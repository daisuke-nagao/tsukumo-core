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

static _Alignas(16) UW s_stack[256 * TEST_STACK_SCALE];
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
  // A wake-up request that the task never used does not carry over to its
  // next start.
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_INT(1, state.wupcnt);
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  check_task(id, TTS_DMT, CHILD_PRIORITY, CHILD_PRIORITY);
  // The request is still queued when the task ends, and a dormant task reports
  // none.
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_INT(0, state.wupcnt);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  check_task(id, TTS_WAI, CHILD_PRIORITY, CHILD_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_INT(0, state.wupcnt);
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

// What a task can see of tk_chg_pri(): the task switch it causes, and the value
// that a waiter it serves gets.
enum { AHEAD_OF_CASE = 2, WAITER_PRIORITY = 3, BEHIND_CASE = 6 };
_Static_assert(AHEAD_OF_CASE < WAITER_PRIORITY &&
                   WAITER_PRIORITY < TEST_CASE_PRIORITY,
               "these children run before the case resumes");
_Static_assert(BEHIND_CASE > TEST_CASE_PRIORITY,
               "this child waits until the case blocks");

static volatile UINT s_ran;

static void run_once(void *arg) {
  (void)arg;
  s_ran = 1;
  test_checkpoint();
}

// A ready task that the call raises above the caller runs before the call
// returns.
static void tk_chg_pri_that_raises_a_ready_task_runs_it_at_once(void) {
  s_ran = 0;
  ID id = test_spawn(run_once, BEHIND_CASE, NULL);
  TEST_ASSERT_EQUAL_UINT(0, s_ran);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, AHEAD_OF_CASE));
  TEST_ASSERT_EQUAL_UINT(1, s_ran);
  test_join_expect(1);
}

// A task that passes its own priority goes behind the tasks of its level, so a
// ready peer runs before the call returns.
static void tk_chg_pri_to_the_own_priority_lets_a_peer_run(void) {
  s_ran = 0;
  test_spawn(run_once, TEST_CASE_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_UINT(0, s_ran);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, TEST_CASE_PRIORITY));
  TEST_ASSERT_EQUAL_UINT(1, s_ran);
  test_join_expect(1);
}

struct sem_waiter {
  INT cnt;
  volatile ER result;
};
static struct sem_waiter s_waiter[2];
static ID s_sem;

static void wait_for_units(void *arg) {
  struct sem_waiter *waiter = arg;
  waiter->result = tk_wai_sem(s_sem, waiter->cnt, TMO_FEVR);
  test_checkpoint();
}

// A waiter that now comes first and whose request fits gets the units, and its
// wait ends with E_OK, while the head that held it back keeps waiting.
static void tk_chg_pri_ends_the_wait_of_a_waiter_that_now_fits(void) {
  s_sem = tk_cre_sem(
      &(T_CSEM){.sematr = TA_TPRI | TA_FIRST, .isemcnt = 1, .maxsem = 4});
  TEST_ASSERT_GREATER_THAN(0, s_sem);
  s_waiter[0].cnt = 3;
  s_waiter[1].cnt = 1;
  s_waiter[0].result = s_waiter[1].result = E_SYS;
  ID big = test_spawn(wait_for_units, WAITER_PRIORITY, &s_waiter[0]);
  ID small = test_spawn(wait_for_units, WAITER_PRIORITY, &s_waiter[1]);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(big));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(small));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(small, AHEAD_OF_CASE));
  TEST_ASSERT_EQUAL(E_OK, s_waiter[1].result);
  TEST_ASSERT_EQUAL(E_SYS, s_waiter[0].result);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(big));

  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_sem));
  TEST_ASSERT_EQUAL(E_DLT, s_waiter[0].result);
  test_join_expect(2);
}

static const test_case_t s_cases[] = {
    CASE(tk_chg_pri_lasts_until_the_task_ends),
    CASE(tk_chg_pri_that_raises_a_ready_task_runs_it_at_once),
    CASE(tk_chg_pri_to_the_own_priority_lets_a_peer_run),
    CASE(tk_chg_pri_ends_the_wait_of_a_waiter_that_now_fits),
};

TEST_SUITE_MAIN("task-priority", s_cases, 5000)
