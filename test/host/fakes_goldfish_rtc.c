/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The goldfish RTC of the fake machine (see fakes.h), as QEMU has it: 64 bits
// of nanoseconds, and one alarm that fires at its time or, when it is set to a
// time that has passed, at once.

#include "fakes.h"

enum {
  RTC = TKM_BOARD_GOLDFISH_RTC_BASE_ADDRESS,
  TIME_LOW = RTC,
  TIME_HIGH = RTC + 0x04,
  ALARM_LOW = RTC + 0x08,
  ALARM_HIGH = RTC + 0x0c,
  IRQ_ENABLED = RTC + 0x10,
  CLEAR_ALARM = RTC + 0x14,
  CLEAR_INTERRUPT = RTC + 0x1c,
};

static UW s_time_high;
static UD s_alarm;
static BOOL s_alarm_is_set;
static BOOL s_irq_enabled;
static BOOL s_irq_pending;

BOOL host_rtc_line(void) { return s_irq_enabled && s_irq_pending; }

void host_ptimer_advance(UD counts) {
  host_ptimer_time += counts;
  if (s_alarm_is_set && s_alarm <= host_ptimer_time) {
    s_alarm_is_set = FALSE;
    s_irq_pending = TRUE;
  }
  // The PLIC keeps the request when the line goes down again.
  if (host_rtc_line()) {
    host_plic_raise(TKM_BOARD_GOLDFISH_RTC_INTNO);
  }
}

BOOL host_ptimer_out(INT port, UW data) {
  switch (port) {
  case ALARM_LOW:
    s_alarm = (s_alarm & ~(UD)0xffffffff) | data;
    s_alarm_is_set = TRUE;
    break;
  case ALARM_HIGH:
    s_alarm = (UD)data << 32 | (UW)s_alarm;
    break;
  case IRQ_ENABLED:
    s_irq_enabled = (data & 1) != 0;
    break;
  case CLEAR_ALARM:
    s_alarm_is_set = FALSE;
    break;
  case CLEAR_INTERRUPT:
    s_irq_pending = FALSE;
    break;
  default:
    return FALSE;
  }
  host_ptimer_advance(0); // An alarm in the past fires now.
  host_ptimer_accessed();
  return TRUE;
}

BOOL host_ptimer_in(INT port, UW *value) {
  switch (port) {
  case TIME_LOW:
    *value = (UW)host_ptimer_time;
    s_time_high = (UW)(host_ptimer_time >> 32);
    break;
  case TIME_HIGH:
    *value = s_time_high;
    break;
  default:
    return FALSE;
  }
  host_ptimer_accessed();
  return TRUE;
}

void host_ptimer_reset(void) {
  host_ptimer_time = 0;
  host_ptimer_step = 0;
  s_time_high = 0;
  s_alarm = 0;
  s_alarm_is_set = s_irq_enabled = s_irq_pending = FALSE;
}
