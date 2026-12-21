/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The system state calls of kernel/system.c: tk_get_tid, tk_ref_ver,
// tk_ref_sys, tk_rot_rdq, tk_dis_dsp and tk_ena_dsp.

#include <limits.h>
#include <string.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// Where a call is made: whether the ISR state is set and whether interrupts are
// off, as host_enter() takes them. "An ISR, interrupts on" is a handler that
// has turned them on again. sysstat is what tk_ref_sys reports there while
// dispatch is enabled, and sysstat_ddsp while it is disabled.
typedef struct {
  const char *name;
  BOOL in_isr;
  BOOL interrupts_off;
  UINT sysstat;
  UINT sysstat_ddsp;
} context_t;

static const context_t CONTEXTS[] = {
    {"a task", FALSE, FALSE, TSS_TSK, TSS_TSK | TSS_DDSP},
    {"a task inside DI()", FALSE, TRUE, TSS_TSK | TSS_DINT,
     TSS_TSK | TSS_DDSP | TSS_DINT},
    {"an ISR", TRUE, TRUE, TSS_INDP, TSS_INDP},
    {"an ISR with interrupts on", TRUE, FALSE, TSS_INDP, TSS_INDP},
};

// A call made in a context leaves the interrupt state and the ISR state of
// that context as they were. enabled and in_isr are read before host_leave().
static void assert_context_kept(const context_t *context, BOOL enabled,
                                BOOL in_isr) {
  TEST_ASSERT_EQUAL_MESSAGE(!context->interrupts_off, enabled, context->name);
  TEST_ASSERT_EQUAL_MESSAGE(context->in_isr, in_isr, context->name);
}

// The running task is the one that outranks nothing here, and a task that
// outranks it is ready, so that the running task and the task chosen to run
// next differ.
static ID make_running_task_with_a_better_one_ready(void) {
  const ID running = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);
  const ID better = host_make_task(HOST_HIGH_PRIORITY);
  TEST_ASSERT_EQUAL_PTR(host_tcb(better), next);
  return running;
}

// Readies a task that outranks the running one and tells whether the switch to
// it was asked for. It is, unless dispatch is disabled; then neither next nor
// the switch requests change.
static BOOL starting_better_task_asks_for_switch(void) {
  const TCB *held = next;
  const UINT requests = host_write_count(HOST_MSIP);
  const TCB *better = host_tcb(host_make_task(HOST_HIGH_PRIORITY));
  if (next == better) {
    TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
    return TRUE;
  }
  TEST_ASSERT_EQUAL_PTR(held, next);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  return FALSE;
}

static void test_tk_get_tid_returns_id_of_running_task_not_of_next_task(void) {
  const ID running = make_running_task_with_a_better_one_ready();

  TEST_ASSERT_EQUAL_INT(running, tk_get_tid());
}

static void test_tk_get_tid_returns_zero_before_first_task(void) {
  host_make_task(HOST_HIGH_PRIORITY); // Ready, but nothing runs yet.

  TEST_ASSERT_EQUAL_INT(0, tk_get_tid());
}

static void
test_tk_get_tid_returns_running_task_in_every_context_and_changes_nothing(
    void) {
  const ID running = make_running_task_with_a_better_one_ready();
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ID tskid = tk_get_tid();
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(running, tskid, context->name);
    assert_context_kept(context, enabled, in_isr);
    host_assert_unchanged(&before, context->name);
  }
}

// Every byte of a packet is POISON before a call, and no field of a version
// has that value, so a field that the call leaves alone fails its check.
enum { POISON = 0xA5 };

static void
test_tk_ref_ver_reports_spec_version_3_00_configured_ids_and_zero_elsewhere(
    void) {
  T_RVER ver;
  memset(&ver, POISON, sizeof ver);

  const ER ercd = tk_ref_ver(&ver);

  TEST_ASSERT_EQUAL_INT(E_OK, ercd);
  TEST_ASSERT_EQUAL_HEX16(0x6300, ver.spver); // MAGIC 6 (uT-Kernel), Ver 3.00
  // The values that test/host/CMakeLists.txt gives TKM_VER_MAKER and
  // TKM_VER_PRID, written out so that a kernel that ignores them fails.
  TEST_ASSERT_EQUAL_HEX16(0x1234, ver.maker);
  TEST_ASSERT_EQUAL_HEX16(0x5678, ver.prid);
  TEST_ASSERT_EQUAL_HEX16(0, ver.prver);
  TEST_ASSERT_EACH_EQUAL_HEX16(0, ver.prno, HOST_COUNT(ver.prno));
}

