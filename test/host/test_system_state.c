/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The system state calls of kernel/system.c: tk_get_tid, tk_ref_ver,
// tk_ref_sys, tk_rot_rdq, tk_dis_dsp and tk_ena_dsp.

#include <string.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// Where a call is made: whether the ISR state is set and whether interrupts are
// off, as host_enter() takes them. "An ISR, interrupts on" is a handler that
// has turned them on again. sysstat is what tk_ref_sys reports there while
// dispatch is enabled.
typedef struct {
  const char *name;
  BOOL in_isr;
  BOOL interrupts_off;
  UINT sysstat;
} context_t;

static const context_t CONTEXTS[] = {
    {"a task", FALSE, FALSE, TSS_TSK},
    {"a task inside DI()", FALSE, TRUE, TSS_TSK | TSS_DINT},
    {"an ISR", TRUE, TRUE, TSS_INDP},
    {"an ISR with interrupts on", TRUE, FALSE, TSS_INDP},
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

static void test_tk_ref_ver_reports_spec_version_3_00_and_zero_elsewhere(void) {
  T_RVER ver;
  memset(&ver, POISON, sizeof ver);

  const ER ercd = tk_ref_ver(&ver);

  TEST_ASSERT_EQUAL_INT(E_OK, ercd);
  TEST_ASSERT_EQUAL_HEX16(0x6300, ver.spver); // MAGIC 6 (uT-Kernel), Ver 3.00
  TEST_ASSERT_EQUAL_HEX16(0, ver.maker);
  TEST_ASSERT_EQUAL_HEX16(0, ver.prid);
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

void run_system_state_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_get_tid_returns_id_of_running_task_not_of_next_task);
  RUN_TEST(test_tk_get_tid_returns_zero_before_first_task);
  RUN_TEST(
      test_tk_get_tid_returns_running_task_in_every_context_and_changes_nothing);
  RUN_TEST(test_tk_ref_ver_reports_spec_version_3_00_and_zero_elsewhere);
  RUN_TEST(test_tk_ref_ver_returns_version_in_task_and_refuses_isr_with_e_ctx);
  RUN_TEST(
      test_tk_ref_ver_refuses_null_packet_with_e_par_before_checking_context);
  RUN_TEST(test_tk_ref_sys_reports_state_of_each_context_and_changes_nothing);
  RUN_TEST(
      test_tk_ref_sys_reports_running_task_as_scheduled_when_none_is_better);
  RUN_TEST(test_tk_ref_sys_reports_no_task_when_none_exists);
  RUN_TEST(
      test_tk_ref_sys_reports_first_ready_task_as_scheduled_before_any_runs);
  RUN_TEST(test_tk_ref_sys_refuses_null_packet_with_e_par_in_every_context);
}
