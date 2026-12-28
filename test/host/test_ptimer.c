/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The physical timers (kernel/ptimer.c). host-tests runs this file on the
// goldfish RTC and host-xh3irq-tests on TIMER1 of the RP2350. The models follow
// what QEMU does and what the datasheet says; no test here shows that the
// hardware does.

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
enum { TIMERS = 1, CLOCK_HZ = 1000000000, FIRST_INTNO = 11 };
#else
enum { TIMERS = 4, CLOCK_HZ = 1000000, FIRST_INTNO = 4 };
#endif
_Static_assert(TK_SUPPORT_PTIMER == TRUE, "the board has physical timers");
_Static_assert(TK_MAX_PTIMER == TIMERS, "the default is every timer");

static const UW MAX_LIMIT = 0xffffffff;
static const UD LOW_WORD_PERIOD = (UD)1 << 32;
static const UW UNWRITTEN = 0xdeadbeef;
enum { LIMIT = 99, PERIOD = LIMIT + 1 };

static UINT s_calls[TIMERS + 1]; // By the timer number in exinf.
static BOOL s_called_outside_isr;
static UINT s_other_calls;

static void *number(UINT ptmrno) { return (void *)(size_t)ptmrno; }

static void counting_handler(void *exinf) {
  const UINT ptmrno = (UINT)(size_t)exinf;
  TEST_ASSERT_LESS_OR_EQUAL_UINT(TIMERS, ptmrno);
  s_calls[ptmrno] += 1;
  if (!tkmc_in_isr()) {
    s_called_outside_isr = TRUE;
  }
}

static void other_handler(void *exinf) {
  (void)exinf;
  s_other_calls += 1;
}

static void define(UINT ptmrno, void (*handler)(void *)) {
  TEST_ASSERT_EQUAL(E_OK, DefinePhysicalTimerHandler(
                              ptmrno, &(T_DPTMR){.exinf = number(ptmrno),
                                                 .ptmratr = TA_HLNG,
                                                 .ptmrhdr = (FP)handler}));
}

static void begin(void) {
  host_reset();
  for (UINT i = 0; i <= TIMERS; ++i) {
    s_calls[i] = 0;
  }
  s_called_outside_isr = FALSE;
  s_other_calls = 0;
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    define(ptmrno, counting_handler);
  }
}

static void start(UINT ptmrno, UW limit, UINT mode) {
  TEST_ASSERT_EQUAL(E_OK, StartPhysicalTimer(ptmrno, limit, mode));
}

static UW count_of(UINT ptmrno) {
  UW count = UNWRITTEN;
  TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerCount(ptmrno, &count));
  return count;
}

// Takes the external interrupt as often as the hart would, up to a limit: a
// request that is not cleared would keep it there forever.
static UINT take_interrupts(void) {
  enum { MANY = 10 };
  UINT traps = 0;
  host_log_count = 0; // The accesses are not looked at.
  while (host_controller_raises() && traps < MANY) {
    // start.S runs the handler with interrupts off and one level deeper.
    const host_context_t context = host_enter(TRUE, TRUE);
    host_external_interrupt();
    host_leave(context);
    ++traps;
  }
  TEST_ASSERT_LESS_THAN_UINT_MESSAGE(MANY, traps, "a request stays up");
  return traps;
}

static void advance(UD counts) {
  host_ptimer_advance(counts);
  take_interrupts();
}

static void
test_get_config_reports_the_clock_the_highest_count_and_the_handler(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    T_RPTMR config = {.ptmrclk = 1, .maxcount = 1, .defhdr = FALSE};
    TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerConfig(ptmrno, &config));
    TEST_ASSERT_EQUAL_UINT32(CLOCK_HZ, config.ptmrclk);
    TEST_ASSERT_EQUAL_HEX32(MAX_LIMIT, config.maxcount);
    TEST_ASSERT_EQUAL(TRUE, config.defhdr);
  }
}

// One call in a table of refused ones, whose timer number is the row's.
typedef ER (*timer_call)(UINT ptmrno);
static ER start_once(UINT n) { return StartPhysicalTimer(n, 1, TA_ALM_PTMR); }
static ER stop(UINT n) { return StopPhysicalTimer(n); }
static UW s_count;
static ER get_count(UINT n) { return GetPhysicalTimerCount(n, &s_count); }
static ER define_other(UINT n) {
  return DefinePhysicalTimerHandler(
      n, &(T_DPTMR){.ptmratr = TA_HLNG, .ptmrhdr = (FP)other_handler});
}
static ER undefine(UINT n) { return DefinePhysicalTimerHandler(n, NULL); }
static T_RPTMR s_config;
static ER get_config(UINT n) { return GetPhysicalTimerConfig(n, &s_config); }

