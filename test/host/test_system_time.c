/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_set_utc() and tk_get_utc(): a millisecond clock that the kernel timer
// advances by 10 ms per tick. It reads 0 each time the timer starts, counts the
// ticks whose interrupt is still pending when it is read, and a set value
// counts from the moment of the set. Setting it changes no wait and no timer
// register.
//
// tk_get_otm(): the operating time, the same tick count read from 0 at the
// start of the timer, which no set of the UTC clock moves.
//
// tk_get_tim(): the UTC clock counted from 1985-01-01 00:00:00 instead of
// 1970-01-01 00:00:00, so 473385600000 ms less. Before 1985 it is negative.
//
// tk_set_tim(): sets that clock from a time counted the same way. It takes no
// time before 1985, and none that the end of the UTC range leaves out.
//
// Values are written as (high word, low word). Time passes only where a test
// moves host_mtime: host_tick() adds one tick and runs the handler, and a plain
// host_mtime assignment leaves the interrupt pending, as a late one is. After
// boot the next tick edge is HOST_TICK.
//
// The access log of the fake machine holds 256 entries and every read of the
// machine timer is one, so tick() starts each tick with an empty log.

#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "timer.h"

enum { HIGH_WORD_MAX = 0x7fffffff };

#define LOW_WORD_MAX 0xffffffffu

static const SYSTIM s_sentinel = {.hi = 0x55555555, .lo = 0xaaaaaaaau};

// The task the calls come from.
static void run_a_task(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static void tick(UINT ticks) {
  for (UINT i = 0; i < ticks; ++i) {
    host_log_count = 0;
    host_tick(1);
  }
}

static void set_utc(W hi, UW lo) {
  const SYSTIM time = {.hi = hi, .lo = lo};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc(&time));
}

static void set_tim(W hi, UW lo) {
  const SYSTIM time = {.hi = hi, .lo = lo};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_tim(&time));
}

// Unity's own line number would be this helper's, so the caller's goes in.
static void check_utc(UNITY_LINE_TYPE line, W hi, UW lo) {
  SYSTIM now = s_sentinel;
  UNITY_TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc(&now), line, "tk_get_utc()");
  UNITY_TEST_ASSERT_EQUAL_HEX32((UW)hi, (UW)now.hi, line, "high word");
  UNITY_TEST_ASSERT_EQUAL_HEX32(lo, now.lo, line, "low word");
}
#define EXPECT_UTC(hi, lo) check_utc(__LINE__, (hi), (lo))

static void check_otm(UNITY_LINE_TYPE line, W hi, UW lo) {
  SYSTIM now = s_sentinel;
  UNITY_TEST_ASSERT_EQUAL_INT(E_OK, tk_get_otm(&now), line, "tk_get_otm()");
  UNITY_TEST_ASSERT_EQUAL_HEX32((UW)hi, (UW)now.hi, line, "high word");
  UNITY_TEST_ASSERT_EQUAL_HEX32(lo, now.lo, line, "low word");
}
#define EXPECT_OTM(hi, lo) check_otm(__LINE__, (hi), (lo))

static void check_tim(UNITY_LINE_TYPE line, W hi, UW lo) {
  SYSTIM now = s_sentinel;
  UNITY_TEST_ASSERT_EQUAL_INT(E_OK, tk_get_tim(&now), line, "tk_get_tim()");
  UNITY_TEST_ASSERT_EQUAL_HEX32((UW)hi, (UW)now.hi, line, "high word");
  UNITY_TEST_ASSERT_EQUAL_HEX32(lo, now.lo, line, "low word");
}
#define EXPECT_TIM(hi, lo) check_tim(__LINE__, (hi), (lo))

static void test_utc_clock_reads_zero_after_boot(void) {
  run_a_task();
  EXPECT_UTC(0, 0);
}

// The clock counts from the start of the timer, not from the machine time, and
// forgets earlier sets and ticks. Each case starts the timer again on a machine
// that has run for a different time, with the clock dirty, so a clock that is
// reset only at the first boot (or follows the machine time) fails.
static void test_utc_clock_resets_on_timer_restart_whatever_machine_time(void) {
  const UD machine_times[] = {0,
                              1,
                              HOST_TICK - 1,
                              0xffffffffu,
                              ((UD)1 << 32) - HOST_TICK,
                              ((UD)5 << 32) | 0x01234567u,
                              (UD)1 << 40};
  for (UINT i = 0; i < HOST_COUNT(machine_times); ++i) {
    host_reset();
    run_a_task();
    tick(1); // The set is not at tick 0, so a stale set tick shows too.
    set_utc(7, 123456);
    tick(3);
    EXPECT_UTC(7, 123486);

    host_mtime = machine_times[i];
    host_log_count = 0;
    tkmc_init_timer();
    tkmc_start_timer();
    EXPECT_UTC(0, 0);
    tick(1);
    EXPECT_UTC(0, 10);
  }
}

