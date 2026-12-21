/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// SetCtrlIntLevel() and GetCtrlIntLevel() on the PLIC of the QEMU machine. The
// source is the transmitter-empty interrupt of the UART, raised and cleared by
// software as in interrupt.c. A source gets through when its priority is at
// least the level; the cases show that it is held back below the level, that it
// is served once the level is lowered, and what a handler sees and leaves.
//
// Each case ends with clean_up() before its asserts where it can: a failed
// assert ends the case task and would leave the level or the source for the
// next case, which sets both again.

#include <tk/tkernel.h>
#include <unity.h>

#include "qemu_virt.h"
#include "runner.h"

enum {
  WAIT_MS = 400,
  HOLD_MS = 100, // How long a held back source is watched.
  UART_LEVEL = 3,
};

static volatile UINT s_hits;
static volatile INT s_level_in_handler;
static volatile INT s_level_after_lowering;

static void uart_handler(UINT intno) {
  (void)intno;
  out_b(UART_IER, 0);
  s_level_in_handler = GetCtrlIntLevel();
  s_hits += 1;
}

// Tries to lower the level below its own priority, then to raise it to DI.
static void level_setting_handler(UINT intno) {
  uart_handler(intno);
  SetCtrlIntLevel(INTLEVEL_EI);
  s_level_after_lowering = GetCtrlIntLevel();
  SetCtrlIntLevel(INTLEVEL_DI);
}

static void clean_up(void) {
  out_b(UART_IER, 0);
  SetCtrlIntLevel(INTLEVEL_EI);
  DisableInt(UART_IRQ);
  tk_def_int(UART_IRQ, NULL);
}

static void arm(FP handler, INT priority) {
  s_hits = 0;
  s_level_in_handler = 0;
  s_level_after_lowering = 0;
  T_DINT dint = {.intatr = TA_HLNG, .inthdr = handler};
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(UART_IRQ, &dint));
  EnableInt(UART_IRQ, priority);
}

// Raises the source and waits until the PLIC holds it, so that "no handler
// ran" below means "held back" and not "not raised yet".
static BOOL raise_and_wait_pending(void) {
  out_b(UART_IER, IER_THRE);
  return TEST_WAIT_UNTIL(CheckInt(UART_IRQ), WAIT_MS);
}

static void a_source_below_the_level_waits_until_the_level_is_lowered(void) {
  arm((FP)uart_handler, UART_LEVEL);
  SetCtrlIntLevel(UART_LEVEL + 1);
  const BOOL raised = raise_and_wait_pending();
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(HOLD_MS));
  const UINT hits_while_held = s_hits;
  SetCtrlIntLevel(UART_LEVEL);
  const BOOL served = TEST_WAIT_UNTIL(s_hits >= 1, WAIT_MS);
  clean_up();
  TEST_ASSERT_TRUE_MESSAGE(raised, "the source was never raised");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, hits_while_held,
                                 "a source below the level got through");
  TEST_ASSERT_TRUE_MESSAGE(served, "a source at the level did not get through");
}

static void the_level_di_holds_back_every_source_until_ei(void) {
  arm((FP)uart_handler, PLIC_MAX_PRIORITY);
  SetCtrlIntLevel(INTLEVEL_DI);
  const BOOL raised = raise_and_wait_pending();
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(HOLD_MS));
  const UINT hits_while_held = s_hits;
  SetCtrlIntLevel(INTLEVEL_EI);
  const BOOL served = TEST_WAIT_UNTIL(s_hits >= 1, WAIT_MS);
  clean_up();
  TEST_ASSERT_TRUE_MESSAGE(raised, "the source was never raised");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, hits_while_held,
                                 "INTLEVEL_DI let a source through");
  TEST_ASSERT_TRUE_MESSAGE(served, "INTLEVEL_EI did not let it through");
}

static void the_level_ei_lets_the_lowest_priority_through(void) {
  arm((FP)uart_handler, PLIC_LOWEST_LEVEL);
  SetCtrlIntLevel(INTLEVEL_EI);
  out_b(UART_IER, IER_THRE);
  const BOOL served = TEST_WAIT_UNTIL(s_hits >= 1, WAIT_MS);
  clean_up();
  TEST_ASSERT_TRUE(served);
}

static void get_level_returns_what_was_set_in_a_task(void) {
  INT seen[INTLEVEL_DI - INTLEVEL_EI + 1];
  for (INT level = INTLEVEL_EI; level <= INTLEVEL_DI; ++level) {
    SetCtrlIntLevel(level);
    seen[level - INTLEVEL_EI] = GetCtrlIntLevel();
  }
  clean_up();
  for (INT level = INTLEVEL_EI; level <= INTLEVEL_DI; ++level) {
    TEST_ASSERT_EQUAL_INT(level, seen[level - INTLEVEL_EI]);
  }
  TEST_ASSERT_EQUAL_INT(INTLEVEL_EI, GetCtrlIntLevel());
}

// While a handler runs, the threshold is the priority of its source, which is
// the level above it: a source of the same priority is held back. The level
// that a handler sets ends with the handler.
static void a_handler_sees_its_priority_and_leaves_the_level_it_found(void) {
  arm((FP)level_setting_handler, UART_LEVEL);
  SetCtrlIntLevel(UART_LEVEL - 1);
  out_b(UART_IER, IER_THRE);
  const BOOL served = TEST_WAIT_UNTIL(s_hits >= 1, WAIT_MS);
  const INT level_after = GetCtrlIntLevel();
  clean_up();
  TEST_ASSERT_TRUE_MESSAGE(served, "the handler did not run");
  TEST_ASSERT_EQUAL_INT_MESSAGE(UART_LEVEL + 1, s_level_in_handler,
                                "the level in the handler");
  TEST_ASSERT_EQUAL_INT_MESSAGE(UART_LEVEL + 1, s_level_after_lowering,
                                "a handler lowered the level below its own");
  TEST_ASSERT_EQUAL_INT_MESSAGE(UART_LEVEL - 1, level_after,
                                "the handler's level outlived it");
}

static const test_case_t s_cases[] = {
    CASE(a_source_below_the_level_waits_until_the_level_is_lowered),
    CASE(the_level_di_holds_back_every_source_until_ei),
    CASE(the_level_ei_lets_the_lowest_priority_through),
    CASE(get_level_returns_what_was_set_in_a_task),
    CASE(a_handler_sees_its_priority_and_leaves_the_level_it_found),
};

TEST_SUITE_MAIN("int-level", s_cases, 5000)
