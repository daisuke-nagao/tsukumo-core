/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The microsecond calls on the target. A wait with a time limit in us ends no
// sooner than the limit and, as the limit is in us and not in ms, long before
// a thousand times the limit. The clocks read in us as the kernel's ticks make
// them, with the ns since the last tick edge; a time set in us reads back in us
// and in whole ms; and a cyclic handler and an alarm handler that are given
// times in us are called by the real timer trap in the task-independent portion
// with interrupts off, no sooner than their times.
// The exact tick counts and the ranges of the arguments are checked by the PC
// unit tests (test_usec_wait.c, test_usec_clock.c, test_usec_timers.c).
//
// The suite also runs on the host clock, so the checks are lower bounds, and
// upper bounds only wide enough to tell us from ms.

#include <tk/tkernel.h>
#include <unity.h>

#include "asm/rv32/address.h"
#include "context.h"
#include "runner.h"

enum { US_PER_COUNT_DIVISOR = TEST_MTIME_PER_MS / 1000 };

// The time since a reading of the machine timer, in us.
static UD elapsed_us(UW since) {
  return (UD)((UW)(test_mtime() - since) / US_PER_COUNT_DIVISOR);
}

enum {
  WAIT_US = 25000,
  DELAY_US = 15000,
  FAR_LIMIT_MS = 2000,
  FAR_ALARM_US = 10000000,
};

static void check_took(UD least_us, UW since, const char *what) {
  const UD took = elapsed_us(since);
  TEST_ASSERT_TRUE_MESSAGE(took >= least_us, what);
  TEST_ASSERT_TRUE_MESSAGE(took < (UD)FAR_LIMIT_MS * 1000,
                           "the limit was counted in ms, not in us");
}

static void wait_calls_time_out_no_sooner_than_their_limit_in_us(void) {
  const ID semid =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, semid);

  UW start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk_u(WAIT_US));
  check_took(WAIT_US, start, "tk_slp_tsk_u() returned before its limit");

  start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk_u(DELAY_US));
  check_took(DELAY_US, start, "tk_dly_tsk_u() returned before its delay");

  start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_TMOUT, tk_wai_sem_u(semid, 1, WAIT_US));
  check_took(WAIT_US, start, "tk_wai_sem_u() returned before its limit");

  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk_u(TMO_POL));
  TEST_ASSERT_EQUAL(E_PAR, tk_slp_tsk_u(TMO_FEVR - 1));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(semid));
}

static void clocks_read_in_us_with_the_ns_since_the_tick_edge(void) {
  SYSTIM_U utc1, utc2, otm1, otm2;
  UW ofs1, ofs2;
  TEST_ASSERT_EQUAL(E_OK, tk_get_utc_u(&utc1, &ofs1));
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm_u(&otm1, NULL));
  TEST_ASSERT_TRUE(ofs1 < 10000000u); // Less than a tick, 10 ms, in ns.
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(30));
  TEST_ASSERT_EQUAL(E_OK, tk_get_utc_u(&utc2, &ofs2));
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm_u(&otm2, NULL));
  TEST_ASSERT_TRUE(ofs2 < 10000000u);
  TEST_ASSERT_TRUE_MESSAGE(utc2 - utc1 >= 30000,
                           "the UTC clock moved less than the delay");
  TEST_ASSERT_TRUE_MESSAGE(otm2 - otm1 >= 30000,
                           "the operating time moved less than the delay");
  TEST_ASSERT_TRUE_MESSAGE(otm2 - otm1 < (SYSTIM_U)FAR_LIMIT_MS * 1000,
                           "the clock counts in ms, not in us");

  // Two reads in a row: the time and the offset only grow.
  UW ofs;
  SYSTIM_U first, second;
  UW ofs_second;
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm_u(&first, &ofs));
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm_u(&second, &ofs_second));
  TEST_ASSERT_TRUE(second > first || (second == first && ofs_second >= ofs));

  // Half a tick after an edge the offset is about 5 ms, in ns. A host stalled
  // past the next edge would wrap it, so the check holds only when the read
  // came soon after the spin.
  const UW spun_at = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm_u(&first, &ofs));
  if ((UW)(test_mtime() - spun_at) < 4 * TEST_MTIME_PER_MS) {
    TEST_ASSERT_TRUE_MESSAGE(ofs >= 4000000u && ofs < 9000000u,
                             "the offset is not the ns since the tick edge");
  }
}

