#!/usr/bin/env python3
"""Generate the rtbench sweep manifest (issue #8, parameters from ADR-0001).

Deterministic: fixed seed, so the committed manifest.txt is reproducible and
the same task sets can be replayed against the hierarchical scheduler later.

Sweep: U in 0.50..1.00 step 0.05 x 30 task sets (UUniFast) x k in {0,1,4}.
Fixed non-harmonic periods {20,30,40,60} logical ticks; 1 tick = 10000 mtime
units (1 ms virtual at the pinned 10 MHz timebase); hyperperiod 120 ticks.
Common random numbers across U (#14): each set index draws its UUniFast share
shape and share->period assignment once at U=1 and rescales per U point
(UUniFast is scale-invariant, so the per-U distribution is unchanged), which
keeps each set's curve smooth along the U axis instead of resampling noise at
every point. Shares are reused for every k, so the host-load axis varies
nothing else.

Writes manifest.txt (sh-friendly, consumed by guest/run_all.sh) and
tasksets.json (full metadata for the offline analysis).
"""
import json
import os
import random

SEED = 20260831
M = 4
PERIODS_TICKS = [20, 30, 40, 60]
TICK_MTIME = 10000
HYPER_TICKS = 120
N_HYPER = 11          # 1 warm-up hyperperiod (discarded) + 10 measured
U_POINTS = [round(0.50 + 0.05 * i, 2) for i in range(11)]
N_SETS = 30
K_LEVELS = [0, 1, 4]

HERE = os.path.dirname(os.path.abspath(__file__))


def uunifast(rng, n, u):
    """Bini & Buttazzo UUniFast: n utilization shares summing to u."""
    shares = []
    sum_u = u
    for i in range(1, n):
        next_sum = sum_u * rng.random() ** (1.0 / (n - i))
        shares.append(sum_u - next_sum)
        sum_u = next_sum
    shares.append(sum_u)
    return shares


def main():
    shapes = []
    for s in range(N_SETS):
        rng = random.Random((SEED, s).__hash__())
        shape = uunifast(rng, M, 1.0)
        periods = PERIODS_TICKS[:]
        rng.shuffle(periods)  # random share->period assignment, fixed per set
        shapes.append((shape, periods))

    manifest, meta = [], []
    for u in U_POINTS:
        for s in range(N_SETS):
            shape, periods = shapes[s]
            shares = [x * u for x in shape]
            tasks = []
            for share, t_ticks in zip(shares, periods):
                t_mtime = t_ticks * TICK_MTIME
                c_mtime = max(1, round(share * t_mtime))
                njobs = N_HYPER * HYPER_TICKS // t_ticks
                tasks.append({"T_ticks": t_ticks, "T": t_mtime, "C": c_mtime,
                              "u": share, "njobs": njobs})
            tasks.sort(key=lambda x: x["T"])  # stable task_idx = RM order
            for k in K_LEVELS:
                tag = f"u{int(round(u * 100)):03d}s{s:02d}k{k}"
                row = [tag, f"{u:.2f}", str(s), str(k)]
                for t in tasks:
                    row += [str(t["T"]), str(t["C"]), str(t["njobs"])]
                manifest.append(" ".join(row))
                meta.append({"tag": tag, "U": u, "set": s, "k": k,
                             "tasks": tasks})

    with open(os.path.join(HERE, "manifest.txt"), "w") as f:
        f.write("# tag U set k  then per task: T C njobs (mtime units)\n")
        f.write("\n".join(manifest) + "\n")
    with open(os.path.join(HERE, "tasksets.json"), "w") as f:
        json.dump({"seed": SEED, "tick_mtime": TICK_MTIME,
                   "hyper_mtime": HYPER_TICKS * TICK_MTIME,
                   "n_hyper": N_HYPER, "runs": meta}, f, indent=1)
    print(f"{len(manifest)} runs -> manifest.txt, tasksets.json")


if __name__ == "__main__":
    main()
