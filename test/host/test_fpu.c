/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tasks that use the FPU (TA_FPU), in the kernel with TKERNEL_SUPPORT_FPU. The
// PC has no RISC-V FPU: these tests check where the kernel keeps the registers
// of a task and what it puts there. host-tests checks the kernel without the
// option.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "fpu.h"
#include "task.h"

// The registers of the CPU, in place of kernel/asm/rv32/fpu.S.
static FpuContext s_cpu;
void tkmc_fpu_save(FpuContext *context) { *context = s_cpu; }
void tkmc_fpu_restore(const FpuContext *context) { s_cpu = *context; }
UW tkmc_fpu_disable(void) { return 0; }
void tkmc_fpu_enable(UW fs) { (void)fs; }

void setUp(void) { host_reset(); }
void tearDown(void) {}

// Bytes at the top of the stack of a TA_FPU task, from the top down: the
// registers f0 to f31 and fcsr with the padding to 16 bytes, and the first
// frame.
enum {
  REGISTER_BYTES = 32 * sizeof(tkm_freg) + sizeof(UW),
  CONTEXT_BYTES = sizeof(FpuContext),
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

// tk_get_cpr() and tk_set_cpr(). The packets are in statics, so that
// host_call_in_context() can make the calls.
_Static_assert(TK_SUPPORT_FPU == TRUE && TK_SUPPORT_COP0 == TRUE,
               "the kernel has the FPU, as coprocessor 0");
_Static_assert(sizeof(tkm_freg) == TKERNEL_FPU_FLEN / 8 &&
                   offsetof(T_COPREGS, cop0.fcsr) == 32 * sizeof(tkm_freg),
               "f0 to f31 and fcsr");

enum { TOWARD_ZERO_INEXACT = 0x21 };

// The upper halves, which only registers of 64 bits have, differ too.
static T_COPREGS distinct_registers(UW base) {
  T_COPREGS registers;
  for (UINT i = 0; i < HOST_COUNT(registers.cop0.f); ++i) {
    registers.cop0.f[i] = (tkm_freg)((UD)(0x40080000 + i) << 32 | (base + i));
  }
  registers.cop0.fcsr = TOWARD_ZERO_INEXACT;
  return registers;
}

// What the kernel keeps of the task of s_stack.
static T_COPREGS saved_registers(void) {
  T_COPREGS registers;
  memcpy(&registers, stack_end() - CONTEXT_BYTES, sizeof registers);
  return registers;
}

static void check_registers(const T_COPREGS *expected, const T_COPREGS *actual,
                            const char *where) {
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(expected, actual, REGISTER_BYTES, where);
}

static ID start_task(ATR attribute) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID id = create(attribute, STACK_BYTES);
  TEST_ASSERT_GREATER_THAN(0, id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  return id;
}

static void test_tk_get_cpr_reads_saved_context(void) {
  const ID id = start_task(TA_FPU);
  const T_COPREGS saved = distinct_registers(0x1000);
  memcpy(s_stack + STACK_BYTES - CONTEXT_BYTES, &saved, sizeof saved);
  T_COPREGS read = {0};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_cpr(id, 0, &read));
  check_registers(&saved, &read, "read");
  const T_COPREGS after = saved_registers();
  check_registers(&saved, &after, "saved");
}

static void test_tk_set_cpr_writes_saved_context(void) {
  const ID id = start_task(TA_FPU);
  const T_COPREGS set = distinct_registers(0x2000);
  UB below[STACK_BYTES - CONTEXT_BYTES];
  memcpy(below, s_stack, sizeof below);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_cpr(id, 0, &set));
  const T_COPREGS saved = saved_registers();
  check_registers(&set, &saved, "saved");
  TEST_ASSERT_EQUAL_MEMORY(below, s_stack, sizeof below);
}

// fcsr holds five flags and the rounding modes 0 to 4.
static void test_tk_set_cpr_refuses_bad_fcsr(void) {
  static const struct {
    UW fcsr;
    ER expected;
  } rows[] = {{0x00, E_OK},   {0x9f, E_OK},   {0xa0, E_PAR},      {0xe0, E_PAR},
              {0x100, E_PAR}, {0x121, E_PAR}, {0x80000000, E_PAR}};
  const ID id = start_task(TA_FPU);
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const T_COPREGS before = distinct_registers(0x3000);
    TEST_ASSERT_EQUAL_INT(E_OK, tk_set_cpr(id, 0, &before));
    T_COPREGS set = distinct_registers(0x4000);
    set.cop0.fcsr = rows[i].fcsr;
    TEST_ASSERT_EQUAL_INT(rows[i].expected, tk_set_cpr(id, 0, &set));
    const T_COPREGS after = saved_registers();
    check_registers(rows[i].expected == E_OK ? &set : &before, &after,
                    "the registers of the task");
  }
}

