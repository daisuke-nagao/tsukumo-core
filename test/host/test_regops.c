/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The task register calls: tk_get_reg() reads and tk_set_reg() writes the
// registers that a task that is not running has saved, and td_get_reg() and
// td_set_reg() do the same for a debugger. The tests use the calls as an
// application does and compare what they return with what was set, or, for a
// task that has not run, with what the start of a task is documented to leave
// in the registers. That the task then runs with the registers set is for the
// regops QEMU suite.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

// The calls under test with the packets in statics, so that the table tests
// can pass them to host_call_in_context().
static T_REGS s_regs;
static T_EIT s_eit;
static T_CREGS s_cregs;

static ER get_all(ID tskid) {
  return tk_get_reg(tskid, &s_regs, &s_eit, &s_cregs);
}
static ER set_all(ID tskid) {
  return tk_set_reg(tskid, &s_regs, &s_eit, &s_cregs);
}
static ER td_get_all(ID tskid) {
  return td_get_reg(tskid, &s_regs, &s_eit, &s_cregs);
}
static ER td_set_all(ID tskid) {
  return td_set_reg(tskid, &s_regs, &s_eit, &s_cregs);
}

static void entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

// Registers whose values differ in every field, so that a field that is
// copied to or from a neighbour shows.
static T_REGS distinct_regs(UW base) {
  return (T_REGS){
      .ra = base + 0,
      .t0 = base + 1,
      .t1 = base + 2,
      .t2 = base + 3,
      .s0 = base + 4,
      .s1 = base + 5,
      .a0 = base + 6,
      .a1 = base + 7,
      .a2 = base + 8,
      .a3 = base + 9,
      .a4 = base + 10,
      .a5 = base + 11,
      .a6 = base + 12,
      .a7 = base + 13,
      .s2 = base + 14,
      .s3 = base + 15,
      .s4 = base + 16,
      .s5 = base + 17,
      .s6 = base + 18,
      .s7 = base + 19,
      .s8 = base + 20,
      .s9 = base + 21,
      .s10 = base + 22,
      .s11 = base + 23,
      .t3 = base + 24,
      .t4 = base + 25,
      .t5 = base + 26,
      .t6 = base + 27,
  };
}

static UW stack_top(const void *buffer, SZ size) {
  return (UW)((const char *)buffer + size);
}

static _Alignas(16) UW s_stack[64];

// A started task that has not run: it is ready, below the caller.
static ID start_task(UW stacd, void *exinf) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = exinf,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)entry,
                                     .itskpri = 9,
                                     .stksz = sizeof s_stack,
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, (INT)stacd));
  return id;
}

static void test_a_task_that_has_not_run_has_the_registers_of_its_start(void) {
  host_reset();
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  int marker;
  const ID id = start_task(0x1234, &marker);

  memset(&s_regs, 0, sizeof s_regs);
  memset(&s_eit, 0, sizeof s_eit);
  memset(&s_cregs, 0, sizeof s_cregs);
  TEST_ASSERT_EQUAL(E_OK, get_all(id));

  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x1234, s_regs.a0,
                                  "stacd is the first argument");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE((UW)&marker, s_regs.a1,
                                  "exinf is the second argument");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE((UW)tk_ext_tsk, s_regs.ra,
                                  "the task ends if it returns");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE((UW)entry, s_eit.pc,
                                  "the task starts at its function");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(stack_top(s_stack, sizeof s_stack),
                                  s_cregs.sp,
                                  "the stack pointer is the end of the stack");
  host_check_kernel_state();
}