static void
test_tk_ref_ver_returns_version_in_task_and_refuses_isr_with_e_ctx(void) {
  make_running_task_with_a_better_one_ready();
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    T_RVER ver;
    T_RVER untouched;
    memset(&ver, POISON, sizeof ver);
    memset(&untouched, POISON, sizeof untouched);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_ref_ver(&ver);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    if (context->in_isr) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, ercd, context->name);
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&untouched, &ver, sizeof ver,
                                       context->name);
    } else {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
      TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x6300, ver.spver, context->name);
    }
    assert_context_kept(context, enabled, in_isr);
    host_assert_unchanged(&before, context->name);
  }
}

static void
test_tk_ref_ver_refuses_null_packet_with_e_par_before_checking_context(void) {
  make_running_task_with_a_better_one_ready();
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_ref_ver(NULL);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, ercd, context->name);
    assert_context_kept(context, enabled, in_isr);
    host_assert_unchanged(&before, context->name);
  }
}

static void
test_tk_ref_sys_reports_state_of_each_context_and_changes_nothing(void) {
  const ID running = make_running_task_with_a_better_one_ready();
  const ID better = host_first_ready(HOST_HIGH_PRIORITY)->tskid;
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    T_RSYS sys;
    memset(&sys, POISON, sizeof sys);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_ref_sys(&sys);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(context->sysstat, sys.sysstat, context->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(running, sys.runtskid, context->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(better, sys.schedtskid, context->name);
    assert_context_kept(context, enabled, in_isr);
    host_assert_unchanged(&before, context->name);
  }
}

// A task that outranks the running one is ready, and dispatch is disabled, so
// the switch to it is held back: the running task is not the scheduled one.
static void
test_tk_ref_sys_reports_ddsp_in_task_while_dispatch_is_disabled_and_not_in_isr(
    void) {
  const ID running = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
  const ID better = host_make_task(HOST_HIGH_PRIORITY);
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    T_RSYS sys;
    memset(&sys, POISON, sizeof sys);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_ref_sys(&sys);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(context->sysstat_ddsp, sys.sysstat,
                                  context->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(running, sys.runtskid, context->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(better, sys.schedtskid, context->name);
    assert_context_kept(context, enabled, in_isr);
    host_assert_unchanged(&before, context->name);
  }
}

static void
test_tk_ref_sys_reports_running_task_as_scheduled_when_none_is_better(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);
  T_RSYS sys;
  memset(&sys, POISON, sizeof sys);

  const ER ercd = tk_ref_sys(&sys);

  TEST_ASSERT_EQUAL_INT(E_OK, ercd);
  TEST_ASSERT_EQUAL_INT(running, sys.runtskid);
  TEST_ASSERT_EQUAL_INT(running, sys.schedtskid);
}

static void test_tk_ref_sys_reports_no_task_when_none_exists(void) {
  T_RSYS sys;
  memset(&sys, POISON, sizeof sys);

  const ER ercd = tk_ref_sys(&sys);

  TEST_ASSERT_EQUAL_INT(E_OK, ercd);
  TEST_ASSERT_EQUAL_HEX(TSS_INDP, sys.sysstat); // Start-up code is no task.
  TEST_ASSERT_EQUAL_INT(0, sys.runtskid);
  TEST_ASSERT_EQUAL_INT(0, sys.schedtskid);
}

static void
test_tk_ref_sys_reports_first_ready_task_as_scheduled_before_any_runs(void) {
  host_make_task(HOST_LOW_PRIORITY);
  const ID first = host_make_task(HOST_HIGH_PRIORITY);
  T_RSYS sys;
  memset(&sys, POISON, sizeof sys);

  const ER ercd = tk_ref_sys(&sys);

  TEST_ASSERT_EQUAL_INT(E_OK, ercd);
  TEST_ASSERT_EQUAL_HEX(TSS_INDP, sys.sysstat);
  TEST_ASSERT_EQUAL_INT(0, sys.runtskid);
  TEST_ASSERT_EQUAL_INT(first, sys.schedtskid);
}

static void
test_tk_ref_sys_refuses_null_packet_with_e_par_in_every_context(void) {
  make_running_task_with_a_better_one_ready();
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_ref_sys(NULL);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, ercd, context->name);
    assert_context_kept(context, enabled, in_isr);
    host_assert_unchanged(&before, context->name);
  }
}