// The operating time starts at 0 with the timer, whatever the machine time and
// whatever it read before, and moves 10 ms at each tick edge, in steps.
static void
test_tk_get_otm_counts_ten_milliseconds_per_tick_from_timer_start(void) {
  const UD machine_times[] = {0, HOST_TICK - 1, ((UD)1 << 32) - HOST_TICK,
                              (UD)1 << 40};
  for (UINT i = 0; i < HOST_COUNT(machine_times); ++i) {
    host_reset();
    run_a_task();
    EXPECT_OTM(0, 0);
    tick(3);
    EXPECT_OTM(0, 30);

    host_mtime = machine_times[i];
    host_log_count = 0;
    tkmc_init_timer();
    tkmc_start_timer();
    EXPECT_OTM(0, 0);
    for (UINT n = 1; n <= 100; ++n) {
      host_log_count = 0;
      host_mtime += HOST_TICK - 1; // Just short of the next edge.
      EXPECT_OTM(0, 10 * (n - 1));
      host_mtime += 1;
      tkmc_timer_handler();
      EXPECT_OTM(0, 10 * n);
    }
  }
}

// The operating time is not the system time: a set of the UTC clock, forward
// or back, in the middle of a tick, moves neither its value nor its edges.
static void test_tk_get_otm_ignores_tk_set_utc(void) {
  run_a_task();
  tick(2);
  host_mtime += HOST_TICK / 2;
  host_log_count = 0;
  set_utc(5, 0);
  EXPECT_OTM(0, 20);
  tick(1);
  EXPECT_OTM(0, 30);
  set_utc(0, 0);
  EXPECT_OTM(0, 30);
  set_utc(HIGH_WORD_MAX, LOW_WORD_MAX);
  tick(2);
  EXPECT_OTM(0, 50);
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);
}

// Ticks whose interrupt has not run are counted, once, as tk_get_utc() counts
// them, and a late interrupt counts every tick it missed.
static void test_tk_get_otm_counts_pending_and_missed_ticks_once(void) {
  run_a_task();
  host_mtime = 3 * HOST_TICK + 7;
  host_log_count = 0;
  EXPECT_OTM(0, 30);
  EXPECT_OTM(0, 30);
  tkmc_timer_handler();
  EXPECT_OTM(0, 30);

  host_mtime += 4 * HOST_TICK;
  host_log_count = 0;
  tkmc_timer_handler();
  EXPECT_OTM(0, 70);
}

// The same moments in the two representations. The TRON values come from the
// calendar (days from 1970-01-01 to 1985-01-01, and 2026-12-16 from each
// origin), not from the kernel's arithmetic, so a wrong origin shows. A moment
// before 1985 is negative, and its high word is too.
typedef struct {
  SYSTIM utc;
  SYSTIM tron;
} moment_t;

static const moment_t s_moments[] = {
    // The clock at the start of the kernel.
    {{0x0, 0x00000000u}, {-111, 0xc804fc00u}},
    {{0x0, 0xffffffffu}, {-110, 0xc804fbffu}},
    // The last millisecond of 1984, the first of 1985 and the second one.
    {{0x6e, 0x37fb03ffu}, {-1, 0xffffffffu}},
    {{0x6e, 0x37fb0400u}, {0x0, 0x00000000u}},
    {{0x6e, 0x37fb0401u}, {0x0, 0x00000001u}},
    // The low word of the UTC value is below the one of the origin: a borrow.
    {{0x6f, 0x00000000u}, {0x0, 0xc804fc00u}},
    // 2026-12-16 00:00:00.
    {{0x1a2, 0x7c261400u}, {0x134, 0x442b1000u}},
    {{0x12345678, 0x9abcdef0u}, {0x1234560a, 0x62c1daf0u}},
    // The end of the UTC range.
    {{HIGH_WORD_MAX, LOW_WORD_MAX}, {0x7fffff91, 0xc804fbffu}},
};

static void test_tk_get_tim_reads_utc_clock_counted_from_1985(void) {
  run_a_task();
  for (UINT i = 0; i < HOST_COUNT(s_moments); ++i) {
    host_log_count = 0;
    set_utc(s_moments[i].utc.hi, s_moments[i].utc.lo);
    EXPECT_TIM(s_moments[i].tron.hi, s_moments[i].tron.lo);
    EXPECT_UTC(s_moments[i].utc.hi, s_moments[i].utc.lo);
  }
}

// The clock starts at 1970, so until the application sets it the TRON time is
// the 15 years before 1985, below zero.
static void test_tk_get_tim_reads_negative_time_after_boot(void) {
  run_a_task();
  EXPECT_TIM(-111, 0xc804fc00u);
  tick(2);
  EXPECT_TIM(-111, 0xc804fc14u);
}

// A tick adds 10 ms to a time below zero and to one above it, and the clock
// goes through zero.
static void test_tk_get_tim_goes_from_negative_to_positive_at_1985(void) {
  run_a_task();
  set_utc(0x6e, 0x37fb03f1u); // 15 ms before 1985.
  EXPECT_TIM(-1, 0xfffffff1u);
  tick(1);
  EXPECT_TIM(-1, 0xfffffffbu);
  tick(1);
  EXPECT_TIM(0, 5);
}

