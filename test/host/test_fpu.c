/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tasks that use the FPU (TA_FPU), in the kernel with TKERNEL_SUPPORT_FPU. The
// PC has no RISC-V FPU: these tests check where the kernel keeps the registers
// of a task and what it puts there. host-tests checks the kernel without the
// option.

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "fpu.h"
#include "task.h"

// The registers of the CPU, in place of kernel/asm/rv32/fpu.S.
static FpuContext s_cpu;
void tkmc_fpu_save(FpuContext *context) { *context = s_cpu; }
void tkmc_fpu_restore(const FpuContext *context) { s_cpu = *context; }

void setUp(void) { host_reset(); }
void tearDown(void) {}

// Bytes at the top of the stack of a TA_FPU task, from the top down: the
// registers f0 to f31 and fcsr with the padding to 16 bytes, and the first
// frame.
enum {
  REGISTER_BYTES = 33 * 4,
  CONTEXT_BYTES = 144,
  FRAME_BYTES = 128,
  STACK_BYTES = 1024,
  FILL = 0xa5,
};
static _Alignas(16) UB s_stack[STACK_BYTES];

static void entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static ID create(ATR attribute, SZ stksz) {
  return tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF | attribute,
                              .task = (FP)entry,
                              .itskpri = HOST_HIGH_PRIORITY,
                              .stksz = stksz,
                              .bufptr = s_stack});
}

static ID create_fpu_task(void) {
  const ID id = create(TA_FPU, STACK_BYTES);
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static const UB *stack_end(void) { return s_stack + STACK_BYTES; }

static void check_context_is_zero(void) {
  TEST_ASSERT_EACH_EQUAL_HEX8(0, stack_end() - CONTEXT_BYTES, REGISTER_BYTES);
}

static void test_tk_cre_tsk_accepts_ta_fpu(void) {
  TEST_ASSERT_GREATER_THAN(0, create(TA_FPU, STACK_BYTES));
  TEST_ASSERT_EQUAL_HEX32(TA_COP0, TA_FPU);
}

static void test_tk_cre_tsk_refuses_ta_cop1_to_cop3(void) {
  static const ATR attributes[] = {TA_COP1, TA_COP2, TA_COP3};
  for (UINT i = 0; i < HOST_COUNT(attributes); ++i) {
    TEST_ASSERT_EQUAL_INT(E_RSATR, create(attributes[i], STACK_BYTES));
    TEST_ASSERT_EQUAL_INT(E_RSATR, create(TA_FPU | attributes[i], STACK_BYTES));
  }
}

static void test_ta_fpu_stack_must_hold_context_and_frame(void) {
  TEST_ASSERT_EQUAL_INT(E_PAR, create(TA_FPU, CONTEXT_BYTES + FRAME_BYTES));
  TEST_ASSERT_GREATER_THAN(0, create(TA_FPU, CONTEXT_BYTES + FRAME_BYTES + 16));
}

static void test_ta_fpu_context_is_above_first_frame(void) {
  const TCB *tcb = &tkmc_tcbs[create_fpu_task() - 1];
  TEST_ASSERT_EQUAL_PTR(stack_end() - CONTEXT_BYTES - FRAME_BYTES,
                        tcb->initial_sp);
  TEST_ASSERT_EQUAL_PTR(tcb->initial_sp, tcb->sp);
  // The buffer that td_ref_tsk() reports is still the whole one.
  TEST_ASSERT_EQUAL_PTR(stack_end(), tcb->stack_end);
  TEST_ASSERT_EQUAL_INT(STACK_BYTES, tcb->stksz);
}

static void test_tk_sta_tsk_clears_fpu_context(void) {
  memset(s_stack, FILL, sizeof s_stack);
  const ID id = create_fpu_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  check_context_is_zero();
  host_check_kernel_queues();
}

static void test_restart_clears_fpu_context(void) {
  const ID id = create_fpu_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(id));
  memset(s_stack, FILL, sizeof s_stack);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  check_context_is_zero();
}

