/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "asm/rv32/address.h"
#include "timer.h"

_Static_assert(TKM_BOARD_MTIME_FREQUENCY <= 0xffffffffu,
               "the count of a wait must fit 64 bits");

/*
 * Spin until the machine timer has passed `counts` counts. The timer is read
 * at an unknown point inside a count, so waiting for one count more than asked
 * is what keeps the wait from ending early. The loop takes no lock and changes
 * no state, so any context may call it, and an interrupt only makes it longer.
 */
static void wait_counts(UD counts) {
  if (counts == 0) {
    return;
  }
  const UD start = tkmc_read_mtime();
  while (tkmc_read_mtime() - start <= counts) {
  }
}

/**
 * @brief Busy wait for usec microseconds.
 *
 * The time is rounded up to whole counts of the machine timer, one count more
 * is added (see wait_counts()), and the caller stays in the running state. A
 * wait of 0 returns at once.
 *
 * @param usec The time to wait, in microseconds.
 */
void WaitUsec(UW usec) {
  // The sum cannot overflow UD: usec and the frequency are below 2^32 (see the
  // assertion above).
  const UD ticks = (UD)usec * TKM_BOARD_MTIME_FREQUENCY + (1000000u - 1);
  wait_counts(tkmc_divide(ticks, 1000000u, NULL));
}

/**
 * @brief Busy wait for nsec nanoseconds; see WaitUsec().
 *
 * @param nsec The time to wait, in nanoseconds.
 */
void WaitNsec(UW nsec) {
  const UD ticks = (UD)nsec * TKM_BOARD_MTIME_FREQUENCY + (1000000000u - 1);
  wait_counts(tkmc_divide(ticks, 1000000000u, NULL));
}