// Tasks of one priority, ready in the order of ids, the first of them running.
enum { PEERS = 3 };

static void make_peers(ID ids[PEERS]) {
  for (UINT i = 0; i < PEERS; ++i) {
    ids[i] = host_make_task(HOST_HIGH_PRIORITY);
  }
  host_set_current(ids[0]);
}

static void
test_tk_rot_rdq_moves_first_task_to_end_of_queue_once_per_call(void) {
  ID ids[PEERS];
  make_peers(ids);
  const UINT requests = host_write_count(HOST_MSIP);
  // The tasks (indexes into ids) at the head and at the end of the queue, and
  // the switch requests made so far. The third call puts the running task at
  // the head again, so it asks for no switch.
  static const struct {
    const char *name;
    UINT first;
    UINT last;
    UINT requests;
  } AFTER[] = {
      {"after one call", 1, 0, 1},
      {"after two calls", 2, 1, 2},
      {"after three calls", 0, 2, 2},
  };
  for (UINT i = 0; i < HOST_COUNT(AFTER); ++i) {
    const char *name = AFTER[i].name;
    const TCB *first = host_tcb(ids[AFTER[i].first]);
    const TCB *last = host_tcb(ids[AFTER[i].last]);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_rot_rdq(HOST_HIGH_PRIORITY), name);

    TEST_ASSERT_EQUAL_PTR_MESSAGE(first, host_first_ready(HOST_HIGH_PRIORITY),
                                  name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(last, host_last_ready(HOST_HIGH_PRIORITY),
                                  name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(first, next, name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + AFTER[i].requests,
                                   host_write_count(HOST_MSIP), name);
  }
  host_check_kernel_queues();
}

// The running task is not at the best priority while a better task is ready
// and the switch to it has not happened. TPRI_RUN still names the running
// task's priority, and for an ISR the priority of the task it interrupted.
static void
test_tk_rot_rdq_with_tpri_run_rotates_queue_of_running_task_not_best_queue_in_every_context(
    void) {
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_reset();
    const ID running = host_make_task(HOST_LOW_PRIORITY);
    const ID peer = host_make_task(HOST_LOW_PRIORITY);
    host_set_current(running);
    const ID better = host_make_task(HOST_HIGH_PRIORITY);
    const ID better_peer = host_make_task(HOST_HIGH_PRIORITY);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_rot_rdq(TPRI_RUN);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(peer), host_first_ready(HOST_LOW_PRIORITY), context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(running), host_last_ready(HOST_LOW_PRIORITY), context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(better), host_first_ready(HOST_HIGH_PRIORITY), context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(better_peer),
                                  host_last_ready(HOST_HIGH_PRIORITY),
                                  context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(better), next, context->name);
    assert_context_kept(context, enabled, in_isr);
    host_check_kernel_queues();
  }
}

