/* rtbench eapp: one periodic hard-deadline task inside a stock Keystone
 * enclave (issue #8, ADR-0001 baseline).
 *
 * The task self-reports: rdtime stamps around each job land in an in-enclave
 * buffer dumped through the edge-call path at the end, so the untrusted host
 * never grades its own scheduling. Deadline = period; late jobs run to
 * completion; misses are computed offline.
 *
 * Built -nostdlib against libkeystone-eapp/-edge, same shape as the
 * attestation example. rdtime works in enclave U-mode because the SM adopts
 * the OS's scounteren (sm/src/thread.c: "we take whatever the OS was doing")
 * and Linux enables TM for the vDSO.
 */
#include "app/eapp_utils.h"
#include "app/syscall.h"
#include "edge/edge_common.h"

#include "rtb_proto.h"

static inline uint64_t rdtime(void)
{
  uint64_t t;
  __asm__ volatile("rdtime %0" : "=r"(t));
  return t;
}

static inline uint64_t rdcycle(void)
{
  uint64_t c;
  __asm__ volatile("rdcycle %0" : "=r"(c));
  return c;
}

/* Same LCG body as scripts/measure/guest/mtimeprobe.c, so job work and
 * calibration cost the same instructions per iteration. The empty asm
 * (zero instructions) makes the function impure: without it GCC proves
 * spin() pure, hoists the loop-invariant call out of the job loop, and
 * every job collapses to two adjacent rdtime reads. */
static unsigned long __attribute__((noinline)) spin(unsigned long n)
{
  unsigned long acc = 0;
  for (unsigned long i = 0; i < n; i++) {
    acc = acc * 6364136223846793005UL + 1442695040888963407UL + i;
    __asm__ volatile("" : "+r"(acc));
  }
  return acc;
}

static struct rtb_dump dump;

int main(void)
{
  /* Clock diagnostics: which counters actually tick in enclave U-mode? */
  for (int i = 0; i < 4; i++) {
    dump.diag_time[i] = rdtime();
    dump.diag_cycle[i] = rdcycle();
    if (i < 3)
      dump.acc += spin(10000);
  }

  struct rtb_cfg cfg;
  ocall(RTB_OCALL_GET_CFG, 0, 0, &cfg, sizeof(cfg));
  if (cfg.njobs > RTB_MAX_JOBS)
    cfg.njobs = RTB_MAX_JOBS;

  /* Calibrate iterations-per-mtime-unit. Preempted segments only ever read
   * high, so the min over many short segments approximates the unpreempted
   * rate; under icount that rate is a build constant (~0.2% noise). */
  uint64_t cal_min = ~0UL;
  uint64_t acc = 0;
  for (int s = 0; s < RTB_CAL_SEGS; s++) {
    uint64_t t0 = rdtime();
    acc += spin(RTB_CAL_ITERS);
    uint64_t d = rdtime() - t0;
    if (d > 0 && d < cal_min)
      cal_min = d;
  }
  uint64_t iters_job = cfg.wcet * RTB_CAL_ITERS / cal_min;

  /* Barrier: tell the launcher we are ready, get the common epoch back. */
  uint64_t epoch = 0;
  ocall(RTB_OCALL_WAIT_EPOCH, 0, 0, &epoch, sizeof(epoch));

  for (uint64_t j = 0; j < cfg.njobs; j++) {
    uint64_t release = epoch + j * cfg.period;
    if (rdtime() < release) {
      struct rtb_wait w = { release, j };
      uint64_t now;
      ocall(RTB_OCALL_WAIT_UNTIL, &w, sizeof(w), &now, sizeof(now));
    }
    /* else: backlogged (previous job overran past this release); start
     * immediately — job queueing, not job dropping. */
    dump.trace[j].start = rdtime();
    acc += spin(iters_job);
    dump.trace[j].finish = rdtime();
  }

  dump.epoch = epoch;
  dump.cal_min = cal_min;
  dump.cal_iters = RTB_CAL_ITERS;
  dump.iters_job = iters_job;
  dump.acc = acc;
  dump.njobs = cfg.njobs;
  ocall(RTB_OCALL_DUMP, &dump, sizeof(dump), 0, 0);

  EAPP_RETURN(0);
}

/* Explicit entry: libkeystone-eapp provides no _start, and relying on the
 * first .text address (as the attestation example does) breaks as soon as a
 * second function precedes main. Linked with -Wl,-e,rtb_start. */
void rtb_start(void)
{
  EAPP_RETURN(main());
}
