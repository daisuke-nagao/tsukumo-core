/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_set_utc_u(), tk_get_utc_u(), tk_set_tim_u(), tk_get_tim_u() and
// tk_get_otm_u(): the clocks of tk_set_utc() and the others, in microseconds.
// They are one clock: a time set in ms reads in us as 1000 times as many, and
// the other way round, with the part of a millisecond that only the
// microsecond calls set and read kept apart (the ms calls read the whole
// milliseconds). The tick adds 10000 us. ofs is the ns since the last tick
// edge, counted from the machine timer, 100 ns a count at 10 MHz.
//
// The clock has the range of the ms clock, so the us calls read it as far as
// INT64_MAX us, where it stops.
//
// After boot the machine time is 0 and the next tick edge is HOST_TICK.

#include <stdint.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { TICK_US = 10000, NS_PER_COUNT = 100 };

// 1985-01-01 00:00:00 in us since 1970-01-01.
#define TRON_EPOCH_US ((SYSTIM_U)473385600000000)

static const SYSTIM_U s_sentinel = INT64_C(0x5555555555555555);
#define OFS_SENTINEL 0xaaaaaaaau

static void run_a_task(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static void tick(UINT ticks) {
  for (UINT i = 0; i < ticks; ++i) {
    host_log_count = 0;
    host_tick(1);
  }
}

static void check(UNITY_LINE_TYPE line, ER (*get)(SYSTIM_U *, UW *),
                  SYSTIM_U tim, UW ofs) {
  SYSTIM_U now = s_sentinel;
  UW offset = OFS_SENTINEL;
  host_log_count = 0;
  UNITY_TEST_ASSERT_EQUAL_INT(E_OK, get(&now, &offset), line, "the call");
  UNITY_TEST_ASSERT_EQUAL_HEX64(tim, now, line, "tim_u");
  UNITY_TEST_ASSERT_EQUAL_UINT32(ofs, offset, line, "ofs");
}
#define EXPECT_UTC(tim, ofs) check(__LINE__, tk_get_utc_u, (tim), (ofs))
#define EXPECT_TIM(tim, ofs) check(__LINE__, tk_get_tim_u, (tim), (ofs))
#define EXPECT_OTM(tim, ofs) check(__LINE__, tk_get_otm_u, (tim), (ofs))

static void expect_utc_ms(UNITY_LINE_TYPE line, W hi, UW lo) {
  SYSTIM now = {.hi = 0x55555555, .lo = 0xaaaaaaaau};
  UNITY_TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc(&now), line, "tk_get_utc()");
  UNITY_TEST_ASSERT_EQUAL_HEX32((UW)hi, (UW)now.hi, line, "high word");
  UNITY_TEST_ASSERT_EQUAL_HEX32(lo, now.lo, line, "low word");
}
#define EXPECT_UTC_MS(hi, lo) expect_utc_ms(__LINE__, (hi), (lo))

static void test_clocks_read_zero_after_boot(void) {
  run_a_task();
  EXPECT_UTC(0, 0);
  EXPECT_OTM(0, 0);
  EXPECT_TIM(-TRON_EPOCH_US, 0);
}

static void test_clocks_advance_10000_us_per_tick(void) {
  run_a_task();
  for (UINT i = 1; i <= 5; ++i) {
    tick(1);
    EXPECT_UTC((SYSTIM_U)i * TICK_US, 0);
    EXPECT_OTM((SYSTIM_U)i * TICK_US, 0);
    EXPECT_TIM((SYSTIM_U)i * TICK_US - TRON_EPOCH_US, 0);
  }
}

static void test_tk_set_utc_u_sets_the_clock_to_the_microsecond(void) {
  static const SYSTIM_U times[] = {0,
                                   1,
                                   999,
                                   1000,
                                   1001,
                                   INT64_C(4294967295),
                                   INT64_C(4294967296),
                                   INT64_C(1767225600123456),
                                   INT64_MAX - 1,
                                   INT64_MAX};
  for (UINT i = 0; i < HOST_COUNT(times); ++i) {
    host_reset();
    run_a_task();
    tick(3);
    TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(times[i]));
    EXPECT_UTC(times[i], 0);
  }
}

static void test_clock_counts_on_from_a_time_set_in_microseconds(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(1500));
  tick(1);
  EXPECT_UTC(11500, 0);
  tick(2);
  EXPECT_UTC(31500, 0);
}

