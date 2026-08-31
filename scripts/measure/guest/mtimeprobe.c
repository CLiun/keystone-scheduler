/* Read the mtime counter (the `time` CSR, driven by QEMU's ACLINT mtimer)
 * around a fixed amount of pure computation, and print the readings.
 *
 * Used by the icount smoke test (issue #13) to check whether logical time is
 * a function of executed instructions rather than of the host's wall clock:
 * the deltas should be stable across runs and unaffected by host load.
 */
#include <stdio.h>
#include <stdlib.h>

static inline unsigned long rdtime(void)
{
	unsigned long t;
	__asm__ volatile("rdtime %0" : "=r"(t));
	return t;
}

/* A fixed, deterministic amount of work. `acc` is printed so the compiler
 * cannot discard the loop. */
static unsigned long spin(unsigned long n)
{
	unsigned long acc = 0;
	for (unsigned long i = 0; i < n; i++)
		acc = acc * 6364136223846793005UL + 1442695040888963407UL + i;
	return acc;
}

int main(int argc, char **argv)
{
	unsigned long n = (argc > 1) ? strtoul(argv[1], NULL, 0) : 2000000;

	unsigned long t0 = rdtime();
	unsigned long acc = spin(n);
	unsigned long t1 = rdtime();
	unsigned long acc2 = spin(n);
	unsigned long t2 = rdtime();

	printf("MTIME t0=%lu t1=%lu t2=%lu d1=%lu d2=%lu acc=%lu/%lu\n",
	       t0, t1, t2, t1 - t0, t2 - t1, acc, acc2);
	return 0;
}
