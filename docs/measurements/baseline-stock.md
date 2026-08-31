# Stock-Keystone baseline: deadline misses under untrusted Linux scheduling

The measured baseline of ADR-0001's headline comparison (issue #8): the task
set Γ packed as m single-task enclaves, one host process each, scheduled by
untrusted Linux; k plain busy-loop host processes as uncooperative load.
Everything here is dimensionless (logical time via `-icount shift=6,sleep=off`,
counts and ratios only) and reused unchanged for the final comparison.

Run **2026-08-31** on the pinned toolchain (`TOOLCHAIN-PINS.md`): QEMU 7.2.1,
OpenSBI 1.1 with the **stock** SM (no ADR-0003 prototype symbols), Linux
6.1.32, `QEMU_SMP=1`. Harness: `scripts/measure/rtbench/`.

## Reproducing

```sh
scripts/measure/rtbench/stage_image.sh     # cross-build + stage rootfs copy
scripts/measure/rtbench/run_sweep.py --shards 6
python3 scripts/measure/rtbench/plot_baseline.py --outdir <sweep dir>
```

330 unattended boots-shards (11 U points x 10 UUniFast task sets x
k in {0,1,4}), sharded over parallel QEMU instances — parallel-safe because
of icount (#13). Raw per-job data and summaries land beside the shard logs;
the committed copies live under `docs/measurements/data/baseline/`.

## Setup facts (verified in-run, every run)

- **Calibration is deterministic.** Each enclave calibrates its spin loop
  against rdtime at startup (min over 256 short segments): `calmin` came out
  **6561 in all 1320 enclaves of the sweep** — logical time really is a pure
  function of executed instructions.
- **Clock diagnostics.** In-enclave `rdtime` and `rdcycle` both tick;
  `rdcycle == 100 x rdtime` under icount (cycle counter advances with
  virtual ns). Stamps use `rdtime`, same domain as the host's epoch.
- **k=0 stays at 0–2% misses at U=0.5** (one 8% outlier, explained below) —
  the pure-overhead check.

## Results

**330/330 runs clean** (no watchdog, barrier, calibration, or job-count
flags); 54,450 jobs; sweep wall time 306 s on 6 shards. Figures and raw data:
`data/baseline/` (`baseline-missratio.*`, `baseline-overhead.*`,
`summary.csv`, `runs.csv`, `jobs.csv.gz`, gzipped shard logs).

Deadline miss ratio (mean over 10 task sets):

| U | k=0 | k=1 | k=4 (headline) |
|------|------|------|------|
| 0.50 | 0.014 | 0.103 | **0.386** |
| 0.60 | 0.045 | 0.304 | **0.540** |
| 0.70 | 0.111 | 0.345 | **0.664** |
| 0.80 | 0.239 | 0.457 | **0.759** |
| 0.90 | 0.339 | 0.428 | **0.685** |
| 1.00 | 0.470 | 0.642 | **0.765** |

Reading, in the terms the thesis needs:

- **Contended (k=4): 39–77% of jobs miss across the whole sweep.** Under
  fair-share scheduling the four enclave processes and four spinners each get
  ~1/8 of the hart, so any task with u_i above its share is structurally
  doomed regardless of feasibility — the expected shape, demonstrated rather
  than asserted.
- **Even unloaded (k=0), misses rise 1.4% → 47% with U.** CFS gives each of
  the m runnable processes ~1/m of the hart, not its share u_i; whenever a
  task's u_i exceeds 1/m during overlap windows it misses even though EDF/RM
  would trivially schedule Γ (U ≤ 1, m=4). Verified at task granularity:
  in `u050s04k0` (8% outlier) every miss belongs to the one task with
  u = 0.261 > 1/4, tightest period; the other three tasks miss nothing.
  This is the sharpest single fact for the motivation chapter: **the baseline
  fails Γ even with zero host load**, because no level of the stack schedules
  by deadline or share.
- **Variance across task sets is wide** (k=4 min–max band 0.13–1.0). Each U
  point draws 10 fresh UUniFast sets, so skewed shares dominate the spread;
  per-set lines are reproducible (icount).
- **Overhead: 20 → 44 world switches per hyperperiod** as U rises (k=4;
  k-dependence small), counted at the host boundary from the epoch barrier to
  enclave exit. This is the stock fixed-tick cost the event-driven design
  must beat.
- **Observed effective tick ≈ 25–30k mtime, not the nominal 10k** of
  `DEFAULT_CLOCK_DELAY`: `mtimecmp` is shared between Eyrie and Linux (both
  program it through SBI, last write wins) and re-arming happens only after
  the host chooses to resume the enclave, so the yield cadence is stretched
  by resume latency and by Linux's own timer programming. The stock tick is
  not even reliably periodic — one more mechanism fact feeding ADR-0003's
  case for SM timer ownership.

Not produced here: the *adversarial* host-load statement figure (host
withholds resumption; trivially ratio 1.0 against stock). ADR-0001 keeps it
as a separate statement figure at comparison time, not part of the sweep.

## Harness notes (pitfalls that cost a debugging round)

- **GCC hoists pure spin loops.** The job's busy-loop is a pure function of
  its iteration count; at -O2 GCC proved it loop-invariant and called it once
  for the whole job loop, collapsing every job to two adjacent rdtime reads.
  An empty `asm volatile` on the accumulator (zero instructions) makes it
  impure. The parser flags any recurrence (`cal_broken`: calmin under 1000).
- **MAX_EDGE_CALL is 10** (`sdk/include/edge/edge_common.h`) and the bound
  check is off by one (`register_call(10)` writes out of bounds). Harness
  ocall IDs sit at 5–8.
- **The epoch barrier needs a wide margin.** Post-barrier wakeup under k=4
  contention measured ~15M mtime worst-case; the margin is 30M so release 0
  is never late by construction (`late_start` flag guards the invariant).
- **World switches are counted at the host boundary**: one
  `Error::EnclaveInterrupted` return is exactly one `sbi_stop_enclave(0)`
  from `runtime/sys/interrupt.c`; edge calls are counted separately. The SDK
  host classes are compiled into the runner with a harness-local accessor —
  nothing on the target (SM, Eyrie, driver) is modified.
