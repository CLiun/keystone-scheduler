---
status: accepted
---

# Baseline workload and chart axes

The thesis's headline comparison (stock Keystone vs. hierarchical scheduling) needs a
baseline measured before the new design exists, on a harness reused unchanged for the
final comparison. Stock Keystone allows one task per enclave (`MAX_ENCL_THREADS 1` in
`sm/src/enclave.h`), so a multi-task baseline cannot live inside one enclave. We decided:
**the task set is the invariant and the packing is the variable.** One logical task set
Γ of m periodic tasks; the baseline runs each task in its own enclave (m single-task
enclaves, one host process each, scheduled by untrusted Linux), the final design runs
the same Γ under the hierarchical scheduler. The chart then compares "who schedules Γ",
which is exactly the thesis question, and the baseline needs zero Keystone modification.

## Locked (structural)

- **Headline chart:** X = total utilization U, 0.5–1.0 in 0.05 steps; Y = deadline miss
  ratio (missed jobs / total jobs). **One panel**, at the contended host-load level
  (k = 4 spinning host processes): lines stock / hier-RM / hier-EDF. Deliberately
  isomorphic to RT-TEE Fig. 8. Data for k ∈ {0, 1} is collected every run and reported
  in a table or appendix; k = 0 doubles as the pure-overhead check.
- **Host load model:** *uncooperative* load = k plain busy-loop host processes (no
  stress-ng dependency) and provides the chart; *adversarial* load (host withholds
  resumption) is a separate small statement figure, not a sweep — against stock Keystone
  the outcome is trivially miss ratio 1.0.
- **Overhead figure:** X = U (aligned), Y = world-switch count per hyperperiod, counted
  at the `sbi_stop_enclave` call site in `runtime/sys/interrupt.c`; one line per system.
  Resumption (host→enclave) counts are also collected as a consistency check (must match
  yields ±1 per activation) but only yields are reported.
- **Time base:** logical time via QEMU `-icount shift=6,sleep=off`, making `mtime` a
  function of executed instructions rather than of the host's wall clock, dimensionless
  by construction. (Stock `run.mk` passes no `-icount`, so wall-clock TCG would let the
  *host machine's* load leak into guest timing.) Smoke-tested on the pinned QEMU 7.2.1 —
  see [the measurement record](../measurements/icount-smoke-test.md). The decision stands,
  with two corrections to this bullet's original wording:
  - Not *bit-exactly* reproducible run-to-run. `-icount` fixes the virtual clock, not the
    instruction stream; asynchronous host events still land at varying points, and only
    QEMU's record/replay mode makes execution reproducible. Measured noise floor is
    **~0.2%**, against **83%** inflation from host load with no `-icount` at all. Metrics
    must therefore be intervals within one run, never absolute mtime compared across runs.
  - Measurement runs cannot use the console interactively: virtual time races ahead while
    the guest idles, so `login(1)` times out before a password can be typed. The harness
    drives the guest from an init script.
- **Instrumentation:** enclave tasks self-report — job release/completion stamps into a
  preallocated in-enclave buffer, dumped through the existing edge-call path at teardown;
  misses computed offline. The host never grades its own behaviour (it is the adversary);
  the SM stays unmodified in the baseline.
- **Job model:** each job is a calibrated busy-loop in logical time; late jobs run to
  completion (nothing in stock Keystone could abort them, and the new design gets no
  courtesy the baseline lacks); a late or never-started job counts as 1 miss.

## Confirmed (reviewed against the first baseline plots, issue #14)

Originally provisional, adopted so the harness could be built; reviewed against the first
stock-Keystone sweep (issue #8) and confirmed or amended as follows:

- **m = 4** tasks — confirmed. (RM bound U_lub(4) ≈ 0.757 sits mid-sweep, so the RM/EDF
  separation is visible if it exists. The k=0 sweep validated the mechanism at task
  granularity: misses trace exactly to tasks with u_i > 1/m under CFS's fair shares.)
- **Periods {20, 30, 40, 60} logical ticks, hyperperiod 120** — confirmed; deliberately
  *non-harmonic*: harmonic periods push RM's schedulable bound to 1.0 and would erase the
  separation the chart exists to show. Fixed set at every U point; only execution times scale.
- **Utilization shares via UUniFast, with common random numbers across U** — amended:
  each set index draws its share shape and share→period assignment once at U = 1 and
  rescales per U point. UUniFast is scale-invariant, so the per-point distribution is
  unchanged, but each set's curve becomes smooth along U instead of resampling noise at
  every point.
- **30 task sets per U point** — amended from 10: the 10-set mean was visibly jagged and
  non-monotonic. Sweep cost is not a constraint (990 runs in minutes under icount sharding).
- **Aggregation: median over task sets with a p10–p90 band** — amended from mean +
  min–max: the min–max band only widens with more sets (it touched 0.13 and 1.0 at 10),
  and the mean is dragged by skewed draws. Means stay in `summary.csv` for the record.
- **11 hyperperiods per run, first discarded as warm-up** — confirmed (exceeds the
  provisional "≥5"; 10 measured).
- **Sweep range 0.5–1.0 stands.** The stock k=4 curve has no knee inside the sweep — it
  enters already failing (≈0.4 at U = 0.5). That is the motivation fact, not a parameter
  defect: the headline chart's knees belong to the hierarchical lines. Extending below
  0.5 would only locate where *stock* starts working and break the RT-TEE Fig. 8
  isomorphism.
- **Finding carried forward, not a structural change:** the observed stock cost is
  20–44 world switches per hyperperiod (effective tick ≈ 25–30k mtime, not the nominal
  10k), so a naive event-driven scheduler at ~15 job releases per hyperperiod does not
  beat stock "strictly" by a wide margin. The overhead figure stands; the write-up
  framing of this margin is tracked on the map under "How overhead is presented".
