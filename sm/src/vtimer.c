//******************************************************************************
// PROTOTYPE (sm-timer-mux): SM-owned timer multiplexing, per ADR-0003.
// Throwaway validation code for CLiun/keystone-scheduler#11 — not production.
//
// The SM owns the only timer that can arm an M-mode trap:
//  - menvcfg.STCE is forced to 0 and the Sstc hart feature is masked from
//    OpenSBI, so every S-mode timer request goes through SBI.
//  - Both SBI timer paths (TIME extension and legacy 0.1 SET_TIMER) are
//    replaced with an SM handler that records the request in a per-hart,
//    per-world virtual deadline and programs mtimecmp = min(...).
//  - A host deadline that expires while an enclave runs is deferred and
//    injected (mip.STIP) when the host world next runs.
//  - The SM keeps its own periodic scheduling event (VTIMER_SM_TICK); when it
//    fires during enclave execution the enclave is preempted to the host.
//------------------------------------------------------------------------------
#include "vtimer.h"
#include "cpu.h"
#include "sm-sbi.h"
#include <sbi/riscv_asm.h>
#include <sbi/riscv_encoding.h>
#include <sbi/sbi_console.h>
#include <sbi/sbi_ecall.h>
#include <sbi/sbi_ecall_interface.h>
#include <sbi/sbi_error.h>
#include <sbi/sbi_hart.h>
#include <sbi/sbi_scratch.h>
#include <sbi/sbi_timer.h>

#ifndef TARGET_PLATFORM_HEADER
#error "SM requires a defined platform to build"
#endif
#include TARGET_PLATFORM_HEADER

/* Provided by the opensbi-timer-process-override patch */
void sbi_timer_set_process_override(void (*fn)(void));

static struct vtimer_state vtimers[MAX_HARTS] = {0,};

static inline struct vtimer_state* vt_this(void)
{
  return &vtimers[csr_read(mhartid)];
}

/* Program the hardware mtimer device directly. Deliberately NOT
 * sbi_timer_event_start(): that clears mip.STIP as a side effect, and STIP is
 * managed explicitly here (deferred injection). */
static void vtimer_hw_program(uint64_t next)
{
  const struct sbi_timer_device *dev = sbi_timer_get_device();
  if (dev && dev->timer_event_start)
    dev->timer_event_start(next);
  csr_set(CSR_MIE, MIP_MTIP);
}

/* mtimecmp = min(SM's own event, the running world's deadline) */
static void vtimer_program(int enclave_world)
{
  struct vtimer_state *vt = vt_this();
  uint64_t world = enclave_world ? vt->encl_next : vt->host_next;
  uint64_t next = vt->sm_next;
  if (world < next)
    next = world;
  vtimer_hw_program(next);
}

static void vtimer_report(struct vtimer_state *vt)
{
  uint64_t ticks = vt->n_sm_tick_host + vt->n_sm_tick_encl;
  if (ticks == 0 || (ticks % VTIMER_REPORT_EVERY) != 0)
    return;
  sbi_printf("[SM-vt] hart%lu sm_ticks=%lu(h=%lu,e=%lu) set(h=%lu,e=%lu) "
             "defer=%lu encl_tick=%lu resume=%lu stop_path_avg=%lu\n",
             (unsigned long)csr_read(mhartid), ticks, vt->n_sm_tick_host,
             vt->n_sm_tick_encl,
             vt->n_host_set, vt->n_encl_set, vt->n_defer, vt->n_encl_tick,
             vt->n_resume,
             vt->n_stop_path ? vt->stop_path_ticks / vt->n_stop_path : 0);
}

/* ---- SBI set_timer mediation (both TIME extension and legacy 0.1) ---- */

static void vtimer_set_timer(uint64_t next)
{
  struct vtimer_state *vt = vt_this();
  if (cpu_is_enclave_context()) {
    vt->encl_next = next;
    vt->n_encl_set++;
    vtimer_program(1);
  } else {
    vt->host_next = next;
    vt->n_host_set++;
    /* classic SBI set_timer semantics: acknowledge the pending S-timer */
    csr_clear(CSR_MIP, MIP_STIP);
    vtimer_program(0);
  }
}

static int keystone_time_handler(unsigned long extid, unsigned long funcid,
                                 const struct sbi_trap_regs *regs,
                                 unsigned long *out_val,
                                 struct sbi_trap_info *out_trap)
{
  if (funcid != SBI_EXT_TIME_SET_TIMER)
    return SBI_ENOTSUPP;
  vtimer_set_timer((uint64_t)regs->a0);
  return 0;
}

static struct sbi_ecall_extension ecall_keystone_time = {
  .extid_start = SBI_EXT_TIME,
  .extid_end   = SBI_EXT_TIME,
  .handle      = keystone_time_handler,
};

/* Legacy 0.1 extensions share one handler covering extids 0x0..0x8; wrap it so
 * SET_TIMER (extid 0x0) is mediated and everything else passes through. */
static int keystone_legacy_handler(unsigned long extid, unsigned long funcid,
                                   const struct sbi_trap_regs *regs,
                                   unsigned long *out_val,
                                   struct sbi_trap_info *out_trap)
{
  if (extid == SBI_EXT_0_1_SET_TIMER) {
    vtimer_set_timer((uint64_t)regs->a0);
    return 0;
  }
  return ecall_legacy.handle(extid, funcid, regs, out_val, out_trap);
}