typedef struct {
  SYSTIM_U time;
  UW ofs;
  UINT back;    // Reads before the one that came before them.
  UINT refused; // Reads that returned an error.
} readings_t;

static void read_again(readings_t *readings) {
  SYSTIM_U time = 0;
  UW ofs = 0;
  readings->refused += tk_get_otm_u(&time, &ofs) != E_OK;
  readings->back += time * 1000 + ofs < readings->time * 1000 + readings->ofs;
  readings->time = time;
  readings->ofs = ofs;
}

// Use mtimecmp to locate each edge. A faulty clock could change several times
// within a tick. Read on both sides with interrupts off, then read again after
// the timer handler has counted the tick.
static void the_time_with_its_offset_never_goes_back_at_a_tick(void) {
  enum { EDGES = 20, LIMIT_MS = 2000 };
  readings_t readings = {0};
  UINT crossed = 0;
  const UW start = test_mtime();
  while (crossed < EDGES &&
         (UW)(test_mtime() - start) < LIMIT_MS * TEST_MTIME_PER_MS) {
    UINT intsts;
    DI(intsts);
    const UW edge = in_w(TKM_BOARD_MTIMECMP_ADDRESS);
    read_again(&readings);
    const BOOL was_before = (W)(test_mtime() - edge) < 0;
    while ((W)(test_mtime() - edge) < 0) {
      read_again(&readings);
    }
    read_again(&readings);
    EI(intsts);
    // The timer interrupt may be delivered after mtime passed the edge; wait
    // for mtimecmp to advance so the next iteration does not reuse this edge.
    while (in_w(TKM_BOARD_MTIMECMP_ADDRESS) == edge &&
           (UW)(test_mtime() - start) < LIMIT_MS * TEST_MTIME_PER_MS) {
    }
    read_again(&readings);
    crossed += was_before;
  }
  TEST_ASSERT_EQUAL_UINT(0, readings.refused);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, readings.back, "the time went back");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(EDGES, crossed,
                                 "the reads did not cross the tick edges");
}

static void a_time_set_in_us_is_read_back_in_us_and_in_ms(void) {
  static const SYSTIM_U set = (SYSTIM_U)1000000000 * 1000 + 123;
  TEST_ASSERT_EQUAL(E_OK, tk_set_utc_u(set));
  SYSTIM_U now = 0;
  TEST_ASSERT_EQUAL(E_OK, tk_get_utc_u(&now, NULL));
  TEST_ASSERT_TRUE_MESSAGE(now >= set, "the clock went back after the set");
  TEST_ASSERT_TRUE_MESSAGE(now < set + 1000000, "the clock jumped");
  SYSTIM ms = {0};
  TEST_ASSERT_EQUAL(E_OK, tk_get_utc(&ms));
  TEST_ASSERT_EQUAL_INT(0, ms.hi);
  TEST_ASSERT_TRUE(ms.lo >= 1000000000u && ms.lo < 1000001000u);

  TEST_ASSERT_EQUAL(E_OK, tk_set_tim_u(2500));
  TEST_ASSERT_EQUAL(E_OK, tk_get_tim_u(&now, NULL));
  TEST_ASSERT_TRUE(now >= 2500 && now < 2500 + 1000000);
}

static volatile UINT s_calls;
static volatile BOOL s_all_in_isr;
static volatile BOOL s_any_irq_on;
static volatile UW s_first_call_mtime;

static void reset_record(void) {
  s_calls = 0;
  s_all_in_isr = TRUE;
  s_any_irq_on = FALSE;
  s_first_call_mtime = 0;
}

