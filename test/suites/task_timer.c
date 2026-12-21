/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of task sleeping, waking, cancelling wake-up requests, releasing a wait
// and delaying (tk_slp_tsk, tk_wup_tsk, tk_can_wup, tk_rel_wai, tk_dly_tsk).
//
// Most cases below spawn a child at priority 2 while the case itself runs at
// priority 4. The child therefore runs first and is already blocked in its
// first wait when test_spawn() returns, so the case can wake or release it at
// once. Each child reaches test_checkpoint() only after its last assert, and
// the case expects it, so a child that never ran cannot pass.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "task.h"

enum { CHILD_PRIORITY = 2, LATE_CHILD_PRIORITY = 5, SLEEP_MS = 50 };
_Static_assert(
    CHILD_PRIORITY < TEST_CASE_PRIORITY,
    "the child must preempt the case, to block before the case goes on");
_Static_assert(LATE_CHILD_PRIORITY > TEST_CASE_PRIORITY,
               "the child must not run until the case blocks");

// tk_slp_tsk() with nobody to wake the task times out.
static void sleeping_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(SLEEP_MS));
  test_checkpoint();
}

static void tk_slp_tsk_times_out(void) {
  test_spawn(sleeping_child, CHILD_PRIORITY, 0);
  test_join_expect(1);
}

// Two tk_rel_wai() calls end two sleeps early; the third sleep is not released
// and times out.
static void released_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_RLWAI, tk_slp_tsk(SLEEP_MS));
  TEST_ASSERT_EQUAL(E_OK, current->wupcause);
  TEST_ASSERT_EQUAL(E_RLWAI, tk_slp_tsk(SLEEP_MS));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(SLEEP_MS));
  test_checkpoint();
}

static void tk_rel_wai_ends_sleeps_early(void) {
  ID child = test_spawn(released_child, CHILD_PRIORITY, 0);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  test_join_expect(1);
}

// Sleeps four times: the case sends three wake-up requests, so three sleeps
// end with E_OK, and the fourth is not woken and times out.
static void three_wakeups_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(SLEEP_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(SLEEP_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(SLEEP_MS));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(SLEEP_MS));
  test_checkpoint();
}

// Three tk_wup_tsk() calls end three sleeps with E_OK; the fourth sleep is not
// woken and times out.
static void tk_wup_tsk_ends_multiple_sleeps(void) {
  ID child = test_spawn(three_wakeups_child, CHILD_PRIORITY, 0);
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  test_join_expect(1);
}

// Wakeups sent before the task sleeps are queued, and each later tk_slp_tsk()
// consumes one without blocking. The child runs below the case, so all three
// tk_wup_tsk() calls reach it before its first sleep.
static void tk_wup_tsk_queued_before_sleep_is_consumed_by_tk_slp_tsk(void) {
  ID child = test_spawn(three_wakeups_child, LATE_CHILD_PRIORITY, 0);
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  test_join_expect(1);
}

// tk_dly_tsk() must not return early. Only a lower bound is checked: a stalled
// host makes the delay longer, never shorter, so this cannot be flaky.
static void tk_dly_tsk_lasts_long_enough(void) {
  UW start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(SLEEP_MS));
  TEST_ASSERT_EQUAL(E_OK, current->wupcause);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(SLEEP_MS * TEST_MTIME_PER_MS,
                                      (UW)(test_mtime() - start));
}

// The longest time limit becomes 214748366 ticks. The count is copied with
// interrupts off and checked only after the child is woken: a failed assert
// before that would leave the child asleep and time the suite out. Two ticks
// may pass before the copy; a count that wrapped is far outside. The exact
// rounding is checked on the host (test_timeout_ticks.c).
enum { LONGEST_MS = __INT_MAX__, LONGEST_TICKS = 214748366 };

static void long_sleeper(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(LONGEST_MS));
  test_checkpoint();
}

static void tk_slp_tsk_longest_limit_counts_its_ticks(void) {
  ID child = test_spawn(long_sleeper, CHILD_PRIORITY, 0);
  UINT intsts;
  DI(intsts);
  UINT ticks = tkmc_tcbs[child - 1].delay_ticks;
  EI(intsts);
  ER woken = tk_wup_tsk(child);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_UINT_WITHIN(1, LONGEST_TICKS - 1, ticks);
  test_join_expect(1);
}

