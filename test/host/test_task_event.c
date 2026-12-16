/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task events: tk_sig_tev() and tk_wai_tev().

#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// The bit that tk_ref_tsk() reports for each event number, 1 to 8. Written out
// on purpose: a test that computed 1 << (number - 1) would pass whatever shift
// the kernel used.
static const UINT EVENT_BITS[] = {0x01, 0x02, 0x04, 0x08,
                                  0x10, 0x20, 0x40, 0x80};

// Calls tk_sig_tev() in a context, and fails the running test if the call
// changes the interrupt flag or the ISR state.
static ER send_event(ID tskid, INT tskevt, BOOL interrupts_off, BOOL in_isr) {
  const host_context_t entered = host_enter(in_isr, interrupts_off);
  const ER ercd = tk_sig_tev(tskid, tskevt);
  const BOOL enabled = host_interrupts_enabled();
  const BOOL still_in_isr = tkmc_in_isr();
  host_leave(entered);
  TEST_ASSERT_EQUAL(!interrupts_off, enabled);
  TEST_ASSERT_EQUAL(in_isr, still_in_isr);
  return ercd;
}

// The four contexts of a call: a task, a task inside DI(), an ISR, and an ISR
// that has turned interrupts on again.
static BOOL context_interrupts_off(UINT context) { return (context & 1) != 0; }
static BOOL context_in_isr(UINT context) { return (context & 2) != 0; }
enum { CONTEXT_COUNT = 4 };

static void
test_tk_sig_tev_sets_bit_of_each_event_number_for_that_task_only(void) {
  for (INT number = 1; number <= 8; ++number) {
    host_reset();
    const ID running = host_make_task(HOST_HIGH_PRIORITY);
    const ID other = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(running);
    char label[32];
    snprintf(label, sizeof(label), "event %d", (int)number);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sig_tev(other, number), label);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(EVENT_BITS[number - 1],
                                   host_refer(other).tskevent, label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_refer(running).tskevent, label);
    host_check_kernel_state();
  }
}

// The specification keeps whether an event occurred, not how many times.
static void test_tk_sig_tev_keeps_that_event_occurred_not_how_often(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(other, 3));
  }
  TEST_ASSERT_EQUAL_UINT(0x04, host_refer(other).tskevent);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(other, 1));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(other, 8));
  TEST_ASSERT_EQUAL_UINT(0x85, host_refer(other).tskevent);
  host_check_kernel_state();
}

static void test_tk_sig_tev_sends_to_caller_for_tsk_self_and_for_own_id(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(TSK_SELF, 2));
  TEST_ASSERT_EQUAL_UINT(0x02, host_refer(running).tskevent);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(running, 4));
  TEST_ASSERT_EQUAL_UINT(0x0a, host_refer(running).tskevent);
  TEST_ASSERT_EQUAL_UINT(0, host_refer(other).tskevent);
  host_check_kernel_state();
}

// A task that waits for something else, or for nothing, is not released by an
// event: tk_ref_tsk() shows the event and no other change.
static void
test_tk_sig_tev_changes_only_event_of_task_that_does_not_wait_for_events(void) {
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  static const struct {
    const char *name;
    host_target_t target;
  } TARGETS[] = {
      {"the running task", HOST_TARGET_RUNNING},
      {"a ready task", HOST_TARGET_READY},
      {"a task that sleeps", HOST_TARGET_WAITING},
  };
  for (UINT i = 0; i < HOST_COUNT(TARGETS); ++i) {
    const ID tskid = host_target_id(&scene, TARGETS[i].target, 0);
    T_RTSK expected = host_refer(tskid);
    expected.tskevent = 0x10;

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sig_tev(tskid, 5), TARGETS[i].name);

    const T_RTSK after = host_refer(tskid);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&expected, &after, sizeof(expected),
                                     TARGETS[i].name);
  }
  host_check_kernel_state();
}

