/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The physical timers on the real interrupts: when a handler is called, that it
// runs as an ISR, and that the time of the kernel goes on beside it. The suite
// runs on QEMU virt, whose RTC must follow the clock of mtime ("-rtc
// clock=vm"), and on the Raspberry Pi Pico 2 W (test/pico2w-kernel), where the
// application prepares TIMER1 (ptimer_board_init()).
//
// Every time is taken from mtime, which the physical timers do not use. The two
// clocks tick at different moments, so a time can seem short by a count or two.
//
// The completion trace of QEMU counts the interrupts of each case, so a case
// stops its timer at a known number of calls.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  MTIME_PER_US = TEST_MTIME_PER_MS / 1000,
  EARLY_US = 2,   // The difference of the two clocks.
  LATE_US = 500,  // How late an interrupt that nothing holds back may be.
  WAIT_MS = 1000, // The limit of a wait for calls that come.
  PERIOD_US = 2000,
};
_Static_assert(TK_SUPPORT_PTIMER == TRUE, "the board has physical timers");

// What the handlers note, by the index of the timer.
enum { NOTED_CALLS = 1000 };
static volatile UINT s_calls[TK_MAX_PTIMER];
static volatile UW s_called_at[TK_MAX_PTIMER][NOTED_CALLS];
static volatile BOOL s_interrupts_were_on;

static void noting_handler(void *exinf) {
  const UINT index = (UINT)exinf;
  const UINT call = s_calls[index];
  if (call < NOTED_CALLS) {
    s_called_at[index][call] = test_mtime();
  }
  if (test_irq_enabled()) {
    s_interrupts_were_on = TRUE;
  }
  s_calls[index] = call + 1;
}

static void define(UINT ptmrno, void (*handler)(void *)) {
  TEST_ASSERT_EQUAL(E_OK, DefinePhysicalTimerHandler(
                              ptmrno, &(T_DPTMR){.exinf = (void *)(ptmrno - 1),
                                                 .ptmratr = TA_HLNG,
                                                 .ptmrhdr = (FP)handler}));
}

// Takes back what the case before left, also when it failed half way.
static void begin(void) {
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    define(ptmrno, noting_handler);
    s_calls[ptmrno - 1] = 0;
  }
  s_interrupts_were_on = FALSE;
}

static UW counts_per_us(void) {
  T_RPTMR config = {0};
  TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerConfig(1, &config));
  TEST_ASSERT_EQUAL_UINT32(0, config.ptmrclk % 1000000);
  return config.ptmrclk / 1000000;
}

// Starts a timer whose period is period_us and returns the time before that.
static UW start(UINT ptmrno, UW period_us, UINT mode) {
  const UW limit = period_us * counts_per_us() - 1;
  const UW now = test_mtime();
  TEST_ASSERT_EQUAL(E_OK, StartPhysicalTimer(ptmrno, limit, mode));
  return now;
}

static void spin_us(UW us) {
  const UW from = test_mtime();
  while ((UW)(test_mtime() - from) < us * MTIME_PER_US) {
  }
}

// Waits without giving the CPU away, to go on at once after the call.
static void spin_until_calls(UINT index, UINT calls) {
  const UW from = test_mtime();
  while (s_calls[index] < calls) {
    TEST_ASSERT_LESS_THAN_UINT32_MESSAGE(WAIT_MS * TEST_MTIME_PER_MS,
                                         test_mtime() - from, "no call");
  }
}

static void check_time(UW from, UW at, UW expected_us) {
  const UW us = (at - from) / MTIME_PER_US;
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(expected_us - EARLY_US, us);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(expected_us + LATE_US, us);
}

static void a_one_shot_timer_calls_its_handler_once_after_its_period(void) {
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    const UW from = start(ptmrno, PERIOD_US, TA_ALM_PTMR);
    spin_us(4 * PERIOD_US);
    TEST_ASSERT_EQUAL_UINT(1, s_calls[ptmrno - 1]);
    check_time(from, s_called_at[ptmrno - 1][0], PERIOD_US);
    TEST_ASSERT_FALSE(s_interrupts_were_on);
    UW count = 1;
    TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerCount(ptmrno, &count));
    TEST_ASSERT_EQUAL_UINT32(0, count);
  }
}

