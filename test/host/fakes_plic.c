/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The PLIC of the fake machine (see fakes.h).

#include "fakes.h"

#include <string.h>

#include "asm/rv32/address.h"
#include "intctl.h"

static UW s_plic_enable[(PLIC_SOURCE_COUNT + 31) / 32];
static UW s_plic_pending[(PLIC_SOURCE_COUNT + 31) / 32];
static BOOL s_plic_claimed[PLIC_SOURCE_COUNT];
static UW s_plic_priority[PLIC_SOURCE_COUNT];
static UW s_plic_threshold;
static UW s_plic_threshold_highest;
static UINT s_plic_ignored_completions;

static BOOL plic_enabled(UINT src) {
  return (s_plic_enable[src / 32] & (1u << (src % 32))) != 0;
}

static UINT plic_claim_pending(void) {
  UINT claimed = 0;
  UW highest_priority = 0;
  for (UINT src = 1; src < PLIC_SOURCE_COUNT; ++src) {
    if ((s_plic_pending[src / 32] & (1u << (src % 32))) != 0 &&
        plic_enabled(src) && s_plic_priority[src] > highest_priority) {
      claimed = src;
      highest_priority = s_plic_priority[src];
    }
  }
  if (claimed != 0) {
    s_plic_pending[claimed / 32] &= ~(1u << (claimed % 32));
    s_plic_claimed[claimed] = TRUE;
  }
  return claimed;
}

// A source that is pending, enabled and above the threshold. A claim itself
// does not look at the threshold (see plic_claim_pending()).
BOOL host_controller_raises(void) {
  // A line that stayed up over the completion asks again.
  if (host_rtc_line()) {
    host_plic_raise(TKM_BOARD_GOLDFISH_RTC_INTNO);
  }
  for (UINT src = 1; src < PLIC_SOURCE_COUNT; ++src) {
    if ((s_plic_pending[src / 32] & (1u << (src % 32))) != 0 &&
        plic_enabled(src) && s_plic_priority[src] > s_plic_threshold) {
      return TRUE;
    }
  }
  return FALSE;
}

BOOL host_controller_out(INT port, UW data) {
  switch (port) {
  case HOST_PLIC_THRESHOLD:
    s_plic_threshold = (UW)data;
    if (s_plic_threshold > s_plic_threshold_highest) {
      s_plic_threshold_highest = s_plic_threshold;
    }
    return TRUE;
  case HOST_PLIC_CLAIM: // A completion for a disabled source is ignored, and
                        // the source stays claimed until a later enabled
                        // completion.
    if (data >= PLIC_SOURCE_COUNT || !plic_enabled((UINT)data)) {
      s_plic_ignored_completions += 1;
    } else {
      s_plic_claimed[(UINT)data] = FALSE;
    }
    return TRUE;
  default:
    break;
  }
  if (port >= HOST_PLIC_PRIORITY_FIRST && port <= HOST_PLIC_PRIORITY_LAST) {
    s_plic_priority[(port - HOST_PLIC_PRIORITY_FIRST) / 4 + 1] = (UW)data;
    return TRUE;
  }
  if (port >= HOST_PLIC_ENABLE_FIRST && port <= HOST_PLIC_ENABLE_LAST) {
    s_plic_enable[(port - HOST_PLIC_ENABLE_FIRST) / 4] = (UW)data;
    return TRUE;
  }
  return FALSE;
}

BOOL host_controller_in(INT port, UW *value) {
  switch (port) {
  case HOST_PLIC_THRESHOLD:
    *value = s_plic_threshold;
    return TRUE;
  case HOST_PLIC_CLAIM: // Claim one enabled, nonzero-priority pending source.
                        // The threshold affects notifications, not the claim
                        // result.
    *value = plic_claim_pending();
    s_plic_ignored_completions = 0;
    return TRUE;
  default:
    break;
  }
  if (port >= HOST_PLIC_PRIORITY_FIRST && port <= HOST_PLIC_PRIORITY_LAST) {
    *value = s_plic_priority[(port - HOST_PLIC_PRIORITY_FIRST) / 4 + 1];
    return TRUE;
  }
  if (port >= HOST_PLIC_ENABLE_FIRST && port <= HOST_PLIC_ENABLE_LAST) {
    *value = s_plic_enable[(port - HOST_PLIC_ENABLE_FIRST) / 4];
    return TRUE;
  }
  if (port >= HOST_PLIC_PENDING_FIRST && port <= HOST_PLIC_PENDING_LAST) {
    *value = s_plic_pending[(port - HOST_PLIC_PENDING_FIRST) / 4];
    return TRUE;
  }
  return FALSE;
}

static UINT s_external_interrupt_enables;
UINT host_external_interrupt_enable_count(void) {
  return s_external_interrupt_enables;
}
void tkmc_enable_external_interrupt(void) { ++s_external_interrupt_enables; }

// The hart has no part in the priorities of the PLIC.
void host_controller_enter(void) {}
void host_controller_leave(void) {}

void host_controller_reset(void) {
  s_external_interrupt_enables = 0;
  memset(s_plic_enable, 0, sizeof(s_plic_enable));
  memset(s_plic_pending, 0, sizeof(s_plic_pending));
  memset(s_plic_claimed, 0, sizeof(s_plic_claimed));
  s_plic_threshold = 0;
  s_plic_threshold_highest = 0;
  s_plic_ignored_completions = 0;
  for (UINT src = 0; src < PLIC_SOURCE_COUNT; ++src) {
    s_plic_priority[src] = 0;
  }
}

INT host_plic_priority_port(UINT src) {
  return PLIC_BASE_ADDRESS + PLIC_PRIORITY_OFFSET + 4 * src;
}

void host_plic_set_enabled(UINT src, BOOL on) {
  if (src >= PLIC_SOURCE_COUNT) {
    return;
  }
  UW bit = 1u << (src % 32);
  s_plic_enable[src / 32] =
      on ? s_plic_enable[src / 32] | bit : s_plic_enable[src / 32] & ~bit;
}

BOOL host_plic_is_enabled(UINT src) {
  return src < PLIC_SOURCE_COUNT && plic_enabled(src);
}

BOOL host_plic_pending(UINT src) {
  if (src >= PLIC_SOURCE_COUNT) {
    return FALSE;
  }
  INT port = HOST_PLIC_PENDING_FIRST + 4 * (src / 32);
  return (in_w(port) & (1u << (src % 32))) != 0;
}

UINT host_plic_ignored_completions(void) { return s_plic_ignored_completions; }

void host_plic_raise(UINT src) {
  if (src == 0 || src >= PLIC_SOURCE_COUNT || s_plic_claimed[src]) {
    return;
  }
  s_plic_pending[src / 32] |= 1u << (src % 32);
}

UW host_plic_threshold(void) { return s_plic_threshold; }

void host_plic_set_threshold(UW value) { s_plic_threshold = value; }

// The highest value the threshold register held since host_reset(), and so
// whether the kernel ever raised it.
UW host_plic_threshold_highest(void) { return s_plic_threshold_highest; }

void host_plic_set_priority(UINT src, UW priority) {
  if (src < PLIC_SOURCE_COUNT) {
    s_plic_priority[src] = priority;
  }
}

INT host_plic_claim_port(void) { return HOST_PLIC_CLAIM; }
