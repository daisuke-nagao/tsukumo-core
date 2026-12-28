/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// TIMER1 of the RP2350 of the fake machine (see fakes.h), as section 12.8 of
// the datasheet describes it: 64 bits of microseconds, and four alarms that
// fire only when the low 32 bits of the counter become equal to theirs.

#include "fakes.h"

enum { ALARMS = 4, ALL = (1 << ALARMS) - 1 };
enum {
  TIMER = TKM_BOARD_RP2350_TIMER_BASE_ADDRESS,
  ALARM0 = TIMER + 0x10,
  ALARM3 = TIMER + 0x1c,
  ARMED = TIMER + 0x20,
  TIMERAWH = TIMER + 0x24,
  TIMERAWL = TIMER + 0x28,
  INTR = TIMER + 0x3c,
  INTE = TIMER + 0x40,
  INTF = TIMER + 0x44,
  INTS = TIMER + 0x48,
};

BOOL host_timer1_fires_on_equal_write;
static UW s_inte;
static UW s_alarm[ALARMS];
static UW s_armed;
static UW s_intr;
static UW s_intf;

static UW ints(void) { return (s_intr & s_inte) | s_intf; }

static void update_lines(void) {
  for (UINT i = 0; i < ALARMS; ++i) {
    host_xh3irq_set_line(TKM_BOARD_RP2350_TIMER_FIRST_INTNO + i,
                         (ints() >> i & 1) != 0);
  }
}

static void fire(UINT i) {
  s_armed &= ~(1u << i);
  s_intr |= 1u << i;
}

void host_ptimer_advance(UD counts) {
  for (UINT i = 0; i < ALARMS; ++i) {
    // The counts until the counter is equal to the alarm next, 1 to 2^32.
    const UD until = (UD)(UW)(s_alarm[i] - (UW)host_ptimer_time - 1) + 1;
    if ((s_armed >> i & 1) != 0 && until <= counts) {
      fire(i);
    }
  }
  host_ptimer_time += counts;
  update_lines();
}

BOOL host_ptimer_out(INT port, UW data) {
  if (port >= ALARM0 && port <= ALARM3) {
    const UINT i = (UINT)(port - ALARM0) / 4;
    s_alarm[i] = data;
    s_armed |= 1u << i;
    if (host_timer1_fires_on_equal_write && data == (UW)host_ptimer_time) {
      fire(i);
    }
  } else if (port == ARMED) {
    s_armed &= ~data;
  } else if (port == INTR) {
    s_intr &= ~data;
  } else if (port == INTE) {
    s_inte = data & ALL;
  } else if (port == INTF) {
    s_intf = data & ALL;
  } else {
    return FALSE;
  }
  host_ptimer_accessed();
  return TRUE;
}

BOOL host_ptimer_in(INT port, UW *value) {
  switch (port) {
  case ARMED:
    *value = s_armed;
    break;
  case TIMERAWH:
    *value = (UW)(host_ptimer_time >> 32);
    break;
  case TIMERAWL:
    *value = (UW)host_ptimer_time;
    break;
  case INTR:
    *value = s_intr;
    break;
  case INTE:
    *value = s_inte;
    break;
  case INTF:
    *value = s_intf;
    break;
  case INTS:
    *value = ints();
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
  host_timer1_fires_on_equal_write = FALSE;
  s_inte = 0;
  for (UINT i = 0; i < ALARMS; ++i) {
    s_alarm[i] = 0;
  }
  s_armed = s_intr = s_intf = 0;
  update_lines();
}
