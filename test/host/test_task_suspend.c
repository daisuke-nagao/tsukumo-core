/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The forced wait: tk_sus_tsk() suspends a task other than the caller, which
// does not run until it is resumed. SUSPENDED is a state of its own, and it
// leaves the priorities and the queued wake-up requests of the task as they
// are.

#include <limits.h>
#include <stdio.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { LEVEL_A = 3, LEVEL_B = 6, LEVEL_C = 9 };

// The kernel's limit on nested forced-wait requests (TK_SUSPEND_MAXCNT),
// written out on purpose: a test that used the constant would pass whatever its
// value.
enum { SUSPEND_LIMIT = 4095 };

// A ready task is suspended: it leaves the ready queue, and nothing else about
// it changes. The caller keeps the processor. With a task's interrupts off they
// stay off.
static void
test_tk_sus_tsk_suspends_ready_task_and_keeps_its_other_state(void) {
  for (UINT i = 0; i < 2; ++i) {
    const BOOL interrupts_off = i == 1;
    const char *where = interrupts_off ? "interrupts off" : "interrupts on";

    host_reset();
    const ID caller = host_make_task(LEVEL_A);
    const ID target = host_make_task(LEVEL_C);
    host_set_current(caller);
    host_tcb(target)->wupcnt = 2;
    const UINT requests = host_write_count(HOST_MSIP);

    const ER result =
        host_call_in_context(tk_sus_tsk, target, interrupts_off, FALSE);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, where);
    const T_RTSK state = host_refer(target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, state.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, state.suscnt, where);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, state.tskwait, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, state.wid, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LEVEL_C, state.tskpri, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LEVEL_C, state.tskbpri, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, state.wupcnt, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(caller), next, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   where);
    host_check_kernel_state();
  }
}

// Each call of a task adds a request, up to the limit; one more is refused and
// changes nothing.
static void
test_tk_sus_tsk_nests_requests_up_to_limit_and_refuses_one_more(void) {
  const ID caller = host_make_task(LEVEL_A);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(caller);

  for (INT count = 1; count <= SUSPEND_LIMIT; ++count) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(target),
                              "a request within the limit");
  }
  const T_RTSK state = host_refer(target);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, state.tskstat);
  TEST_ASSERT_EQUAL_INT(SUSPEND_LIMIT, state.suscnt);
  host_check_kernel_state();

  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_QOVR, tk_sus_tsk(target));
  host_assert_unchanged(&before, "a request over the limit changes nothing");
  host_check_kernel_state();
}

// An ISR may suspend the task it interrupted, with a handler's interrupts on or
// off: the switch at the end of the handler goes to the next ready task, and
// what the handler asks the kernel about the task is that it is suspended.
static void
test_tk_sus_tsk_in_isr_suspends_interrupted_task_and_chooses_next_task(void) {
  for (UINT i = 0; i < 2; ++i) {
    const BOOL interrupts_off = i == 1;
    const char *where = interrupts_off ? "interrupts off" : "interrupts on";

    host_reset();
    const host_scene_t scene = host_build_scene(HOST_CALLER_ISR);
    const UINT requests = host_write_count(HOST_MSIP);

    host_context_t context = host_enter(TRUE, interrupts_off);
    const ER result = tk_sus_tsk(scene.running);
    const T_RTSK seen_by_isr = host_refer(scene.running);
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, seen_by_isr.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, seen_by_isr.suscnt, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene.ready), next, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + 1, host_write_count(HOST_MSIP),
                                   where);
    host_check_kernel_state();
  }
}

// The switch that a task in DI state asked for goes to the task chosen when
// interrupts come back. When that task is suspended, the one chosen has to
// change.
static void
test_tk_sus_tsk_picks_next_task_again_when_it_suspends_chosen_one(void) {
  const ID caller = host_make_task(LEVEL_B);
  const ID chosen = host_create_dormant_task(LEVEL_A, NULL);
  host_set_current(caller);

  host_context_t context = host_enter(FALSE, TRUE);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(chosen, 0));
  TEST_ASSERT_EQUAL_PTR(host_tcb(chosen), next);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(chosen));
  const TCB *picked = next;
  host_leave(context);

  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), picked);
  host_check_kernel_state();
}