// A task is ready, waits, or is suspended: the calls work on its saved
// registers in each state and leave the state as it is.
static void
test_registers_set_are_the_registers_got_in_every_state_of_a_task(void) {
  static const struct {
    const char *name;
    host_target_t target;
    BOOL suspend;
  } rows[] = {
      {"a ready task", HOST_TARGET_READY, FALSE},
      {"a waiting task", HOST_TARGET_WAITING, FALSE},
      {"a suspended task", HOST_TARGET_READY, TRUE},
      {"a waiting and suspended task", HOST_TARGET_WAITING, TRUE},
  };
  for (UINT row = 0; row < HOST_COUNT(rows); ++row) {
    for (UINT off = 0; off < 2; ++off) {
      char where[64];
      snprintf(where, sizeof where, "%s, interrupts %s", rows[row].name,
               off ? "off" : "on");
      host_reset();
      const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
      const ID id = host_target_id(&scene, rows[row].target, 0);
      if (rows[row].suspend) {
        TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(id));
      }
      const UINT state = host_refer(id).tskstat;

      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, host_call_in_context(get_all, id, off, FALSE), where);
      const T_CREGS cregs = s_cregs;
      s_regs = distinct_regs(0x100);
      s_eit.pc = 0x8000200;
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, host_call_in_context(set_all, id, off, FALSE), where);
      const T_REGS set = s_regs;
      const T_EIT set_eit = s_eit;
      memset(&s_regs, 0, sizeof s_regs);
      memset(&s_eit, 0, sizeof s_eit);
      memset(&s_cregs, 0, sizeof s_cregs);
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, host_call_in_context(get_all, id, off, FALSE), where);

      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&set, &s_regs, sizeof set, where);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(set_eit.pc, s_eit.pc, where);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(cregs.sp, s_cregs.sp, where);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(state, host_refer(id).tskstat, where);
      host_check_kernel_state();
    }
  }
}

// Registers of two tasks are kept apart, and a set changes only the packets
// that are given.
static void test_a_set_changes_only_the_task_and_the_packets_given(void) {
  host_reset();
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  TEST_ASSERT_EQUAL(E_OK, get_all(scene.ready));
  const T_REGS ready_regs = s_regs;
  TEST_ASSERT_EQUAL(E_OK, get_all(scene.waiting));
  const T_REGS waiting_regs = s_regs;
  const T_EIT waiting_eit = s_eit;

  // Only the EIT packet: the general registers stay.
  const T_EIT only_eit = {.pc = 0x8000400};
  TEST_ASSERT_EQUAL(E_OK, tk_set_reg(scene.ready, NULL, &only_eit, NULL));
  TEST_ASSERT_EQUAL(E_OK, get_all(scene.ready));
  TEST_ASSERT_EQUAL_MEMORY(&ready_regs, &s_regs, sizeof s_regs);
  TEST_ASSERT_EQUAL_HEX32(only_eit.pc, s_eit.pc);

  // Only the general registers: the pc stays.
  const T_REGS only_regs = distinct_regs(0x300);
  TEST_ASSERT_EQUAL(E_OK, tk_set_reg(scene.ready, &only_regs, NULL, NULL));
  TEST_ASSERT_EQUAL(E_OK, get_all(scene.ready));
  TEST_ASSERT_EQUAL_MEMORY(&only_regs, &s_regs, sizeof s_regs);
  TEST_ASSERT_EQUAL_HEX32(only_eit.pc, s_eit.pc);

  // The other task has the registers it had.
  TEST_ASSERT_EQUAL(E_OK, get_all(scene.waiting));
  TEST_ASSERT_EQUAL_MEMORY(&waiting_regs, &s_regs, sizeof s_regs);
  TEST_ASSERT_EQUAL_HEX32(waiting_eit.pc, s_eit.pc);
  host_check_kernel_state();
}

