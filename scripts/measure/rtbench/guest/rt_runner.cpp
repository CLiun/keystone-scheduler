// rtbench host runner: launches one single-task enclave and lets untrusted
// Linux schedule it (issue #8, ADR-0001 baseline — the host is the
// adversary, so it only ferries config in and the trace out).
//
// Differences from the stock examples' host:
//  * the Enclave::run() resume loop is inlined here so every world switch is
//    counted at the host boundary: an EnclaveInterrupted return is exactly one
//    sbi_stop_enclave(0) from runtime/sys/interrupt.c (the ADR's overhead
//    metric); an EdgeCallHost return is one ocall. Needs the harness-local
//    getDevice() accessor patched into the compiled-from-source SDK by
//    stage_image.sh.
//  * WAIT_UNTIL sleeps on the guest's virtual clock and records waypoint
//    counter snapshots so switch counts can be sliced per hyperperiod offline.
//
// usage: rt_runner <eapp> <eyrie-rt> <loader> <task_idx> <T> <C> <njobs>
//                  <rundir> <tag>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cinttypes>
#include <string>
#include <vector>
#include <time.h>
#include <unistd.h>

#include "edge/edge_call.h"
#include "host/keystone.h"

#include "rtb_proto.h"

using namespace Keystone;

static inline uint64_t rdtime(void)
{
  uint64_t t;
  __asm__ volatile("rdtime %0" : "=r"(t));
  return t;
}

/* mtime is 10 MHz on the pinned QEMU virt machine: 100 ns per unit on the
 * virtual clock, which is what guest nanosleep consumes under icount. */
static void sleep_mtime(uint64_t units)
{
  struct timespec ts;
  uint64_t ns = units * 100;
  ts.tv_sec = ns / 1000000000UL;
  ts.tv_nsec = ns % 1000000000UL;
  nanosleep(&ts, NULL);
}

struct waypoint {
  uint64_t job, target, t_enter, t_wake, intr, edge;
};

static struct rtb_cfg g_cfg;
static uint64_t g_epoch;
static struct rtb_dump g_dump;
static bool g_dumped;
static uint64_t n_intr, n_edge;          // world-switch counters
static uint64_t intr_ready, edge_ready;  // snapshot at the epoch barrier
static std::vector<waypoint> g_waypoints;
static std::string g_rundir;
static int g_task;

static int wrap_args(struct edge_call* ec, void* dst, size_t len)
{
  uintptr_t args;
  size_t args_len;
  if (edge_call_args_ptr(ec, &args, &args_len) != 0 || args_len < len) {
    ec->return_data.call_status = CALL_STATUS_BAD_OFFSET;
    return -1;
  }
  memcpy(dst, (void*)args, len);
  return 0;
}

static void wrap_ret(struct edge_call* ec, const void* src, size_t len)
{
  uintptr_t data = edge_call_data_ptr();
  memcpy((void*)data, src, len);
  if (edge_call_setup_ret(ec, (void*)data, len))
    ec->return_data.call_status = CALL_STATUS_BAD_PTR;
  else
    ec->return_data.call_status = CALL_STATUS_OK;
}

static void h_get_cfg(void* buf)
{
  wrap_ret((struct edge_call*)buf, &g_cfg, sizeof(g_cfg));
}

static void h_wait_epoch(void* buf)
{
  struct edge_call* ec = (struct edge_call*)buf;
  intr_ready = n_intr;
  edge_ready = n_edge;

  char path[256];
  snprintf(path, sizeof(path), "%s/ready.%d", g_rundir.c_str(), g_task);
  FILE* f = fopen(path, "w");
  if (f) fclose(f);

  snprintf(path, sizeof(path), "%s/epoch", g_rundir.c_str());
  uint64_t epoch = 0;
  for (;;) {
    f = fopen(path, "r");
    if (f) {
      if (fscanf(f, "%" SCNu64, &epoch) == 1 && epoch) {
        fclose(f);
        break;
      }
      fclose(f);
    }
    sleep_mtime(50000); /* 5 ms virtual */
  }
  g_epoch = epoch;
  wrap_ret(ec, &epoch, sizeof(epoch));
}

static void h_wait_until(void* buf)
{
  struct edge_call* ec = (struct edge_call*)buf;
  struct rtb_wait w;
  if (wrap_args(ec, &w, sizeof(w)) != 0)
    return;

  waypoint wp;
  wp.job = w.job;
  wp.target = w.target;
  wp.t_enter = rdtime();
  wp.intr = n_intr;
  wp.edge = n_edge;

  uint64_t now;
  while ((now = rdtime()) < w.target) {
    uint64_t rem = w.target - now;
    sleep_mtime(rem > 500000 ? 500000 : rem); /* cap 50 ms virtual */
  }
  wp.t_wake = now;
  g_waypoints.push_back(wp);
  wrap_ret(ec, &now, sizeof(now));
}