// The read counts the ticks that the interrupt has not counted yet, as
// tk_get_utc() does, and takes none of them off the handler.
static void test_tk_get_tim_counts_ticks_whose_interrupt_is_pending(void) {
  run_a_task();
  set_utc(0x6e, 0x37fb0400u); // 1985-01-01 00:00:00.
  host_mtime = 3 * HOST_TICK + 7;
  host_log_count = 0;
  EXPECT_TIM(0, 30);
  EXPECT_TIM(0, 30);
  EXPECT_UTC(0x6e, 0x37fb0400u + 30);

  tkmc_timer_handler();
  EXPECT_TIM(0, 30);
  tick(1);
  EXPECT_TIM(0, 40);
}

// The clock stops at the end of the UTC range, 473385600000 ms short of the
// largest value that the representation can hold.
static void test_tk_get_tim_stops_with_the_clock_at_end_of_range(void) {
  run_a_task();
  set_utc(HIGH_WORD_MAX, LOW_WORD_MAX - 10);
  tick(1);
  EXPECT_TIM(0x7fffff91, 0xc804fbffu);
  tick(2);
  EXPECT_TIM(0x7fffff91, 0xc804fbffu);
}

// The moments of the table from 1985 on, set in TRON time and read in both.
// The ones before 1985 cannot be set that way, see the refusals below.
static void test_tk_set_tim_sets_utc_clock_counted_from_1985(void) {
  run_a_task();
  for (UINT i = 0; i < HOST_COUNT(s_moments); ++i) {
    if (s_moments[i].tron.hi < 0) {
      continue;
    }
    host_log_count = 0;
    set_tim(s_moments[i].tron.hi, s_moments[i].tron.lo);
    EXPECT_UTC(s_moments[i].utc.hi, s_moments[i].utc.lo);
    EXPECT_TIM(s_moments[i].tron.hi, s_moments[i].tron.lo);
  }
}

// Edges that passed before the set are not part of the new time, and each edge
// after it adds 10 ms, once, as after tk_set_utc().
static void test_tk_set_tim_counts_from_the_moment_of_the_set(void) {
  run_a_task();
  host_mtime = 2 * HOST_TICK + 3000; // Edges 1 and 2 are pending.
  set_tim(0, 50000);
  EXPECT_TIM(0, 50000);
  EXPECT_UTC(0x6e, 0x37fb0400u + 50000);

  host_mtime += HOST_TICK; // One edge after the set.
  host_log_count = 0;
  EXPECT_TIM(0, 50010);
  tkmc_timer_handler(); // Counting the edges now must not add them again.
  EXPECT_TIM(0, 50010);
  tick(1);
  EXPECT_TIM(0, 50020);
  EXPECT_UTC(0x6e, 0x37fb0400u + 50020);
}

// A time before 1985 has a negative high word and is refused, though the clock
// can hold it: tk_set_utc() sets the years from 1970 to 1985. The refusal
// leaves the clock alone, so it is checked with a clock that is not zero and
// has ticked since the set.
static void test_tk_set_tim_refuses_negative_high_word_and_keeps_clock(void) {
  const SYSTIM refused[] = {{-1, 0},
                            {-1, LOW_WORD_MAX},
                            {-111, 0xc804fc00u}, // 1970-01-01 00:00:00.
                            {-2147483647 - 1, 0},
                            {-2147483647 - 1, 7}};
  run_a_task();
  set_utc(3, 1000);
  tick(2);
  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_tim(&refused[i]));
    EXPECT_UTC(3, 1020);
  }
  tick(1);
  EXPECT_UTC(3, 1030);
}

// The clock ends at 2^63 - 1 ms of UTC time, which is 473385600000 ms less as a
// TRON time. A time past it is refused, instead of wrapping to a negative
// time or stopping short, and the last one the clock can hold is accepted.
static void
test_tk_set_tim_refuses_time_past_end_of_utc_range_and_keeps_clock(void) {
  const SYSTIM refused[] = {{0x7fffff91, 0xc804fc00u},
                            {0x7fffff91, LOW_WORD_MAX},
                            {0x7fffff92, 0},
                            {HIGH_WORD_MAX, 0},
                            {HIGH_WORD_MAX, LOW_WORD_MAX}};
  run_a_task();
  set_utc(3, 1000);
  tick(2);
  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_tim(&refused[i]));
    EXPECT_UTC(3, 1020);
  }
  tick(1);
  EXPECT_UTC(3, 1030);

  set_tim(0x7fffff91, 0xc804fbffu);
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);
}

// Time between two tick edges is not visible: the clock moves in steps.
static void
test_tk_get_utc_returns_same_value_for_repeated_reads_within_tick(void) {
  run_a_task();
  set_utc(2, 5000);
  for (UINT i = 0; i < 10; ++i) {
    host_log_count = 0;
    host_mtime += HOST_TICK / 10 - 1;
    EXPECT_UTC(2, 5000);
    EXPECT_UTC(2, 5000);
  }
}

static void test_utc_clock_advances_ten_milliseconds_per_tick(void) {
  static const UW starts[] = {0, 1000};
  for (UINT row = 0; row < HOST_COUNT(starts); ++row) {
    host_reset();
    run_a_task();
    TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
    set_utc(0, starts[row]);
    for (UINT i = 1; i <= 100; ++i) {
      tick(1);
      EXPECT_UTC(0, starts[row] + 10 * i);
    }
  }
}