static const timer_call s_calls_with_number[] = {
    start_once, stop, get_count, define_other, undefine, get_config};

static ER start_with_limit_0(UINT n) {
  return StartPhysicalTimer(n, 0, TA_CYC_PTMR);
}
static ER start_with_mode_2(UINT n) { return StartPhysicalTimer(n, 1, 2); }
static ER get_count_to_null(UINT n) { return GetPhysicalTimerCount(n, NULL); }
static ER get_config_to_null(UINT n) { return GetPhysicalTimerConfig(n, NULL); }
static ER define_null_handler(UINT n) {
  return DefinePhysicalTimerHandler(
      n, &(T_DPTMR){.ptmratr = TA_HLNG, .ptmrhdr = NULL});
}
static ER define_null_handler_with_ds_name(UINT n) {
  return DefinePhysicalTimerHandler(
      n, &(T_DPTMR){.ptmratr = TA_HLNG | TA_DSNAME, .ptmrhdr = NULL});
}
static ER define_with_ds_name(UINT n) {
  return DefinePhysicalTimerHandler(
      n,
      &(T_DPTMR){.ptmratr = TA_HLNG | TA_DSNAME, .ptmrhdr = (FP)other_handler});
}

// Runs timer 1 half way, makes the call, and checks that it is refused, writes
// nothing and leaves the timer and its handler as they were.
static void check_refused(timer_call call, UINT ptmrno, ER expected, BOOL isr) {
  begin();
  start(1, LIMIT, TA_CYC_PTMR);
  advance(PERIOD / 2);
  s_count = UNWRITTEN;
  s_config = (T_RPTMR){.ptmrclk = UNWRITTEN, .maxcount = UNWRITTEN};
  host_snapshot_t before;
  host_take_snapshot(&before);
  const host_context_t context = host_enter(isr, isr);
  const ER ercd = call(ptmrno);
  host_leave(context);
  TEST_ASSERT_EQUAL(expected, ercd);
  host_assert_unchanged(&before, "a refused call");
  TEST_ASSERT_EQUAL_HEX32(UNWRITTEN, s_count);
  TEST_ASSERT_EQUAL_HEX32(UNWRITTEN, s_config.ptmrclk);
  TEST_ASSERT_EQUAL_HEX32(UNWRITTEN, s_config.maxcount);
  TEST_ASSERT_EQUAL_UINT32(PERIOD / 2, count_of(1));
  advance(PERIOD / 2);
  TEST_ASSERT_EQUAL_UINT(1, s_calls[1]);
  TEST_ASSERT_EQUAL_UINT(0, s_other_calls);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

// The arguments are checked before the context, so these are refused in the
// same way in a handler.
static void test_a_number_that_no_timer_has_is_refused_with_e_par(void) {
  static const UINT numbers[] = {0, TIMERS + 1, 0xffffffff};
  for (UINT i = 0; i < HOST_COUNT(s_calls_with_number); ++i) {
    for (UINT j = 0; j < HOST_COUNT(numbers); ++j) {
      check_refused(s_calls_with_number[i], numbers[j], E_PAR, FALSE);
      check_refused(s_calls_with_number[i], numbers[j], E_PAR, TRUE);
    }
  }
}

static void test_a_bad_parameter_is_refused_and_changes_nothing(void) {
  static const struct {
    timer_call call;
    ER expected;
  } rows[] = {
      {start_with_limit_0, E_PAR},
      {start_with_mode_2, E_PAR},
      {get_count_to_null, E_PAR},
      {get_config_to_null, E_PAR},
      {define_null_handler, E_PAR},
      {define_with_ds_name, E_RSATR},
      {define_null_handler_with_ds_name, E_RSATR},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    check_refused(rows[i].call, 1, rows[i].expected, FALSE);
    check_refused(rows[i].call, 1, rows[i].expected, TRUE);
  }
}

static void test_every_call_from_a_handler_is_refused_with_e_ctx(void) {
  for (UINT i = 0; i < HOST_COUNT(s_calls_with_number); ++i) {
    check_refused(s_calls_with_number[i], 1, E_CTX, TRUE);
  }
}

// StartPhysicalTimer() defines an interrupt handler, which tk_def_int() refuses
// there. The other calls do not depend on it.
static void test_only_start_is_refused_with_interrupts_disabled(void) {
  for (UINT i = 0; i < HOST_COUNT(s_calls_with_number); ++i) {
    begin();
    start(1, LIMIT, TA_CYC_PTMR);
    advance(10);
    const host_context_t context = host_enter(FALSE, TRUE);
    const ER ercd = s_calls_with_number[i](1);
    TEST_ASSERT_FALSE(host_interrupts_enabled());
    host_leave(context);
    TEST_ASSERT_EQUAL(s_calls_with_number[i] == start_once ? E_CTX : E_OK,
                      ercd);
    TEST_ASSERT_EQUAL_UINT32(10, count_of(1));
  }
}

static void test_the_count_of_a_timer_that_never_started_is_0(void) {
  // Runs first in this file, so no timer has been started in the program.
  host_ptimer_time = 12345;
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
  }
}

