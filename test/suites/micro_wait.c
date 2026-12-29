/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// WaitUsec() and WaitNsec() on the target. A wait lasts no less than the time
// asked, measured on the machine timer, and, as the time is in us or ns and
// not in ms, far less than a tick; it works in a task and in a handler of the
// task-independent portion, and it leaves the interrupt state as it was.
// The rounding, the largest times and the wrap of the timer are checked by the
// PC unit tests (test_micro_wait.c).
//
// The suite also runs on the host clock, so the checks are lower bounds, and
// the upper bound is only wide enough to tell us from ms.

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "runner.h"

enum {
  COUNTS_PER_US = TEST_MTIME_PER_MS / 1000,
  WAIT_US = 200,
  WAIT_NS = 200000,
  WAIT_NS_COUNTS = WAIT_NS / 1000 * COUNTS_PER_US,
  // A wait of 200 us counted in ms lasts 200 ms. The bound is far enough from
  // both that a stall of the host clock does not reach it.
  TOO_LONG_US = 50000,
};

static UD elapsed_counts(UW since) { return (UW)(test_mtime() - since); }

static void check_took_counts(UD least_counts, UW since, const char *what) {
  const UD took = elapsed_counts(since);
  TEST_ASSERT_TRUE_MESSAGE(took >= least_counts, what);
  TEST_ASSERT_TRUE_MESSAGE(took < (UD)TOO_LONG_US * COUNTS_PER_US,
                           "the wait was counted in ms, not in us or ns");
}

static void waits_last_no_less_than_the_time_asked(void) {
  UW start = test_mtime();
  WaitUsec(WAIT_US);
  check_took_counts((UD)WAIT_US * COUNTS_PER_US, start,
                    "WaitUsec() returned before its time");

  start = test_mtime();
  WaitNsec(WAIT_NS);
  check_took_counts(WAIT_NS_COUNTS, start,
                    "WaitNsec() returned before its time");

  start = test_mtime();
  WaitUsec(0);
  WaitNsec(0);
  TEST_ASSERT_TRUE_MESSAGE(elapsed_counts(start) <
                               (UD)TOO_LONG_US * COUNTS_PER_US,
                           "a wait of 0 did not return at once");
}

static volatile BOOL s_peer_ran;

static void peer(void *arg) {
  (void)arg;
  s_peer_ran = TRUE;
  test_checkpoint();
}

// A task of the same priority is ready while the case waits, and runs only if
// the wait gives up the processor.
static void waits_keep_the_task_running_and_the_interrupt_state(void) {
  s_peer_ran = FALSE;
  test_spawn(peer, TEST_CASE_PRIORITY, NULL);
  const BOOL irq_before = test_irq_enabled();
  WaitUsec(WAIT_US);
  WaitNsec(WAIT_NS);
  TEST_ASSERT_FALSE_MESSAGE(s_peer_ran, "a wait gave up the processor");
  TEST_ASSERT_EQUAL(irq_before, test_irq_enabled());
  test_join_expect(1);
  TEST_ASSERT_TRUE(s_peer_ran);
}

static volatile UINT s_calls;
static volatile BOOL s_in_isr;
static volatile UW s_usec_counts;
static volatile UW s_nsec_counts;

static void waiting_handler(void *exinf) {
  (void)exinf;
  s_in_isr = tkmc_in_isr();
  UW start = test_mtime();
  WaitUsec(WAIT_US);
  s_usec_counts = (UW)(test_mtime() - start);
  start = test_mtime();
  WaitNsec(WAIT_NS);
  s_nsec_counts = (UW)(test_mtime() - start);
  s_calls = s_calls + 1;
}

static void waits_work_in_a_handler_of_the_task_independent_portion(void) {
  s_calls = 0;
  s_in_isr = FALSE;
  const ID almid =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)waiting_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_TRUE_MESSAGE(s_in_isr, "the handler ran outside an ISR");
  TEST_ASSERT_TRUE_MESSAGE(s_usec_counts >= (UD)WAIT_US * COUNTS_PER_US,
                           "WaitUsec() returned early in the handler");
  TEST_ASSERT_TRUE_MESSAGE(s_nsec_counts >= WAIT_NS_COUNTS,
                           "WaitNsec() returned early in the handler");
  TEST_ASSERT_TRUE_MESSAGE(s_usec_counts < (UD)TOO_LONG_US * COUNTS_PER_US &&
                               s_nsec_counts < (UD)TOO_LONG_US * COUNTS_PER_US,
                           "a wait in the handler took ms");
}

static const test_case_t s_cases[] = {
    CASE(waits_last_no_less_than_the_time_asked),
    CASE(waits_keep_the_task_running_and_the_interrupt_state),
    CASE(waits_work_in_a_handler_of_the_task_independent_portion),
};

TEST_SUITE_MAIN("micro-wait", s_cases, 5000)
