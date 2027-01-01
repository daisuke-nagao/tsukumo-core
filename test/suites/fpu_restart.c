/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// A TA_FPU task starts with 0 in every floating-point register and in fcsr,
// whatever it, or the task that had its TCB and its stack before, left there.
// The tasks run above the case, so they end or wait when tk_sta_tsk() returns.
// The case itself has no TA_FPU, so the FPU must then be off again.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "spin_with_fpu.h"

enum {
  CHILD_PRIORITY = TEST_CASE_PRIORITY - 1,
  MSTATUS_FS = 3 << 13,
  ALL_FLAGS_UPWARD = 0x7f,
  FILL = 0xa5a5a5a5,
};

static _Alignas(16) UW s_stack[512 * TEST_STACK_SCALE];
static T_COP0REG s_seen;
static volatile UW s_fs;
static volatile UINT s_runs;

static UW read_fs(void) {
  UW mstatus;
  __asm__ volatile("csrr %0, mstatus" : "=r"(mstatus));
  return mstatus & MSTATUS_FS;
}

static void read_and_change(void) {
  test_read_fpu(&s_seen);
  ++s_runs;
  test_change_fpu(0x41000000, ALL_FLAGS_UPWARD);
}

static void ending_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  read_and_change();
  tk_ext_tsk();
}

static void sleeping_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  read_and_change();
  (void)tk_slp_tsk(TMO_FEVR);
}

static void integer_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  s_fs = read_fs();
  ++s_runs;
  tk_ext_tsk();
}

static ID create(void (*entry)(INT, void *), ATR attribute) {
  for (UINT i = 0; i < sizeof(s_stack) / sizeof(s_stack[0]); ++i) {
    s_stack[i] = FILL;
  }
  const ID id = tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF | attribute,
                                     .task = (FP)entry,
                                     .itskpri = CHILD_PRIORITY,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static void check_start(ID id) {
  for (UINT i = 0; i < 32; ++i) {
    s_seen.f[i] = test_fpu_value(FILL, i);
  }
  s_seen.fcsr = FILL;
  s_runs = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_HEX32(0, read_fs());
  TEST_ASSERT_EQUAL_UINT(1, s_runs);
  test_assert_fpu_is_zero(&s_seen);
}

static void restarted_task_starts_from_zero(void) {
  const ID id = create(ending_task, TA_FPU);
  check_start(id);
  check_start(id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
}

static void terminated_task_starts_from_zero(void) {
  const ID id = create(sleeping_task, TA_FPU);
  check_start(id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(id));
  check_start(id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
}

// Creates a task in the TCB of a deleted one. The kernel hands out the free
// TCBs in turn, so it takes a round of them to come back to that one.
static ID create_in_slot_of(ID deleted, void (*entry)(INT, void *),
                            ATR attribute) {
  for (UINT i = 0; i < CFN_MAX_TSKID; ++i) {
    const ID id = create(entry, attribute);
    if (id == deleted) {
      return id;
    }
    TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
  }
  TEST_FAIL_MESSAGE("the TCB did not come back");
  return 0;
}

static ID run_and_delete_fpu_task(void) {
  const ID id = create(ending_task, TA_FPU);
  check_start(id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
  return id;
}

static void reused_slot_starts_from_zero(void) {
  const ID id =
      create_in_slot_of(run_and_delete_fpu_task(), ending_task, TA_FPU);
  check_start(id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
}

static void reused_slot_without_ta_fpu_cannot_use_fpu(void) {
  const ID id = create_in_slot_of(run_and_delete_fpu_task(), integer_task, 0);
  s_runs = 0;
  s_fs = MSTATUS_FS;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_UINT(1, s_runs);
  TEST_ASSERT_EQUAL_HEX32(0, s_fs);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
}

static const test_case_t s_cases[] = {
    CASE(restarted_task_starts_from_zero),
    CASE(terminated_task_starts_from_zero),
    CASE(reused_slot_starts_from_zero),
    CASE(reused_slot_without_ta_fpu_cannot_use_fpu),
};

TEST_SUITE_MAIN("fpu-restart", s_cases, 5000)
