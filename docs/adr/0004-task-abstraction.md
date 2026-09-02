---
status: accepted
---

# The task abstraction: static periodic tasks, declared in the measured binary, preemptively scheduled in Eyrie

Stock Keystone has no intra-enclave concurrency at all (`sm/src/enclave.h`:
`MAX_ENCL_THREADS 1`; `struct thread_state` is the host↔enclave context buffer, not a
schedulable unit; the enclave lock is commented out pending "multithreaded enclave").
Since ERTOS schedules across single-task enclaves, scheduling *within* one is this
thesis's novelty locus. This ADR fixes what a task is, where it is declared, and how the
second level runs it. Decided in ticket #12.

## The task model

A task is τᵢ = (Tᵢ, entry, stack_size): synchronous release (phase 0 between tasks),
implicit deadline, its own stack and saved context. No general threading API — no
spawn, join, mutex, or sleep. Priority is computed (RM: shorter period; EDF: earlier
absolute deadline), never declared; ties break to the lower manifest index.

**Task bodies are permanent loops** (`for(;;){ do_work(); rt_next_period(); }`), not
per-release job functions. The deciding argument: the baseline harness's `rt_eapp.c` is
already this shape, and the differential experiment's credibility rests on minimal diff
between arms — the job body is shared source; only the wait differs. Secondary: the
catch-up rule lands naturally in `rt_next_period`, matching `rt_eapp.c` line-for-line
rather than re-proving equivalence in a dispatcher.

`rt_next_period(void)` — no arguments, no return value. Γ's tasks are non-adaptive, so
a backlog indication would be used by neither arm and exist only as a divergence
attractor; the release grid is bookkept solely by the runtime (a task-side job index
would be a second ledger that can drift). At first dispatch the runtime records the
task's sp; `rt_next_period` asserts the caller's sp is within one frame of it and halts
otherwise — "blocking only at job boundaries" is an invariant, not a convention.

## The manifest: `.rt_tasks` in the measured eapp binary

The task set is static, declared in a `.rt_tasks` ELF section of the eapp binary.
Header: format version + n_tasks — **no reserved fields** (the version field already
absorbs format evolution; an unimplemented field would demand explanation in the
write-up while doing nothing). Entry: Tᵢ, entry address, stack_size. Table index is
task identity.

Why the binary and not host parameters: the declaration must originate inside the trust
boundary — host-side `Params` would put untrusted Linux in charge of intra-enclave
scheduling, contradicting the thesis's central claim — and host-supplied parameters are
unmeasured by construction (`attest.c` hashes only the three binaries; the
`free_requested` "for attestation" field is dead). The eapp binary is hashed page by
page, so the manifest is attested for free. Precise wording for the write-up: the
advantage over an in-code registration call is *not* "being measured" (registration
constants sit in the hashed binary too) but being **statically parseable** — a verifier
reads the (Tᵢ, entry, stack) table from the ELF and replays the hash without
understanding code semantics. Also structural: Eyrie already parses the eapp ELF at
boot from the complete file image (host `copyFile` copies whole files; the section API
exists in `runtime/loader/elf.c`), the task set is known before user mode runs, and no
registration window needs closing. Consequence: the eapp must not be stripped of its
section headers.

**Single source of truth.** The build generates `.rt_tasks` from the harness's taskset
spec (one generator, not two hand-written copies), and at startup the runtime asserts
`cfg.period[i] == manifest.period[i]` **per index** — an ordered comparison, because
index carries identity across the harness↔manifest boundary; a multiset comparison
would pass while shares are transposed, corrupting per-task results invisibly.

**The Tᵢ/Cᵢ division, named.** Tᵢ lives in the manifest: measured, inside the trust
boundary. Cᵢ is not an input of the abstraction at all — no scheduler path reads a
work amount (there is no admission test to feed). The harness delivers per-job work via
its own ocall channel as an *experiment input*, exactly like the k busy-loop processes.
The line: **the timing contract is attested; work magnitude is an external parameter.**
The host decides how much work; the SM and runtime decide when it runs.