static void test_a_get_writes_only_the_packets_given(void) {
  host_reset();
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  const T_REGS untouched = distinct_regs(0x500);
  s_regs = untouched;
  s_eit.pc = 0xAAAAAAAA;
  s_cregs.sp = 0xBBBBBBBB;

  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(scene.ready, NULL, NULL, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(scene.ready, NULL, &s_eit, NULL));
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&untouched, &s_regs, sizeof s_regs, "regs");
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0xAAAAAAAA, s_eit.pc, "pc is written");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xBBBBBBBB, s_cregs.sp, "sp is not");

  s_eit.pc = 0xAAAAAAAA;
  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(scene.ready, NULL, NULL, &s_cregs));
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xAAAAAAAA, s_eit.pc, "pc is not");
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0xBBBBBBBB, s_cregs.sp, "sp is written");

  s_cregs.sp = 0xBBBBBBBB;
  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(scene.ready, &s_regs, NULL, NULL));
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, memcmp(&untouched, &s_regs, sizeof s_regs),
                                "regs are written");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xAAAAAAAA, s_eit.pc, "pc is not");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xBBBBBBBB, s_cregs.sp, "sp is not");
}

typedef ER (*call_t)(ID);

// The 32 words of the frame that a task has saved, if it has a frame.
static BOOL read_frame(ID tskid, UW frame[32]) {
  if (tskid < 1 || tskid > CFN_MAX_TSKID) {
    return FALSE;
  }
  const TCB *tcb = host_tcb(tskid);
  if (tcb->tskstat == TTS_NOEXS || tcb->sp == NULL) {
    return FALSE;
  }
  memcpy(frame, tcb->sp, 32 * sizeof(UW));
  return TRUE;
}

// One row of a table of refusals: builds the scene, makes the call in the
// context, and checks that it gave the result and changed nothing: neither the
// tables of the kernel, nor the frame the task has saved on its stack, nor, for
// a get, the packets.
static void expect_refusal(call_t call, BOOL is_get, const char *where,
                           host_caller_t caller, host_target_t target,
                           ID literal, ER expected, BOOL interrupts_off) {
  host_reset();
  const host_scene_t scene = host_build_scene(caller);
  const ID id = host_target_id(&scene, target, literal);
  s_regs = distinct_regs(0x700);
  s_eit.pc = 0x8000600;
  s_cregs.sp = 0;
  const T_REGS regs_in = s_regs;
  UW frame_before[32] = {0};
  const BOOL has_frame = read_frame(id, frame_before);
  host_snapshot_t before;
  host_take_snapshot(&before);

  const ER result =
      host_call_in_context(call, id, interrupts_off, caller == HOST_CALLER_ISR);

  TEST_ASSERT_EQUAL_MESSAGE(expected, result, where);
  host_assert_unchanged(&before, where);
  // The saved frame lies on the stack of the task, which the snapshot of the
  // tables does not hold.
  UW frame_after[32] = {0};
  TEST_ASSERT_EQUAL_MESSAGE(has_frame, read_frame(id, frame_after), where);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(frame_before, frame_after,
                                   sizeof frame_before, where);
  if (is_get) {
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&regs_in, &s_regs, sizeof s_regs,
                                     "a refused get writes no registers");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x8000600, s_eit.pc,
                                    "a refused get writes no pc");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0, s_cregs.sp,
                                    "a refused get writes no sp");
  }
  host_check_kernel_state();
}