// The kernel's limit on queued wake-up requests (TK_WAKEUP_MAXCNT), written
// out on purpose: a test that used the constant would pass whatever its value.
enum { WAKEUP_LIMIT = 4095 };
static ID s_wakeup_gate;

static void consume_wakeup_limit(void *arg) {
  (void)arg;
  for (UINT i = 0; i < WAKEUP_LIMIT; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_POL));
  }
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(TMO_POL));
  test_checkpoint();
}

static void semaphore_waiting_wakeup_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(s_wakeup_gate, 1, TMO_FEVR));
  consume_wakeup_limit(NULL);
}

static ER queue_wakeup_limit(ID child) {
  for (UINT i = 0; i < WAKEUP_LIMIT; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  }
  return tk_wup_tsk(child);
}

static void tk_wup_tsk_refuses_wakeup_past_limit_for_ready_task(void) {
  ID child = test_spawn(consume_wakeup_limit, LATE_CHILD_PRIORITY, 0);
  ER overflow = queue_wakeup_limit(child);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_QOVR, overflow);
}

static void tk_wup_tsk_refuses_wakeup_past_limit_for_semaphore_waiter(void) {
  s_wakeup_gate =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_wakeup_gate);
  ID child = test_spawn(semaphore_waiting_wakeup_child, CHILD_PRIORITY, 0);
  ER overflow = queue_wakeup_limit(child);
  // Release the child before asserting, so a failed check cannot strand it.
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_wakeup_gate, 1));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_wakeup_gate));
  TEST_ASSERT_EQUAL(E_QOVR, overflow);
}

// A wake-up request queued during a semaphore wait outlives tk_rel_wai(): the
// released child uses it up with its next sleep, and only that one.
static void released_semaphore_waiter(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_RLWAI, tk_wai_sem(s_wakeup_gate, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL(E_OK, current->wupcause);
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(TMO_POL));
  test_checkpoint();
}

static void tk_rel_wai_keeps_queued_wakeup(void) {
  s_wakeup_gate =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_wakeup_gate);
  ID child = test_spawn(released_semaphore_waiter, CHILD_PRIORITY, 0);
  ER woken = tk_wup_tsk(child);
  ER released = tk_rel_wai(child);
  // Delete before asserting: if the release failed, E_DLT frees the child.
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_wakeup_gate));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL(E_OK, released);
}

// A task that wakes itself is refused and queues nothing, with interrupts on
// and with them off: DI() does not make a task an ISR. The result is kept and
// checked after interrupts are back on, since a failed assert must not run in
// the DI section. The poll afterwards finds no request.
static void tk_wup_tsk_refuses_task_waking_itself(void) {
  UINT intsts;
  DI(intsts);
  ID self = current->tskid;
  EI(intsts);
  for (UINT off = 0; off < 2; ++off) {
    UINT saved = 0;
    if (off) {
      DI(saved);
    }
    ER ercd = tk_wup_tsk(self);
    UINT probe;
    DI(probe);
    BOOL was_off = isDI(probe);
    EI(probe);
    if (off) {
      EI(saved);
    }
    TEST_ASSERT_EQUAL(E_OBJ, ercd);
    TEST_ASSERT_EQUAL(off, was_off);
    TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(TMO_POL));
  }
}

// tk_sta_tsk(), tk_wup_tsk() and tk_rel_wai() do not accept TSK_SELF. From a
// task, with interrupts on and with them off, 0 names the calling task, which
// they refuse with E_OBJ, as the reference implementation does. The results
// are checked after interrupts are back on, and the poll afterwards finds no
// request.
static void task_calls_refuse_tsk_self_from_task_with_e_obj(void) {
  for (UINT off = 0; off < 2; ++off) {
    UINT saved = 0;
    if (off) {
      DI(saved);
    }
    ER started = tk_sta_tsk(TSK_SELF, 0);
    ER woken = tk_wup_tsk(TSK_SELF);
    ER released = tk_rel_wai(TSK_SELF);
    UINT probe;
    DI(probe);
    BOOL was_off = isDI(probe);
    EI(probe);
    if (off) {
      EI(saved);
    }
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, started, "tk_sta_tsk");
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, woken, "tk_wup_tsk");
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, released, "tk_rel_wai");
    TEST_ASSERT_EQUAL(off, was_off);
    TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(TMO_POL));
  }
}