static const UW s_limits[] = {1,          2,          LIMIT,     0x7fffffff,
                              0x80000000, 0xfffffffe, 0xffffffff};
// The counter at the start: the last ones make the low word go round in the
// period, and the high word matter.
static const UD s_start_times[] = {0, 1000, 0xffffffff, 0xffffffff - 50,
                                   0x1fffffffeull};

static void test_a_one_shot_timer_counts_to_its_limit_and_calls_once(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    for (UINT i = 0; i < HOST_COUNT(s_limits); ++i) {
      for (UINT j = 0; j < HOST_COUNT(s_start_times); ++j) {
        const UW limit = s_limits[i];
        begin();
        host_ptimer_time = s_start_times[j];
        start(ptmrno, limit, TA_ALM_PTMR);
        TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
        advance(1);
        TEST_ASSERT_EQUAL_UINT32(1, count_of(ptmrno));
        advance(limit - 1);
        TEST_ASSERT_EQUAL_HEX32(limit, count_of(ptmrno));
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_calls[ptmrno], "at the limit");
        advance(1);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_calls[ptmrno], "after the limit");
        TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
        advance(3 * LOW_WORD_PERIOD);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_calls[ptmrno], "later");
        TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
        TEST_ASSERT_FALSE(s_called_outside_isr);
        TEST_ASSERT_TRUE(host_interrupts_enabled());
      }
    }
  }
}

static void test_a_cyclic_timer_starts_again_and_adds_up_no_lateness(void) {
  enum { ROUNDS = 5 };
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    for (UINT i = 0; i < HOST_COUNT(s_limits); ++i) {
      for (UINT j = 0; j < HOST_COUNT(s_start_times); ++j) {
        const UD period = (UD)s_limits[i] + 1;
        begin();
        host_ptimer_time = s_start_times[j];
        start(ptmrno, s_limits[i], TA_CYC_PTMR);
        for (UINT round = 1; round <= ROUNDS; ++round) {
          // The time of this check is at the end of the period, and every
          // interrupt but the first is due one count later.
          advance(period - 1);
          TEST_ASSERT_EQUAL_UINT_MESSAGE(round - 1, s_calls[ptmrno], "early");
          TEST_ASSERT_EQUAL_HEX32(s_limits[i], count_of(ptmrno));
          // Served as late as the period allows.
          host_ptimer_advance(period - 1);
          TEST_ASSERT_TRUE(host_controller_raises());
          take_interrupts();
          TEST_ASSERT_EQUAL_UINT_MESSAGE(round, s_calls[ptmrno], "calls");
          TEST_ASSERT_EQUAL_HEX32(s_limits[i] - 1, count_of(ptmrno));
          advance(2); // To the start of the period after the next.
          TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
          s_calls[ptmrno] = round;
        }
      }
    }
  }
}

static void
test_a_cyclic_timer_that_missed_periods_calls_once_and_keeps_its_phase(void) {
  static const UD missed[] = {1, 2, 3, 1000, 1234567, 0x300000001ull};
  static const UW limits[] = {1, 2, LIMIT, 0x7fffffff};
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    for (UINT i = 0; i < HOST_COUNT(limits); ++i) {
      for (UINT j = 0; j < HOST_COUNT(missed); ++j) {
        const UD period = (UD)limits[i] + 1;
        begin();
        start(ptmrno, limits[i], TA_CYC_PTMR);
        host_ptimer_advance(period * (missed[j] + 1) + 1);
        // Not served yet: the count is that of the period that runs now.
        TEST_ASSERT_EQUAL_UINT32(1, count_of(ptmrno));
        TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
        TEST_ASSERT_EQUAL_UINT(1, s_calls[ptmrno]);
        TEST_ASSERT_EQUAL_UINT32(1, count_of(ptmrno));
        advance(period - 2);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_calls[ptmrno], "early");
        advance(1);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(2, s_calls[ptmrno], "in phase");
      }
    }
  }
}