// A call is refused in this order: the context (E_CTX), the ID (E_ID, and E_OBJ
// for the calling task), then the task (E_NOEXS, E_OBJ for a dormant task). A
// refusal changes nothing.
static void test_get_and_set_refuse_bad_calls_and_change_nothing(void) {
  static const struct {
    const char *name;
    host_caller_t caller;
    host_target_t target;
    ID literal;
    ER expected;
  } rows[] = {
      {"a negative ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, -1, E_ID},
      {"the smallest ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, INT_MIN, E_ID},
      {"an ID past the table", HOST_CALLER_TASK, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"TSK_SELF from a task", HOST_CALLER_TASK, HOST_TARGET_LITERAL, TSK_SELF,
       E_OBJ},
      {"the ID of the calling task", HOST_CALLER_TASK, HOST_TARGET_RUNNING, 0,
       E_OBJ},
      {"a task that does not exist", HOST_CALLER_TASK, HOST_TARGET_MISSING, 0,
       E_NOEXS},
      {"a dormant task", HOST_CALLER_TASK, HOST_TARGET_DORMANT, 0, E_OBJ},
      {"a ready task from an ISR", HOST_CALLER_ISR, HOST_TARGET_READY, 0,
       E_CTX},
      {"TSK_SELF from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL, TSK_SELF,
       E_CTX},
      {"an ID past the table from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_CTX},
      {"a task that does not exist from an ISR", HOST_CALLER_ISR,
       HOST_TARGET_MISSING, 0, E_CTX},
      {"TSK_SELF before the first task", HOST_CALLER_NONE, HOST_TARGET_LITERAL,
       TSK_SELF, E_ID},
      {"a dormant task before the first task", HOST_CALLER_NONE,
       HOST_TARGET_DORMANT, 0, E_OBJ},
  };
  static const call_t calls[] = {get_all, set_all};
  static const char *const call_names[] = {"tk_get_reg", "tk_set_reg"};
  for (UINT call = 0; call < 2; ++call) {
    for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
      const BOOL off = i >= HOST_COUNT(rows);
      const UINT row = i % HOST_COUNT(rows);
      char where[128];
      snprintf(where, sizeof where, "%s, %s, interrupts %s", call_names[call],
               rows[row].name, off ? "off" : "on");

      expect_refusal(calls[call], call == 0, where, rows[row].caller,
                     rows[row].target, rows[row].literal, rows[row].expected,
                     off);
    }
  }
}

// The debugger calls refuse in the order of the task register calls, except
// that an ISR is not refused: TSK_SELF is then an ID that no task has (E_ID),
// and the task the ISR interrupted is the one that runs (E_OBJ).
static void test_td_get_and_set_refuse_bad_calls_and_change_nothing(void) {
  static const struct {
    const char *name;
    host_caller_t caller;
    host_target_t target;
    ID literal;
    ER expected;
  } rows[] = {
      {"a negative ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, -1, E_ID},
      {"an ID past the table", HOST_CALLER_TASK, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"TSK_SELF from a task", HOST_CALLER_TASK, HOST_TARGET_LITERAL, TSK_SELF,
       E_OBJ},
      {"the ID of the calling task", HOST_CALLER_TASK, HOST_TARGET_RUNNING, 0,
       E_OBJ},
      {"a task that does not exist", HOST_CALLER_TASK, HOST_TARGET_MISSING, 0,
       E_NOEXS},
      {"a dormant task", HOST_CALLER_TASK, HOST_TARGET_DORMANT, 0, E_OBJ},
      {"TSK_SELF from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL, TSK_SELF,
       E_ID},
      {"a negative ID from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL, -1,
       E_ID},
      {"an ID past the table from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"the task the ISR interrupted", HOST_CALLER_ISR, HOST_TARGET_RUNNING, 0,
       E_OBJ},
      {"a task that does not exist from an ISR", HOST_CALLER_ISR,
       HOST_TARGET_MISSING, 0, E_NOEXS},
      {"a dormant task from an ISR", HOST_CALLER_ISR, HOST_TARGET_DORMANT, 0,
       E_OBJ},
      {"TSK_SELF before the first task", HOST_CALLER_NONE, HOST_TARGET_LITERAL,
       TSK_SELF, E_ID},
      {"a dormant task before the first task", HOST_CALLER_NONE,
       HOST_TARGET_DORMANT, 0, E_OBJ},
  };
  static const call_t calls[] = {td_get_all, td_set_all};
  static const char *const call_names[] = {"td_get_reg", "td_set_reg"};
  for (UINT call = 0; call < 2; ++call) {
    for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
      const BOOL off = i >= HOST_COUNT(rows);
      const UINT row = i % HOST_COUNT(rows);
      char where[128];
      snprintf(where, sizeof where, "%s, %s, interrupts %s", call_names[call],
               rows[row].name, off ? "off" : "on");
      expect_refusal(calls[call], call == 0, where, rows[row].caller,
                     rows[row].target, rows[row].literal, rows[row].expected,
                     off);
    }
  }
}

// A debugger reads and writes the registers of a task from a task or from an
// ISR, with interrupts on or off, as tk_get_reg() and tk_set_reg() do from a
// task: what td_set_reg() sets is what both get calls give, and td_get_reg()
// gives what tk_get_reg() gives.
static void
test_td_calls_give_and_take_what_the_tk_calls_do_in_any_context(void) {
  for (UINT in_isr = 0; in_isr < 2; ++in_isr) {
    for (UINT off = 0; off < 2; ++off) {
      for (UINT target = 0; target < 2; ++target) {
        char where[64];
        snprintf(where, sizeof where, "%s, interrupts %s, %s task",
                 in_isr ? "an ISR" : "a task", off ? "off" : "on",
                 target ? "a waiting" : "a ready");
        host_reset();
        const host_scene_t scene =
            host_build_scene(in_isr ? HOST_CALLER_ISR : HOST_CALLER_TASK);
        const ID id = target ? scene.waiting : scene.ready;
        TEST_ASSERT_EQUAL_MESSAGE(E_OK, get_all(id), where);
        const T_REGS tk_regs = s_regs;
        const T_EIT tk_eit = s_eit;
        const T_CREGS tk_cregs = s_cregs;
        memset(&s_regs, 0xEE, sizeof s_regs);
        memset(&s_eit, 0xEE, sizeof s_eit);
        memset(&s_cregs, 0xEE, sizeof s_cregs);

        TEST_ASSERT_EQUAL_MESSAGE(
            E_OK, host_call_in_context(td_get_all, id, off, in_isr), where);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&tk_regs, &s_regs, sizeof s_regs,
                                         where);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(tk_eit.pc, s_eit.pc, where);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(tk_cregs.sp, s_cregs.sp, where);

        s_regs = distinct_regs(0xB00);
        s_eit.pc = tk_eit.pc + 2;
        const T_REGS set = s_regs;
        const T_EIT set_eit = s_eit;
        TEST_ASSERT_EQUAL_MESSAGE(
            E_OK, host_call_in_context(td_set_all, id, off, in_isr), where);
        memset(&s_regs, 0, sizeof s_regs);
        memset(&s_eit, 0, sizeof s_eit);
        memset(&s_cregs, 0, sizeof s_cregs);
        TEST_ASSERT_EQUAL_MESSAGE(E_OK, get_all(id), where);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&set, &s_regs, sizeof set, where);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(set_eit.pc, s_eit.pc, where);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(tk_cregs.sp, s_cregs.sp, where);
        host_check_kernel_state();
      }
    }
  }
}

