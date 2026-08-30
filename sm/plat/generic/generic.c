#include <platform_override.h>
#include <libfdt.h>
#include <sbi_utils/fdt/fdt_helper.h>
#include <sbi_utils/fdt/fdt_fixup.h>

#include "sm.h"

static int generic_final_init(bool cold_boot, const struct fdt_match *match) {
        sm_init(cold_boot);
        return 0;
}

/* PROTOTYPE (sm-timer-mux): the SM owns the timer, so S-mode must not be
 * offered Sstc. menvcfg.STCE=0 makes stimecmp trap, but Linux probes Sstc
 * from the ISA string in the DT and would die on the trap — so strip the
 * "_sstc" token from every cpu node's riscv,isa before S-mode boots. */
static int generic_fdt_fixup(void *fdt, const struct fdt_match *match) {
        int cpus, cpu, len, i, o;
        const char *isa;
        char buf[256];

        cpus = fdt_path_offset(fdt, "/cpus");
        if (cpus < 0)
                return 0;

        fdt_for_each_subnode(cpu, fdt, cpus) {
                isa = fdt_getprop(fdt, cpu, "riscv,isa", &len);
                if (!isa || len <= 0 || len > (int)sizeof(buf))
                        continue;
                for (i = 0, o = 0; i < len;) {
                        if (i + 5 <= len &&
                            isa[i] == '_' && isa[i+1] == 's' &&
                            isa[i+2] == 's' && isa[i+3] == 't' &&
                            isa[i+4] == 'c' &&
                            (i + 5 == len || isa[i+5] == '_' ||
                             isa[i+5] == '\0')) {
                                i += 5;
                                continue;
                        }
                        buf[o++] = isa[i++];
                }
                if (o != len)
                        fdt_setprop(fdt, cpu, "riscv,isa", buf, o);
        }
        return 0;
}

static const struct fdt_match generic_match[] = {
	{ .compatible = "riscv-virtio" },
	{ .compatible = "riscv-virtio,qemu" },
	{ },
};

const struct platform_override generic = {
	.match_table = generic_match,
        .final_init = generic_final_init,
        .fdt_fixup = generic_fdt_fixup
};