static void test_ms_calls_read_whole_ms_of_a_time_set_in_microseconds(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(5999));
  EXPECT_UTC_MS(0, 5);
  tick(1);
  EXPECT_UTC_MS(0, 15);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_C(0x123456789a) * 1000 + 999));
  EXPECT_UTC_MS(0x12, 0x3456789au + 0);
}

static void test_us_calls_read_a_time_set_in_ms(void) {
  run_a_task();
  const SYSTIM time = {.hi = 0x12, .lo = 0x3456789a};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc(&time));
  EXPECT_UTC((SYSTIM_U)0x123456789a * 1000, 0);
  tick(2);
  EXPECT_UTC((SYSTIM_U)0x123456789a * 1000 + 2 * TICK_US, 0);
}

// A later set in ms drops what the earlier one set below a millisecond.
static void test_tk_set_utc_drops_part_of_ms_set_in_microseconds(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(1999));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc(&(SYSTIM){.hi = 0, .lo = 7}));
  EXPECT_UTC(7000, 0);
}

static void test_tk_set_utc_u_refuses_negative_time_and_keeps_clock(void) {
  static const SYSTIM_U refused[] = {-1, INT64_MIN};
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(123456));
  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_utc_u(refused[i]));
    EXPECT_UTC(123456, 0);
  }
}

static void test_clock_stops_at_int64_max_microseconds(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_MAX - 5000));
  tick(1);
  EXPECT_UTC(INT64_MAX, 0);
  tick(3);
  EXPECT_UTC(INT64_MAX, 0);
  EXPECT_OTM(4 * (SYSTIM_U)TICK_US, 0);
}

// The TRON clock is the UTC clock less 1985, so it stops with it.
static void test_tim_clock_stops_where_the_utc_clock_stops(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_MAX - 5000));
  tick(1);
  EXPECT_UTC(INT64_MAX, 0);
  EXPECT_TIM(INT64_MAX - TRON_EPOCH_US, 0);
  tick(2);
  EXPECT_TIM(INT64_MAX - TRON_EPOCH_US, 0);
}

// The us clock stops at the last us it can read, also when the ms part of the
// time is the last whole ms and the us below it are more than the clock has.
static void test_clock_stops_at_int64_max_with_us_below_the_last_ms(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_C(9223372036854765900)));
  EXPECT_UTC(INT64_C(9223372036854765900), 0);
  tick(1);
  EXPECT_UTC(INT64_MAX, 0);
}

// The time and the offset are one reading: tim_u + ofs ns. Near the end of the
// clock the time stops at INT64_MAX us, so the offset must stop with it, or
// the reading goes back when the clock reaches the end.
static void test_reading_never_goes_back_while_the_clock_reaches_its_end(void) {
  static const SYSTIM_U starts[] = {INT64_MAX - 25000, INT64_MAX - 10000,
                                    INT64_MAX - 5000, INT64_MAX};
  static const UD phases[] = {0, HOST_TICK / 2, HOST_TICK - 1};
  static ER (*const gets[])(SYSTIM_U *, UW *) = {tk_get_utc_u, tk_get_tim_u};
  static const SYSTIM_U offset[] = {0, TRON_EPOCH_US};
  for (UINT g = 0; g < HOST_COUNT(gets); ++g) {
    for (UINT s = 0; s < HOST_COUNT(starts); ++s) {
      host_reset();
      run_a_task();
      TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(starts[s]));
      UD last_us = 0;
      UD last_ns = 0;
      for (UINT k = 0; k < 6; ++k) {
        host_mtime = (UD)k * HOST_TICK;
        host_log_count = 0;
        tkmc_timer_handler();
        for (UINT p = 0; p < HOST_COUNT(phases); ++p) {
          host_mtime = (UD)k * HOST_TICK + phases[p];
          SYSTIM_U us = 0;
          UW ofs = 0;
          host_log_count = 0;
          TEST_ASSERT_EQUAL_INT(E_OK, gets[g](&us, &ofs));
          // As an unsigned sum, whole us and ns below one us apart.
          const UD whole_us = (UD)(us + offset[g]) + ofs / 1000;
          const UD ns = ofs % 1000;
          TEST_ASSERT_TRUE_MESSAGE(whole_us > last_us ||
                                       (whole_us == last_us && ns >= last_ns),
                                   "the time and the offset went back");
          last_us = whole_us;
          last_ns = ns;
        }
      }
    }
  }
}

