//******************************************************************************
// PROTOTYPE (sm-timer-mux): SM-owned timer multiplexing, per ADR-0003.
// Throwaway validation code for CLiun/keystone-scheduler#11 — not production.
//------------------------------------------------------------------------------
#ifndef __VTIMER_H__
#define __VTIMER_H__

#include <sbi/sbi_trap.h>

#define VTIMER_NONE ((uint64_t)-1)

/* SM scheduling quantum in mtime ticks (QEMU virt: 10 MHz => 100000 = 10ms) */
#define VTIMER_SM_TICK 100000UL

/* Print a counter summary every N SM ticks (hart-local) */
#define VTIMER_REPORT_EVERY 1000UL

struct vtimer_state {
  uint64_t host_next;      /* host world's requested S-timer deadline */
  uint64_t encl_next;      /* enclave world's requested S-timer deadline */
  uint64_t sm_next;        /* SM's own next scheduling event */
  int host_stip_due;       /* host deadline expired off-world: inject on next host entry */
  /* counters (prototype instrumentation) */
  uint64_t n_host_set;     /* host sbi_set_timer calls mediated */
  uint64_t n_encl_set;     /* enclave sbi_set_timer calls mediated */
  uint64_t n_sm_tick_host; /* SM events handled while host ran */
  uint64_t n_sm_tick_encl; /* SM events handled while enclave ran (= SM preemptions) */
  uint64_t n_encl_tick;    /* enclave-deadline stops (stock yield semantics) */
  uint64_t n_defer;        /* host deadlines deferred while enclave ran */
  uint64_t n_resume;       /* host->enclave entries */
  uint64_t stop_path_ticks;/* accumulated mtime ticks spent in timer-stop path */
  uint64_t n_stop_path;    /* samples for the above */
};

void vtimer_init_hart(int cold_boot);
void vtimer_switch_to_enclave(void);
void vtimer_switch_to_host(void);
void vtimer_encl_mtimer(struct sbi_trap_regs *regs);

#endif