// An interrupt that comes late counts every tick it missed, once.
static void
test_utc_clock_advances_by_every_tick_late_timer_interrupt_missed(void) {
  run_a_task();
  set_utc(0, 1000);
  host_mtime = 7 * HOST_TICK + 5000;
  host_log_count = 0;
  tkmc_timer_handler();
  EXPECT_UTC(0, 1070);

  host_mtime += 3 * HOST_TICK;
  host_log_count = 0;
  tkmc_timer_handler();
  EXPECT_UTC(0, 1100);
}

static void test_tk_set_utc_keeps_millisecond_remainder(void) {
  run_a_task();
  set_utc(0, 10005);
  EXPECT_UTC(0, 10005);
  tick(1);
  EXPECT_UTC(0, 10015);
  tick(1);
  EXPECT_UTC(0, 10025);
}

static void test_tk_set_utc_moves_clock_forward_and_backward(void) {
  run_a_task();
  set_utc(1, 0);
  tick(1);
  EXPECT_UTC(1, 10);

  set_utc(0, 500);
  EXPECT_UTC(0, 500);
  tick(1);
  EXPECT_UTC(0, 510);

  set_utc(9, 9);
  EXPECT_UTC(9, 9);
  tick(1);
  EXPECT_UTC(9, 19);
}

static void test_tk_set_utc_round_trips_ends_of_utc_range(void) {
  static const SYSTIM values[] = {
      {0, 0},
      {0, 1},
      {0, LOW_WORD_MAX},
      {1, 0},
      {0x12345678, 0x9abcdef0u},
      {HIGH_WORD_MAX, 0},
      {HIGH_WORD_MAX - 1, LOW_WORD_MAX},
      {HIGH_WORD_MAX, LOW_WORD_MAX},
  };
  run_a_task();
  for (UINT i = 0; i < HOST_COUNT(values); ++i) {
    host_log_count = 0;
    set_utc(values[i].hi, values[i].lo);
    EXPECT_UTC(values[i].hi, values[i].lo);
  }
}

static void test_utc_clock_carries_low_word_into_high_word_on_tick(void) {
  run_a_task();
  set_utc(0, LOW_WORD_MAX - 5);
  tick(1);
  EXPECT_UTC(1, 4);

  set_utc(0, LOW_WORD_MAX - 9); // Lands exactly on the boundary.
  tick(1);
  EXPECT_UTC(1, 0);

  set_utc(0x12345678, LOW_WORD_MAX);
  tick(1);
  EXPECT_UTC(0x12345679, 9);
}

// The value is signed in its high word and must not be negative; the refusal
// leaves the clock alone, so it is checked with a clock that is not zero and
// has ticked since the set.
static void test_tk_set_utc_refuses_negative_high_word_and_keeps_clock(void) {
  const SYSTIM refused[] = {
      {-1, 0}, {-1, LOW_WORD_MAX}, {-2147483647 - 1, 0}, {-2147483647 - 1, 7}};
  run_a_task();
  set_utc(3, 1000);
  tick(2);
  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    TEST_ASSERT_EQUAL_INT(E_PAR, tk_set_utc(&refused[i]));
    EXPECT_UTC(3, 1020);
  }
  tick(1);
  EXPECT_UTC(3, 1030);
}

// 2^63 - 1 ms is the end of the range. Past it the clock stays at the end,
// whether the ticks come one by one, late in one interrupt, or are only
// pending.
static void test_utc_clock_saturates_at_maximum_and_stays(void) {
  run_a_task();
  set_utc(HIGH_WORD_MAX, LOW_WORD_MAX - 10);
  tick(1); // Reaches the maximum exactly.
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);
  tick(1);
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);

  set_utc(HIGH_WORD_MAX, LOW_WORD_MAX - 5);
  tick(1); // Would pass the maximum by 5.
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);
  tick(3);
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);

  set_utc(HIGH_WORD_MAX, LOW_WORD_MAX - 20);
  host_mtime += 5 * HOST_TICK + 5000; // Five ticks pending.
  host_log_count = 0;
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);
  tkmc_timer_handler(); // And one late interrupt for all of them.
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);
}

static void test_tk_set_utc_after_saturation_restarts_clock(void) {
  run_a_task();
  set_utc(HIGH_WORD_MAX, LOW_WORD_MAX);
  tick(2);
  EXPECT_UTC(HIGH_WORD_MAX, LOW_WORD_MAX);

  set_utc(3, 3);
  EXPECT_UTC(3, 3);
  tick(1);
  EXPECT_UTC(3, 13);
}

// An interrupt that has not run yet has not been counted by the handler, but
// the time has passed: a reader sees it.
static void test_tk_get_utc_counts_ticks_whose_interrupt_is_pending(void) {
  run_a_task();
  set_utc(0, 1000);
  host_mtime = 3 * HOST_TICK + 7; // Edges 1, 2 and 3 are behind, unhandled.
  host_log_count = 0;
  EXPECT_UTC(0, 1030);
  EXPECT_UTC(0, 1030);

  tkmc_timer_handler(); // Counting them now must not add them a second time.
  EXPECT_UTC(0, 1030);
  tick(1);
  EXPECT_UTC(0, 1040);
}