static void a_cyclic_timer_keeps_its_phase_over_many_periods(void) {
  enum { ROUNDS = 25 };
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    const UW from = start(ptmrno, PERIOD_US, TA_CYC_PTMR);
    spin_until_calls(ptmrno - 1, ROUNDS);
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    TEST_ASSERT_EQUAL_UINT(ROUNDS, s_calls[ptmrno - 1]);
    for (UINT i = 0; i < ROUNDS; ++i) {
      check_time(from, s_called_at[ptmrno - 1][i], (i + 1) * PERIOD_US);
    }
  }
}

// Long enough to show a lateness that adds up by a microsecond a period, or a
// call that is lost or added only now and then.
static void a_cyclic_timer_calls_once_in_phase_in_each_of_1000_periods(void) {
  enum { ROUNDS = NOTED_CALLS };
  begin();
  const UW from = start(1, PERIOD_US, TA_CYC_PTMR);
  for (UINT calls = 1; calls <= ROUNDS; ++calls) {
    spin_until_calls(0, calls);
  }
  TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(1));
  TEST_ASSERT_EQUAL_UINT(ROUNDS, s_calls[0]);
  for (UINT i = 0; i < ROUNDS; ++i) {
    check_time(from, s_called_at[0][i], (i + 1) * PERIOD_US);
  }
}

// A period can be over before the kernel has set the timer. An alarm of the
// RP2350 that is set too late would not come for 71 minutes.
static void a_timer_with_a_very_short_period_is_not_lost(void) {
  enum { LONGEST_US = 40 };
  const UW per_us = counts_per_us();
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    for (UW us = 1; us <= LONGEST_US; ++us) {
      TEST_ASSERT_EQUAL(E_OK,
                        StartPhysicalTimer(ptmrno, us * per_us, TA_ALM_PTMR));
      spin_until_calls(ptmrno - 1, us);
      TEST_ASSERT_EQUAL_UINT(us, s_calls[ptmrno - 1]);
    }
  }
}

static void a_stopped_timer_keeps_its_count_and_calls_no_handler(void) {
  const UW per_us = counts_per_us();
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    start(ptmrno, PERIOD_US, TA_CYC_PTMR);
    spin_us(PERIOD_US / 2);
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    UW count = 0, later = 0;
    TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerCount(ptmrno, &count));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32((PERIOD_US / 2 - EARLY_US) * per_us,
                                        count);
    TEST_ASSERT_LESS_THAN_UINT32((PERIOD_US / 2 + LATE_US) * per_us, count);
    spin_us(3 * PERIOD_US);
    TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerCount(ptmrno, &later));
    TEST_ASSERT_EQUAL_UINT32(count, later);
    TEST_ASSERT_EQUAL_UINT(0, s_calls[ptmrno - 1]);
  }
}

static void a_stop_drops_the_request_that_waits_for_interrupts(void) {
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    start(ptmrno, PERIOD_US, TA_CYC_PTMR);
    UINT intsts;
    DI(intsts);
    spin_us(PERIOD_US + PERIOD_US / 2);
    const ER ercd = StopPhysicalTimer(ptmrno);
    EI(intsts);
    TEST_ASSERT_EQUAL(E_OK, ercd);
    spin_us(2 * PERIOD_US);
    TEST_ASSERT_EQUAL_UINT(0, s_calls[ptmrno - 1]);
  }
}

static void a_handler_held_back_for_periods_is_called_once_and_in_phase(void) {
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    const UW from = start(ptmrno, PERIOD_US, TA_CYC_PTMR);
    UINT intsts;
    DI(intsts);
    spin_us(3 * PERIOD_US + PERIOD_US / 2);
    EI(intsts);
    spin_until_calls(ptmrno - 1, 2);
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    TEST_ASSERT_EQUAL_UINT(2, s_calls[ptmrno - 1]);
    check_time(from, s_called_at[ptmrno - 1][0], 3 * PERIOD_US + PERIOD_US / 2);
    check_time(from, s_called_at[ptmrno - 1][1], 4 * PERIOD_US);
  }
}

