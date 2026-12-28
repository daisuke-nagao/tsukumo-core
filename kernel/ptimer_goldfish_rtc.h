/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of ptimer.c that is about the goldfish RTC of QEMU virt: 64 bits of
// nanoseconds and one alarm. It defines functions, so ptimer.c alone includes
// it. The callers keep interrupts off, which also keeps the two halves of a
// time together.
//
// The RTC follows the clock of the PC unless QEMU runs with "-rtc clock=vm", so
// the counts jump when that clock is set.

#ifndef UUID_01A2BBF3_7B32_7613_A7D4_FDCACBCC617E
#define UUID_01A2BBF3_7B32_7613_A7D4_FDCACBCC617E

#include <tk/tkernel.h>

enum {
  RTC_BASE = TKM_BOARD_GOLDFISH_RTC_BASE_ADDRESS,
  RTC_TIME_LOW = RTC_BASE + 0x00, // Reading it holds TIME_HIGH.
  RTC_TIME_HIGH = RTC_BASE + 0x04,
  RTC_ALARM_LOW = RTC_BASE + 0x08, // Writing it sets the alarm.
  RTC_ALARM_HIGH = RTC_BASE + 0x0c,
  RTC_IRQ_ENABLED = RTC_BASE + 0x10,
  RTC_CLEAR_ALARM = RTC_BASE + 0x14,
  RTC_CLEAR_INTERRUPT = RTC_BASE + 0x1c,
};

enum {
  FIRST_INTNO = TKM_BOARD_GOLDFISH_RTC_INTNO,
  CLOCK_HZ = 1000000000,
};

static UD read_time(void) {
  const UW low = in_w(RTC_TIME_LOW);
  return (UD)in_w(RTC_TIME_HIGH) << 32 | low;
}

// Takes back the alarm and its request. The PLIC can still hold the request, so
// one interrupt can come after this.
static void quiet(UINT index) {
  (void)index;
  out_w(RTC_CLEAR_ALARM, 1);
  out_w(RTC_CLEAR_INTERRUPT, 1);
}

// Requests the interrupt at due, or now if due has passed: the RTC itself does
// that.
static void request_at(UINT index, UD due) {
  (void)index;
  out_w(RTC_IRQ_ENABLED, 1);
  out_w(RTC_ALARM_HIGH, (UW)(due >> 32));
  out_w(RTC_ALARM_LOW, (UW)due);
}

#endif /* UUID_01A2BBF3_7B32_7613_A7D4_FDCACBCC617E */