static T_COPREGS s_packet;
static INT s_copno;
static BOOL s_null_packet;

static ER get_cpr(ID tskid) {
  return tk_get_cpr(tskid, s_copno, s_null_packet ? NULL : &s_packet);
}
static ER set_cpr(ID tskid) {
  return tk_set_cpr(tskid, s_copno, s_null_packet ? NULL : &s_packet);
}

// Each row breaks one rule, and the later ones too where that is possible, so
// that a check that moved up gives another error. fcsr is bad in every row,
// which tk_set_cpr() checks last.
static void test_cpr_refusals_in_order(void) {
  typedef enum { LITERAL, CALLER, MISSING, DORMANT, STARTED } target_t;
  static const struct {
    const char *name;
    BOOL in_isr;
    target_t target;
    ID literal;
    INT copno;
    BOOL null_packet;
    ER expected;
  } rows[] = {
      {"from an ISR", TRUE, LITERAL, -1, 1, TRUE, E_CTX},
      {"TSK_SELF from an ISR", TRUE, LITERAL, TSK_SELF, 1, TRUE, E_CTX},
      {"TSK_SELF", FALSE, LITERAL, TSK_SELF, 1, TRUE, E_OBJ},
      {"a negative ID", FALSE, LITERAL, -1, 1, TRUE, E_ID},
      {"an ID past the table", FALSE, LITERAL, CFN_MAX_TSKID + 1, 1, TRUE,
       E_ID},
      {"coprocessor 1 of no task", FALSE, MISSING, 0, 1, FALSE, E_PAR},
      {"coprocessor -1 of no task", FALSE, MISSING, 0, -1, FALSE, E_PAR},
      {"coprocessor 1 of a dormant task", FALSE, DORMANT, 0, 1, FALSE, E_PAR},
      {"no packet for no task", FALSE, MISSING, 0, 0, TRUE, E_PAR},
      {"no task", FALSE, MISSING, 0, 0, FALSE, E_NOEXS},
      {"the ID of the caller", FALSE, CALLER, 0, 0, FALSE, E_OBJ},
      {"a dormant task", FALSE, DORMANT, 0, 0, FALSE, E_OBJ},
      {"a task without TA_FPU", FALSE, STARTED, 0, 0, FALSE, E_PAR},
  };
  static ER (*const calls[])(ID) = {get_cpr, set_cpr};
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const UINT row = i % HOST_COUNT(rows);
    host_reset();
    const ID caller = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(caller);
    const ID dormant = create(0, STACK_BYTES);
    const ID started = host_make_task(HOST_HIGH_PRIORITY);
    const ID ids[] = {rows[row].literal, caller, started + 1, dormant, started};
    s_copno = rows[row].copno;
    s_null_packet = rows[row].null_packet;
    s_packet = distinct_registers(0x5000);
    s_packet.cop0.fcsr = 0x100;
    const T_COPREGS packet = s_packet;
    UB stack[STACK_BYTES];
    memcpy(stack, s_stack, sizeof stack);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        rows[row].expected,
        host_call_in_context(calls[i / HOST_COUNT(rows)], ids[rows[row].target],
                             FALSE, rows[row].in_isr),
        rows[row].name);
    check_registers(&packet, &s_packet, rows[row].name);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(stack, s_stack, sizeof stack,
                                     rows[row].name);
    host_check_kernel_state();
  }
}

static FN s_traced;
static void *record_call(FN code, TD_CALINF *info, ...) {
  (void)info;
  s_traced = code;
  return NULL;
}

static void test_cpr_calls_reach_the_svc_hook(void) {
  const ID id = start_task(TA_FPU);
  T_COPREGS registers;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&(TD_HSVC){.enter = (FP)record_call}));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_cpr(id, 0, &registers));
  TEST_ASSERT_EQUAL_INT(TFN_GET_CPR, s_traced);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_cpr(id, 0, &registers));
  TEST_ASSERT_EQUAL_INT(TFN_SET_CPR, s_traced);
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(NULL));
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
  RUN_TEST(test_tk_get_cpr_reads_saved_context);
  RUN_TEST(test_tk_set_cpr_writes_saved_context);
  RUN_TEST(test_tk_set_cpr_refuses_bad_fcsr);
  RUN_TEST(test_cpr_refusals_in_order);
  RUN_TEST(test_cpr_calls_reach_the_svc_hook);
  return UNITY_END();
}