// The specification marks every context ○. An ISR has interrupted the running
// task, which it may send to like any other.
static void test_tk_sig_tev_sets_event_in_every_context(void) {
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    host_reset();
    const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
    char label[48];
    snprintf(label, sizeof(label), "%s, interrupts %s",
             context_in_isr(context) ? "an ISR" : "a task",
             context_interrupts_off(context) ? "off" : "on");

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK,
                                  send_event(scene.ready, 2,
                                             context_interrupts_off(context),
                                             context_in_isr(context)),
                                  label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK,
                                  send_event(scene.running, 3,
                                             context_interrupts_off(context),
                                             context_in_isr(context)),
                                  label);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x02, host_refer(scene.ready).tskevent,
                                   label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x04, host_refer(scene.running).tskevent,
                                   label);
    host_check_kernel_state();
  }
}

// What a call returns, by the order of the checks: E_ID, then E_PAR, then
// E_NOEXS, then E_OBJ. A refusal changes nothing. An ISR has no task of its
// own, so TSK_SELF is E_ID there.
static void
test_tk_sig_tev_checks_id_number_existence_and_state_in_order_in_every_context(
    void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    INT tskevt;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, 1, E_ID, E_ID},
      {"an ID above the range", HOST_TARGET_LITERAL, CFN_MAX_TSKID + 1, 1, E_ID,
       E_ID},
      {"an ID out of range and a bad number", HOST_TARGET_LITERAL, -1, 0, E_ID,
       E_ID},
      {"number 0", HOST_TARGET_READY, 0, 0, E_PAR, E_PAR},
      {"number 9", HOST_TARGET_READY, 0, 9, E_PAR, E_PAR},
      {"a negative number", HOST_TARGET_READY, 0, -1, E_PAR, E_PAR},
      {"a bad number and a missing task", HOST_TARGET_MISSING, 0, 0, E_PAR,
       E_PAR},
      {"a bad number and a dormant task", HOST_TARGET_DORMANT, 0, 9, E_PAR,
       E_PAR},
      {"a missing task", HOST_TARGET_MISSING, 0, 1, E_NOEXS, E_NOEXS},
      {"a dormant task", HOST_TARGET_DORMANT, 0, 1, E_OBJ, E_OBJ},
      {"a ready task", HOST_TARGET_READY, 0, 8, E_OK, E_OK},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, 1, E_OK, E_ID},
  };
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      host_reset();
      const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      char label[96];
      snprintf(label, sizeof(label), "%s, interrupts %s, %s",
               context_in_isr(context) ? "an ISR" : "a task",
               context_interrupts_off(context) ? "off" : "on", CALLS[i].name);
      const ER expected =
          context_in_isr(context) ? CALLS[i].in_isr : CALLS[i].in_task;
      host_snapshot_t before;
      host_take_snapshot(&before);

      const ER ercd =
          send_event(tskid, CALLS[i].tskevt, context_interrupts_off(context),
                     context_in_isr(context));

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
      if (expected != E_OK) {
        host_assert_unchanged(&before, label);
      }
    }
  }
}

// The code before the first task has no task of its own either.
static void test_tk_sig_tev_refuses_tsk_self_before_first_task(void) {
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_ID, tk_sig_tev(TSK_SELF, 1));

  host_assert_unchanged(&before, "no task runs yet");
}

// A task that ends loses its events: tk_ref_tsk() reports none for a dormant
// task, and the one that starts again has none.
static void test_tk_sta_tsk_starts_task_without_events_of_its_last_run(void) {
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  const ID target = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(caller);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(target, 1));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(target, 8));
  TEST_ASSERT_EQUAL_UINT(0x81, host_refer(target).tskevent);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(target));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_refer(target).tskevent, "dormant");

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(target, 0));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_refer(target).tskevent, "started");
  host_check_kernel_state();
}

void run_task_event_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_sig_tev_sets_bit_of_each_event_number_for_that_task_only);
  RUN_TEST(test_tk_sig_tev_keeps_that_event_occurred_not_how_often);
  RUN_TEST(test_tk_sig_tev_sends_to_caller_for_tsk_self_and_for_own_id);
  RUN_TEST(
      test_tk_sig_tev_changes_only_event_of_task_that_does_not_wait_for_events);
  RUN_TEST(test_tk_sig_tev_sets_event_in_every_context);
  RUN_TEST(
      test_tk_sig_tev_checks_id_number_existence_and_state_in_order_in_every_context);
  RUN_TEST(test_tk_sig_tev_refuses_tsk_self_before_first_task);
  RUN_TEST(test_tk_sta_tsk_starts_task_without_events_of_its_last_run);
}