static void test_task_without_ta_fpu_keeps_its_stack_layout(void) {
  memset(s_stack, FILL, sizeof s_stack);
  const ID id = create(0, STACK_BYTES);
  TEST_ASSERT_GREATER_THAN(0, id);
  TEST_ASSERT_EQUAL_PTR(stack_end() - FRAME_BYTES,
                        tkmc_tcbs[id - 1].initial_sp);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  // The top word is the last one of the frame, and not of a cleared context.
  UINT top;
  memcpy(&top, stack_end() - sizeof top, sizeof top);
  TEST_ASSERT_EQUAL_HEX32(0xdeadbeef, top);
  TEST_ASSERT_EACH_EQUAL_HEX8(FILL, s_stack, STACK_BYTES - FRAME_BYTES);
}

// The tasks of the switches. Each has its own stack, so that a save into the
// wrong one shows.
enum { NO_TASK, PLAIN, FPU, TASKS };
static _Alignas(16) UB s_stacks[TASKS][STACK_BYTES];

static const TCB *create_on(UINT which) {
  if (which == NO_TASK) {
    return NULL;
  }
  const ID id = tk_cre_tsk(&(T_CTSK){
      .tskatr = TA_HLNG | TA_USERBUF | (which == PLAIN ? 0 : (ATR)TA_FPU),
      .task = (FP)entry,
      .itskpri = HOST_HIGH_PRIORITY,
      .stksz = STACK_BYTES,
      .bufptr = s_stacks[which]});
  TEST_ASSERT_GREATER_THAN(0, id);
  return &tkmc_tcbs[id - 1];
}

// The registers that are in the CPU, and those that the next task had.
enum { IN_CPU = 0x11, OF_NEXT = 0x22, OLD = 0x33, MSTATUS_FS = 3 << 13 };

static void test_switch_moves_registers_of_ta_fpu_tasks_only(void) {
  for (UINT from = NO_TASK; from <= FPU; ++from) {
    for (UINT to = PLAIN; to <= FPU; ++to) {
      host_reset();
      const TCB *before = create_on(from);
      memset(s_stacks, OLD, sizeof s_stacks);
      // A second stack of the same kind, for a switch from FPU to FPU.
      memset(s_stack, OF_NEXT, sizeof s_stack);
      const ID id = create(to == FPU ? TA_FPU : 0, STACK_BYTES);
      TEST_ASSERT_GREATER_THAN(0, id);
      memset(&s_cpu, IN_CPU, sizeof s_cpu);

      tkmc_fpu_switch(before, &tkmc_tcbs[id - 1]);

      if (from == FPU) {
        TEST_ASSERT_EACH_EQUAL_HEX8(IN_CPU,
                                    s_stacks[FPU] + STACK_BYTES - CONTEXT_BYTES,
                                    REGISTER_BYTES);
        TEST_ASSERT_EACH_EQUAL_HEX8(OLD, s_stacks[FPU],
                                    STACK_BYTES - CONTEXT_BYTES);
      } else {
        TEST_ASSERT_EACH_EQUAL_HEX8(OLD, s_stacks, sizeof s_stacks);
      }
      TEST_ASSERT_EACH_EQUAL_HEX8(to == FPU ? OF_NEXT : IN_CPU, &s_cpu,
                                  REGISTER_BYTES);
      TEST_ASSERT_EACH_EQUAL_HEX8(OF_NEXT, s_stack, STACK_BYTES);
      TEST_ASSERT_EQUAL_HEX32(to == FPU ? MSTATUS_FS : 0, tkmc_fpu_fs);
    }
  }
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  RUN_TEST(test_tk_cre_tsk_accepts_ta_fpu);
  RUN_TEST(test_tk_cre_tsk_refuses_ta_cop1_to_cop3);
  RUN_TEST(test_ta_fpu_stack_must_hold_context_and_frame);
  RUN_TEST(test_ta_fpu_context_is_above_first_frame);
  RUN_TEST(test_tk_sta_tsk_clears_fpu_context);
  RUN_TEST(test_restart_clears_fpu_context);
  RUN_TEST(test_task_without_ta_fpu_keeps_its_stack_layout);
  RUN_TEST(test_switch_moves_registers_of_ta_fpu_tasks_only);
  return UNITY_END();
}
