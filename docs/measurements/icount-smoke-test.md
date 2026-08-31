# icount logical time — smoke test on the pinned QEMU

Validates the time-base decision of [ADR-0001](../adr/0001-baseline-workload-and-chart-axes.md)
before the measurement harness builds on it. Issue
[#13](https://github.com/CLiun/keystone-scheduler/issues/13); blocks #8.

Run **2026-08-31** on the pinned QEMU **7.2.1** from
`build-generic64/buildroot.build/host/bin/`, host: 8-core Ubuntu 22.04.5.

## Working flag line

```
-icount shift=6,sleep=off
```

added alongside the already-decided `-cpu rv64,sstc=false` and `QEMU_SMP=1`.
`shift=6` needed no adjustment: it booted and ran enclaves first try. It is
wired into `mkutils/plat/generic/run.mk` as `QEMU_ICOUNT`, on by default, with
`make run-interactive` to turn it off (see *Interactive login* below).

## Reproducing

```sh
scripts/measure/prepare_image.sh
scripts/measure/icount_smoke.py --label base                            # wall clock
scripts/measure/icount_smoke.py --label ic6 --icount shift=6,sleep=off  # logical time
```

`prepare_image.sh` stages a *copy* of `rootfs.ext2` carrying an mtime probe and
an `S99bench` init script; the pinned images are never modified. Each run boots,
runs the workload unattended, and powers off.

Firmware under test was the **stock** SM — `fw_jump.elf` contains no
`vtimer` symbols from the ADR-0003 prototype. `bootrom.bin` and `Image`
match the `TOOLCHAIN-PINS.md` checksums; `fw_jump.elf` and `rootfs.ext2` do not,
because they were rebuilt on 2026-08-31 from stock sources and Buildroot output
is not bit-reproducible.

## 1. Boots, and an enclave runs end-to-end — yes

Under icount, unchanged from wall clock: `hello.ke` prints `hello, world!`, and
`tests.ke` passes the whole suite — `test-stack`, `test-loop`, `test-malloc`,
`test-long-nop`, `test-fibonacci`, `test-fib-bench`, `test-attestation`
(*Attestation report SIGNATURE is valid*), `test-untrusted`, `test-data-sealing`.
So icount interacts correctly with both virtio-blk and Sstc-disabled
timekeeping, which was the specific worry.

## 2. Determinism — the useful half holds, bit-exactness does not

**Two identical runs do not produce identical readings.** This is not a
misconfiguration. `-icount` makes the *virtual clock* a function of executed
instructions; it does not make the *instruction stream* identical, because
asynchronous host events (device completions, console I/O) still land at
varying points. QEMU only guarantees reproducible execution in record/replay
mode, which is built on top of icount rather than implied by it.

What icount *does* deliver is the property ADR-0001 actually argues for:
**logical time no longer depends on host load.** Measuring the enclave
workload's duration in logical time (the `hello`→`tests` interval):

| configuration | idle run 1 | idle run 2 | 8 cores fully loaded | spread |
| --- | --- | --- | --- | --- |
| wall clock (no icount) | 4.14 | — | 7.59 | **+83%** |
| `-icount shift=6,sleep=off` | 237.46 | 236.95 | 236.98 | **0.21%** |
| icount, no net/rng, `rtc clock=vm` | 236.69 | 236.91 | — | 0.09% |
| icount + initramfs (no block I/O) | 24.98 | 24.97 | — | 0.04% |

Without icount, saturating the host's 8 cores inflates the guest's own view of
how long its workload took by 83%. With icount the same stressor moves it by
0.2% — no more than two idle runs differ from each other.

Residual variance is concentrated in the boot and device-probe phase (the
absolute `boot` mark varies by up to 7% between runs) and largely drains away
once the workload is running. Removing block I/O by booting an initramfs
tightens every mark to ~0.1%, but still does not reach bit-exactness.

**Consequence for the harness:** report metrics as *intervals within one run*,
never as absolute mtime readings compared across runs, and treat ~0.2% as the
noise floor. ADR-0001's phrase "reproducible run-to-run" is accurate at that
tolerance, not bit-exactly.

## 3. Slowdown — tolerable

Wall-clock cost of the same unattended workload, idle host:

| phase | wall clock | icount | factor |
| --- | --- | --- | --- |
| boot to init | 4.94 s | 5.80 s | 1.17× |
| `hello.ke` | 2.19 s | 2.68 s | 1.22× |
| `tests.ke` | 4.14 s | 8.07 s | 1.95× |
| **whole run** | **11.54 s** | **16.85 s** | **1.46×** |

About 1.5× overall, approaching 2× on compute-heavy enclave work. The planned
sweep — 11 U points × 10 task sets × 3 systems = 330 runs — costs roughly
**1.6 hours sequentially** at this workload's size. Comfortably overnight.

It is also better than that, because icount makes runs *parallel-safe*: the
fully-loaded run above returned the same logical duration as the idle ones, so
the sweep can be fanned out across cores without corrupting its own
measurements. Under wall clock that same parallelism would inflate results by
the 83% shown above.

## Two operational findings

**Interactive login is impossible under icount.** With `sleep=off`, virtual
time races ahead of real time whenever the guest idles, so `login(1)`'s
60-second timeout expires in about one second of wall clock — the password is
echoed and the prompt resets, forever. Every measurement run must therefore
drive the guest non-interactively (this test uses an `S99bench` init script that
runs the workload and powers off). This is a hard constraint on the harness in
#7/#8, and the reason `make run-interactive` exists.

**Logical time is inflated, by design.** `shift=6` means one instruction per
64 ns of virtual time, so the same work reports ~29× more elapsed guest time
than wall clock does. mtime is thereby a linear function of instructions
retired — the intended dimensionless *logical tick* of CONTEXT.md — and must
never be read as microseconds.