static void record(void *exinf) {
  (void)exinf;
  if (s_calls == 0) {
    s_first_call_mtime = test_mtime();
  }
  s_calls = s_calls + 1;
  if (!tkmc_in_isr()) {
    s_all_in_isr = FALSE;
  }
  if (test_irq_enabled()) {
    s_any_irq_on = TRUE;
  }
}

static void check_record(void) {
  TEST_ASSERT_TRUE_MESSAGE(s_all_in_isr, "a handler ran outside an ISR");
  TEST_ASSERT_FALSE_MESSAGE(s_any_irq_on, "a handler ran with interrupts on");
}

static void alarm_handler_started_with_a_time_in_us_is_called_after_it(void) {
  reset_record();
  const ID almid =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)record});
  TEST_ASSERT_GREATER_THAN(0, almid);
  const UW started_at = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, WAIT_US));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_TRUE_MESSAGE((UD)(UW)(s_first_call_mtime - started_at) /
                                   US_PER_COUNT_DIVISOR >=
                               WAIT_US,
                           "the handler was called before its time");
  check_record();
  TEST_ASSERT_EQUAL_UINT(1, s_calls);

  // The time left is read from an alarm so far off that only a very long stall
  // of the host clock lets it pass first.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, FAR_ALARM_US));
  T_RALM_U ref = {.lfttim_u = 0x5555, .almstat = 0x77};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm_u(almid, &ref));
  TEST_ASSERT_EQUAL_UINT(TALM_STA, ref.almstat);
  TEST_ASSERT_TRUE_MESSAGE(ref.lfttim_u > FAR_ALARM_US / 2 &&
                               ref.lfttim_u <= FAR_ALARM_US,
                           "the time left is out of the range of the start");
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(almid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static void cyclic_handler_created_with_times_in_us_is_called_each_cycle(void) {
  enum { CYCLE_US = 20000, CALLS = 4 };
  reset_record();
  const UW created_at = test_mtime_mid_tick();
  const ID cycid = tk_cre_cyc_u(&(T_CCYC_U){.cycatr = TA_HLNG | TA_STA,
                                            .cychdr = (FP)record,
                                            .cyctim_u = CYCLE_US,
                                            .cycphs_u = CYCLE_US});
  TEST_ASSERT_GREATER_THAN(0, cycid);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= CALLS, 2000));
  TEST_ASSERT_EQUAL(E_OK, tk_stp_cyc(cycid));
  TEST_ASSERT_TRUE_MESSAGE((UD)(UW)(s_first_call_mtime - created_at) /
                                   US_PER_COUNT_DIVISOR >=
                               CYCLE_US,
                           "the handler was called before its phase");
  check_record();
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));

  // The time left is read from a handler that is stopped, with a phase so far
  // off that only a very long stall of the host clock lets it pass first.
  const ID idle = tk_cre_cyc_u(&(T_CCYC_U){.cycatr = TA_HLNG | TA_PHS,
                                           .cychdr = (FP)record,
                                           .cyctim_u = CYCLE_US,
                                           .cycphs_u = FAR_ALARM_US});
  TEST_ASSERT_GREATER_THAN(0, idle);
  T_RCYC_U ref = {.lfttim_u = 0x5555, .cycstat = 0x77};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc_u(idle, &ref));
  TEST_ASSERT_EQUAL_UINT(TCYC_STP, ref.cycstat);
  TEST_ASSERT_TRUE_MESSAGE(ref.lfttim_u > FAR_ALARM_US / 2 &&
                               ref.lfttim_u <= FAR_ALARM_US,
                           "the time left is out of the range of the phase");
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(idle));
}

static const test_case_t s_cases[] = {
    CASE(wait_calls_time_out_no_sooner_than_their_limit_in_us),
    CASE(clocks_read_in_us_with_the_ns_since_the_tick_edge),
    CASE(the_time_with_its_offset_never_goes_back_at_a_tick),
    CASE(a_time_set_in_us_is_read_back_in_us_and_in_ms),
    CASE(alarm_handler_started_with_a_time_in_us_is_called_after_it),
    CASE(cyclic_handler_created_with_times_in_us_is_called_each_cycle),
};

TEST_SUITE_MAIN("usec", s_cases, 5000)