static void
test_a_one_shot_timer_past_its_limit_counts_0_before_its_interrupt(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    begin();
    start(ptmrno, LIMIT, TA_ALM_PTMR);
    host_ptimer_advance(PERIOD + 7);
    TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
    take_interrupts();
    TEST_ASSERT_EQUAL_UINT(1, s_calls[ptmrno]);
  }
}

static void test_stop_keeps_the_count_and_no_handler_is_called_after_it(void) {
  // The counts at which the timer is stopped, and the count that is left.
  static const struct {
    UINT mode;
    UW at;
    UW kept;
  } rows[] = {
      {TA_ALM_PTMR, 0, 0},          {TA_ALM_PTMR, 40, 40},
      {TA_ALM_PTMR, LIMIT, LIMIT},  {TA_ALM_PTMR, PERIOD, 0},
      {TA_ALM_PTMR, PERIOD + 5, 0}, {TA_CYC_PTMR, 40, 40},
      {TA_CYC_PTMR, LIMIT, LIMIT},  {TA_CYC_PTMR, PERIOD, 0},
      {TA_CYC_PTMR, PERIOD + 5, 5}, {TA_CYC_PTMR, 3 * PERIOD + 6, 6},
  };
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
      begin();
      start(ptmrno, LIMIT, rows[i].mode);
      host_ptimer_advance(rows[i].at); // A request that is up is not served.
      TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
      TEST_ASSERT_EQUAL_UINT32(rows[i].kept, count_of(ptmrno));
      for (UINT again = 0; again < 2; ++again) {
        advance(2 * PERIOD);
        TEST_ASSERT_EQUAL_UINT(0, s_calls[ptmrno]);
        TEST_ASSERT_EQUAL_UINT32(rows[i].kept, count_of(ptmrno));
        TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
      }
    }
  }
}

static void test_a_timer_stopped_in_its_period_asks_for_no_interrupt(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    begin();
    start(ptmrno, LIMIT, TA_CYC_PTMR);
    host_ptimer_advance(LIMIT);
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    host_ptimer_advance(LOW_WORD_PERIOD);
    TEST_ASSERT_FALSE(host_controller_raises());
  }
}

static void
test_a_restart_counts_from_0_and_drops_the_request_that_is_up(void) {
  static const UW served_late[] = {0, 40, PERIOD, 3 * PERIOD + 6};
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    for (UINT i = 0; i < HOST_COUNT(served_late); ++i) {
      for (UINT mode = TA_ALM_PTMR; mode <= TA_CYC_PTMR; ++mode) {
        begin();
        start(ptmrno, LIMIT, mode);
        host_ptimer_advance(served_late[i]);
        start(ptmrno, 2 * LIMIT, TA_ALM_PTMR);
#ifndef TKM_BOARD_PLIC_BASE_ADDRESS
        // A PLIC keeps the request, and the interrupt then calls nothing.
        TEST_ASSERT_FALSE(host_controller_raises());
#endif
        TEST_ASSERT_EQUAL_UINT32(0, count_of(ptmrno));
        advance(2 * LIMIT);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_calls[ptmrno], "early");
        advance(1);
        TEST_ASSERT_EQUAL_UINT(1, s_calls[ptmrno]);
      }
    }
  }
}

