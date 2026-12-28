/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of ptimer.c that is about a TIMER block of the RP2350 (section 12.8
// of the datasheet): 64 bits of microseconds and four alarms, each with an IRQ
// of its own. It defines functions, so ptimer.c alone includes it. The callers
// keep interrupts off, which also keeps the changes of INTE and INTF whole.
//
// The kernel does not release the block from reset nor start its tick: the
// application does both, as for mtime.

#ifndef UUID_01A2BBF3_7B2C_7D01_BE51_9B8840F22EF4
#define UUID_01A2BBF3_7B2C_7D01_BE51_9B8840F22EF4

#include <tk/tkernel.h>

enum {
  TIMER_BASE = TKM_BOARD_RP2350_TIMER_BASE_ADDRESS,
  TIMER_ALARM0 = TIMER_BASE + 0x10,
  TIMER_ARMED = TIMER_BASE + 0x20, // Writing 1 disarms.
  TIMER_TIMERAWH = TIMER_BASE + 0x24,
  TIMER_TIMERAWL = TIMER_BASE + 0x28,
  TIMER_INTR = TIMER_BASE + 0x3c, // Writing 1 clears.
  TIMER_INTE = TIMER_BASE + 0x40,
  TIMER_INTF = TIMER_BASE + 0x44, // Requests an interrupt by software.
};

enum {
  FIRST_INTNO = TKM_BOARD_RP2350_TIMER_FIRST_INTNO,
  CLOCK_HZ = 1000000,
};

// Not TIMELR and TIMEHR: a read of TIMELR holds TIMEHR, so it would spoil a
// read of the application that this one interrupts.
static UD read_time(void) {
  UW high = in_w(TIMER_TIMERAWH);
  for (;;) {
    const UW low = in_w(TIMER_TIMERAWL);
    const UW high_after = in_w(TIMER_TIMERAWH);
    if (high_after == high) {
      return (UD)high << 32 | low;
    }
    high = high_after;
  }
}

// Takes back the alarm and its request. The last read makes the request be down
// on return, or the interrupt that is being served would come again.
static void quiet(UINT index) {
  const UW bit = 1u << index;
  out_w(TIMER_ARMED, bit);
  out_w(TIMER_INTF, in_w(TIMER_INTF) & ~bit);
  out_w(TIMER_INTR, bit);
  (void)in_w(TIMER_INTR);
}

// Requests the interrupt at due, or now if due has passed. An alarm fires only
// at the moment when the low word of the time is equal to it, so one that is
// set after due would wait for 2^32 counts. INTF makes up for that.
static void request_at(UINT index, UD due) {
  const UW bit = 1u << index;
  out_w(TIMER_INTE, in_w(TIMER_INTE) | bit);
  out_w(TIMER_ALARM0 + 4 * (INT)index, (UW)due);
  if (read_time() >= due) {
    out_w(TIMER_INTF, in_w(TIMER_INTF) | bit);
  }
}

#endif /* UUID_01A2BBF3_7B2C_7D01_BE51_9B8840F22EF4 */
