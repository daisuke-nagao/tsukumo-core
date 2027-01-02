/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The clock conversions at a frequency that no board of the repository has: its
// tick count does not divide 10^9 ns. main.c and main_xh3irq.c run the same
// tests at 10 MHz and 1 MHz.

#include <stdio.h>

#include <unity.h>

#include "fakes.h"

void setUp(void) { host_reset(); }
void tearDown(void) {}

void run_clock_frequency_tests(void);

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  run_clock_frequency_tests();
  return UNITY_END();
}
