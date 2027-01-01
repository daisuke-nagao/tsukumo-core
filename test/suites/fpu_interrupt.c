/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An external interrupt over a TA_FPU task leaves its floating-point registers
// as they were, through each of the exits that an interrupt handler has: the
// return of a C handler, tk_ret_int and TKMC_RET_INT_ASM, with and without a
// switch to another TA_FPU task. The software and timer interrupts are in
// fpu_switch.c. In a handler the FPU is off, and stays off when an inner
// interrupt returns to it through any of these exits.
//
// The outer source is the UART, which the task itself arms once its registers
// hold their values. The inner one is the RTC.

#include <tk/asm/rv32/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "asm/rv32/address.h"
#include "qemu_virt.h"
#include "runner.h"
#include "spin_with_fpu.h"

enum {
  LOW_PRIORITY = TEST_CASE_PRIORITY + 2,
  HIGH_PRIORITY = TEST_CASE_PRIORITY + 1,
  WAIT_MS = 2000,
  OUTER_LEVEL = 2,
  INNER_LEVEL = 5,
  MSTATUS_FS = 3 << 13,
  LOW_PATTERN = 0x41000000,
  HIGH_PATTERN = 0x42000000,
  TOWARD_ZERO_INEXACT = 0x21,
  UPWARD_DIVIDE_BY_ZERO = 0x68,
};

static volatile UW s_done;
static volatile UINT s_hits;
// The task that the UART handler wakes, or 0.
static volatile ID s_sleeper;
static volatile ER s_woken;
// Whether the UART handler lets the RTC interrupt it, and what it saw after.
static volatile BOOL s_nest;
static volatile BOOL s_inner_ran;
static volatile UW s_outer_mstatus;

static UW elapsed_ticks(UW start) { return test_mtime() - start; }

static void wait_for_inner_interrupt(void) {
  EI(0);
  rtc_set_alarm();
  out_w(RTC_IRQ_ENABLED, 1);
  const UW start = test_mtime();
  while (!s_inner_ran && elapsed_ticks(start) < WAIT_MS * TEST_MTIME_PER_MS) {
  }
  UINT intsts;
  DI(intsts);
  (void)intsts;
}

static void handle(UINT intno) {
  if (intno == RTC_IRQ) {
    rtc_quiet();
    s_inner_ran = TRUE;
    return;
  }
  out_b(UART_IER, 0);
  ++s_hits;
  if (s_nest) {
    wait_for_inner_interrupt();
  }
  UW mstatus;
  __asm__ volatile("csrr %0, mstatus" : "=r"(mstatus));
  s_outer_mstatus = mstatus;
  if (s_sleeper != 0) {
    s_woken = tk_rel_wai(s_sleeper);
  }
  s_done = 1;
}

// asm_interrupt_entries.S calls asm_irq_callback(), and records for the
// interrupt suite what this one does not read.
volatile UW asm_irq_seen_intno;
volatile UW asm_irq_seen_frame;
volatile UW asm_irq_seen_sp;
volatile UW asm_irq_seen_mstatus;
volatile UW asm_irq_seen_mie;
extern void asm_irq_ret_entry(void);
extern void asm_irq_direct_entry(void);
extern void asm_irq_callback(UINT intno, void *frame);

void asm_irq_callback(UINT intno, void *frame) {
  (void)frame;
  handle(intno);
}

static CONST T_DINT s_c_handler = {.intatr = TA_HLNG, .inthdr = (FP)handle};
static CONST T_DINT s_ret_int_handler = {.intatr = TA_ASM,
                                         .inthdr = (FP)asm_irq_ret_entry};
static CONST T_DINT s_direct_handler = {.intatr = TA_ASM,
                                        .inthdr = (FP)asm_irq_direct_entry};

static volatile UW s_interrupted_task_result;

static void interrupted_task(void *arg) {
  (void)arg;
  const UW deadline = test_mtime() + WAIT_MS * TEST_MTIME_PER_MS;
  s_interrupted_task_result =
      test_spin_with_fpu(&s_done, deadline, LOW_PATTERN, TOWARD_ZERO_INEXACT,
                         (volatile UB *)UART_IER, IER_THRE);
}

