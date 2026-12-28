/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The physical timers with other settings than the defaults: two of the four
// alarms of TIMER1, at the highest interrupt level. The application has the
// other alarms for itself.

#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

_Static_assert(TKM_PTIMER_COUNT == 2 && TK_MAX_PTIMER == 2,
               "the kernel has two timers");
_Static_assert(TKM_PTIMER_LEVEL == TKM_BOARD_XH3IRQ_MAX_PRIORITY,
               "the interrupts have the highest level");

enum { TIMERS = 2, FIRST_INTNO = 4, LIMIT = 99, PERIOD = LIMIT + 1 };
enum {
  TIMER = TKM_BOARD_RP2350_TIMER_BASE_ADDRESS,
  ALARM2 = TIMER + 0x18,
  ARMED = TIMER + 0x20,
  INTR = TIMER + 0x3c,
  INTE = TIMER + 0x40,
  INTF = TIMER + 0x44,
};
// The bits of the application's alarms.
enum { BIT_2 = 1 << 2, BIT_3 = 1 << 3 };

void setUp(void) { host_reset(); }
void tearDown(void) {}

static UINT s_calls;
static void counting_handler(void *exinf) {
  (void)exinf;
  s_calls += 1;
}

static void serve(void) {
  TEST_ASSERT_TRUE(host_controller_raises());
  const host_context_t context = host_enter(TRUE, TRUE);
  host_external_interrupt();
  host_leave(context);
  host_log_count = 0;
}

static void test_the_interrupts_have_the_level_that_is_set(void) {
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    TEST_ASSERT_EQUAL(E_OK, StartPhysicalTimer(ptmrno, LIMIT, TA_ALM_PTMR));
    TEST_ASSERT_EQUAL_UINT(TKM_BOARD_XH3IRQ_MAX_PRIORITY,
                           host_xh3irq_priority(FIRST_INTNO + ptmrno - 1));
  }
}

static void test_a_timer_above_the_number_that_is_set_is_refused(void) {
  UW count;
  T_RPTMR config;
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT ptmrno = TIMERS + 1; ptmrno <= 4; ++ptmrno) {
    TEST_ASSERT_EQUAL(E_PAR, StartPhysicalTimer(ptmrno, LIMIT, TA_ALM_PTMR));
    TEST_ASSERT_EQUAL(E_PAR, StopPhysicalTimer(ptmrno));
    TEST_ASSERT_EQUAL(E_PAR, GetPhysicalTimerCount(ptmrno, &count));
    TEST_ASSERT_EQUAL(E_PAR, DefinePhysicalTimerHandler(ptmrno, NULL));
    TEST_ASSERT_EQUAL(E_PAR, GetPhysicalTimerConfig(ptmrno, &config));
  }
  host_assert_unchanged(&before, "a refused call");
}

// All four alarms share INTE, INTF, INTR and ARMED.
static void test_the_other_alarms_stay_as_the_application_set_them(void) {
  // Alarm 2 runs, and an interrupt of alarm 3 is requested by software.
  enum { ALARM_2_AT = 10 * PERIOD };
  out_w(INTE, BIT_2 | BIT_3);
  out_w(INTF, BIT_3);
  out_w(ALARM2, ALARM_2_AT);
  for (UINT ptmrno = 1; ptmrno <= TIMERS; ++ptmrno) {
    s_calls = 0;
    TEST_ASSERT_EQUAL(E_OK,
                      DefinePhysicalTimerHandler(
                          ptmrno, &(T_DPTMR){.ptmratr = TA_HLNG,
                                             .ptmrhdr = (FP)counting_handler}));
    TEST_ASSERT_EQUAL(E_OK, StartPhysicalTimer(ptmrno, LIMIT, TA_CYC_PTMR));
    host_ptimer_advance(PERIOD);
    serve();
    TEST_ASSERT_EQUAL_UINT(1, s_calls);
    TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(ptmrno));
    TEST_ASSERT_EQUAL_HEX32(BIT_2 | BIT_3, in_w(INTE) & (BIT_2 | BIT_3));
    TEST_ASSERT_EQUAL_HEX32(BIT_3, in_w(INTF));
    TEST_ASSERT_EQUAL_HEX32(BIT_2, in_w(ARMED));
  }
  host_ptimer_advance(ALARM_2_AT);
  TEST_ASSERT_EQUAL_HEX32(BIT_2, in_w(INTR));
  // Nor is a request of alarm 2 that is up taken back.
  TEST_ASSERT_EQUAL(E_OK, StartPhysicalTimer(1, LIMIT, TA_ALM_PTMR));
  TEST_ASSERT_EQUAL(E_OK, StopPhysicalTimer(1));
  TEST_ASSERT_EQUAL_HEX32(BIT_2, in_w(INTR));
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  RUN_TEST(test_the_interrupts_have_the_level_that_is_set);
  RUN_TEST(test_a_timer_above_the_number_that_is_set_is_refused);
  RUN_TEST(test_the_other_alarms_stay_as_the_application_set_them);
  return UNITY_END();
}