// td_set_reg() refuses the values that tk_set_reg() does, also from an ISR and
// with interrupts off, and writes none of the packets.
static void test_td_set_refuses_an_odd_pc_and_another_sp_from_an_isr(void) {
  for (UINT i = 0; i < 4; ++i) {
    const UINT row = i % 2;
    const BOOL off = i >= 2;
    host_reset();
    const host_scene_t scene = host_build_scene(HOST_CALLER_ISR);
    TEST_ASSERT_EQUAL(E_OK, get_all(scene.ready));
    s_eit.pc |= row ? 0U : 1U;
    s_cregs.sp += row ? 16 : 0;
    s_regs = distinct_regs(0xC00);
    UW frame_before[32];
    TEST_ASSERT_TRUE(read_frame(scene.ready, frame_before));

    TEST_ASSERT_EQUAL(E_PAR,
                      host_call_in_context(td_set_all, scene.ready, off, TRUE));

    UW frame_after[32];
    TEST_ASSERT_TRUE(read_frame(scene.ready, frame_after));
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(frame_before, frame_after,
                                     sizeof frame_before,
                                     row ? "another sp" : "an odd pc");
    host_check_kernel_state();
  }
}

// A register value that the kernel cannot give a task: a pc that is odd, and a
// stack pointer other than the one the task has. The refusal is E_PAR and no
// packet is written, whichever of the others are given and good. A value that
// it can give, a pc two or four bytes on and the sp the task has, is set.
static void
test_set_refuses_a_value_it_cannot_set_and_writes_none_of_the_packets(void) {
  static const struct {
    const char *name;
    BOOL regs, eit, cregs; // The packets that are given.
    UW pc_offset;          // Added to the pc the task has.
    UW sp_offset;          // Added to the sp the task has.
    ER expected;
  } rows[] = {
      {"an odd pc with the others", TRUE, TRUE, TRUE, 1, 0, E_PAR},
      {"an odd pc alone", FALSE, TRUE, FALSE, 1, 0, E_PAR},
      {"an odd pc and the registers", TRUE, TRUE, FALSE, 3, 0, E_PAR},
      {"a sp above, with the others", TRUE, TRUE, TRUE, 0, 16, E_PAR},
      {"a sp above alone", FALSE, FALSE, TRUE, 0, 16, E_PAR},
      {"a sp below alone", FALSE, FALSE, TRUE, 0, (UW)-16, E_PAR},
      {"a sp four bytes above alone", FALSE, FALSE, TRUE, 0, 4, E_PAR},
      {"a pc two bytes on", TRUE, TRUE, TRUE, 2, 0, E_OK},
      {"a pc four bytes on alone", FALSE, TRUE, FALSE, 4, 0, E_OK},
      {"the sp the task has alone", FALSE, FALSE, TRUE, 0, 0, E_OK},
  };
  for (UINT row = 0; row < HOST_COUNT(rows); ++row) {
    host_reset();
    const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
    TEST_ASSERT_EQUAL(E_OK, get_all(scene.ready));
    const T_REGS old_regs = s_regs;
    const T_EIT old_eit = s_eit;
    const T_CREGS old_cregs = s_cregs;

    const T_REGS regs = distinct_regs(0x900);
    const T_EIT eit = {.pc = old_eit.pc + rows[row].pc_offset};
    const T_CREGS cregs = {.sp = old_cregs.sp + rows[row].sp_offset};
    const ER result = tk_set_reg(scene.ready, rows[row].regs ? &regs : NULL,
                                 rows[row].eit ? &eit : NULL,
                                 rows[row].cregs ? &cregs : NULL);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, rows[row].name);
    TEST_ASSERT_EQUAL(E_OK, get_all(scene.ready));
    const BOOL written = result == E_OK;
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(written && rows[row].regs ? &regs
                                                               : &old_regs,
                                     &s_regs, sizeof regs, rows[row].name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(written && rows[row].eit ? eit.pc
                                                             : old_eit.pc,
                                    s_eit.pc, rows[row].name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(old_cregs.sp, s_cregs.sp, rows[row].name);
    host_check_kernel_state();
  }
}

void run_regops_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_task_that_has_not_run_has_the_registers_of_its_start);
  RUN_TEST(test_registers_set_are_the_registers_got_in_every_state_of_a_task);
  RUN_TEST(test_a_set_changes_only_the_task_and_the_packets_given);
  RUN_TEST(test_a_get_writes_only_the_packets_given);
  RUN_TEST(test_get_and_set_refuse_bad_calls_and_change_nothing);
  RUN_TEST(
      test_set_refuses_a_value_it_cannot_set_and_writes_none_of_the_packets);
  RUN_TEST(test_td_get_and_set_refuse_bad_calls_and_change_nothing);
  RUN_TEST(test_td_calls_give_and_take_what_the_tk_calls_do_in_any_context);
  RUN_TEST(test_td_set_refuses_an_odd_pc_and_another_sp_from_an_isr);
}