static void h_dump(void* buf)
{
  struct edge_call* ec = (struct edge_call*)buf;
  if (wrap_args(ec, &g_dump, sizeof(g_dump)) == 0) {
    g_dumped = true;
    ec->return_data.call_status = CALL_STATUS_OK;
  }
}

int main(int argc, char** argv)
{
  if (argc < 10) {
    fprintf(stderr,
            "usage: %s eapp rt loader task_idx T C njobs rundir tag\n",
            argv[0]);
    return 2;
  }
  g_task = atoi(argv[4]);
  g_cfg.period = strtoull(argv[5], NULL, 0);
  g_cfg.wcet = strtoull(argv[6], NULL, 0);
  g_cfg.njobs = strtoull(argv[7], NULL, 0);
  g_rundir = argv[8];
  const char* tag = argv[9];

  uint64_t t_create0 = rdtime();

  Enclave enclave;
  Params params;
  params.setFreeMemSize(512 * 1024);
  params.setUntrustedSize(256 * 1024);
  if (enclave.init(argv[1], argv[2], argv[3], params) != Error::Success) {
    fprintf(stderr, "rt_runner: enclave init failed\n");
    return 2;
  }

  if (register_call(RTB_OCALL_GET_CFG, h_get_cfg) ||
      register_call(RTB_OCALL_WAIT_EPOCH, h_wait_epoch) ||
      register_call(RTB_OCALL_WAIT_UNTIL, h_wait_until) ||
      register_call(RTB_OCALL_DUMP, h_dump)) {
    fprintf(stderr, "rt_runner: register_call failed (id >= MAX_EDGE_CALL?)\n");
    return 2;
  }
  edge_call_init_internals((uintptr_t)enclave.getSharedBuffer(),
                           enclave.getSharedBufferSize());

  uint64_t t_create1 = rdtime();

  /* The stock Enclave::run() loop, instrumented. */
  KeystoneDevice* dev = enclave.getDevice();
  uintptr_t retval = 0;
  Error ret = dev->run(&retval);
  while (ret == Error::EdgeCallHost || ret == Error::EnclaveInterrupted) {
    if (ret == Error::EdgeCallHost) {
      n_edge++;
      incoming_call_dispatch(enclave.getSharedBuffer());
    } else {
      n_intr++;
    }
    ret = dev->resume(&retval);
  }
  uint64_t t_end = rdtime();

  /* Everything below is outside the measurement window: print in one burst. */
  printf("===RTT tag=%s task=%d T=%" PRIu64 " C=%" PRIu64 " njobs=%" PRIu64
         " epoch=%" PRIu64 " calmin=%" PRIu64 " caliters=%" PRIu64
         " itersjob=%" PRIu64 " nintr=%" PRIu64 " nedge=%" PRIu64
         " intr_ready=%" PRIu64 " edge_ready=%" PRIu64
         " tc0=%" PRIu64 " tc1=%" PRIu64 " tend=%" PRIu64
         " ret=%d retval=%lu dumped=%d dnjobs=%" PRIu64 " acc=%" PRIu64 "\n",
         tag, g_task, g_cfg.period, g_cfg.wcet, g_cfg.njobs, g_dump.epoch,
         g_dump.cal_min, g_dump.cal_iters, g_dump.iters_job, n_intr, n_edge,
         intr_ready, edge_ready, t_create0, t_create1, t_end, (int)ret,
         (unsigned long)retval, g_dumped ? 1 : 0, g_dump.njobs, g_dump.acc);
  if (g_dumped)
    printf("===RTD tag=%s task=%d time=%" PRIu64 ",%" PRIu64 ",%" PRIu64
           ",%" PRIu64 " cycle=%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
           " host_time=%" PRIu64 "\n",
           tag, g_task, g_dump.diag_time[0], g_dump.diag_time[1],
           g_dump.diag_time[2], g_dump.diag_time[3], g_dump.diag_cycle[0],
           g_dump.diag_cycle[1], g_dump.diag_cycle[2], g_dump.diag_cycle[3],
           t_end);
  if (g_dumped) {
    for (uint64_t j = 0; j < g_dump.njobs && j < RTB_MAX_JOBS; j++)
      printf("===RTJ tag=%s task=%d j=%" PRIu64 " rel=%" PRIu64
             " start=%" PRIu64 " fin=%" PRIu64 "\n",
             tag, g_task, j, g_dump.epoch + j * g_cfg.period,
             g_dump.trace[j].start, g_dump.trace[j].finish);
  }
  for (const waypoint& wp : g_waypoints)
    printf("===RTW tag=%s task=%d j=%" PRIu64 " target=%" PRIu64
           " enter=%" PRIu64 " wake=%" PRIu64 " intr=%" PRIu64
           " edge=%" PRIu64 "\n",
           tag, g_task, wp.job, wp.target, wp.t_enter, wp.t_wake, wp.intr,
           wp.edge);
  fflush(stdout);

  return (ret == Error::Success && g_dumped && retval == 0) ? 0 : 1;
}