// A ceiling mutex raises its holder above its base priority. TPRI_RUN names
// the raised priority, at which the task runs.
static void
test_tk_rot_rdq_with_tpri_run_rotates_queue_of_current_priority_not_base_priority(
    void) {
  const ID running = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);
  const ID mtxid = tk_cre_mtx(&(T_CMTX){
      .exinf = NULL, .mtxatr = TA_CEILING, .ceilpri = HOST_HIGH_PRIORITY});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_loc_mtx(mtxid, TMO_POL));
  const ID peer = host_make_task(HOST_HIGH_PRIORITY);
  const ID base_first = host_make_task(HOST_LOW_PRIORITY);
  const ID base_second = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL_INT(HOST_HIGH_PRIORITY, host_refer(running).tskpri);
  TEST_ASSERT_EQUAL_INT(HOST_LOW_PRIORITY, host_refer(running).tskbpri);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_rot_rdq(TPRI_RUN));

  TEST_ASSERT_EQUAL_PTR(host_tcb(peer), host_first_ready(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL_PTR(host_tcb(running), host_last_ready(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL_PTR(host_tcb(base_first),
                        host_first_ready(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL_PTR(host_tcb(base_second),
                        host_last_ready(HOST_LOW_PRIORITY));
  host_check_kernel_queues();
}

static void
test_tk_rot_rdq_of_other_priority_rotates_that_queue_and_asks_for_no_switch(
    void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID first = host_make_task(HOST_LOW_PRIORITY);
  const ID second = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_rot_rdq(HOST_LOW_PRIORITY));

  TEST_ASSERT_EQUAL_PTR(host_tcb(second), host_first_ready(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL_PTR(host_tcb(first), host_last_ready(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL_PTR(host_tcb(running), next);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  host_check_kernel_queues();
}

static void test_tk_rot_rdq_works_in_every_context_and_asks_for_switch(void) {
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_reset();
    ID ids[PEERS];
    make_peers(ids);
    const UINT requests = host_write_count(HOST_MSIP);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_rot_rdq(TPRI_RUN);
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(ids[1]), host_first_ready(HOST_HIGH_PRIORITY), context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(ids[0]), host_last_ready(HOST_HIGH_PRIORITY), context->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(ids[1]), next, context->name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + 1, host_write_count(HOST_MSIP),
                                   context->name);
    assert_context_kept(context, enabled, in_isr);
    host_check_kernel_queues();
  }
}

// A better task is ready and the switch to it is pending. A call that rotated a
// queue of one task would ask for that switch again, and show in the count of
// switch requests.
static void
test_tk_rot_rdq_changes_nothing_for_queue_of_none_or_one_task(void) {
  make_running_task_with_a_better_one_ready();
  static const struct {
    const char *name;
    PRI tskpri;
  } CALLS[] = {
      {"queue of the better task alone", HOST_HIGH_PRIORITY},
      {"queue of the running task alone", HOST_LOW_PRIORITY},
      {"TPRI_RUN, running task alone at its priority", TPRI_RUN},
      {"queue of no task", HOST_HIGH_PRIORITY - 1},
  };
  for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER ercd = tk_rot_rdq(CALLS[i].tskpri);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, CALLS[i].name);
    host_assert_unchanged(&before, CALLS[i].name);
  }
}

// The range is TPRI_RUN and 1 to CFN_MAX_PRI. The state has no queue of two
// tasks, so a call that is accepted changes nothing either.
static void
test_tk_rot_rdq_accepts_priorities_up_to_range_ends_and_refuses_others_with_e_par(
    void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);
  static const struct {
    const char *name;
    PRI tskpri;
    ER expected;
  } CALLS[] = {
      {"TPRI_RUN", TPRI_RUN, E_OK},
      {"priority 1", 1, E_OK},
      {"CFN_MAX_PRI", CFN_MAX_PRI, E_OK},
      {"-1", -1, E_PAR},
      {"CFN_MAX_PRI + 1", CFN_MAX_PRI + 1, E_PAR},
      {"INT_MIN", INT_MIN, E_PAR},
      {"INT_MAX", INT_MAX, E_PAR},
  };
  for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER ercd = tk_rot_rdq(CALLS[i].tskpri);

    TEST_ASSERT_EQUAL_INT_MESSAGE(CALLS[i].expected, ercd, CALLS[i].name);
    host_assert_unchanged(&before, CALLS[i].name);
  }
}

static void
test_tk_rot_rdq_with_tpri_run_changes_nothing_before_first_task(void) {
  host_make_task(HOST_HIGH_PRIORITY);
  host_make_task(HOST_HIGH_PRIORITY); // Two ready, but no task runs yet.
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_rot_rdq(TPRI_RUN));

  host_assert_unchanged(&before, "TPRI_RUN names no priority before any task");
}

static void
test_tk_rot_rdq_rotates_before_first_task_without_asking_for_switch(void) {
  const ID first = host_make_task(HOST_HIGH_PRIORITY);
  const ID second = host_make_task(HOST_HIGH_PRIORITY);
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_rot_rdq(HOST_HIGH_PRIORITY));

  TEST_ASSERT_EQUAL_PTR(host_tcb(second), host_first_ready(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL_PTR(host_tcb(first), host_last_ready(HOST_HIGH_PRIORITY));
  TEST_ASSERT_NULL(next); // The start-up code picks the first task.
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  host_check_kernel_queues();
}

// Calls that make a task the best one to run while the running task is at
// HOST_LOW_PRIORITY. prepare() builds what call() needs, with the running task
// current, and returns the task that call() makes the best one.
typedef struct {
  const char *name;
  ID (*prepare)(void);
  ER (*call)(ID target);
} readying_call_t;

static ID create_dormant_better_task(void) {
  return host_create_dormant_task(HOST_HIGH_PRIORITY, NULL);
}

static ID make_ready_task_of_running_priority(void) {
  return host_make_task(HOST_LOW_PRIORITY);
}

static ER start_task(ID target) { return tk_sta_tsk(target, 0); }

static ER raise_to_best_priority(ID target) {
  return tk_chg_pri(target, HOST_HIGH_PRIORITY);
}

// The running task goes to the end of its queue, and its peer is at the head.
static ER rotate_priority_of_running_task(ID target) {
  (void)target;
  return tk_rot_rdq(TPRI_RUN);
}

static const readying_call_t READYING_CALLS[] = {
    {"tk_sta_tsk of a better task", create_dormant_better_task, start_task},
    {"tk_chg_pri raising a ready task", make_ready_task_of_running_priority,
     raise_to_best_priority},
    {"tk_rot_rdq with a peer of the running task",
     make_ready_task_of_running_priority, rotate_priority_of_running_task},
};

static void
test_tk_dis_dsp_holds_back_switch_until_tk_ena_dsp_for_every_call_that_readies_better_task(
    void) {
  for (UINT i = 0; i < HOST_COUNT(READYING_CALLS); ++i) {
    const readying_call_t *row = &READYING_CALLS[i];
    host_reset();
    const ID running = host_make_task(HOST_LOW_PRIORITY);
    host_set_current(running);
    const ID target = row->prepare();
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_dsp(), row->name);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, row->call(target), row->name);

    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(running), next, row->name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   row->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_dsp(), row->name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(target), next, row->name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + 1, host_write_count(HOST_MSIP),
                                   row->name);
    host_check_kernel_queues();
  }
}

