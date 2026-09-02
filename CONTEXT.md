# Keystone hierarchical scheduling (thesis)

Two-level scheduling for real-time enclaves on Keystone/RISC-V: a trusted top level
arbitrating enclaves against the untrusted OS, a second level over tasks inside an
enclave. This glossary fixes the measurement vocabulary; the decision map lives at
CLiun/keystone-scheduler#1.

## Language

**Task set (Γ)**:
The fixed collection of m synchronous periodic tasks with implicit deadlines that both
systems under comparison schedule. The invariant of every experiment; only its packing
into enclaves varies.
_Avoid_: workload (reserved for host-side load), thread

**Packing**:
How Γ's tasks are assigned to enclaves: m single-task enclaves in the baseline, one
multi-task enclave under the hierarchical design.

**Task**:
One member of Γ as realized inside an enclave: a periodic task (period, entry, stack)
with synchronous release, implicit deadline, and its own stack and saved context. Not a
general thread: no spawn, join, or synchronization primitives exist.
_Avoid_: thread, process

**Task manifest**:
The static declaration of an enclave's task set, embedded in the measured eapp binary;
the attested timing contract. Position in the table is task identity — there is no
separate id. Fixed for the enclave's life.
_Avoid_: task config, task list

**Task descriptor**:
Eyrie's per-task runtime structure: declaration, scheduling state, saved context, and
counters. Owned by the runtime; invisible to the SM and to other enclaves.
_Avoid_: TCB, task control block (TCB in this project means trusted computing base only)

**Release grid**:
The absolute release schedule r_j = epoch + j·T_i of each task. Releases are never
skipped, clamped, or aborted: overdue jobs run back-to-back until the backlog drains
(catch-up). The rule both arms of every experiment share.
_Avoid_: skipped release, throttled release

**rt_next_period**:
The second level's sole blocking primitive: marks end of job, waits for the task's next
grid release. Takes nothing, returns nothing.
_Avoid_: wait_event, sleep, yield

**Manifest validation**:
Boot-time structural checking of the task manifest (version, table bounds, stack fit).
Distinct from a schedulability admission test, which this design deliberately does not
perform — infeasible task sets are accepted and allowed to miss.
_Avoid_: admission test (for these checks)

**Logical tick**:
The dimensionless time unit of the *workload*: task periods and hyperperiods are stated
in logical ticks. One tick is a fixed number of `mtime` units under QEMU icount (the
exact scale is a harness parameter, not part of the definition), so it is a
deterministic function of executed instructions. Never µs or ms.
_Avoid_: cycle, wall-clock time, tick (unqualified — see Fixed tick)

**Fixed tick (Eyrie)**:
Stock Eyrie's periodic preemption timer: re-armed on every enclave entry, it forces one
world switch per interval of enclave execution. Its nominal interval is a runtime
constant; the *effective* interval is whatever the shared timer and host resumption
latency stretch it to, and is not reliably periodic. This is the "tick" in all overhead
discussion, unrelated in role to the logical tick.
_Avoid_: tick (unqualified)

**World switch**:
One enclave→host yield (`sbi_stop_enclave`). The unit of scheduling overhead, counted
per hyperperiod.
_Avoid_: context switch (ambiguous between levels)

**Resumption**:
One host→enclave re-entry. Collected only as a consistency check against world switches.

**Miss ratio**:
Missed jobs / total jobs over the measured hyperperiods. A job late or never started is
missed; jobs are never aborted.
_Avoid_: miss rate (RT-TEE's term; same meaning, but be consistent internally)

**Uncooperative host**:
Untrusted Linux competing for the hart with k plain busy-loop processes, without
violating protocol. The headline chart's load model.

**Adversarial host**:
Untrusted Linux deliberately withholding or delaying enclave resumption. A separate
statement experiment, never on the sweep.

**Top level**:
The scheduler in the M-mode SM: schedules partitions (and the host as background).
_Avoid_: global scheduler, world scheduler (RT-TEE's term)

**Partition**:
A periodic-resource server (budget Θ, period Π) wrapping one enclave; the unit the top
level schedules and the contract between levels.
_Avoid_: slice, slot, reservation

**Second level**:
The per-enclave scheduler in Eyrie, over that enclave's tasks, against its own (Π,Θ)
supply. Linux plays this role for the untrusted partition, unmodified and outside the TCB.

**Background**:
How the host world is scheduled: it runs when no partition has budget and pending work.
No responsiveness guarantee, by explicit non-goal.

**Virtual timer**:
The per-world deadline the SM tracks for each hart; the physical `mtimecmp` is always
the minimum of these and the SM's own next scheduling event.

**Deferred injection**:
Delivery of a world's expired timer (`mip.STIP`) postponed until that world next runs.
Worlds lose timer punctuality, never time.
