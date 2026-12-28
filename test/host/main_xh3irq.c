/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The PC unit tests of a board whose interrupt controller is Xh3irq. main.c
// runs those of a board with a PLIC, and everything else of the kernel.

#include <stdio.h>

#include <unity.h>

#include "fakes.h"

void setUp(void) { host_reset(); }
void tearDown(void) {}

void run_xh3irq_tests(void);

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  run_xh3irq_tests();
  return UNITY_END();
}
