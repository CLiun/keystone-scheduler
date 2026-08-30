---
status: accepted
---

# SM timer ownership: mediated SBI_EXT_TIME with virtual timers and deferred injection

The SM must own the only timer that can arm an M-mode trap, or budget enforcement is
fiction. With menvcfg.STCE=0 already forcing S-mode back onto SBI timer calls (Sstc
finding), we decided:

- **Interception:** replace OpenSBI's built-in TIME extension with an SM-owned handler in
  `sm/src`. The OpenSBI diff shrinks to dropping one builtin registration; all Keystone
  logic stays in the SM tree, keeping the TCB delta legible for the write-up.
- **Multiplexing (virtual timers):** per hart, the SM tracks one requested deadline per
  world plus its own next scheduling event, and programs `mtimecmp = min(...)`.
- **Deferred injection:** a host deadline that expires while an enclave runs is marked
  pending and injected (`mip.STIP`) when the host world next runs. The host loses timer
  *punctuality*, never time itself — `mtime` keeps advancing and Linux's clocksource
  catches up. The alternative (host deadlines preempt enclaves) reopens the DoS vector
  through the front door: short timer requests as a preemption primitive. The same
  mechanism serves enclave timer requests within their budget.
- **Enforcement:** S-mode cannot move `mtimecmp` by any path (STCE=0 + mediated SBI);
  the SM handles its own event first on every M-trap, so budget exhaustion switches
  worlds regardless of host state.

Prerequisite fixes inherited from Peredy (*Keystone Availability*, 2025): the a0/mepc
"invisible traps" clobber must be fixed before SM-initiated preemption; server period
timers are armed at period start, not at dispatch. Peredy enforces exclusivity by
*separation* (host pushed onto Sstc, SBI fallback deleted — incompatible with non-Sstc
parts like Rocket) and names virtual timers as future work; this design is that future
work, and answers what RT-TEE never explains: how the non-secure side keeps time under
secure timer ownership without banked registers.

Validation, not re-decision, happens in the QEMU multiplexing prototype.
