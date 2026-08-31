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
  **identical across all enclaves of a run and across runs** (TBD value),
  confirming logical time is a pure function of executed instructions.
- **Clock diagnostics.** In-enclave `rdtime` and `rdcycle` both tick;
  `rdcycle == 100 x rdtime` under icount (cycle counter advances with
  virtual ns). Stamps use `rdtime`, same domain as the host's epoch.
- **k=0 gives (near-)zero misses** at low U — the pure-overhead check.

## Results

TBD after sweep: headline numbers, chart references, flagged-run count.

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