// Before the first task the start-up code picks the first one and switches to
// it: tk_sus_tsk() picks no next task and asks for no switch.
static void
test_tk_sus_tsk_without_current_task_picks_no_next_and_requests_no_switch(
    void) {
  const ID target = host_make_task(LEVEL_B);
  // A choice the kernel never makes while a task is ready.
  next = NULL;
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(target));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, host_refer(target).tskstat);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_NULL(next);
  host_check_kernel_state();
}

// A call is refused in this order: the ID (E_ID, and E_OBJ for the calling
// task, as tk_sta_tsk() does), then the task (E_NOEXS, E_OBJ). A refusal
// changes nothing and leaves interrupts as the caller had them. A ready task,
// and the task that an ISR interrupted, are not refusals: no row names them.
static void test_tk_sus_tsk_refuses_bad_calls_and_changes_nothing(void) {
  static const struct {
    const char *name;
    host_caller_t caller;
    host_target_t target;
    ID literal; // Used by HOST_TARGET_LITERAL
    ER expected;
  } rows[] = {
      {"a negative ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, -1, E_ID},
      {"the smallest ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, INT_MIN, E_ID},
      {"an ID past the table", HOST_CALLER_TASK, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"TSK_SELF from a task", HOST_CALLER_TASK, HOST_TARGET_LITERAL, TSK_SELF,
       E_OBJ},
      {"the ID of the calling task", HOST_CALLER_TASK, HOST_TARGET_RUNNING, 0,
       E_OBJ},
      {"a task that does not exist", HOST_CALLER_TASK, HOST_TARGET_MISSING, 0,
       E_NOEXS},
      {"a dormant task", HOST_CALLER_TASK, HOST_TARGET_DORMANT, 0, E_OBJ},
      {"TSK_SELF from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL, TSK_SELF,
       E_ID},
      {"an ID past the table from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"a task that does not exist from an ISR", HOST_CALLER_ISR,
       HOST_TARGET_MISSING, 0, E_NOEXS},
      {"a dormant task from an ISR", HOST_CALLER_ISR, HOST_TARGET_DORMANT, 0,
       E_OBJ},
      {"TSK_SELF before the first task", HOST_CALLER_NONE, HOST_TARGET_LITERAL,
       TSK_SELF, E_ID},
      {"a dormant task before the first task", HOST_CALLER_NONE,
       HOST_TARGET_DORMANT, 0, E_OBJ},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(rows);
    const UINT row = i % HOST_COUNT(rows);
    char where[96];
    snprintf(where, sizeof(where), "%s, interrupts %s", rows[row].name,
             interrupts_off ? "off" : "on");

    host_reset();
    const host_scene_t scene = host_build_scene(rows[row].caller);
    const ID id = host_target_id(&scene, rows[row].target, rows[row].literal);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER result = host_call_in_context(tk_sus_tsk, id, interrupts_off,
                                           rows[row].caller == HOST_CALLER_ISR);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

void run_task_suspend_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_sus_tsk_suspends_ready_task_and_keeps_its_other_state);
  RUN_TEST(test_tk_sus_tsk_nests_requests_up_to_limit_and_refuses_one_more);
  RUN_TEST(
      test_tk_sus_tsk_in_isr_suspends_interrupted_task_and_chooses_next_task);
  RUN_TEST(test_tk_sus_tsk_picks_next_task_again_when_it_suspends_chosen_one);
  RUN_TEST(
      test_tk_sus_tsk_without_current_task_picks_no_next_and_requests_no_switch);
  RUN_TEST(test_tk_sus_tsk_refuses_bad_calls_and_changes_nothing);
}
