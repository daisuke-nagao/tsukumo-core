/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { CHILD_PRIORITY = 2, CHANGED_PRIORITY = 3, CLEANUP = -1 };
_Static_assert(CHANGED_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

static _Alignas(16) UW s_stack[256];
static ID s_gate;

// Waits at the gate, so that the case can look at the task waiting, and ends
// itself when the gate opens.
static void child(INT stacd, void *exinf) {
  (void)exinf;
  if (stacd == CLEANUP) {
    tk_exd_tsk();
  }
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(s_gate, 1, TMO_FEVR));
  test_checkpoint();
  tk_ext_tsk();
}

static void check_task(ID id, UINT tskstat, PRI tskpri, PRI tskbpri) {
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_UINT(tskstat, state.tskstat);
  TEST_ASSERT_EQUAL_INT(tskpri, state.tskpri);
  TEST_ASSERT_EQUAL_INT(tskbpri, state.tskbpri);
}

// What tk_chg_pri() sets lasts until the task ends: the task that ends is back
// at the priority of tk_cre_tsk(), and a start uses the priority that is set
// while the task is dormant.
static void tk_chg_pri_lasts_until_the_task_ends(void) {
  s_gate = tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_gate);
  ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                               .tskatr = TA_HLNG | TA_USERBUF,
                               .task = (FP)child,
                               .itskpri = CHILD_PRIORITY,
                               .stksz = sizeof(s_stack),
                               .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, CHANGED_PRIORITY));
  check_task(id, TTS_DMT, CHANGED_PRIORITY, CHANGED_PRIORITY);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  check_task(id, TTS_WAI, CHANGED_PRIORITY, CHANGED_PRIORITY);
  // A wake-up request that a waiting task never used is dropped when it ends:
  // a dormant task has none to report.
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_INT(1, state.wupcnt);
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  check_task(id, TTS_DMT, CHILD_PRIORITY, CHILD_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_INT(0, state.wupcnt);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  check_task(id, TTS_WAI, CHILD_PRIORITY, CHILD_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, CHANGED_PRIORITY));
  check_task(id, TTS_WAI, CHANGED_PRIORITY, CHANGED_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, TPRI_INI));
  check_task(id, TTS_WAI, CHILD_PRIORITY, CHILD_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  check_task(id, TTS_DMT, CHILD_PRIORITY, CHILD_PRIORITY);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, CLEANUP));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_tsk(id, &(T_RTSK){0}));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_gate));
  test_join_expect(2);
}

static const test_case_t s_cases[] = {
    CASE(tk_chg_pri_lasts_until_the_task_ends),
};

TEST_SUITE_MAIN("task-priority", s_cases, 5000)
