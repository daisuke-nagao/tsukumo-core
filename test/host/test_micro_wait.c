/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// WaitUsec() and WaitNsec() are busy waits on the machine timer, which counts
// 100 ns at 10 MHz. They end no sooner than the time asked for, the one count
// of resolution included, and not much later. They work in every context, as
// the specification marks all three portions available, and leave the
// interrupt state as it was.
//
// The fake machine timer does not move on its own. host_mtime_step makes it
// advance by a number of counts at each read, which is what a running timer
// does between two reads of a busy loop.

#include <limits.h>
#include <stdint.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { NS_PER_COUNT = 100, COUNTS_PER_US = 10 };

// Runs wait(time) with the machine timer at start and moving by step counts at
// each read, and returns how far the timer has moved when the wait returns.
static UD moved_during(void (*wait)(UW), UW time, UD start, UD step) {
  host_mtime = start;
  host_mtime_step = step;
  wait(time);
  host_mtime_step = 0;
  return host_mtime - start;
}

// The last reading of the timer is moved - step counts past the start (the step
// after it is not seen). The first reading came somewhere inside a count after
// the call began, so the call had run for at least one count less than that.
// The wait has not ended too soon if even that is as long as asked, and is not
// much too long if that is less than one count over.
static void expect_waited(UD asked_ns, UD moved, UD step, const char *what) {
  TEST_ASSERT_TRUE_MESSAGE(moved > step, what); // The timer was not read twice.
  const UD ran_at_least_ns = (moved - step - 1) * NS_PER_COUNT;
  TEST_ASSERT_TRUE_MESSAGE(ran_at_least_ns >= asked_ns,
                           what); // The wait ended too soon.
  TEST_ASSERT_TRUE_MESSAGE(ran_at_least_ns < asked_ns + NS_PER_COUNT,
                           what); // The wait went on too long.
}

static void
test_wait_usec_and_wait_nsec_end_no_sooner_than_the_time_asked(void) {
  static const struct {
    const char *name;
    void (*wait)(UW);
    UW time;
    UD ns;
  } rows[] = {
      {"1 us", WaitUsec, 1, 1000},          {"7 us", WaitUsec, 7, 7000},
      {"1000 us", WaitUsec, 1000, 1000000}, {"1 ns", WaitNsec, 1, 1},
      {"99 ns", WaitNsec, 99, 99},          {"100 ns", WaitNsec, 100, 100},
      {"101 ns", WaitNsec, 101, 101},       {"1000 ns", WaitNsec, 1000, 1000},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    expect_waited(rows[i].ns, moved_during(rows[i].wait, rows[i].time, 1000, 1),
                  1, rows[i].name);
  }
}

static void test_wait_of_zero_returns_without_reading_the_timer(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL_UINT64(0, moved_during(WaitUsec, 0, 1000, 1));
  TEST_ASSERT_EQUAL_UINT64(0, moved_during(WaitNsec, 0, 1000, 1));
}

// The wait is counted in 64 bits: the largest time asked in us, 4.3e4 s, is
// 4.3e10 counts.
static void test_largest_times_do_not_overflow_the_count(void) {
  enum { STEP = 1 << 24, STEP_NSEC = 1 << 10 };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const UD moved_usec = moved_during(WaitUsec, UINT_MAX, 0, STEP);
  TEST_ASSERT_TRUE(moved_usec >= (UD)UINT_MAX * COUNTS_PER_US);
  TEST_ASSERT_TRUE(moved_usec < (UD)UINT_MAX * COUNTS_PER_US + 3 * STEP);
  // The wait of UINT_MAX ns is 4.3e7 counts, so a small step keeps the upper
  // bound tight.
  const UD moved_nsec = moved_during(WaitNsec, UINT_MAX, 0, STEP_NSEC);
  TEST_ASSERT_TRUE(moved_nsec * NS_PER_COUNT >= (UD)UINT_MAX);
  TEST_ASSERT_TRUE(moved_nsec * NS_PER_COUNT <
                   (UD)UINT_MAX + 3 * (UD)STEP_NSEC * NS_PER_COUNT);
}

// The timer is 64 bits wide: a wait that starts just below a 32-bit boundary
// ends above it.
static void test_wait_crosses_the_low_word_of_the_timer(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  expect_waited(10000, moved_during(WaitUsec, 10, UINT32_MAX - 20u, 1), 1,
                "across 2^32");
  expect_waited(
      10000, moved_during(WaitUsec, 10, (UD)UINT32_MAX << 32 | 0xfffffff0u, 1),
      1, "across 2^64");
}

typedef enum {
  CTX_TASK,
  CTX_ISR,
  CTX_ISR_INTERRUPTS_OFF,
  CTX_NO_TASK
} context_t;

static void
test_waits_work_in_every_context_and_keep_the_interrupt_state(void) {
  for (context_t context = CTX_TASK; context <= CTX_NO_TASK; ++context) {
    host_reset();
    if (context != CTX_NO_TASK) {
      host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    }
    host_context_t entered = {0};
    if (context == CTX_ISR || context == CTX_ISR_INTERRUPTS_OFF) {
      entered = host_enter(TRUE, context == CTX_ISR_INTERRUPTS_OFF);
    } else if (context == CTX_NO_TASK) {
      entered = host_enter(FALSE, FALSE);
    }
    const BOOL interrupts_before = host_interrupts_enabled();
    expect_waited(5000, moved_during(WaitUsec, 5, 0, 1), 1, "WaitUsec");
    expect_waited(500, moved_during(WaitNsec, 500, 0, 1), 1, "WaitNsec");
    TEST_ASSERT_EQUAL(interrupts_before, host_interrupts_enabled());
    if (context != CTX_TASK) {
      host_leave(entered);
    }
  }
}

void run_micro_wait_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_wait_usec_and_wait_nsec_end_no_sooner_than_the_time_asked);
  RUN_TEST(test_wait_of_zero_returns_without_reading_the_timer);
  RUN_TEST(test_largest_times_do_not_overflow_the_count);
  RUN_TEST(test_wait_crosses_the_low_word_of_the_timer);
  RUN_TEST(test_waits_work_in_every_context_and_keep_the_interrupt_state);
}