// Edges that passed before a set are not part of the new value, whether the
// handler runs before or after the next edge: only the edges after the set add
// to it, and each is added once.
static void test_tk_set_utc_drops_ticks_pending_before_set(void) {
  for (UINT later = 0; later < 4; ++later) {
    host_reset();
    run_a_task();
    host_mtime = 2 * HOST_TICK + 3000; // Edges 1 and 2 are pending.
    set_utc(0, 50000);
    EXPECT_UTC(0, 50000);

    host_mtime += later * HOST_TICK; // Edges after the set.
    host_log_count = 0;
    EXPECT_UTC(0, 50000 + 10 * later);
    tkmc_timer_handler();
    EXPECT_UTC(0, 50000 + 10 * later);
    tick(1);
    EXPECT_UTC(0, 50000 + 10 * (later + 1));
  }
}

// A read does not take the pending tick away from the handler: the waiter due
// at that tick is released by the interrupt, and the clock never goes back.
static void test_tk_get_utc_leaves_waiter_due_at_pending_tick_to_handler(void) {
  ID waiter = host_sleep_for(2);
  host_run_idle_task();
  set_utc(0, 1000);
  host_mtime = 2 * HOST_TICK; // The waiter's second tick is pending.
  host_log_count = 0;

  host_snapshot_t before;
  host_take_snapshot(&before);
  SYSTIM first = s_sentinel, second = s_sentinel;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc(&first));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_utc(&second));
  host_assert_unchanged(&before, "tk_get_utc() with a wait due");
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(waiter)->tskstat);
  TEST_ASSERT_EQUAL_UINT(2, host_tcb(waiter)->delay_ticks);
  TEST_ASSERT_EQUAL_UINT32(0, first.hi);
  TEST_ASSERT_EQUAL_UINT32(1020, first.lo);
  TEST_ASSERT_EQUAL_UINT32(first.hi, second.hi);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(first.lo, second.lo);

  tkmc_timer_handler();
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(waiter)->tskstat);
  TEST_ASSERT_EQUAL(E_TMOUT, host_tcb(waiter)->wupcause);
  host_check_kernel_queues();
  EXPECT_UTC(0, 1020);
}

// The machine timer is two words. If the low word wraps between the reads, the
// reader reads again (as the timer code does), or it would see a time that is a
// whole 2^32 counts behind or ahead.
static void
test_tk_get_utc_retries_machine_time_read_that_carries_into_high_word(void) {
  run_a_task();
  host_mtime = ((UD)1 << 32) - HOST_TICK;
  tkmc_init_timer();
  tkmc_start_timer(); // The next edge is exactly 2^32.
  host_mtime = ((UD)1 << 32) - 16;
  host_mtime_advance_after_low_read = 0x30; // 2^32 + 0x20 after the low read.
  host_log_count = 0;
  EXPECT_UTC(0, 10);
}

// One interrupt that ends two waits and leaves a third counts all its ticks,
// not one per wait it ended.
static void
test_utc_clock_advances_by_all_ticks_when_handler_releases_several_waits(void) {
  ID first = host_sleep_for(2);
  ID second = host_sleep_for(3);
  ID third = host_sleep_for(6);
  host_run_idle_task();
  set_utc(0, 1000);

  host_mtime = 4 * HOST_TICK;
  host_log_count = 0;
  tkmc_timer_handler();
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(first)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(second)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(third)->tskstat);
  TEST_ASSERT_EQUAL_UINT(2, host_tcb(third)->delay_ticks);
  EXPECT_UTC(0, 1040);
  host_check_kernel_queues();
}

// A set in the middle of a tick moves only the clock: the next edge, and the
// 10 ms it adds, come when they were due, and a wait due at that edge ends
// there.
static void test_tk_set_utc_in_middle_of_tick_keeps_tick_edge(void) {
  ID waiter = host_sleep_for(2);
  host_run_idle_task();
  tick(1);
  TEST_ASSERT_EQUAL_UINT(1, host_tcb(waiter)->delay_ticks);

  host_mtime += 5000; // Half way through the second tick.
  host_log_count = 0;
  set_utc(0, 777);
  EXPECT_UTC(0, 777);
  host_mtime = 2 * HOST_TICK - 1;
  EXPECT_UTC(0, 777);
  host_mtime =
      2 * HOST_TICK; // The original edge, not one a tick after the set.
  EXPECT_UTC(0, 787);

  tkmc_timer_handler();
  EXPECT_UTC(0, 787);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(waiter)->tskstat);
  TEST_ASSERT_EQUAL(E_TMOUT, host_tcb(waiter)->wupcause);
  host_check_kernel_queues();
}