// A set counts from the moment of the call: the tick whose interrupt has not
// run yet is not added to the time set, when the interrupt runs.
static void test_set_with_a_tick_pending_is_not_moved_by_that_tick(void) {
  run_a_task();
  host_mtime = HOST_TICK + 5;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(1500));
  EXPECT_UTC(1500, 5 * NS_PER_COUNT);
  tkmc_timer_handler();
  EXPECT_UTC(1500, 5 * NS_PER_COUNT);
  EXPECT_OTM(TICK_US, 5 * NS_PER_COUNT);
}

static void test_get_otm_u_ignores_set_utc_u(void) {
  run_a_task();
  tick(2);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_C(1000000123)));
  EXPECT_OTM(2 * TICK_US, 0);
  tick(1);
  EXPECT_OTM(3 * TICK_US, 0);
  EXPECT_UTC(INT64_C(1000000123) + TICK_US, 0);
}

static void test_tk_set_tim_u_sets_the_clock_counted_from_1985(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_tim_u(2500));
  EXPECT_TIM(2500, 0);
  EXPECT_UTC(TRON_EPOCH_US + 2500, 0);
  tick(1);
  EXPECT_TIM(2500 + TICK_US, 0);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(TRON_EPOCH_US - 1));
  EXPECT_TIM(-1, 0);
}

static void test_tk_set_tim_u_takes_times_up_to_the_end_of_the_clock(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_tim_u(INT64_MAX - TRON_EPOCH_US));
  EXPECT_UTC(INT64_MAX, 0);
  EXPECT_TIM(INT64_MAX - TRON_EPOCH_US, 0);
}

static void test_tk_set_tim_u_refuses_what_the_clock_cannot_hold(void) {
  static const SYSTIM_U refused[] = {-1, INT64_MIN,
                                     INT64_MAX - TRON_EPOCH_US + 1, INT64_MAX};
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(4242));
  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_tim_u(refused[i]));
    EXPECT_UTC(4242, 0);
  }
}

// ofs is the time since the tick edge before the call, in ns.
static void test_ofs_is_ns_since_the_last_tick_edge(void) {
  static const struct {
    UD mtime;
    SYSTIM_U ticks;
    UW ofs;
  } rows[] = {
      {0, 0, 0},
      {1, 0, 100},
      {HOST_TICK - 1, 0, (HOST_TICK - 1) * NS_PER_COUNT},
      // The edge has passed and its interrupt has not run: the tick counts.
      {HOST_TICK, 1, 0},
      {HOST_TICK + 500, 1, 500 * NS_PER_COUNT},
      {7 * HOST_TICK + 3, 7, 3 * NS_PER_COUNT},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    run_a_task();
    host_mtime = rows[i].mtime;
    EXPECT_UTC(rows[i].ticks * TICK_US, rows[i].ofs);
    EXPECT_OTM(rows[i].ticks * TICK_US, rows[i].ofs);
    EXPECT_TIM(rows[i].ticks * TICK_US - TRON_EPOCH_US, rows[i].ofs);
  }
}

static ER get_otm(void) {
  SYSTIM tim;
  return tk_get_otm(&tim);
}
static ER get_td_otm(void) {
  SYSTIM tim;
  return td_get_otm(&tim, NULL);
}
static ER get_td_otm_ofs(void) {
  SYSTIM tim;
  UW ofs;
  return td_get_otm(&tim, &ofs);
}
static ER get_otm_u(void) {
  SYSTIM_U tim_u;
  return tk_get_otm_u(&tim_u, NULL);
}
static ER get_otm_u_ofs(void) {
  SYSTIM_U tim_u;
  UW ofs;
  return tk_get_otm_u(&tim_u, &ofs);
}
static ER get_td_otm_u(void) {
  SYSTIM_U tim_u;
  return td_get_otm_u(&tim_u, NULL);
}
static ER get_td_otm_u_ofs(void) {
  SYSTIM_U tim_u;
  UW ofs;
  return td_get_otm_u(&tim_u, &ofs);
}

