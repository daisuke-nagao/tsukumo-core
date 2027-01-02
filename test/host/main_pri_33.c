/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The tests of the ready queues and of tk_chg_pri() on a kernel with
// CFN_MAX_PRI=33 (see test/host/CMakeLists.txt).

#include <unity.h>

#include "fakes.h"

void setUp(void) { host_reset(); }
void tearDown(void) {}

void run_ready_queue_tests(void);
void run_task_priority_tests(void);

int main(void) {
  UNITY_BEGIN();
  run_ready_queue_tests();
  run_task_priority_tests();
  return UNITY_END();
}
