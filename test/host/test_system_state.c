/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The system state calls of kernel/system.c: tk_get_tid, tk_ref_ver,
// tk_ref_sys, tk_rot_rdq, tk_dis_dsp and tk_ena_dsp.

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// Where a call is made: whether the ISR state is set and whether interrupts are
// off, as host_enter() takes them. "An ISR, interrupts on" is a handler that
// has turned them on again.
typedef struct {
  const char *name;
  BOOL in_isr;
  BOOL interrupts_off;
} context_t;

static const context_t CONTEXTS[] = {
    {"a task", FALSE, FALSE},
    {"a task inside DI()", FALSE, TRUE},
    {"an ISR", TRUE, TRUE},
    {"an ISR with interrupts on", TRUE, FALSE},
};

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
    TEST_ASSERT_EQUAL_MESSAGE(!context->interrupts_off, enabled, context->name);
    TEST_ASSERT_EQUAL_MESSAGE(context->in_isr, in_isr, context->name);
    host_assert_unchanged(&before, context->name);
  }
}

void run_system_state_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_get_tid_returns_id_of_running_task_not_of_next_task);
  RUN_TEST(test_tk_get_tid_returns_zero_before_first_task);
  RUN_TEST(
      test_tk_get_tid_returns_running_task_in_every_context_and_changes_nothing);
}