// One sample of the machine timer is a read of its low word between two reads
// of its high word.
static void test_a_clock_call_reads_the_machine_time_once(void) {
  static const struct {
    const char *name;
    ER (*get)(void);
  } calls[] = {
      {"tk_get_otm", get_otm},
      {"td_get_otm without ofs", get_td_otm},
      {"td_get_otm with ofs", get_td_otm_ofs},
      {"tk_get_otm_u without ofs", get_otm_u},
      {"tk_get_otm_u with ofs", get_otm_u_ofs},
      {"td_get_otm_u without ofs", get_td_otm_u},
      {"td_get_otm_u with ofs", get_td_otm_u_ofs},
  };
  run_a_task();
  for (UINT i = 0; i < HOST_COUNT(calls); ++i) {
    host_log_count = 0;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, calls[i].get(), calls[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, host_access_count(HOST_MTIME_LOW, FALSE),
                                   calls[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, host_access_count(HOST_MTIME_HIGH, FALSE),
                                   calls[i].name);
  }
}

static void
test_a_clock_call_reads_again_only_when_the_high_word_changes(void) {
  run_a_task();
  host_mtime = ((UD)1 << 32) - 1;
  host_mtime_advance_after_low_read = 1;
  host_log_count = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, get_otm_u_ofs());
  TEST_ASSERT_EQUAL_UINT(2, host_access_count(HOST_MTIME_LOW, FALSE));
  TEST_ASSERT_EQUAL_UINT(4, host_access_count(HOST_MTIME_HIGH, FALSE));
}

// The machine time moves on while the kernel reads it, and can pass the next
// edge. The time and the offset belong together, as of the read.
static void test_edge_that_passes_after_the_read_shows_in_the_next_call(void) {
  run_a_task();
  host_mtime = HOST_TICK - 1;
  host_mtime_advance_after_low_read = 10;
  EXPECT_OTM(0, (HOST_TICK - 1) * NS_PER_COUNT);
  EXPECT_OTM(TICK_US, 9 * NS_PER_COUNT);
}

static void test_ofs_restarts_after_the_timer_interrupt(void) {
  run_a_task();
  host_mtime = HOST_TICK + 250;
  tkmc_timer_handler();
  EXPECT_UTC(TICK_US, 250 * NS_PER_COUNT);
  host_mtime += 100;
  EXPECT_UTC(TICK_US, 350 * NS_PER_COUNT);
}

static void test_get_calls_take_a_null_ofs(void) {
  run_a_task();
  tick(2);
  SYSTIM_U now = s_sentinel;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc_u(&now, NULL));
  TEST_ASSERT_EQUAL_HEX64(2 * TICK_US, now);
  now = s_sentinel;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_tim_u(&now, NULL));
  TEST_ASSERT_EQUAL_HEX64(2 * TICK_US - TRON_EPOCH_US, now);
  now = s_sentinel;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_otm_u(&now, NULL));
  TEST_ASSERT_EQUAL_HEX64(2 * TICK_US, now);
}

// Without an offset the time still has the part of a ms that tk_set_utc_u()
// set.
static void test_null_ofs_keeps_the_microseconds_of_the_time(void) {
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(1234567));
  tick(1);
  SYSTIM_U now = s_sentinel;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc_u(&now, NULL));
  TEST_ASSERT_EQUAL_INT64(1244567, now);
}

// The low word of the machine timer wraps between the two reads of the high
// word: 2^32 = 42949 * HOST_TICK + 67296.
static void test_time_is_right_when_the_low_word_wraps_during_the_read(void) {
  run_a_task();
  host_mtime = ((UD)1 << 32) - 1;
  host_mtime_advance_after_low_read = 1;
  EXPECT_OTM((SYSTIM_U)42949 * TICK_US, 67296 * NS_PER_COUNT);
}

static void test_get_calls_refuse_null_tim_u_and_write_nothing(void) {
  run_a_task();
  UW ofs = OFS_SENTINEL;
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_utc_u(NULL, &ofs));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_tim_u(NULL, &ofs));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_otm_u(NULL, &ofs));
  TEST_ASSERT_EQUAL_HEX32(OFS_SENTINEL, ofs);
}

typedef enum { CTX_ISR, CTX_NO_TASK } context_t;

