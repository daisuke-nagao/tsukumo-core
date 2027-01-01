/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "power.h"

/*
 * The defaults of a CPU that has no low-power mode but wfi. A wake-up that is
 * pending in mie ends wfi with mstatus.MIE clear, which is how both are called
 * (see low_pow() in sys/power.h). A board defines its own functions.
 */

__attribute__((weak)) void low_pow(void) { __asm__ volatile("wfi"); }

__attribute__((weak)) void off_pow(void) { __asm__ volatile("wfi"); }

enum { MIE_MTIE = 1u << 7 };

BOOL tkmc_mask_timer_interrupt(void) {
  tkm_ureg before;
  __asm__ volatile("csrrc %0, mie, %1"
                   : "=r"(before)
                   : "r"((tkm_ureg)MIE_MTIE)
                   : "memory");
  return (before & MIE_MTIE) != 0;
}

void tkmc_restore_timer_interrupt(BOOL was_enabled) {
  if (was_enabled) {
    __asm__ volatile("csrs mie, %0" ::"r"((tkm_ureg)MIE_MTIE) : "memory");
  }
}