// The compare register is the handler's, and it takes the ticks that are
// pending as they are: a set or a read in between would move or consume them.
static void test_time_calls_write_no_timer_compare_register(void) {
  run_a_task();
  host_mtime = 2 * HOST_TICK + 5; // Two ticks pending.
  host_log_count = 0;
  set_utc(0, 5);
  EXPECT_UTC(0, 5);
  set_tim(1, 1);
  EXPECT_TIM(1, 1);
  set_utc(4, 4);
  EXPECT_UTC(4, 4);
  EXPECT_TIM(-107, 0xc804fc04u);
  EXPECT_OTM(0, 20);
  TEST_ASSERT_EQUAL_UINT(0, host_write_count(HOST_MTIMECMP_LOW));
  TEST_ASSERT_EQUAL_UINT(0, host_write_count(HOST_MTIMECMP_HIGH));
  TEST_ASSERT_EQUAL_UINT(0, host_write_count(HOST_MSIP));

  host_log_count = 0;
  tkmc_timer_handler();
  TEST_ASSERT_EQUAL_UINT64(3 * HOST_TICK,
                           (host_last_write(HOST_MTIMECMP_HIGH) << 32) |
                               host_last_write(HOST_MTIMECMP_LOW));
  EXPECT_UTC(4, 4);
}

// The calls and the contexts they are made in. A context is the task state
// (a running task, an interrupt handler, no current task at all) and the
// interrupt flag the caller has. A call is checked as: its result; that the
// output buffer, the clock, the kernel's tables and queues and the interrupt
// flag are as the call's result says.

typedef enum {
  API_SET,
  API_GET,
  API_OTM,
  API_GET_TIM,
  API_SET_TIM,
  API_COUNT
} api_t;
typedef enum {
  INPUT_NULL,
  INPUT_NEGATIVE,
  INPUT_PAST_RANGE,
  INPUT_VALID
} input_t;
typedef enum { CTX_TASK, CTX_ISR, CTX_NO_TASK, CTX_ISR_NO_TASK } context_t;

static const char *const s_api_name[API_COUNT] = {
    "tk_set_utc", "tk_get_utc", "tk_get_otm", "tk_get_tim", "tk_set_tim"};
static const char *const s_input_name[] = {
    "NULL", "negative", "past the end of the clock", "valid"};
static const char *const s_context_name[] = {
    "a task", "an ISR", "no current task", "an ISR with no current task"};

// What the clock was set to, what it holds at the call (two ticks counted and
// one pending since the set, so a refused call that moved the tick of the set
// loses them), and a value that is far from it, so that a set that took effect
// cannot be mistaken for a tick or for the old value.
static const SYSTIM s_base = {.hi = 3, .lo = 1000};
static const SYSTIM s_base_now = {.hi = 3, .lo = 1030};
static const SYSTIM s_base_now_tim = {.hi = -108, .lo = 0xc8050006u};
static const SYSTIM s_otm_now = {.hi = 0, .lo = 30};
static const SYSTIM s_far = {.hi = 0x12345678, .lo = 0x9abcdef0u};
static const SYSTIM s_far_utc = {.hi = 0x123456e6, .lo = 0xd2b7e2f0u};
static const SYSTIM s_negative = {.hi = -5, .lo = 77};
static const SYSTIM s_past_range = {.hi = 0x7fffff91, .lo = 0xc804fc00u};

static void check_call(api_t api, input_t input, context_t context, BOOL mie,
                       ER expected) {
  char label[128];
  snprintf(label, sizeof(label), "%s(%s) from %s, interrupts %s",
           s_api_name[api], s_input_name[input], s_context_name[context],
           mie ? "on" : "off");

  host_reset();
  ID self = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(self);
  set_utc(s_base.hi, s_base.lo);
  tick(2);
  host_mtime += HOST_TICK;

  const BOOL sets = api == API_SET || api == API_SET_TIM;
  const SYSTIM request = input == INPUT_NEGATIVE     ? s_negative
                         : input == INPUT_PAST_RANGE ? s_past_range
                                                     : s_far;
  SYSTIM output = s_sentinel;
  SYSTIM *buffer = !sets ? &output : NULL;
  const SYSTIM *value = sets ? &request : NULL;
  if (input == INPUT_NULL) {
    buffer = NULL;
    value = NULL;
  }

  const host_context_t entered =
      host_enter(context == CTX_ISR || context == CTX_ISR_NO_TASK, !mie);
  if (context == CTX_NO_TASK || context == CTX_ISR_NO_TASK) {
    current = NULL;
    next = NULL;
  }
  host_log_count = 0;
  host_snapshot_t before;
  host_take_snapshot(&before);

  ER ercd = api == API_SET       ? tk_set_utc(value)
            : api == API_SET_TIM ? tk_set_tim(value)
            : api == API_GET     ? tk_get_utc(buffer)
            : api == API_GET_TIM ? tk_get_tim(buffer)
                                 : tk_get_otm(buffer);
  BOOL interrupts_on = host_interrupts_enabled();

  host_assert_unchanged(&before, label);
  host_leave(entered);
  host_set_current(self);

  TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
  TEST_ASSERT_EQUAL_INT_MESSAGE(mie, interrupts_on, label);
  TEST_ASSERT_EQUAL_INT_MESSAGE(TRUE, host_interrupts_enabled(), label);
  if (!sets && ercd == E_OK) {
    const SYSTIM *read = api == API_GET       ? &s_base_now
                         : api == API_GET_TIM ? &s_base_now_tim
                                              : &s_otm_now;
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(read->hi, output.hi, label);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(read->lo, output.lo, label);
  } else {
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_sentinel.hi, output.hi, label);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_sentinel.lo, output.lo, label);
  }
  const SYSTIM *now = &s_base_now;
  if (ercd == E_OK && api == API_SET) {
    now = &s_far;
  } else if (ercd == E_OK && api == API_SET_TIM) {
    now = &s_far_utc;
  }
  SYSTIM clock = s_sentinel;
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_get_utc(&clock), label);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(now->hi, clock.hi, label);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(now->lo, clock.lo, label);
  SYSTIM operating = s_sentinel;
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_get_otm(&operating), label);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_otm_now.hi, operating.hi, label);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_otm_now.lo, operating.lo, label);
  host_check_kernel_queues();
}

