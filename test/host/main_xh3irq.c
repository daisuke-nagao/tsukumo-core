/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The PC unit tests of a board whose interrupt controller is Xh3irq, and whose
// physical timers are the alarms of a TIMER block of the RP2350, and whose
// machine timer runs at 1 MHz. main.c runs those of a board with a PLIC, and
// everything else of the kernel.

#include <stdio.h>

#include <unity.h>

#include "fakes.h"

void setUp(void) { host_reset(); }
void tearDown(void) {}

void run_xh3irq_tests(void);
void run_clock_frequency_tests(void);
void run_ptimer_tests(void);

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  run_xh3irq_tests();
  run_clock_frequency_tests();
  run_ptimer_tests();
  return UNITY_END();
}
