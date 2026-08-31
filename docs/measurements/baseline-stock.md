# Stock-Keystone baseline: deadline misses under untrusted Linux scheduling

The measured baseline of ADR-0001's headline comparison (issue #8): the task
set Γ packed as m single-task enclaves, one host process each, scheduled by
untrusted Linux; k plain busy-loop host processes as uncooperative load.
Everything here is dimensionless (logical time via `-icount shift=6,sleep=off`,
counts and ratios only) and reused unchanged for the final comparison.

Run **2026-09-01** on the pinned toolchain (`TOOLCHAIN-PINS.md`): QEMU 7.2.1,
OpenSBI 1.1 with the **stock** SM (no ADR-0003 prototype symbols), Linux
6.1.32, `QEMU_SMP=1`. Harness: `scripts/measure/rtbench/`. This sweep uses the
parameters **confirmed** in the #14 review (30 CRN task sets, median + p10–p90
aggregation); it supersedes the first 10-set sweep of 2026-08-31, whose
provisional-parameter numbers survive only in git history.

## Reproducing

```sh
scripts/measure/rtbench/stage_image.sh     # cross-build + stage rootfs copy
scripts/measure/rtbench/run_sweep.py --shards 8
python3 scripts/measure/rtbench/plot_baseline.py --outdir <sweep dir>
```

990 unattended boot-shards (11 U points x 30 UUniFast task sets x
k in {0,1,4}), sharded over parallel QEMU instances — parallel-safe because
of icount (#13). Task sets use common random numbers across U: each set index
draws its share shape and share→period assignment once at U=1 and rescales
per U point, so a set's curve is smooth along U (ADR-0001, confirmed in #14).
Raw per-job data and summaries land beside the shard logs; the committed
copies live under `docs/measurements/data/baseline/`.

## Setup facts (verified in-run, every run)

- **Calibration is deterministic.** Each enclave calibrates its spin loop
  against rdtime at startup (min over 256 short segments): `calmin` came out
  **6561 in all 3960 enclaves of the sweep** — logical time really is a pure
  function of executed instructions.
- **Clock diagnostics.** In-enclave `rdtime` and `rdcycle` both tick;
  `rdcycle == 100 x rdtime` under icount (cycle counter advances with
  virtual ns). Stamps use `rdtime`, same domain as the host's epoch.
- **k=0 stays at 0–5% misses at U=0.5** (median 0.7%) — the pure-overhead
  check.

## Results

**990/990 runs clean** (no watchdog, barrier, calibration, or job-count
flags); 163,350 jobs; sweep wall time 742 s on 8 shards. Figures and raw data:
`data/baseline/` (`baseline-missratio.*`, `baseline-overhead.*`,
`summary.csv`, `runs.csv`, `jobs.csv.gz`, gzipped shard logs).

Deadline miss ratio (median over 30 task sets; means in `summary.csv`):

| U | k=0 | k=1 | k=4 (headline) |
|------|------|------|------|
| 0.50 | 0.007 | 0.083 | **0.460** |
| 0.60 | 0.013 | 0.267 | **0.577** |
| 0.70 | 0.080 | 0.400 | **0.600** |
| 0.80 | 0.230 | 0.403 | **0.600** |
| 0.90 | 0.400 | 0.513 | **0.603** |
| 1.00 | 0.400 | 0.567 | **0.733** |

Reading, in the terms the thesis needs:

- **Contended (k=4): 46–73% of jobs miss (median) across the whole sweep,
  with no knee** — the curve enters the sweep already failing. Under
  fair-share scheduling the four enclave processes and four spinners each get
  ~1/8 of the hart, so any task with u_i above its share is structurally
  doomed regardless of feasibility — the expected shape, demonstrated rather
  than asserted. The #14 review confirmed this kneelessness as the motivation
  fact, not a parameter defect: the headline chart's knees belong to the
  hierarchical lines.
- **Even unloaded (k=0), median misses rise 0.7% → 40% with U.** CFS gives
  each of the m runnable processes ~1/m of the hart, not its share u_i;
  whenever a task's u_i exceeds 1/m during overlap windows it misses even
  though EDF/RM would trivially schedule Γ (U ≤ 1, m=4). Verified at task
  granularity: 93.2% of all k=0 misses (8,886 of 9,532) belong to tasks with
  u_i > 1/4; the remainder are overlap-window interference on tasks below the
  fair share. This is the sharpest single fact for the motivation chapter:
  **the baseline fails Γ even with zero host load**, because no level of the
  stack schedules by deadline or share.
- **Variance across task sets is real and reported honestly** (k=4 p10–p90
  band 0.15–1.0): skewed UUniFast draws dominate the spread. Common random
  numbers across U (#14) remove the point-to-point resampling noise, so the
  medians are monotone and per-set curves smooth; per-set lines are
  reproducible (icount).
- **Overhead: 21 → 40 world switches per hyperperiod** as U rises (k=4;
  k=0 reaches 46), counted at the host boundary from the epoch barrier to
  enclave exit. This is the stock fixed-tick cost the event-driven design
  must beat — and the margin is thin: Γ releases 15 jobs per hyperperiod, so
  a naive event-driven scheduler does not beat these counts by an order of
  magnitude (the honest framing is tracked on the map).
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
