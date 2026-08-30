---
status: accepted
---

# Scheduler placement: periodic-resource servers in the SM, per-enclave second level in Eyrie

Stock Keystone has no scheduling policy at all: `resume_enclave` runs whatever enclave
the host's ioctl names, whenever the host feels like it — the untrusted OS's cooperation
is the availability story. We decided the two-level split as follows.

**Top level: the M-mode SM schedules periodic-resource servers, one per enclave.** Each
enclave is wrapped in a (budget Θ, period Π) partition per Shin & Lee's Γ(Π,Θ); the
(Π,Θ) pair is the contract between levels. Policy lives *in the SM itself*, hooked to
the M-mode timer the SM exclusively owns (menvcfg.STCE forced to 0, see the Sstc
finding): when a server event fires, the hart traps to M-mode unconditionally —
S-mode cannot mask or intercept it — and the SM preempts whatever the host was doing.
This inverts stock Keystone's control flow: the SM initiates enclave resumption; the
host's cooperation leaves the trust story.

**Second level: per-enclave, in Eyrie.** Each enclave's runtime schedules that enclave's
tasks against its own (Π,Θ) supply. A shared second level would need cross-enclave
state, which PMP isolation exists to forbid. Consequence worth claiming: no enclave
learns anything about another enclave's schedule.

**The untrusted OS is background only, stated as an explicit non-goal.** The host world
runs when no enclave server has budget and pending work. Linux's own scheduler stays
unmodified, unobserved, outside the TCB — it becomes the second-level scheduler of the
untrusted partition, an opaque box (mirroring RT-TEE's treatment of the normal world).
RT-TEE's deferrable server is the known upgrade path if host responsiveness ever
becomes a goal; it is not one here.

**TCB:** M-mode SM including top-level policy — trusted by everyone. Eyrie + second-level
scheduler — trusted by its own enclave only. Linux — untrusted; its only change is
losing the ability to withhold resumption, not gaining any duty.

## Considered options

The real alternative was the **ERTOS split**: SM stays policy-free mechanism and a
privileged S-mode scheduler enclave holds policy. Rejected because every scheduling
decision would pay extra world switches into and out of the scheduler enclave — and
world-switch count per hyperperiod is this thesis's own headline overhead metric
(ADR-0001); the design would lose by its own yardstick. Both poles have demonstrated
Keystone implementations — Peredy's *Keystone Availability* (Lübeck MA thesis, 2025)
built in-SM scheduling as a plugin (round-robin over whole enclaves, no real-time
evaluation); ERTOS (CARRV 2021) built the scheduler-enclave split (single-task enclaves,
no real-time evaluation) — so the placement is novel in neither direction: the thesis's
novelty rests on the intra-enclave second level plus the formal real-time evaluation.
The TCB-minimalism objection to in-SM policy is contained: server replenishment plus an
argmin over a handful of servers, a few hundred lines.

## Consequences

- The guarantee is **CPU time, not cooperation**: a host that refuses edge calls or I/O,
  or never launches an enclave, still degrades the application. ADR-0001's workload is
  shaped to live inside this limit (self-contained jobs, teardown-time dump).
- The forced preemption path (M-mode trap, manual mscratch save/restore, PMP switch) is
  exactly the per-event overhead the composed claim attributes to RISC-V's lack of
  banked registers — the thesis's measured object sits at the center of its design.
- Inherited warning (Peredy): stock Keystone's context switches clobber a0/mepc
  ("invisible traps") — must be fixed before any SM-initiated preemption works.