static void test_us_calls_refuse_isr_and_no_task_with_e_ctx(void) {
  for (context_t context = CTX_ISR; context <= CTX_NO_TASK; ++context) {
    host_reset();
    if (context == CTX_ISR) {
      run_a_task();
    }
    const host_context_t entered = host_enter(context == CTX_ISR, FALSE);
    SYSTIM_U now = s_sentinel;
    UW ofs = OFS_SENTINEL;
    TEST_ASSERT_EQUAL_INT(E_CTX, tk_set_utc_u(5));
    TEST_ASSERT_EQUAL_INT(E_CTX, tk_set_tim_u(5));
    TEST_ASSERT_EQUAL_INT(E_CTX, tk_get_utc_u(&now, &ofs));
    TEST_ASSERT_EQUAL_INT(E_CTX, tk_get_tim_u(&now, &ofs));
    TEST_ASSERT_EQUAL_INT(E_CTX, tk_get_otm_u(&now, &ofs));
    // An argument that is wrong is refused before the context is looked at.
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_utc_u(NULL, &ofs));
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_tim_u(NULL, &ofs));
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_otm_u(NULL, &ofs));
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_utc_u(-1));
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_tim_u(-1));
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_tim_u(INT64_MAX));
    host_leave(entered);
    TEST_ASSERT_EQUAL_HEX64(s_sentinel, now);
    TEST_ASSERT_EQUAL_HEX32(OFS_SENTINEL, ofs);
    if (context == CTX_ISR) {
      EXPECT_UTC(0, 0); // The refused sets changed nothing.
    }
  }
}

static void test_us_calls_succeed_with_interrupts_disabled(void) {
  run_a_task();
  UINT intsts;
  DI(intsts);
  SYSTIM_U now = s_sentinel;
  UW ofs = OFS_SENTINEL;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(77));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc_u(&now, &ofs));
  EI(intsts);
  TEST_ASSERT_EQUAL_HEX64(77, now);
}

void run_usec_clock_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_clocks_read_zero_after_boot);
  RUN_TEST(test_clocks_advance_10000_us_per_tick);
  RUN_TEST(test_tk_set_utc_u_sets_the_clock_to_the_microsecond);
  RUN_TEST(test_clock_counts_on_from_a_time_set_in_microseconds);
  RUN_TEST(test_ms_calls_read_whole_ms_of_a_time_set_in_microseconds);
  RUN_TEST(test_us_calls_read_a_time_set_in_ms);
  RUN_TEST(test_tk_set_utc_drops_part_of_ms_set_in_microseconds);
  RUN_TEST(test_tk_set_utc_u_refuses_negative_time_and_keeps_clock);
  RUN_TEST(test_clock_stops_at_int64_max_microseconds);
  RUN_TEST(test_clock_stops_at_int64_max_with_us_below_the_last_ms);
  RUN_TEST(test_tim_clock_stops_where_the_utc_clock_stops);
  RUN_TEST(test_reading_never_goes_back_while_the_clock_reaches_its_end);
  RUN_TEST(test_set_with_a_tick_pending_is_not_moved_by_that_tick);
  RUN_TEST(test_get_otm_u_ignores_set_utc_u);
  RUN_TEST(test_tk_set_tim_u_sets_the_clock_counted_from_1985);
  RUN_TEST(test_tk_set_tim_u_takes_times_up_to_the_end_of_the_clock);
  RUN_TEST(test_tk_set_tim_u_refuses_what_the_clock_cannot_hold);
  RUN_TEST(test_ofs_is_ns_since_the_last_tick_edge);
  RUN_TEST(test_edge_that_passes_after_the_read_shows_in_the_next_call);
  RUN_TEST(test_a_clock_call_reads_the_machine_time_once);
  RUN_TEST(test_a_clock_call_reads_again_only_when_the_high_word_changes);
  RUN_TEST(test_ofs_restarts_after_the_timer_interrupt);
  RUN_TEST(test_get_calls_take_a_null_ofs);
  RUN_TEST(test_null_ofs_keeps_the_microseconds_of_the_time);
  RUN_TEST(test_time_is_right_when_the_low_word_wraps_during_the_read);
  RUN_TEST(test_get_calls_refuse_null_tim_u_and_write_nothing);
  RUN_TEST(test_us_calls_refuse_isr_and_no_task_with_e_ctx);
  RUN_TEST(test_us_calls_succeed_with_interrupts_disabled);
}
