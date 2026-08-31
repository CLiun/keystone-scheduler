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

# PROTOTYPE (sm-timer-mux): pin Sstc off as defence in depth; the SM also
# forces menvcfg.STCE=0 and strips sstc from the DT (ADR-0003).
QEMU_CPU        ?= rv$(KEYSTONE_BITS),sstc=false

QEMU_FLAGS := -m $(QEMU_MEM) -smp $(QEMU_SMP) -cpu $(QEMU_CPU) -nographic \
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
	$(BUILDROOT_BUILDDIR)/host/bin/qemu-system-riscv$(KEYSTONE_BITS) $(QEMU_FLAGS)

debug-connect:
	$(call log,info,Connecting to QEMU)
	$(BUILDROOT_BUILDDIR)/host/bin/riscv$(KEYSTONE_BITS)-buildroot-linux-gnu-gdb \
                -iex "set KEYSTONE=$(KEYSTONE)" \
                -x $(KEYSTONE)/scripts/gdb/generic.cfg
