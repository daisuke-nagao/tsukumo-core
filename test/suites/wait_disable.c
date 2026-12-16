/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The wait factors that tk_dis_wai() disables, and how long they last: a task
// that ends takes them with it, and what is set for a dormant task is there
// when it starts. Every case ends the tasks it made.
//
// The order in which the calls check their arguments, and the state of the
// tasks around, are checked on the PC (test/host/test_wait_disable.c).

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { CHILD_PRIORITY = 2 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

static _Alignas(16) UW s_stack[256];

static volatile UINT s_entries;
static volatile UW s_mask_at_entry;

// A dormant task that runs as soon as the case starts it, and has ended when
// tk_sta_tsk() returns.
static ID create_child(void (*entry)(INT, void *)) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)entry,
                                     .itskpri = CHILD_PRIORITY,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static void check_own_mask_and_end(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTSK own;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &own));
  TEST_ASSERT_EQUAL_UINT32(TTW_SLP | TTX_SVC, own.waitmask);
  ++s_entries;
}

static void tk_sta_tsk_starts_task_with_wait_mask_set_while_dormant(void) {
  s_entries = 0;
  const ID id = create_child(check_own_mask_and_end);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(id, TTW_SLP | TTX_SVC));

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  TEST_ASSERT_EQUAL_UINT(1, s_entries);
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

// Records the mask it starts with, disables two factors for itself, and returns
// through the ra that tk_sta_tsk() set, which is tk_ext_tsk().
static void disable_own_waits_and_end(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTSK own;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &own));
  s_mask_at_entry = own.waitmask;
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_SEM | TTX_SVC));
  ++s_entries;
}

static void tk_ext_tsk_clears_wait_mask_of_ending_task(void) {
  enum { RUNS = 2 };
  s_entries = 0;
  const ID id = create_child(disable_own_waits_and_end);
  for (UINT run = 1; run <= RUNS; ++run) {
    s_mask_at_entry = TTW_FLG; // The child writes it, and it must be 0.

    TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

    TEST_ASSERT_EQUAL_UINT(run, s_entries);
    TEST_ASSERT_EQUAL_UINT32(0, s_mask_at_entry);
    T_RTSK ended;
    TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &ended));
    TEST_ASSERT_EQUAL_UINT(TTS_DMT, ended.tskstat);
    TEST_ASSERT_EQUAL_UINT32(0, ended.waitmask);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

static const test_case_t s_cases[] = {
    CASE(tk_sta_tsk_starts_task_with_wait_mask_set_while_dormant),
    CASE(tk_ext_tsk_clears_wait_mask_of_ending_task),
};

TEST_SUITE_MAIN("wait-disable", s_cases, 5000)
