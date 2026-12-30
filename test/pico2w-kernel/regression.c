/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Runs many suites in one image. Each suite is compiled as it is, with its
// usermain() renamed to suite_<file name>(), and ends in test_board_exit(). The
// next one then starts from _start with a new kernel: task IDs and the system
// time of the suite before would make cases fail. run_regression.py checks the
// suite and case sequence and compares the log's build ID with the ELF.

#include <tk/tkernel.h>
#include <unity.h>

#include "finish.h"
#include "putstring.h"
#include "runner.h"
#include "suite_board.h"

extern const UB regression_build_id[];

// The suites that use devices of the RP2350 come last, so that the state they
// leave there meets no other suite.
#ifdef REGRESSION_WITH_RP2350_SUITES
#define RP2350_SUITES(X)                                                       \
  X(xh3irq, "xh3irq")                                                          \
  X(ptimer, "ptimer")
#else
#define RP2350_SUITES(X)
#endif

#define SUITES(X)                                                              \
  X(system_time, "system-time")                                                \
  X(task_timer, "task-timer")                                                  \
  X(timer_switch, "timer-switch")                                              \
  X(idle_halt, "idle-halt")                                                    \
  X(semaphore, "semaphore")                                                    \
  X(semaphore_wait_release, "semaphore-wait-release")                          \
  X(task_priority, "task-priority")                                            \
  X(task_event, "task-event")                                                  \
  X(task_suspend, "task-suspend")                                              \
  X(task_exception, "task-exception")                                          \
  X(cyclic, "cyclic")                                                          \
  X(alarm, "alarm")                                                            \
  X(usec, "usec")                                                              \
  X(micro_wait, "micro-wait")                                                  \
  X(fastlock, "fastlock")                                                      \
  X(mutex, "mutex")                                                            \
  X(event_flag, "event-flag")                                                  \
  X(regops, "regops")                                                          \
  X(interrupt_state, "interrupt-state")                                        \
  X(memcpy, "memcpy")                                                          \
  X(cache, "cache")                                                            \
  X(wait_context, "wait-context")                                              \
  RP2350_SUITES(X)

#define DECLARE(file, name) extern void suite_##file(INT stacd);
SUITES(DECLARE)

typedef struct {
  const char *name; // As Unity prints it in the result lines.
  void (*start)(INT stacd);
} suite_t;

#define ENTRY(file, name) {name, suite_##file},
static const suite_t s_suites[] = {SUITES(ENTRY)};
enum { SUITE_COUNT = sizeof(s_suites) / sizeof(s_suites[0]) };

// _start clears .bss and leaves .data alone.
#define KEPT_OVER_START __attribute__((__section__(".data")))
static UINT s_next KEPT_OVER_START = 0;
static UINT s_finished KEPT_OVER_START = 0;
static UW s_failures KEPT_OVER_START = 0;

extern __attribute__((__noreturn__)) void _start(void);

static void print_field(const char *name, UW value) {
  UnityPrint(name);
  UnityPrintNumberUnsigned(value);
}

// The system time starts from 0 with each suite, and mtime does not.
static void print_time(void) {
  print_field(" ms=", test_mtime() / TEST_MTIME_PER_MS);
  UNITY_PRINT_EOL();
}

void usermain(INT stacd) {
  if (s_next == 0) {
    prepare_suite_board();
    // Hazard3 starts with its instruction counter stopped, which idle_halt
    // reads.
    __asm__ volatile("csrw mcountinhibit, zero");
    UNITY_PRINT_EOL();
    print_field("BEGIN suites=", SUITE_COUNT);
    UnityPrint(" build=");
    // The note header and its GNU name occupy the first 16 bytes.
    for (UINT i = 16; i < 36; ++i) {
      UnityPrintNumberHex(regression_build_id[i], 2);
    }
    UNITY_PRINT_EOL();
  }
  UnityPrint("SUITE ");
  UnityPrint(s_suites[s_next].name);
  print_time();
  s_suites[s_next].start(stacd);
}

__attribute__((__noreturn__)) void test_board_exit(UW failures) {
  __asm__ volatile("csrci mstatus, 8");
  s_failures += failures;
  ++s_finished;
  ++s_next;
  if (s_next < SUITE_COUNT) {
    flush_suite_board();
    _start();
  }
  print_field("END suites=", s_finished);
  print_field(" failures=", s_failures);
  print_time();
  stop_suite_board(s_failures);
}