static void check_each_context(api_t api, input_t input, ER expected) {
  for (context_t context = CTX_TASK; context <= CTX_ISR_NO_TASK; ++context) {
    for (UINT mie = 0; mie < 2; ++mie) {
      check_call(api, input, context, mie, expected);
    }
  }
}

// The pointer comes first: a null pointer is E_PAR even where nothing else
// could be done, an ISR and the time before the first task included.
static void
test_time_calls_refuse_null_pointer_with_e_par_in_every_context(void) {
  check_each_context(API_SET, INPUT_NULL, E_PAR);
  check_each_context(API_GET, INPUT_NULL, E_PAR);
  check_each_context(API_OTM, INPUT_NULL, E_PAR);
  check_each_context(API_GET_TIM, INPUT_NULL, E_PAR);
  check_each_context(API_SET_TIM, INPUT_NULL, E_PAR);
}

static void
test_utc_calls_refuse_negative_high_word_with_e_par_in_every_context(void) {
  check_each_context(API_SET, INPUT_NEGATIVE, E_PAR);
}

// The value is checked before the context, like the sign: a time that the
// clock cannot hold is E_PAR even in an ISR.
static void
test_tk_set_tim_refuses_invalid_time_with_e_par_in_every_context(void) {
  check_each_context(API_SET_TIM, INPUT_NEGATIVE, E_PAR);
  check_each_context(API_SET_TIM, INPUT_PAST_RANGE, E_PAR);
}

// Only a task takes part: in an ISR or without a current task the call is
// refused and nothing changes, the buffer included.
static void test_time_calls_refuse_isr_or_no_task_with_e_ctx(void) {
  for (api_t api = API_SET; api < API_COUNT; ++api) {
    for (context_t context = CTX_ISR; context <= CTX_ISR_NO_TASK; ++context) {
      for (UINT mie = 0; mie < 2; ++mie) {
        check_call(api, INPUT_VALID, context, mie, E_CTX);
      }
    }
  }
}

// Interrupts off is no reason to refuse a task, and the call leaves them as
// it found them.
static void test_time_calls_succeed_from_task_with_interrupts_on_or_off(void) {
  for (api_t api = API_SET; api < API_COUNT; ++api) {
    for (UINT mie = 0; mie < 2; ++mie) {
      check_call(api, INPUT_VALID, CTX_TASK, mie, E_OK);
    }
  }
}

// A wait counts ticks, not time of day. The wait of each call that can time
// out ends at the same tick, with the same cause, whatever happens to the
// clock in between, and a set changes no wait on its own.
typedef enum {
  WAIT_SLP,
  WAIT_DLY,
  WAIT_SEM,
  WAIT_FLG,
  WAIT_MBX,
  WAIT_COUNT
} wait_t;
typedef enum { UTC_UNCHANGED, UTC_FORWARD, UTC_BACKWARD, UTC_COUNT } change_t;

static const char *const s_wait_name[] = {
    "tk_slp_tsk", "tk_dly_tsk", "tk_wai_sem", "tk_wai_flg", "tk_rcv_mbx"};
static const char *const s_change_name[] = {"unchanged", "forward", "backward"};

// 30 ms is 3 ticks, plus the one the first tick comes at any time.
enum { WAIT_MS = 30, WAIT_TICKS = 4 };

