/* rtbench: shared protocol between the periodic-task eapp and its host
 * runner (issue #8, baseline harness per ADR-0001).
 *
 * All times are raw mtime units read with rdtime. Under the pinned
 * `-icount shift=6,sleep=off` these are logical ticks: a linear function of
 * executed instructions, never microseconds. 1 ADR "logical tick" =
 * RTB_TICK_MTIME mtime units; periods {20,30,40,60} ticks come pre-scaled in
 * the manifest, so this header deals in mtime only.
 */
#ifndef RTB_PROTO_H
#define RTB_PROTO_H

#include <stdint.h>

/* Ocall IDs. Must be < MAX_EDGE_CALL (10, edge_common.h) — the dispatch
 * table is that small and register_call(10) even writes out of bounds.
 * 1-4 are only conventionally used by the stock examples; this harness
 * registers its own table, so 5-8 are free and safely in range. */
#define RTB_OCALL_GET_CFG    5 /* -> struct rtb_cfg */
#define RTB_OCALL_WAIT_EPOCH 6 /* enclave ready; blocks until the launcher
                                  publishes the epoch; -> uint64_t epoch */
#define RTB_OCALL_WAIT_UNTIL 7 /* struct rtb_wait -> uint64_t now */
#define RTB_OCALL_DUMP       8 /* struct rtb_dump + trace, no return */

struct rtb_cfg {
  uint64_t period;   /* T_i, mtime units */
  uint64_t wcet;     /* C_i, mtime units of pure spin work per job */
  uint64_t njobs;    /* jobs to run (N_HYPER * hyperperiod / T_i) */
};

struct rtb_wait {
  uint64_t target;   /* absolute mtime to wait for */
  uint64_t job;      /* job index, for host-side waypoint bookkeeping */
};

/* One job's in-enclave stamps. Release is implicit: epoch + j*T. */
struct rtb_job {
  uint64_t start;    /* rdtime just before the spin */
  uint64_t finish;   /* rdtime just after */
};

#define RTB_MAX_JOBS 128

struct rtb_dump {
  /* time-source diagnostics: alternating counter reads around a fixed spin,
   * taken at startup — sanity-checks the enclave's clock every run */
  uint64_t diag_time[4];
  uint64_t diag_cycle[4];
  uint64_t epoch;      /* echo of what the enclave used */
  uint64_t cal_min;    /* min mtime delta over calibration segments */
  uint64_t cal_iters;  /* iterations per calibration segment */
  uint64_t iters_job;  /* derived spin iterations per job */
  uint64_t acc;        /* spin sink, defeats dead-code elimination */
  uint64_t njobs;      /* entries in trace[] */
  struct rtb_job trace[RTB_MAX_JOBS];
};

/* Calibration: segments short enough (~0.6 Eyrie ticks) that most run
 * unpreempted; min-filter discards the preempted ones. */
#define RTB_CAL_SEGS  256
#define RTB_CAL_ITERS 2048

#endif