static void slow_once_handler(void *exinf) {
  noting_handler(exinf);
  if (s_calls[(UINT)exinf] == 1) {
    spin_us(2 * PERIOD_US + PERIOD_US / 2);
  }
}

static void a_handler_longer_than_the_period_is_called_again_in_phase(void) {
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    define(ptmrno, slow_once_handler);
    const UW from = start(ptmrno, PERIOD_US, TA_CYC_PTMR);
    spin_until_calls(ptmrno - 1, 3);
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    TEST_ASSERT_EQUAL_UINT(3, s_calls[ptmrno - 1]);
    check_time(from, s_called_at[ptmrno - 1][0], PERIOD_US);
    check_time(from, s_called_at[ptmrno - 1][1], 3 * PERIOD_US + PERIOD_US / 2);
    check_time(from, s_called_at[ptmrno - 1][2], 4 * PERIOD_US);
  }
}

static ID s_task;
static volatile ER s_wakeup_result;
static void waking_handler(void *exinf) {
  noting_handler(exinf);
  s_wakeup_result = tk_wup_tsk(s_task);
}

// All tasks wait, and the call comes long before the end of the tick.
static void a_handler_wakes_a_task_at_once(void) {
  begin();
  s_task = tk_get_tid();
  s_wakeup_result = E_SYS;
  define(1, waking_handler);
  tk_dly_tsk(1); // Returns right after a tick.
  const UW from = start(1, PERIOD_US, TA_ALM_PTMR);
  const ER ercd = tk_slp_tsk(WAIT_MS);
  const UW woken_at = test_mtime();
  TEST_ASSERT_EQUAL(E_OK, ercd);
  TEST_ASSERT_EQUAL(E_OK, s_wakeup_result);
  check_time(from, woken_at, PERIOD_US);
}

static void the_count_follows_the_time(void) {
  const UW per_us = counts_per_us();
  for (UINT ptmrno = 1; ptmrno <= TK_MAX_PTIMER; ++ptmrno) {
    begin();
    const UW before_start = test_mtime();
    TEST_ASSERT_EQUAL(E_OK,
                      StartPhysicalTimer(ptmrno, 0xffffffff, TA_ALM_PTMR));
    const UW after_start = test_mtime();
    for (UINT i = 0; i < 5; ++i) {
      spin_us(PERIOD_US);
      UW count = 0;
      const UW before_read = test_mtime();
      TEST_ASSERT_EQUAL(E_OK, GetPhysicalTimerCount(ptmrno, &count));
      const UW after_read = test_mtime();
      TEST_ASSERT_GREATER_OR_EQUAL_UINT32(
          (before_read - after_start) / MTIME_PER_US - EARLY_US,
          count / per_us);
      TEST_ASSERT_LESS_OR_EQUAL_UINT32(
          (after_read - before_start) / MTIME_PER_US + EARLY_US,
          count / per_us);
    }
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
  }
}

enum { REFUSED_CALLS = 5 };
static volatile ER s_results[REFUSED_CALLS];
static void calling_handler(void *exinf) {
  noting_handler(exinf);
  UW count;
  T_RPTMR config;
  s_results[0] = StartPhysicalTimer(1, 1, TA_ALM_PTMR);
  s_results[1] = StopPhysicalTimer(1);
  s_results[2] = GetPhysicalTimerCount(1, &count);
  s_results[3] = DefinePhysicalTimerHandler(1, NULL);
  s_results[4] = GetPhysicalTimerConfig(1, &config);
}

static void every_call_is_refused_in_a_handler(void) {
  begin();
  for (UINT i = 0; i < REFUSED_CALLS; ++i) {
    s_results[i] = E_SYS;
  }
  define(1, calling_handler);
  start(1, PERIOD_US, TA_ALM_PTMR);
  spin_until_calls(0, 1);
  for (UINT i = 0; i < REFUSED_CALLS; ++i) {
    TEST_ASSERT_EQUAL(E_CTX, s_results[i]);
  }
}