## Task descriptors and memory

Eyrie owns a static descriptor array (compile-time MAX_TASKS), populated at boot from
the manifest, invisible to the SM and to other enclaves (per ADR-0002). Four field
groups: declaration (read-only copy), scheduling state (SLEEPING/READY/RUNNING, next
job index, current absolute deadline), saved context (full user register file + sepc +
sstatus — the existing `encl_ctx` shape, moved from in-place-on-kernel-stack to
per-descriptor), counters. Each task gets its own stack with an **unmapped guard page**
at the bottom: Eyrie owns the page tables, so overflow faults instead of silently
corrupting a neighbour — a precondition for trusting data from deliberately overloaded
(U > 1) runs. A SLEEPING task holds a live context (parked in the syscall), so first
dispatch and preemption-resume share one path and one cost.

## Preemptive and tickless

The second level is **preemptive**: RM and EDF are preemptive-priority algorithms, the
non-harmonic periods {20,30,40,60} make priority inversion by a long job exactly the
effect the charts must show, and the Buttazzo preemption-count comparison requires
preemption to exist. Cooperative scheduling would misrepresent the algorithms the
thesis names.

The second-level timer is **tickless**: each scheduling decision programs one one-shot
timer to min(next release, next budget/deadline event) via SBI. A periodic tick would
quantize releases off the exact grid and add an overhead term proportional to an
arbitrary tick-length knob, polluting the count-based overhead metric; tickless makes
re-arms themselves countable (exactly one per decision).

**Overhead symbols.** Under STCE=0 every second-level preemption transits M-mode
(timer reflects through the SM, plus the SBI re-arm ecall — two M round-trips in the
baseline design), so the naive "c₂ < c₁ because contained in S-mode" argument is
false. Three symbols, ordered by strict inclusion of work items:

- c₂ (second-level switch): M-mode reflection + S-mode context/stack switch + one SBI
  re-arm. No PMP reconfiguration, no S-CSR set swap.
- c₁ʰⁱᵉʳ (partition switch): full world switch — PMP reconfiguration + S-CSR set —
  completed inside the SM (ADR-0002's inverted control flow; the headline experiment
  has one enclave, so partition events are enclave↔host only).
- c₁ˢᵗᵒᶜᵏ: all of the above plus the full trip out to Linux (driver, ioctl, SDK
  resume loop).

Only c₂ and c₁ʰⁱᵉʳ enter the Shin & Lee supply-function analysis as symbolic
parameters; c₁ˢᵗᵒᶜᵏ appears in the comparative narrative only — the stock arm is
measured, never modelled. QEMU assigns no numeric value to any of the three.

## Release grid and catch-up (normative, both arms)

