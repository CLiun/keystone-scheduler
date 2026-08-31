######################
## QEMU run targets ##
######################

KEYSTONE_PORT   ?= 9821
QEMU_DBG_PORT   ?= $(shell echo $$(( $(KEYSTONE_PORT) + 1)) )
QEMU_DEBUG      := -gdb tcp::$(QEMU_DBG_PORT) -S

QEMU_MEM        ?= 2G
# Single hart by default: every scheduling experiment must run QEMU_SMP=1, and
# the upstream default of 4 silently flattens results by letting host load run
# on another hart (see the map's standing constraints). Override explicitly
# for non-measurement boots if ever needed.
QEMU_SMP        ?= 1


# Logical time (ADR-0001): mtime advances per executed instruction rather than
# with the host's wall clock, so host load cannot leak into a measurement.
# Smoke-tested in #13 on the pinned QEMU 7.2.1: ~1.5x slower, and the enclave
# workload's logical duration moves 0.2% under full host load versus 83%
# without it.
#
# YOU CANNOT LOG IN INTERACTIVELY WITH THIS ON. sleep=off lets virtual time
# race ahead of real time whenever the guest idles at a prompt, so login(1)'s
# 60-second timeout expires in about a second of wall clock. That is correct
# behaviour, not a bug: measurement runs must drive the guest
# non-interactively. For a hands-on boot use `make run-interactive`.
QEMU_ICOUNT     ?= shift=6,sleep=off
# Deferred, so `run-interactive` can clear QEMU_ICOUNT per-target.
QEMU_ICOUNT_FLAG = $(if $(QEMU_ICOUNT),-icount $(QEMU_ICOUNT))

QEMU_FLAGS := -m $(QEMU_MEM) -smp $(QEMU_SMP) -nographic \
                -machine virt,rom=$(BUILDROOT_BUILDDIR)/images/bootrom.bin \
                -bios $(BUILDROOT_BUILDDIR)/images/fw_jump.elf \
                -kernel $(BUILDROOT_BUILDDIR)/images/Image \
                -drive file=$(BUILDROOT_BUILDDIR)/images/rootfs.ext2,format=raw,id=hd0 \
                -device virtio-blk-device,drive=hd0 \
                -append "console=ttyS0 ro root=/dev/vda" \
                -netdev user,id=net0,net=192.168.100.1/24,dhcpstart=192.168.100.128,hostfwd=tcp::$(KEYSTONE_PORT)-:22 \
                -device virtio-net-device,netdev=net0 \
                -device virtio-rng-pci \

ifneq ($(KEYSTONE_DEBUG),)
        QEMU_FLAGS += $(QEMU_DEBUG)
endif

run:
	$(call log,info,Starting QEMU)
	$(BUILDROOT_BUILDDIR)/host/bin/qemu-system-riscv$(KEYSTONE_BITS) \
                $(QEMU_FLAGS) $(QEMU_ICOUNT_FLAG)

# Wall-clock time, so the console stays usable. Never measure from this target.
run-interactive: QEMU_ICOUNT :=
run-interactive: run

debug-connect:
	$(call log,info,Connecting to QEMU)
	$(BUILDROOT_BUILDDIR)/host/bin/riscv$(KEYSTONE_BITS)-buildroot-linux-gnu-gdb \
                -iex "set KEYSTONE=$(KEYSTONE)" \
                -x $(KEYSTONE)/scripts/gdb/generic.cfg