static void test_a_handler_can_be_replaced_and_taken_away_while_counting(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    begin();
    start(ptmrno, LIMIT, TA_CYC_PTMR);
    // TA_ASM handlers are called as functions of exinf, too.
    TEST_ASSERT_EQUAL(E_OK,
                      DefinePhysicalTimerHandler(
                          ptmrno, &(T_DPTMR){.exinf = number(0),
                                             .ptmratr = TA_ASM,
                                             .ptmrhdr = (FP)counting_handler}));
    advance(PERIOD);
    TEST_ASSERT_EQUAL_UINT(1, s_calls[0]);
    TEST_ASSERT_EQUAL_UINT(0, s_calls[ptmrno]);

    TEST_ASSERT_EQUAL(E_OK, DefinePhysicalTimerHandler(ptmrno, NULL));
    advance(PERIOD + 3);
    TEST_ASSERT_EQUAL_UINT(1, s_calls[0]);
    TEST_ASSERT_EQUAL_UINT32(3, count_of(ptmrno));

    define(ptmrno, counting_handler);
    advance(PERIOD - 3);
    TEST_ASSERT_EQUAL_UINT(1, s_calls[0]);
    TEST_ASSERT_EQUAL_UINT(1, s_calls[ptmrno]);
  }
}

static void test_start_enables_the_interrupt_of_its_timer_only(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    begin();
    start(ptmrno, LIMIT, TA_ALM_PTMR);
    for (UINT intno = 1; intno < 32; ++intno) {
      const BOOL its_own = intno == FIRST_INTNO + ptmrno - 1;
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
      TEST_ASSERT_EQUAL(its_own, host_plic_is_enabled(intno));
#else
      TEST_ASSERT_EQUAL(its_own, host_xh3irq_is_enabled(intno));
      TEST_ASSERT_EQUAL_UINT(its_own ? 1 : 0, host_xh3irq_priority(intno));
#endif
    }
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
    TEST_ASSERT_EQUAL_UINT(1, in_w(host_plic_priority_port(FIRST_INTNO)));
#endif
  }
}

// The timer goes on while the kernel sets it, so its time can pass before the
// alarm is set. An RP2350 alarm that is set too late fires 2^32 counts later,
// so a timer whose time has passed and that asks for nothing is lost.
static void
test_a_timer_asks_for_its_interrupt_however_long_setting_it_takes(void) {
  // Every combination of a short period, how far the time goes in one step, and
  // after how many accesses it does: a count can be longer than an access.
  enum { STEPS = 40, ACCESSES = 8, LIMITS = 60 };
  for (UINT i = 0; i < TIMERS * STEPS * ACCESSES; ++i) {
    const UINT ptmrno = i % TIMERS + 1;
    const UD step = i / TIMERS % STEPS + 1;
    for (UW limit = 1; limit <= LIMITS; ++limit) {
      begin();
      host_ptimer_time = LOW_WORD_PERIOD - 100;
      host_ptimer_step = step;
      host_ptimer_accesses_per_step = i / TIMERS / STEPS + 1;
      start(ptmrno, limit, TA_CYC_PTMR);
      for (UINT round = 1; round <= 3; ++round) {
        host_ptimer_advance(limit + 1);
        TEST_ASSERT_TRUE_MESSAGE(host_controller_raises(), "lost");
        const host_context_t context = host_enter(TRUE, TRUE);
        host_external_interrupt();
        host_leave(context);
        TEST_ASSERT_EQUAL_UINT(round, s_calls[ptmrno]);
        host_log_count = 0;
      }
      TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
      host_log_count = 0;
      host_ptimer_advance(LOW_WORD_PERIOD);
      while (host_controller_raises()) {
        take_interrupts();
      }
      TEST_ASSERT_EQUAL_UINT_MESSAGE(3, s_calls[ptmrno], "after the stop");
    }
  }
}

#ifndef TKM_BOARD_PLIC_BASE_ADDRESS
static void test_the_four_timers_do_not_disturb_one_another(void) {
  static const UW limits[] = {0, 99, 149, 249, 699};
  enum { END = 21000 }; // A common multiple of the four periods, twice.
  begin();
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    start(ptmrno, limits[ptmrno], TA_CYC_PTMR);
  }
  for (UINT t = 1; t <= END; ++t) {
    advance(1);
    for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
      const UW period = limits[ptmrno] + 1;
      TEST_ASSERT_EQUAL_UINT(t / period, s_calls[ptmrno]);
      TEST_ASSERT_EQUAL_UINT32(t % period, count_of(ptmrno));
    }
  }
  // A timer that is stopped or started again while the others ask for their
  // interrupts takes nothing from them.
  for (UINT chosen = 1; chosen <= TIMERS; ++chosen) {
    for (UINT restart = 0; restart < 2; ++restart) {
      begin();
      for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
        start(ptmrno, LIMIT, TA_CYC_PTMR);
      }
      host_ptimer_advance(PERIOD);
      if (restart != 0) {
        start(chosen, LIMIT, TA_CYC_PTMR);
      } else {
        TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(chosen));
      }
      take_interrupts();
      advance(PERIOD);
      for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
        TEST_ASSERT_EQUAL_UINT(ptmrno != chosen ? 2 : restart, s_calls[ptmrno]);
      }
    }
  }
}