// How long a wait of the kernel takes and how far its clock goes meanwhile.
static void measure_kernel_time(UW *waited_us, UW *clock_ms) {
  enum { DELAY_MS = 100 };
  SYSTIM before, after;
  tk_dly_tsk(1); // Start right after a tick.
  const UW from = test_mtime();
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm(&before));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm(&after));
  *waited_us = (test_mtime() - from) / MTIME_PER_US;
  *clock_ms = after.lo - before.lo;
}

static void the_kernel_time_and_waits_go_on_beside_a_timer(void) {
  enum { CALLS = 200, SHORT_PERIOD_US = 1000 };
  begin();
  UW waited_alone, clock_alone, waited, clock;
  measure_kernel_time(&waited_alone, &clock_alone);
  start(1, SHORT_PERIOD_US, TA_CYC_PTMR);
  measure_kernel_time(&waited, &clock);
  TEST_ASSERT_LESS_THAN_UINT(CALLS, s_calls[0]);
  spin_until_calls(0, CALLS);
  TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(1));
  TEST_ASSERT_EQUAL_UINT(CALLS, s_calls[0]);
  TEST_ASSERT_EQUAL_UINT32(clock_alone, clock);
  TEST_ASSERT_UINT32_WITHIN(LATE_US, waited_alone, waited);
}

#if TK_MAX_PTIMER > 1
static void timers_that_run_together_keep_their_phases(void) {
  enum { TOGETHER_US = 42000 };
  static const UW periods[] = {2000, 3000, 5000, 14000};
  _Static_assert(TK_MAX_PTIMER <= sizeof(periods) / sizeof(periods[0]),
                 "each timer needs a period");
  UW from[TK_MAX_PTIMER];
  begin();
  for (UINT i = 0; i < TK_MAX_PTIMER; ++i) {
    from[i] = start(i + 1, periods[i], TA_CYC_PTMR);
  }
  spin_us(TOGETHER_US + LATE_US);
  for (UINT i = 0; i < TK_MAX_PTIMER; ++i) {
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(i + 1));
  }
  for (UINT i = 0; i < TK_MAX_PTIMER; ++i) {
    TEST_ASSERT_EQUAL_UINT(TOGETHER_US / periods[i], s_calls[i]);
    for (UINT call = 0; call < s_calls[i]; ++call) {
      check_time(from[i], s_called_at[i][call], (call + 1) * periods[i]);
    }
  }
}
#endif

static const test_case_t s_cases[] = {
    CASE(a_one_shot_timer_calls_its_handler_once_after_its_period),
    CASE(a_cyclic_timer_keeps_its_phase_over_many_periods),
    CASE(a_cyclic_timer_calls_once_in_phase_in_each_of_1000_periods),
    CASE(a_timer_with_a_very_short_period_is_not_lost),
    CASE(a_stopped_timer_keeps_its_count_and_calls_no_handler),
    CASE(a_stop_drops_the_request_that_waits_for_interrupts),
    CASE(a_handler_held_back_for_periods_is_called_once_and_in_phase),
    CASE(a_handler_longer_than_the_period_is_called_again_in_phase),
    CASE(a_handler_wakes_a_task_at_once),
    CASE(the_count_follows_the_time),
    CASE(every_call_is_refused_in_a_handler),
    CASE(the_kernel_time_and_waits_go_on_beside_a_timer),
#if TK_MAX_PTIMER > 1
    CASE(timers_that_run_together_keep_their_phases),
#endif
};

#ifdef TEST_BOARD_HOOKS
// Not TEST_SUITE_MAIN(): mtime stands still until the board is ready, and the
// runner measures its limits on it.
extern void ptimer_board_init(void);
void usermain(INT stacd) {
  enum { LIMIT_MS = 5000 };
  (void)stacd;
  ptimer_board_init();
  test_start_runner("ptimer", s_cases, sizeof(s_cases) / sizeof(s_cases[0]),
                    LIMIT_MS);
}
#else
TEST_SUITE_MAIN("ptimer", s_cases, 5000)
#endif