static void
test_tk_dis_dsp_disables_dispatch_in_task_and_is_refused_in_isr_with_e_ctx(
    void) {
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_dis_dsp();
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    assert_context_kept(context, enabled, in_isr);
    if (context->in_isr) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, ercd, context->name);
      host_assert_unchanged(&before, context->name);
      TEST_ASSERT_TRUE_MESSAGE(starting_better_task_asks_for_switch(),
                               context->name);
    } else {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
      TEST_ASSERT_FALSE_MESSAGE(starting_better_task_asks_for_switch(),
                                context->name);
    }
  }
}

static void
test_tk_ena_dsp_enables_dispatch_in_task_and_is_refused_in_isr_with_e_ctx(
    void) {
  for (UINT i = 0; i < HOST_COUNT(CONTEXTS); ++i) {
    const context_t *context = &CONTEXTS[i];
    host_reset();
    const ID running = host_make_task(HOST_LOW_PRIORITY);
    host_set_current(running);
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
    const ID better = host_make_task(HOST_HIGH_PRIORITY); // Held back.
    const UINT requests = host_write_count(HOST_MSIP);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(context->in_isr, context->interrupts_off);
    const ER ercd = tk_ena_dsp();
    const BOOL enabled = host_interrupts_enabled();
    const BOOL in_isr = tkmc_in_isr();
    host_leave(entered);

    assert_context_kept(context, enabled, in_isr);
    if (context->in_isr) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, ercd, context->name);
      host_assert_unchanged(&before, context->name);
    } else {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, context->name);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(better), next, context->name);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + 1, host_write_count(HOST_MSIP),
                                     context->name);
    }
  }
}

static void
test_tk_ena_dsp_enables_dispatch_after_any_number_of_tk_dis_dsp(void) {
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
  }

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_dsp());

  TEST_ASSERT_TRUE(starting_better_task_asks_for_switch());
}