static void check_wait_ends_as_if_utc_did_not_change(wait_t wait,
                                                     change_t change) {
  char label[64];
  snprintf(label, sizeof(label), "%s, UTC %s", s_wait_name[wait],
           s_change_name[change]);

  host_reset();
  ID waiter = host_make_task(HOST_HIGH_PRIORITY);
  ID other = host_make_task(HOST_LOW_PRIORITY);
  const host_objects_t obj = host_make_objects();
  host_set_current(other);
  set_utc(1, 0); // Room to move in both directions.

  host_set_current(waiter);
  UINT pattern = 0;
  T_MSG *message = NULL;
  switch (wait) {
  case WAIT_SLP:
    HOST_EXPECT_WAIT(tk_slp_tsk(WAIT_MS));
    break;
  case WAIT_DLY:
    HOST_EXPECT_WAIT(tk_dly_tsk(WAIT_MS));
    break;
  case WAIT_SEM:
    HOST_EXPECT_WAIT(tk_wai_sem(obj.semid, 1, WAIT_MS));
    break;
  case WAIT_FLG:
    HOST_EXPECT_WAIT(tk_wai_flg(obj.flgid, 0x1, TWF_ANDW, &pattern, WAIT_MS));
    break;
  default:
    HOST_EXPECT_WAIT(tk_rcv_mbx(obj.mbxid, &message, WAIT_MS));
    break;
  }
  host_set_current(other);

  tick(1);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(waiter)->tskstat, label);
  host_log_count = 0;
  host_snapshot_t before;
  host_take_snapshot(&before);
  W hi = 1;
  UW lo = 10;
  if (change == UTC_FORWARD) {
    hi = 2;
    lo = 0;
  } else if (change == UTC_BACKWARD) {
    hi = 0;
    lo = 500;
  }
  if (change != UTC_UNCHANGED) {
    set_utc(hi, lo);
    host_assert_unchanged(&before, label);
  }

  for (UINT passed = 2; passed <= WAIT_TICKS; ++passed) {
    tick(1);
    lo += 10;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(passed < WAIT_TICKS ? TTS_WAI : TTS_RDY,
                                   host_tcb(waiter)->tskstat, label);
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_TMOUT, host_tcb(waiter)->wupcause, label);
  host_check_kernel_queues();
  EXPECT_UTC(hi, lo);
}

static void test_relative_waits_end_at_same_tick_whatever_utc_is_set(void) {
  for (wait_t wait = WAIT_SLP; wait < WAIT_COUNT; ++wait) {
    for (change_t change = UTC_UNCHANGED; change < UTC_COUNT; ++change) {
      check_wait_ends_as_if_utc_did_not_change(wait, change);
    }
  }
}

void run_system_time_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_utc_clock_reads_zero_after_boot);
  RUN_TEST(test_utc_clock_resets_on_timer_restart_whatever_machine_time);
  RUN_TEST(test_tk_get_otm_counts_ten_milliseconds_per_tick_from_timer_start);
  RUN_TEST(test_tk_get_otm_ignores_tk_set_utc);
  RUN_TEST(test_tk_get_otm_counts_pending_and_missed_ticks_once);
  RUN_TEST(test_tk_get_tim_reads_utc_clock_counted_from_1985);
  RUN_TEST(test_tk_get_tim_reads_negative_time_after_boot);
  RUN_TEST(test_tk_get_tim_goes_from_negative_to_positive_at_1985);
  RUN_TEST(test_tk_get_tim_counts_ticks_whose_interrupt_is_pending);
  RUN_TEST(test_tk_get_tim_stops_with_the_clock_at_end_of_range);
  RUN_TEST(test_tk_set_tim_sets_utc_clock_counted_from_1985);
  RUN_TEST(test_tk_set_tim_counts_from_the_moment_of_the_set);
  RUN_TEST(test_tk_set_tim_refuses_negative_high_word_and_keeps_clock);
  RUN_TEST(test_tk_set_tim_refuses_time_past_end_of_utc_range_and_keeps_clock);
  RUN_TEST(test_tk_get_utc_returns_same_value_for_repeated_reads_within_tick);
  RUN_TEST(test_utc_clock_advances_ten_milliseconds_per_tick);
  RUN_TEST(test_utc_clock_advances_by_every_tick_late_timer_interrupt_missed);
  RUN_TEST(test_tk_set_utc_keeps_millisecond_remainder);
  RUN_TEST(test_tk_set_utc_moves_clock_forward_and_backward);
  RUN_TEST(test_tk_set_utc_round_trips_ends_of_utc_range);
  RUN_TEST(test_utc_clock_carries_low_word_into_high_word_on_tick);
  RUN_TEST(test_tk_set_utc_refuses_negative_high_word_and_keeps_clock);
  RUN_TEST(test_utc_clock_saturates_at_maximum_and_stays);
  RUN_TEST(test_tk_set_utc_after_saturation_restarts_clock);
  RUN_TEST(test_tk_get_utc_counts_ticks_whose_interrupt_is_pending);
  RUN_TEST(test_tk_set_utc_drops_ticks_pending_before_set);
  RUN_TEST(test_tk_get_utc_leaves_waiter_due_at_pending_tick_to_handler);
  RUN_TEST(
      test_tk_get_utc_retries_machine_time_read_that_carries_into_high_word);
  RUN_TEST(
      test_utc_clock_advances_by_all_ticks_when_handler_releases_several_waits);
  RUN_TEST(test_tk_set_utc_in_middle_of_tick_keeps_tick_edge);
  RUN_TEST(test_time_calls_write_no_timer_compare_register);
  RUN_TEST(test_time_calls_refuse_null_pointer_with_e_par_in_every_context);
  RUN_TEST(
      test_utc_calls_refuse_negative_high_word_with_e_par_in_every_context);
  RUN_TEST(test_tk_set_tim_refuses_invalid_time_with_e_par_in_every_context);
  RUN_TEST(test_time_calls_refuse_isr_or_no_task_with_e_ctx);
  RUN_TEST(test_time_calls_succeed_from_task_with_interrupts_on_or_off);
  RUN_TEST(test_relative_waits_end_at_same_tick_whatever_utc_is_set);
}