static volatile UW s_sleeping_task_result;

// Waits with its own values until the handler releases it, and then leaves
// others in the registers.
static void sleeping_task(void *arg) {
  (void)arg;
  s_sleeping_task_result =
      test_delay_with_fpu(2 * WAIT_MS, HIGH_PATTERN, UPWARD_DIVIDE_BY_ZERO);
}

static void start_case(const T_DINT *outer, const T_DINT *inner) {
  s_done = 0;
  s_hits = 0;
  s_sleeper = 0;
  s_woken = E_SYS;
  s_nest = inner != NULL;
  s_inner_ran = FALSE;
  s_outer_mstatus = MSTATUS_FS;
  s_interrupted_task_result = TEST_FPU_WAIT_FAILED;
  s_sleeping_task_result = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_int(UART_IRQ, outer));
  EnableInt(UART_IRQ, OUTER_LEVEL);
  if (inner != NULL) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_def_int(RTC_IRQ, inner));
    EnableInt(RTC_IRQ, INNER_LEVEL);
  }
}

static void finish_case(void) {
  out_b(UART_IER, 0);
  rtc_quiet();
  DisableInt(UART_IRQ);
  DisableInt(RTC_IRQ);
  tk_def_int(UART_IRQ, NULL);
  tk_def_int(RTC_IRQ, NULL);
  TEST_ASSERT_EQUAL_UINT(1, s_hits);
  TEST_ASSERT_EQUAL_HEX32(0, s_interrupted_task_result);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0, s_outer_mstatus & MSTATUS_FS,
                                  "the FPU is on in the handler");
}

static void run_without_switch(const T_DINT *outer) {
  start_case(outer, NULL);
  test_spawn_fpu(interrupted_task, LOW_PRIORITY, NULL);
  test_join();
  finish_case();
}

static void run_with_switch(const T_DINT *outer) {
  start_case(outer, NULL);
  s_sleeper = test_spawn_fpu(sleeping_task, HIGH_PRIORITY, NULL);
  test_spawn_fpu(interrupted_task, LOW_PRIORITY, NULL);
  test_join();
  finish_case();
  TEST_ASSERT_EQUAL_INT(E_OK, s_woken);
  // Nothing but the end of the delay, which the handler cut short.
  TEST_ASSERT_EQUAL_HEX32(TEST_FPU_WAIT_FAILED, s_sleeping_task_result);
}

static void c_handler_without_switch(void) { run_without_switch(&s_c_handler); }

static void c_handler_with_switch(void) { run_with_switch(&s_c_handler); }

static void asm_handler_leaves_through_tk_ret_int(void) {
  run_without_switch(&s_ret_int_handler);
  run_with_switch(&s_ret_int_handler);
}

// The switch comes in the software interrupt after the handler has returned.
static void asm_handler_leaves_directly(void) {
  run_without_switch(&s_direct_handler);
  run_with_switch(&s_direct_handler);
}

static void nested_interrupt_keeps_registers(void) {
  const T_DINT *const inner[] = {&s_c_handler, &s_ret_int_handler,
                                 &s_direct_handler};
  for (UINT i = 0; i < sizeof(inner) / sizeof(inner[0]); ++i) {
    start_case(&s_c_handler, inner[i]);
    test_spawn_fpu(interrupted_task, LOW_PRIORITY, NULL);
    test_join();
    finish_case();
    TEST_ASSERT_TRUE_MESSAGE(s_inner_ran, "the interrupt did not nest");
  }
}

static const test_case_t s_cases[] = {
    CASE(c_handler_without_switch),
    CASE(c_handler_with_switch),
    CASE(asm_handler_leaves_through_tk_ret_int),
    CASE(asm_handler_leaves_directly),
    CASE(nested_interrupt_keeps_registers),
};

TEST_SUITE_MAIN("fpu-interrupt", s_cases, 5000)
