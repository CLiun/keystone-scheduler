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

## Validation (2026-08-31, prototype/sm-timer-mux)

The mechanism works on the pinned QEMU build (`QEMU_SMP=1`, both `sstc=false`
and `sstc=true`): Linux boots over the mediated timer, keeps exact time idle
and under continuous enclave churn (`sleep 10` → 10s wall / 10s uptime), and
the full Keystone test suite passes while the SM preempts enclaves on its own
10ms tick. Deferred injection observed working at scale (~420 host deadlines
deferred and injected late over a ~60s run with zero drift).

Three mechanism refinements the prototype forced, now part of the decision:

- **Intercepting SBI_EXT_TIME alone intercepts nothing twice over.** OpenSBI
  1.1's Sstc fast path writes `stimecmp` from M-mode inside
  `sbi_timer_event_start`, and Eyrie issues legacy 0.1 `SET_TIMER` (ext 0x0).
  The SM must mask the Sstc hart feature from OpenSBI, wrap the legacy
  extension as well, and program the mtimer device directly (OpenSBI's
  `sbi_timer_event_start` also clears `mip.STIP` as a side effect, which would
  eat deferred injections).
- **STCE=0 alone kills an Sstc-aware host.** Linux probes Sstc from the DT ISA
  string, not from `menvcfg`, and would use `stimecmp` straight into an illegal
  instruction trap. The SM must also sanitize the DT (fdt fixup stripping
  `_sstc`) before S-mode boots. Forcing = STCE=0 + OpenSBI feature mask + DT
  sanitization, all three.
- **One OpenSBI hook suffices.** A ~15-line patch giving `sbi_timer_process` an
  override lets the SM see host-context M-timer traps; all other logic lives in
  `sm/src/vtimer.c` (~230 lines). The TCB delta stays legible.

Cost: each SM scheduling event during enclave execution is exactly one
enclave→host world switch plus one host→enclave resumption — it maps 1:1 onto
the world-switch-per-hyperperiod overhead metric. The M-mode stop-path length
was below mtime resolution on wall-clock QEMU; measuring it needs icount.
