/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// What tk_cre_tsk() refuses on the target. The rules are checked on the PC as
// well (test/host/test_task.c); what only this suite shows is the
// address arithmetic of the target: on RV32 the stack end wraps around at 32
// bits, on the PC at 64.
//
// A refusal leaves the free list unchanged, so the next free TCB is still the
// one that was next. Nothing here starts a task: tk_cre_tsk() writes nothing to
// the stack, and the frame is the business of tk_sta_tsk().
//
// Each case isolates a rule or checks which error wins when rules overlap.
// There is one case per input: a failed assert ends its case, and
// the cases after it would be hidden in a case that held them all.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "task.h"

extern tkmc_list_head tkmc_free_tcb;

enum {
  FRAME_BYTES = 32 * sizeof(tkm_ureg),
  STACK_ALIGN = 16,
  LEAST_STACK_BYTES = FRAME_BYTES + STACK_ALIGN,
};

// -nostdinc rules out <stdint.h>; this is the integer type as wide as a
// pointer.
typedef __UINTPTR_TYPE__ addr_t;
#define ADDR_MAX ((addr_t) - 1)

static _Alignas(STACK_ALIGN) UW s_stack[256 * TEST_STACK_SCALE];

static void entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static T_CTSK packet(PRI itskpri, void *bufptr, SZ stksz) {
  return (T_CTSK){.exinf = NULL,
                  .tskatr = TA_HLNG | TA_USERBUF,
                  .task = (FP)entry,
                  .itskpri = itskpri,
                  .stksz = stksz,
                  .bufptr = bufptr};
}

static void check_refused(CONST T_CTSK *pk, ER expected) {
  tkmc_list_head *next_free = tkmc_free_tcb.next;
  TEST_ASSERT_EQUAL(expected, tk_cre_tsk(pk));
  TEST_ASSERT_EQUAL_PTR(next_free, tkmc_free_tcb.next);
}

static void tk_cre_tsk_refuses_priority_zero(void) {
  T_CTSK pk = packet(0, s_stack, sizeof(s_stack));
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_priority_above_lowest(void) {
  T_CTSK pk = packet(CFN_MAX_PRI + 1, s_stack, sizeof(s_stack));
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_null_entry(void) {
  T_CTSK pk = packet(2, s_stack, sizeof(s_stack));
  pk.task = NULL;
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_null_buffer(void) {
  // From address 0 the least stack ends on a boundary and holds the frame.
  T_CTSK pk = packet(2, NULL, LEAST_STACK_BYTES);
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_stack_size_16(void) {
  T_CTSK pk = packet(2, s_stack, 16);
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_stack_size_112(void) {
  T_CTSK pk = packet(2, s_stack, 112);
  check_refused(&pk, E_PAR);
}

// The frame fits exactly, and nothing is left for the task.
static void tk_cre_tsk_refuses_stack_size_equal_to_frame(void) {
  T_CTSK pk = packet(2, s_stack, FRAME_BYTES);
  check_refused(&pk, E_PAR);
}

// The start is on a boundary, so the rule that matters is the one about the
// end.
// From a low address the end of a negative size does not wrap and is aligned,
// so only the size rule can refuse it. (From a RAM address the overflow check
// refuses it too.) The address is not used as memory.
static void tk_cre_tsk_refuses_negative_size_at_low_address(void) {
  T_CTSK pk = packet(2, (void *)0x1000, -2147483647 - 1);
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_end_not_on_16_byte_boundary(void) {
  T_CTSK pk = packet(2, s_stack, 520);
  check_refused(&pk, E_PAR);
}

// The least stack, at the top of the address space, ends just past it, which is
// 0 after the wrap; it is aligned and large enough. The address is not used as
// memory.
static void tk_cre_tsk_refuses_end_wrapping_around_address_space(void) {
  T_CTSK pk = packet(2, (void *)(addr_t)(ADDR_MAX - (LEAST_STACK_BYTES - 1)),
                     LEAST_STACK_BYTES);
  check_refused(&pk, E_PAR);
}

static void tk_cre_tsk_refuses_separate_user_stack(void) {
  T_CTSK pk = packet(2, s_stack, sizeof(s_stack));
  pk.tskatr |= TA_USERSTACK;
  check_refused(&pk, E_NOSPT);
}

static void tk_cre_tsk_refuses_separate_system_stack_size(void) {
  T_CTSK pk = packet(2, s_stack, sizeof(s_stack));
  pk.tskatr |= TA_SSTKSZ;
  check_refused(&pk, E_RSATR);
}

static void tk_cre_tsk_checks_reserved_bits_before_unsupported_stack(void) {
  T_CTSK pk = packet(2, s_stack, sizeof(s_stack));
  pk.tskatr |= TA_SSTKSZ | TA_USERSTACK;
  check_refused(&pk, E_RSATR);
}

static void tk_cre_tsk_smallest_stack_takes_next_free_slot(void) {
  ID expected = tkmc_list_first_entry(&tkmc_free_tcb, TCB, head)->tskid;

  // The refusals above, and one more here, left the free list as it was.
  T_CTSK refused = packet(0, s_stack, sizeof(s_stack));
  check_refused(&refused, E_PAR);

  T_CTSK pk = packet(2, s_stack, LEAST_STACK_BYTES);
  TEST_ASSERT_EQUAL(expected, tk_cre_tsk(&pk));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(expected));
}

static const test_case_t s_cases[] = {
    CASE(tk_cre_tsk_refuses_priority_zero),
    CASE(tk_cre_tsk_refuses_priority_above_lowest),
    CASE(tk_cre_tsk_refuses_null_entry),
    CASE(tk_cre_tsk_refuses_null_buffer),
    CASE(tk_cre_tsk_refuses_stack_size_16),
    CASE(tk_cre_tsk_refuses_stack_size_112),
    CASE(tk_cre_tsk_refuses_stack_size_equal_to_frame),
    CASE(tk_cre_tsk_refuses_negative_size_at_low_address),
    CASE(tk_cre_tsk_refuses_end_not_on_16_byte_boundary),
    CASE(tk_cre_tsk_refuses_end_wrapping_around_address_space),
    CASE(tk_cre_tsk_refuses_separate_user_stack),
    CASE(tk_cre_tsk_refuses_separate_system_stack_size),
    CASE(tk_cre_tsk_checks_reserved_bits_before_unsupported_stack),
    CASE(tk_cre_tsk_smallest_stack_takes_next_free_slot),
};

TEST_SUITE_MAIN("task-create", s_cases, 5000)
