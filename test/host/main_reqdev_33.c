/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The device I/O tests on a kernel with CFN_MAX_REQDEV=33 (see
// test/host/CMakeLists.txt).

#include <unity.h>

#include "fakes.h"

void setUp(void) { host_reset(); }
void tearDown(void) {}

void run_deviceio_tests(void);

int main(void) {
  UNITY_BEGIN();
  run_deviceio_tests();
  return UNITY_END();
}