Releases sit on the absolute grid r_j = epoch + j·Tᵢ. **No release is ever skipped,
clamped, or aborted**: an overdue job starts immediately after its predecessor
finishes, back-to-back, until the backlog drains. This elevates the rule already
implicit in `rt_eapp.c` (the baseline's measured semantics) to a specification clause;
it decides the shape of the headline chart's overload half. Under EDF the deadlines of
backlogged jobs lie ever further in the past and are deliberately **not** clamped (no
CBS): the degradation regime is the object of study. Prediction for the overload
figure: EDF serves in absolute-deadline order, so completion ≈ U·d and lateness ≈
(U−1)·d — one line for all tasks; RM stratifies, piling the entire (U−1) slope onto
the lowest-priority tasks while high-priority slopes stay zero. Job aborting was
already excluded by ADR-0001's job model (late jobs run to completion, one miss each);
the task-side placement of catch-up is consistent with that exclusion, not the source
of it.

## Runtime discipline and instrumentation

- Eyrie is **non-reentrant**: sstatus.SIE stays 0 throughout S-mode execution; a nested
  trap is fatal (stock's structure, now normative).
- **Job records are written only by the runtime**, inside `rt_next_period` with
  interrupts off; task code never touches the record buffer. One record per job:
  {task_id, j, release, completion}, release/completion as 64-bit absolute mtime.
  Deep-backlog records are data, not outliers; analysis scripts must not clip.
- **Deferral is measured, not bounded on paper**: each timer service records
  delta = mtime − programmed expiry into global counters (count, max, sum). Under
  icount delta *is* an instruction count — deterministic, reproducible — so the
  measured per-run max replaces a hand-derived static instruction bound, which would
  rot with the compiler. Regressions in max delta fail the run.
- **Calibration** runs in init, before the epoch barrier, in both arms (symmetry
  clause). The hier arm never executes outside its (Π,Θ) supply, so additionally:
  calibration segments ≤ Θ/10, and the harness ships the expected icount rate in cfg;
  startup asserts |cal_min − expected| ≤ tolerance and halts on violation.

## Admission vs validation

**No schedulability admission test, by design** — the experiments sweep past U = 1 and
the scheduler must accept infeasible sets and miss, not reject them. **Manifest
validation is mandatory and distinct**: version match, n_tasks ≤ MAX_TASKS, aggregate
stack fit, entry addresses inside the eapp text. The first is a policy decision; the
second is boundary checking. Do not let the former's name delete the latter.

## SDK surface

A macro (shape: `RT_TASK(fn, period, stack_size)`) emits one `.rt_tasks` entry; a
syscall stub provides `rt_next_period` (next free eyrie_call number after 1004/1101).
Nothing else is added to the five-call eapp API.

## Methodology split (for the write-up)

Logical conclusions (miss patterns, preemption counts, catch-up cascades, RM/EDF
degradation difference) run under icount: deterministic, single-run reproducible.
Magnitude claims stop at counts; per-switch cost enters only as the three symbols
above. There is **no icount-off measurement arm**: non-icount TCG wall time measures
the x86 host and the JIT, not the target — a distribution around an invalid center.
Verilator remains the out-of-scope instrument if a measured c is ever wanted. The
overload slope *figures* (U<1 response-time distributions; U>1 per-task tardiness
series with fitted slopes, slopes aggregated median + p10–p90 across task sets) are
purely offline analysis of the job records, adopted as **optional, first against the
cut line**; the slope predictions themselves cost a paragraph and stay.

## Alternatives rejected

- **Per-release job functions (form B)** — structurally forbids mid-job blocking,
  Liu & Layland by construction, cleaner stacks, dispatcher-side records, free idle.
  Rejected on baseline isomorphism (decisive) and catch-up placement; three of its four
  advantages were absorbed (sp assertion; records-in-runtime clause; stack argument
  withdrawn as A's frames pop each round). Recorded because "why not the classic
  dispatcher model" is a certain reviewer question.
- **Host-parameter task declaration** — outside the trust boundary and unmeasured by
  construction. Doubly wrong.
- **In-code registration call** — equally measured but not statically parseable;
  requires a registration-window close; task set unknown until user code runs.
- **Reserved (Π,Θ) request fields in the manifest header** — speculative generality;
  the version field already covers evolution; an unimplemented field is a liability in
  the write-up. Static demand/supply checking goes to future work as a sentence.
- **Explicit task id field** — redundant with table index; adds a uniqueness check for
  no information.
- **Periodic second-level tick** — quantization noise plus an artificial overhead knob.
- **Static instruction bound for the critical window** — superseded by the measured,
  deterministic max-delta (icount).
- **icount-off overhead measurements / rdcycle as time source** — host-machine
  artifacts; and rdcycle is barred by the map's constraints. If `rdtime` turns out to
  trap to M-mode on the pinned build (ten-minute check owed before measurement; the
  990-run baseline suggests it does not), the fallback is an SM-provided read-only
  mtime page — reading time is not a mediation bypass — never rdcycle, which would
  also split the arms' shared time base.
- **Reopening Sstc for the second-level timer** — would hand S-mode the timer and
  dissolve the SM's mediation, the foundation of the level-1 budget guarantee
  (ADR-0003). Performance cannot buy back a security invariant.
