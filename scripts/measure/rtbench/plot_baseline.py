#!/usr/bin/env python3
"""Plot the stock-Keystone baseline from summary.csv (issue #8).

Two figures per ADR-0001, both dimensionless:
  * baseline-missratio: deadline miss ratio vs. U at the contended host-load
    level (k=4) — the stock line of the headline chart (isomorphic to RT-TEE
    Fig. 8); k=0 and k=1 in a lighter style for the appendix table's shape.
    Lines are medians over task sets with a p10–p90 band (#14).
  * baseline-overhead: world-switch count per hyperperiod vs. U.

Needs matplotlib: python3 -m venv .venv && .venv/bin/pip install matplotlib
"""
import argparse
import csv
import os
from collections import defaultdict

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402


def load(path):
    rows = defaultdict(dict)  # k -> U -> row
    with open(path) as f:
        for r in csv.DictReader(f):
            rows[int(r["k"])][float(r["U"])] = r
    return rows


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--outdir", required=True,
                   help="sweep dir holding summary.csv; figures land here too")
    a = p.parse_args()
    rows = load(os.path.join(a.outdir, "summary.csv"))

    styles = {4: dict(color="#c0392b", lw=2, marker="o", ms=4,
                      label="stock Keystone, k=4 (headline)"),
              1: dict(color="#e67e22", lw=1, marker="s", ms=3, alpha=0.7,
                      label="k=1"),
              0: dict(color="#7f8c8d", lw=1, marker="^", ms=3, alpha=0.7,
                      label="k=0 (overhead check)")}

    fig, ax = plt.subplots(figsize=(5.5, 3.8))
    for k in (0, 1, 4):
        if k not in rows:
            continue
        us = sorted(rows[k])
        med = [float(rows[k][u]["miss_ratio_median"]) for u in us]
        ax.plot(us, med, **styles[k])
        if k == 4:
            lo = [float(rows[k][u]["miss_ratio_p10"]) for u in us]
            hi = [float(rows[k][u]["miss_ratio_p90"]) for u in us]
            ax.fill_between(us, lo, hi, color="#c0392b", alpha=0.15,
                            label="k=4 p10–p90 over task sets")
    ax.set_xlabel("total utilization U")
    ax.set_ylabel("deadline miss ratio")
    ax.set_title("Stock Keystone baseline: untrusted Linux schedules Γ")
    ax.set_ylim(-0.02, 1.02)
    ax.grid(alpha=0.3)
    ax.legend(fontsize=8)
    fig.tight_layout()
    for ext in ("png", "pdf"):
        fig.savefig(os.path.join(a.outdir, f"baseline-missratio.{ext}"),
                    dpi=200)

    fig2, ax2 = plt.subplots(figsize=(5.5, 3.8))
    for k in (0, 1, 4):
        if k not in rows:
            continue
        us = sorted(rows[k])
        iph = [float(rows[k][u]["intr_per_hyper_mean"]) for u in us
               if rows[k][u]["intr_per_hyper_mean"]]
        ax2.plot(us[:len(iph)], iph, **styles[k])
    ax2.set_xlabel("total utilization U")
    ax2.set_ylabel("world switches per hyperperiod\n(sbi_stop_enclave(0) count)")
    ax2.set_title("Stock Keystone: fixed-tick yield overhead")
    ax2.grid(alpha=0.3)
    ax2.legend(fontsize=8)
    fig2.tight_layout()
    for ext in ("png", "pdf"):
        fig2.savefig(os.path.join(a.outdir, f"baseline-overhead.{ext}"),
                     dpi=200)

    print(f"figures written to {a.outdir}")


if __name__ == "__main__":
    main()