// The child runs below the case, so it polls only after the case has queued
// three requests and cancelled them: none is left for it.
static void polling_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(TMO_POL));
  test_checkpoint();
}

static void tk_can_wup_returns_queued_requests_and_cancels_them(void) {
  ID child = test_spawn(polling_child, LATE_CHILD_PRIORITY, 0);
  ER first = tk_wup_tsk(child);
  ER second = tk_wup_tsk(child);
  ER third = tk_wup_tsk(child);
  INT cancelled = tk_can_wup(child);
  INT again = tk_can_wup(child);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, first);
  TEST_ASSERT_EQUAL(E_OK, second);
  TEST_ASSERT_EQUAL(E_OK, third);
  TEST_ASSERT_EQUAL(3, cancelled);
  TEST_ASSERT_EQUAL(0, again);
}

// The child, which preempts the case, queues three requests for the case, whose
// ID it gets as its argument, and ends.
static void waker_of_case(void *arg) {
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk((ID)(UINT)arg));
  }
  test_checkpoint();
}

// TSK_SELF names the calling task, the case here, whose requests come from
// another task: the call returns them and cancels them, and the poll that
// follows finds none.
static void tk_can_wup_with_tsk_self_cancels_requests_of_calling_task(void) {
  UINT intsts;
  DI(intsts);
  ID self = current->tskid;
  EI(intsts);
  test_spawn(waker_of_case, CHILD_PRIORITY, (void *)(UINT)self);
  INT cancelled = tk_can_wup(TSK_SELF);
  INT again = tk_can_wup(TSK_SELF);
  ER poll = tk_slp_tsk(TMO_POL);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(3, cancelled);
  TEST_ASSERT_EQUAL(0, again);
  TEST_ASSERT_EQUAL(E_TMOUT, poll);
}

// A timer interrupt held back for ten periods still counts all ten: the child's
// 100 ms sleep (11 ticks) ends about 105 ms after it began, not 195 ms as when
// each interrupt counted one tick. Unlike the other cases this one has an upper
// bound too, since both results are about 45 ms from it.
enum { HELD_BACK_MS = 100 };
static UW s_sleep_start;
static UW s_slept;

static void held_back_sleeper(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(100));
  s_slept = test_mtime() - s_sleep_start;
  test_checkpoint();
}

static void timer_held_back_interrupt_counts_every_period(void) {
  // Taken here: test_mtime_mid_tick() delays, and the child must sleep at once.
  s_sleep_start = test_mtime_mid_tick();
  test_spawn(held_back_sleeper, CHILD_PRIORITY, 0);
  UINT intsts;
  DI(intsts);
  while ((UW)(test_mtime() - s_sleep_start) <
         HELD_BACK_MS * TEST_MTIME_PER_MS) {
  }
  EI(intsts);
  test_join_expect(1);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(100 * TEST_MTIME_PER_MS, s_slept);
  TEST_ASSERT_LESS_THAN_UINT32(150 * TEST_MTIME_PER_MS, s_slept);
}

static const test_case_t s_cases[] = {
    CASE(tk_slp_tsk_times_out),
    CASE(tk_rel_wai_ends_sleeps_early),
    CASE(tk_wup_tsk_ends_multiple_sleeps),
    CASE(tk_wup_tsk_queued_before_sleep_is_consumed_by_tk_slp_tsk),
    CASE(tk_dly_tsk_lasts_long_enough),
    CASE(tk_slp_tsk_longest_limit_counts_its_ticks),
    CASE(tk_wup_tsk_refuses_wakeup_past_limit_for_ready_task),
    CASE(tk_wup_tsk_refuses_wakeup_past_limit_for_semaphore_waiter),
    CASE(tk_rel_wai_keeps_queued_wakeup),
    CASE(tk_wup_tsk_refuses_task_waking_itself),
    CASE(task_calls_refuse_tsk_self_from_task_with_e_obj),
    CASE(tk_can_wup_returns_queued_requests_and_cancels_them),
    CASE(tk_can_wup_with_tsk_self_cancels_requests_of_calling_task),
    CASE(timer_held_back_interrupt_counts_every_period),
};

TEST_SUITE_MAIN("task-timer", s_cases, 5000)