static void
test_tk_ena_dsp_asks_for_no_switch_when_running_task_is_still_best(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
  host_make_task(HOST_LOW_PRIORITY); // Ready, but outranked.
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_dsp());

  TEST_ASSERT_EQUAL_PTR(host_tcb(running), next);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
}

// A switch is pending here. A call that ran the scheduling again would show in
// the count of switch requests.
static void test_tk_ena_dsp_changes_nothing_while_dispatch_is_enabled(void) {
  make_running_task_with_a_better_one_ready();
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_dsp());

  host_assert_unchanged(&before, "tk_ena_dsp with dispatch enabled");
}

static void
test_tk_dis_dsp_and_tk_ena_dsp_refuse_before_first_task_with_e_ctx(void) {
  host_make_task(HOST_HIGH_PRIORITY); // Ready, but nothing runs yet.
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_CTX, tk_dis_dsp());
  host_assert_unchanged(&before, "tk_dis_dsp before the first task");
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_ena_dsp());
  host_assert_unchanged(&before, "tk_ena_dsp before the first task");
}

void run_system_state_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_get_tid_returns_id_of_running_task_not_of_next_task);
  RUN_TEST(test_tk_get_tid_returns_zero_before_first_task);
  RUN_TEST(
      test_tk_get_tid_returns_running_task_in_every_context_and_changes_nothing);
  RUN_TEST(
      test_tk_ref_ver_reports_spec_version_3_00_configured_ids_and_zero_elsewhere);
  RUN_TEST(test_tk_ref_ver_returns_version_in_task_and_refuses_isr_with_e_ctx);
  RUN_TEST(
      test_tk_ref_ver_refuses_null_packet_with_e_par_before_checking_context);
  RUN_TEST(test_tk_ref_sys_reports_state_of_each_context_and_changes_nothing);
  RUN_TEST(
      test_tk_ref_sys_reports_ddsp_in_task_while_dispatch_is_disabled_and_not_in_isr);
  RUN_TEST(
      test_tk_ref_sys_reports_running_task_as_scheduled_when_none_is_better);
  RUN_TEST(test_tk_ref_sys_reports_no_task_when_none_exists);
  RUN_TEST(
      test_tk_ref_sys_reports_first_ready_task_as_scheduled_before_any_runs);
  RUN_TEST(test_tk_ref_sys_refuses_null_packet_with_e_par_in_every_context);
  RUN_TEST(test_tk_rot_rdq_moves_first_task_to_end_of_queue_once_per_call);
  RUN_TEST(
      test_tk_rot_rdq_with_tpri_run_rotates_queue_of_running_task_not_best_queue_in_every_context);
  RUN_TEST(
      test_tk_rot_rdq_with_tpri_run_rotates_queue_of_current_priority_not_base_priority);
  RUN_TEST(
      test_tk_rot_rdq_of_other_priority_rotates_that_queue_and_asks_for_no_switch);
  RUN_TEST(test_tk_rot_rdq_works_in_every_context_and_asks_for_switch);
  RUN_TEST(test_tk_rot_rdq_changes_nothing_for_queue_of_none_or_one_task);
  RUN_TEST(
      test_tk_rot_rdq_accepts_priorities_up_to_range_ends_and_refuses_others_with_e_par);
  RUN_TEST(test_tk_rot_rdq_with_tpri_run_changes_nothing_before_first_task);
  RUN_TEST(test_tk_rot_rdq_rotates_before_first_task_without_asking_for_switch);
  RUN_TEST(
      test_tk_dis_dsp_holds_back_switch_until_tk_ena_dsp_for_every_call_that_readies_better_task);
  RUN_TEST(
      test_tk_dis_dsp_disables_dispatch_in_task_and_is_refused_in_isr_with_e_ctx);
  RUN_TEST(
      test_tk_ena_dsp_enables_dispatch_in_task_and_is_refused_in_isr_with_e_ctx);
  RUN_TEST(test_tk_ena_dsp_enables_dispatch_after_any_number_of_tk_dis_dsp);
  RUN_TEST(test_tk_ena_dsp_asks_for_no_switch_when_running_task_is_still_best);
  RUN_TEST(test_tk_ena_dsp_changes_nothing_while_dispatch_is_enabled);
  RUN_TEST(test_tk_dis_dsp_and_tk_ena_dsp_refuse_before_first_task_with_e_ctx);
}