// The kernel requests the interrupt by software when the time of an alarm has
// passed. All timers share the register for that.
static void test_a_request_by_software_survives_calls_for_other_timers(void) {
  enum { FORCED = 2, LONG_STEP = 20 };
  for (UINT other = 1; other <= TIMERS; ++other) {
    if (other == FORCED) {
      continue;
    }
    for (UINT other_forced = 0; other_forced < 2; ++other_forced) {
      begin();
      host_ptimer_step = LONG_STEP;
      start(FORCED, 1, TA_ALM_PTMR);
      host_ptimer_step = other_forced != 0 ? LONG_STEP : 0;
      start(other, 1, TA_ALM_PTMR);
      host_ptimer_step = 0;
      if (other_forced == 0) {
        TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(other));
      }
      take_interrupts();
      TEST_ASSERT_EQUAL_UINT(1, s_calls[FORCED]);
      TEST_ASSERT_EQUAL_UINT(other_forced, s_calls[other]);
    }
  }
}

// With the longest period the alarm is equal to the counter when it is set, and
// may fire at once.
static void
test_an_alarm_that_fires_when_it_is_set_does_not_end_the_period(void) {
  for (UINT mode = TA_ALM_PTMR; mode <= TA_CYC_PTMR; ++mode) {
    begin();
    host_ptimer_time = 1000;
    host_timer1_fires_on_equal_write = TRUE;
    start(1, MAX_LIMIT, mode);
    for (UINT i = 0; i < 3 && host_controller_raises(); ++i) {
      const host_context_t context = host_enter(TRUE, TRUE);
      host_external_interrupt();
      host_leave(context);
    }
    TEST_ASSERT_EQUAL_UINT(0, s_calls[1]);
    host_ptimer_advance(1);
    take_interrupts();
    TEST_ASSERT_EQUAL_UINT32(1, count_of(1));
    TEST_ASSERT_EQUAL_UINT(0, s_calls[1]);
    host_ptimer_advance(MAX_LIMIT);
    TEST_ASSERT_TRUE(host_controller_raises());
    host_timer1_fires_on_equal_write = FALSE;
    take_interrupts();
    TEST_ASSERT_EQUAL_UINT(1, s_calls[1]);
  }
}
#endif

void run_ptimer_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_the_count_of_a_timer_that_never_started_is_0);
  RUN_TEST(test_get_config_reports_the_clock_the_highest_count_and_the_handler);
  RUN_TEST(test_a_number_that_no_timer_has_is_refused_with_e_par);
  RUN_TEST(test_a_bad_parameter_is_refused_and_changes_nothing);
  RUN_TEST(test_every_call_from_a_handler_is_refused_with_e_ctx);
  RUN_TEST(test_only_start_is_refused_with_interrupts_disabled);
  RUN_TEST(test_a_one_shot_timer_counts_to_its_limit_and_calls_once);
  RUN_TEST(test_a_cyclic_timer_starts_again_and_adds_up_no_lateness);
  RUN_TEST(
      test_a_cyclic_timer_that_missed_periods_calls_once_and_keeps_its_phase);
  RUN_TEST(test_a_one_shot_timer_past_its_limit_counts_0_before_its_interrupt);
  RUN_TEST(test_stop_keeps_the_count_and_no_handler_is_called_after_it);
  RUN_TEST(test_a_timer_stopped_in_its_period_asks_for_no_interrupt);
  RUN_TEST(test_a_restart_counts_from_0_and_drops_the_request_that_is_up);
  RUN_TEST(test_a_handler_can_be_replaced_and_taken_away_while_counting);
  RUN_TEST(test_start_enables_the_interrupt_of_its_timer_only);
  RUN_TEST(test_a_timer_asks_for_its_interrupt_however_long_setting_it_takes);
#ifndef TKM_BOARD_PLIC_BASE_ADDRESS
  RUN_TEST(test_the_four_timers_do_not_disturb_one_another);
  RUN_TEST(test_a_request_by_software_survives_calls_for_other_timers);
  RUN_TEST(test_an_alarm_that_fires_when_it_is_set_does_not_end_the_period);
#endif
}
