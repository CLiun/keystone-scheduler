#!/usr/bin/env python3
"""Parse rtbench shard logs into per-job and per-run CSVs (issue #8).

Metrics follow ADR-0001:
  * miss: finish > release + T (deadline = period), computed from in-enclave
    rdtime stamps only;
  * warm-up: jobs whose release falls in hyperperiod 0 are discarded;
  * world switches: EnclaveInterrupted resumes counted at the host boundary
    (= sbi_stop_enclave(0) calls from runtime/sys/interrupt.c), taken from
    the epoch barrier to enclave exit, normalized per measured hyperperiod.

Writes jobs.csv.gz, runs.csv and summary.csv into --outdir.
"""
import argparse
import csv
import glob
import gzip
import json
import os
import re
import statistics
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))

RUN_RE = re.compile(r"===RUN tag=(\S+) U=(\S+) set=(\d+) k=(\d+)")
END_RE = re.compile(r"===RUN_END tag=(\S+) rc=(\d+) wdog=(\d+)")
RTT_RE = re.compile(r"===RTT (.*)")
RTJ_RE = re.compile(r"===RTJ tag=(\S+) task=(\d+) j=(\d+) rel=(\d+) "
                    r"start=(\d+) fin=(\d+)")


def kv(line):
    return {k: v for k, v in (w.split("=", 1) for w in line.split())}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--outdir", required=True)
    p.add_argument("--tasksets",
                   default=os.path.join(HERE, "tasksets.json"))
    a = p.parse_args()

    with open(a.tasksets) as f:
        ts = json.load(f)
    hyper = ts["hyper_mtime"]
    n_hyper_meas = ts["n_hyper"] - 1  # first hyperperiod is warm-up

    runs = {}     # tag -> run record
    tasks = defaultdict(dict)   # tag -> task_idx -> RTT fields
    jobs = defaultdict(list)    # tag -> job rows

    for log in sorted(glob.glob(os.path.join(a.outdir, "shard-*.log"))):
        with open(log, errors="replace") as f:
            for line in f:
                m = RUN_RE.search(line)
                if m:
                    runs[m.group(1)] = {"tag": m.group(1),
                                        "U": float(m.group(2)),
                                        "set": int(m.group(3)),
                                        "k": int(m.group(4)),
                                        "rc": None, "wdog": None}
                    continue
                m = END_RE.search(line)
                if m and m.group(1) in runs:
                    runs[m.group(1)]["rc"] = int(m.group(2))
                    runs[m.group(1)]["wdog"] = int(m.group(3))
                    continue
                m = RTT_RE.search(line)
                if m:
                    d = kv(m.group(1))
                    tasks[d["tag"]][int(d["task"])] = d
                    continue
                m = RTJ_RE.search(line)
                if m:
                    tag = m.group(1)
                    rel, start, fin = (int(m.group(i)) for i in (4, 5, 6))
                    jobs[tag].append({"task": int(m.group(2)),
                                      "j": int(m.group(3)),
                                      "rel": rel, "start": start, "fin": fin})

    if not runs:
        sys.exit("no ===RUN records found")

    job_rows, run_rows = [], []
    for tag, r in sorted(runs.items()):
        tt = tasks.get(tag, {})
        flags = []
        if r["rc"] is None:
            flags.append("no_end")
        elif r["rc"] != 0:
            flags.append("runner_fail")
        if r["wdog"]:
            flags.append(f"wdog{r['wdog']}")
        if len(tt) != 4:
            flags.append(f"tasks{len(tt)}")

        epoch = None
        for d in tt.values():
            if int(d.get("epoch", 0)):
                epoch = int(d["epoch"])
                break
        if epoch is None:
            flags.append("no_epoch")

        # calibration dispersion across the run's four enclaves
        rates = [int(d["caliters"]) / int(d["calmin"]) for d in tt.values()
                 if int(d.get("calmin", 0))]
        cal_spread = ((max(rates) - min(rates)) / min(rates)
                      if len(rates) == 4 else None)
        if cal_spread is not None and cal_spread > 0.05:
            flags.append("cal_spread")
        # ~4 inst/iter * 64 ns / 100 ns/unit => thousands of mtime units per
        # 2048-iter segment; near-zero means the spin got optimized away
        if any(int(d.get("calmin", 0)) < 1000 for d in tt.values()):
            flags.append("cal_broken")
        # first job starting more than a hyperperiod after its release means
        # the epoch barrier failed, not the scheduler under test
        if epoch is not None:
            j0 = [row["start"] - epoch for row in jobs.get(tag, [])
                  if row["j"] == 0]
            if j0 and min(j0) > hyper:
                flags.append("late_start")

        n_jobs = n_miss = 0
        lateness_max = 0.0
        for row in jobs.get(tag, []):
            d = tt.get(row["task"])
            if not d or epoch is None:
                continue
            T = int(d["T"])
            h = (row["rel"] - epoch) // hyper
            deadline = row["rel"] + T
            miss = 1 if row["fin"] > deadline else 0
            warm = 1 if h < 1 else 0
            if not warm:
                n_jobs += 1
                n_miss += miss
                lateness_max = max(lateness_max,
                                   (row["fin"] - deadline) / T)
            job_rows.append([tag, r["U"], r["set"], r["k"], row["task"], T,
                             int(d["C"]), row["j"], h, row["rel"],
                             row["start"], row["fin"], miss, warm])

        expect_jobs = sum(int(d["njobs"]) for d in tt.values()) \
            - 15 if len(tt) == 4 else 0  # minus warm-up hyperperiod's 15 jobs
        if n_jobs != expect_jobs:
            flags.append(f"jobs{n_jobs}/{expect_jobs}")

        # world switches, epoch barrier -> enclave exit
        n_intr = sum(int(d["nintr"]) - int(d["intr_ready"])
                     for d in tt.values()) if len(tt) == 4 else None
        n_edge = sum(int(d["nedge"]) - int(d["edge_ready"])
                     for d in tt.values()) if len(tt) == 4 else None

        run_rows.append([tag, r["U"], r["set"], r["k"], n_jobs, n_miss,
                         round(n_miss / n_jobs, 6) if n_jobs else None,
                         round(lateness_max, 4),
                         n_intr,
                         round(n_intr / n_hyper_meas, 2)
                         if n_intr is not None else None,
                         n_edge,
                         round(cal_spread, 5) if cal_spread is not None
                         else None,
                         ";".join(flags)])

    with gzip.open(os.path.join(a.outdir, "jobs.csv.gz"), "wt",
                   newline="") as f:
        w = csv.writer(f)
        w.writerow(["tag", "U", "set", "k", "task", "T", "C", "j", "hyper",
                    "rel", "start", "fin", "miss", "warmup"])
        w.writerows(job_rows)

    with open(os.path.join(a.outdir, "runs.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["tag", "U", "set", "k", "jobs", "misses", "miss_ratio",
                    "lateness_max", "n_intr", "intr_per_hyper", "n_edge",
                    "cal_spread", "flags"])
        w.writerows(run_rows)

    # summary: aggregates over task sets per (U, k), clean runs only. The
    # plotted statistic is median + p10-p90 (#14): the min-max band only
    # widens with more sets, and the mean is dragged around by skewed draws.
    agg = defaultdict(list)
    bad = 0
    for row in run_rows:
        if row[12]:
            bad += 1
            continue
        agg[(row[1], row[3])].append(row)
    with open(os.path.join(a.outdir, "summary.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["U", "k", "nsets", "miss_ratio_mean", "miss_ratio_median",
                    "miss_ratio_p10", "miss_ratio_p90", "miss_ratio_min",
                    "miss_ratio_max", "intr_per_hyper_mean"])
        for (u, k), rows in sorted(agg.items()):
            mr = [r[6] for r in rows]
            iph = [r[9] for r in rows if r[9] is not None]
            deciles = (statistics.quantiles(mr, n=10) if len(mr) > 1
                       else [mr[0]] * 9)
            w.writerow([u, k, len(rows), round(sum(mr) / len(mr), 6),
                        round(statistics.median(mr), 6),
                        round(deciles[0], 6), round(deciles[8], 6),
                        min(mr), max(mr),
                        round(sum(iph) / len(iph), 2) if iph else None])

    n_flag = sum(1 for r in run_rows if r[12])
    print(f"{len(run_rows)} runs parsed ({n_flag} flagged, "
          f"{bad} excluded from summary), {len(job_rows)} jobs")
    for r in run_rows:
        if r[12]:
            print(f"  FLAGGED {r[0]}: {r[12]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