static struct sbi_ecall_extension ecall_keystone_legacy = {
  .extid_start = SBI_EXT_0_1_SET_TIMER,
  .extid_end   = SBI_EXT_0_1_SHUTDOWN,
  .handle      = keystone_legacy_handler,
};

/* ---- M-timer interrupt, host world ----
 * Reached from OpenSBI's trap handler via the sbi_timer_process override. */
static void vtimer_host_mtimer(void)
{
  struct vtimer_state *vt = vt_this();
  uint64_t now = sbi_timer_value();
  int host_due = 0;

  while (vt->sm_next <= now) {
    vt->sm_next += VTIMER_SM_TICK;
    vt->n_sm_tick_host++;
    /* SM scheduling event with host (background world) running: nothing to
     * preempt in the prototype; the full design dispatches partitions here. */
  }
  if (vt->host_next != VTIMER_NONE && vt->host_next <= now) {
    vt->host_next = VTIMER_NONE;
    host_due = 1;
  }
  vtimer_program(0);
  if (host_due || vt->host_stip_due) {
    vt->host_stip_due = 0;
    csr_set(CSR_MIP, MIP_STIP);
  }
  vtimer_report(vt);
}

/* ---- M-timer interrupt, enclave world ----
 * Reached from the Keystone enclave trap handler (sbi_trap_hack.c). */
void vtimer_encl_mtimer(struct sbi_trap_regs *regs)
{
  struct vtimer_state *vt = vt_this();
  uint64_t now = sbi_timer_value();
  int stop = 0;

  /* Host deadline expired while the enclave ran: defer, never preempt for it */
  if (vt->host_next != VTIMER_NONE && vt->host_next <= now) {
    vt->host_next = VTIMER_NONE;
    vt->host_stip_due = 1;
    vt->n_defer++;
  }
  /* SM scheduling event: preempt the enclave */
  while (vt->sm_next <= now) {
    vt->sm_next += VTIMER_SM_TICK;
    vt->n_sm_tick_encl++;
    stop = 1;
  }
  /* Enclave's own requested deadline: stock Keystone yield semantics */
  if (vt->encl_next != VTIMER_NONE && vt->encl_next <= now) {
    vt->encl_next = VTIMER_NONE;
    vt->n_encl_tick++;
    stop = 1;
  }

  if (stop) {
    regs->mepc -= 4;
    sbi_sm_stop_enclave(regs, STOP_TIMER_INTERRUPT);
    regs->a0 = SBI_ERR_SM_ENCLAVE_INTERRUPTED;
    regs->mepc += 4;
    /* world switched: vtimer_switch_to_host() already reprogrammed */
    vt->stop_path_ticks += sbi_timer_value() - now;
    vt->n_stop_path++;
  } else {
    vtimer_program(1);
  }
  vtimer_report(vt);
}

/* ---- world-switch hooks (called from context_switch_to_* in enclave.c) ---- */

void vtimer_switch_to_enclave(void)
{
  struct vtimer_state *vt = vt_this();
  vt->n_resume++;
  vtimer_program(1);
}

void vtimer_switch_to_host(void)
{
  struct vtimer_state *vt = vt_this();
  uint64_t now = sbi_timer_value();

  if (vt->host_next != VTIMER_NONE && vt->host_next <= now) {
    vt->host_next = VTIMER_NONE;
    vt->host_stip_due = 1;
    vt->n_defer++;
  }
  vtimer_program(0);
  if (vt->host_stip_due) {
    vt->host_stip_due = 0;
    csr_set(CSR_MIP, MIP_STIP);
  }
}

/* ---- init ---- */

void vtimer_init_hart(int cold_boot)
{
  struct sbi_scratch *scratch = sbi_scratch_thishart_ptr();
  struct vtimer_state *vt = vt_this();

  /* Force S-mode off stimecmp and onto the mediated SBI path, and make
   * OpenSBI's own timer paths (event_start/process) take the classic
   * mtimecmp+STIP route instead of the Sstc fast path. */
  if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SSTC)) {
    csr_clear(CSR_MENVCFG, ENVCFG_STCE);
    sbi_hart_update_extension(scratch, SBI_HART_EXT_SSTC, false);
  }

  vt->host_next = VTIMER_NONE;
  vt->encl_next = VTIMER_NONE;
  vt->host_stip_due = 0;
  vt->sm_next = sbi_timer_value() + VTIMER_SM_TICK;

  if (cold_boot) {
    sbi_ecall_unregister_extension(&ecall_time);
    sbi_ecall_register_extension(&ecall_keystone_time);
    sbi_ecall_unregister_extension(&ecall_legacy);
    sbi_ecall_register_extension(&ecall_keystone_legacy);
    sbi_timer_set_process_override(vtimer_host_mtimer);
    sbi_printf("[SM-vt] timer multiplexing armed: SM tick %lu, Sstc masked\n",
               VTIMER_SM_TICK);
  }

  vtimer_hw_program(vt->sm_next);
}
