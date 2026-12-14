/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// How long a mutex call keeps interrupts disabled. Three of its paths do work
// that grows: the walk of TA_INHERIT along a chain of holders that wait for
// mutexes, the move of a waiter to its place in a wait queue, and the end of
// every wait when a mutex is deleted. The guest's retired-instruction counter
// shows it: with interrupts disabled throughout, the count between two reads
// around a call is the length of the section.
//
// Each case measures the call on the largest case the configuration allows
// and requires it to stay within BUDGET_INSTRUCTIONS; the unlock, whose work
// should not depend on the waiters, is compared with one that has a single
// waiter instead. See docs/developer/notes/mutex-di-budget.md.
//
// Every measured call is followed by checks that it did what the case means it
// to do: a case that measured a call that took another path would otherwise
// pass for the wrong reason.

#include <tk/tkernel.h>
#include <unity.h>

#include "cost.h"
#include "runner.h"

enum {
  // The longest chain the mutexes allow: each hop is a task that holds one
  // mutex and waits for the one before it.
  CHAIN_DEPTH = CFN_MAX_MTXID,
  // The task at the bottom of a chain has the lowest priority; each task above
  // it has a priority one higher. All of them are below the cases, so that a
  // call that changes them makes no task switch inside the measurement.
  CHAIN_LOW_PRIORITY = 15,
  CHAIN_RAISED_PRIORITY = 5,
  // Tasks that wait for a mutex that the case holds: all of the tasks but the
  // idle task, the runner and the case.
  WAITERS = CFN_MAX_TSKID - 3,
  WAITER_PRIORITY = 5,
  // A waiter that goes behind the others.
  LAST_PRIORITY = 6,
  // What the unlock may cost more with many waiters than with one.
  SLACK = 100
};

// Waits for a tick edge, so that no tick handler runs inside the measurement
// that follows: the next tick is 10 ms, far more than any call here, away.
static void start_on_a_tick_edge(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
}

static const UINT s_slot[CHAIN_DEPTH + 1] = {0, 1, 2, 3, 4};
_Static_assert(CHAIN_DEPTH == 4, "s_slot has one entry for each task");

// The checkpoints of the running case: test_join_expect() counts them from the
// start of the case, and a case measures more than once.
static UINT s_reached;

static void join_tasks(UINT count) {
  s_reached += count;
  test_join_expect(s_reached);
}

static ID s_mtx[CHAIN_DEPTH];
static ID s_task[CHAIN_DEPTH + 1];
static UINT s_depth;

// Task i of a chain holds mutex i, and waits for mutex i-1; task 0 sleeps, and
// the top task holds nothing.
static void chain_task(void *arg) {
  const UINT i = *(const UINT *)arg;
  if (i < s_depth) {
    TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtx[i], TMO_POL));
  }
  if (i == 0) {
    (void)tk_slp_tsk(TMO_FEVR);
  } else {
    (void)tk_loc_mtx(s_mtx[i - 1], TMO_FEVR);
  }
  test_checkpoint();
}

// Builds a chain of depth+1 tasks over depth TA_INHERIT mutexes. Each task is
// below the case, so it runs while the case sleeps, in the order of the calls.
static void build_chain(UINT depth) {
  s_depth = depth;
  for (UINT i = 0; i < depth; ++i) {
    s_mtx[i] = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_INHERIT});
    TEST_ASSERT_GREATER_THAN(E_OK, s_mtx[i]);
  }
  for (UINT i = 0; i <= depth; ++i) {
    s_task[i] =
        test_spawn(chain_task, CHAIN_LOW_PRIORITY - (PRI)i, (void *)&s_slot[i]);
    start_on_a_tick_edge();
  }
}

static PRI priority_of(ID tskid) {
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(tskid, &state));
  return state.tskpri;
}

// Every task of the chain but the top one runs at `expected`.
static void assert_holders_run_at(UINT depth, PRI expected) {
  for (UINT i = 0; i < depth; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected, priority_of(s_task[i]),
                                  "a holder of the chain is at another level");
  }
}

// Deleting the mutexes ends every wait, and the sleeper wakes: every task
// ends.
static void end_chain(UINT depth) {
  for (UINT i = 0; i < depth; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtx[i]));
  }
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_task[0]));
  join_tasks(depth + 1);
}

static void report(const char *label, UINT count, UW used) {
  UnityPrint("mutex-cost: ");
  UnityPrint(label);
  UnityPrint(": with ");
  UnityPrintNumberUnsigned(count);
  UnityPrint(" it took ");
  UnityPrintNumberUnsigned(used);
  UnityPrint(" of ");
  UnityPrintNumberUnsigned(BUDGET_INSTRUCTIONS);
  UnityPrint(" budgeted instructions");
  UNITY_PRINT_EOL();
}

// The instructions of tk_chg_pri() on the top task of a chain, which lifts
// every holder of it.
static UW instructions_to_lift_a_chain(UINT depth) {
  build_chain(depth);
  assert_holders_run_at(depth, CHAIN_LOW_PRIORITY - (PRI)depth);

  start_on_a_tick_edge();
  const UW before = test_instret();
  const ER ercd = tk_chg_pri(s_task[depth], CHAIN_RAISED_PRIORITY);
  const UW used = test_instret() - before;

  TEST_ASSERT_EQUAL(E_OK, ercd);
  assert_holders_run_at(depth, CHAIN_RAISED_PRIORITY);
  end_chain(depth);
  return used;
}

// The instructions of tk_rel_wai() on the top task of a chain, which lowers
// every holder of it again.
static UW instructions_to_lower_a_chain(UINT depth) {
  build_chain(depth);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(s_task[depth], CHAIN_RAISED_PRIORITY));
  assert_holders_run_at(depth, CHAIN_RAISED_PRIORITY);

  start_on_a_tick_edge();
  const UW before = test_instret();
  const ER ercd = tk_rel_wai(s_task[depth]);
  const UW used = test_instret() - before;

  TEST_ASSERT_EQUAL(E_OK, ercd);
  // The holder below the top task now has the priority that the top task had:
  // the best of the others, which every holder under it inherits in turn.
  assert_holders_run_at(depth, CHAIN_LOW_PRIORITY - (PRI)depth + 1);
  end_chain(depth);
  return used;
}

static void tk_chg_pri_of_top_of_longest_chain_stays_within_budget(void) {
  s_reached = 0;
  const UW one = instructions_to_lift_a_chain(1);
  const UW used = instructions_to_lift_a_chain(CHAIN_DEPTH);
  report("lifting a chain", 1, one);
  report("lifting a chain", CHAIN_DEPTH, used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, one, "minstret does not count");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      one, used, "the walk did not grow with the length of the chain");
  UnityPrint("mutex-cost: each holder of the chain took about ");
  UnityPrintNumberUnsigned((used - one) / (CHAIN_DEPTH - 1));
  UnityPrint(" instructions");
  UNITY_PRINT_EOL();
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, used,
      "lifting the longest chain is over the budget");
}

static void tk_rel_wai_of_top_of_longest_chain_stays_within_budget(void) {
  s_reached = 0;
  const UW one = instructions_to_lower_a_chain(1);
  const UW used = instructions_to_lower_a_chain(CHAIN_DEPTH);
  report("lowering a chain", 1, one);
  report("lowering a chain", CHAIN_DEPTH, used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, one, "minstret does not count");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      one, used, "the walk did not grow with the length of the chain");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, used,
      "lowering the longest chain is over the budget");
}

static ID s_wmtx;
static ID s_waiter[WAITERS];

static void waiter(void *arg) {
  (void)arg;
  (void)tk_loc_mtx(s_wmtx, TMO_FEVR);
  test_checkpoint();
}

// The case holds a TA_INHERIT mutex that `count` tasks wait for, all below the
// case, in the order of their creation.
static void build_waiters(UINT count) {
  s_wmtx = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_INHERIT});
  TEST_ASSERT_GREATER_THAN(E_OK, s_wmtx);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_wmtx, TMO_POL));
  for (UINT i = 0; i < count; ++i) {
    s_waiter[i] = test_spawn(waiter, WAITER_PRIORITY, NULL);
  }
  start_on_a_tick_edge();
  T_RMTX state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(s_wmtx, &state));
  TEST_ASSERT_EQUAL_MESSAGE(s_waiter[0], state.wtsk,
                            "the waiters did not queue in order");
}

// The instructions of tk_chg_pri() on the first of `count` waiters, which goes
// behind the others.
static UW instructions_to_send_the_first_waiter_back(UINT count) {
  build_waiters(count);

  start_on_a_tick_edge();
  const UW before = test_instret();
  const ER ercd = tk_chg_pri(s_waiter[0], LAST_PRIORITY);
  const UW used = test_instret() - before;

  TEST_ASSERT_EQUAL(E_OK, ercd);
  T_RMTX state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(s_wmtx, &state));
  TEST_ASSERT_EQUAL_MESSAGE(count > 1 ? s_waiter[1] : s_waiter[0], state.wtsk,
                            "the first waiter was not moved behind the others");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_wmtx));
  join_tasks(count);
  return used;
}

// The instructions of tk_unl_mtx() with `count` waiters, the first of which
// gets the mutex.
static UW instructions_to_unlock(UINT count) {
  build_waiters(count);

  start_on_a_tick_edge();
  const UW before = test_instret();
  const ER ercd = tk_unl_mtx(s_wmtx);
  const UW used = test_instret() - before;

  TEST_ASSERT_EQUAL(E_OK, ercd);
  T_RMTX state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(s_wmtx, &state));
  TEST_ASSERT_EQUAL_MESSAGE(s_waiter[0], state.htsk,
                            "the first waiter did not get the mutex");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_wmtx));
  join_tasks(count);
  return used;
}

// The instructions of tk_del_mtx() with `count` waiters, which all get E_DLT.
static UW instructions_to_delete(UINT count) {
  build_waiters(count);

  start_on_a_tick_edge();
  const UW before = test_instret();
  const ER ercd = tk_del_mtx(s_wmtx);
  const UW used = test_instret() - before;

  TEST_ASSERT_EQUAL(E_OK, ercd);
  join_tasks(count);
  return used;
}

static void tk_chg_pri_behind_many_waiters_stays_within_budget(void) {
  s_reached = 0;
  const UW one = instructions_to_send_the_first_waiter_back(1);
  const UW used = instructions_to_send_the_first_waiter_back(WAITERS);
  report("sending a waiter behind the others", 1, one);
  report("sending a waiter behind the others", WAITERS, used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, one, "minstret does not count");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      one, used, "the walk did not grow with the waiters of the mutex");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, used,
      "moving a waiter behind all the others is over the budget");
}

static void tk_unl_mtx_costs_same_with_any_number_of_waiters(void) {
  s_reached = 0;
  const UW one = instructions_to_unlock(1);
  const UW many = instructions_to_unlock(WAITERS);
  UnityPrint("mutex-cost: tk_unl_mtx with ");
  UnityPrintNumberUnsigned(WAITERS);
  UnityPrint(" waiters took ");
  UnityPrintNumberUnsigned(many > one ? many - one : 0);
  UnityPrint(" more instructions than with one, of ");
  UnityPrintNumberUnsigned(SLACK);
  UnityPrint(" allowed");
  UNITY_PRINT_EOL();
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, one, "minstret does not count");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      one + SLACK, many, "tk_unl_mtx() depends on the waiters of the mutex");
}

static void tk_del_mtx_with_many_waiters_stays_within_budget(void) {
  s_reached = 0;
  const UW one = instructions_to_delete(1);
  const UW used = instructions_to_delete(WAITERS);
  report("deleting a mutex", 1, one);
  report("deleting a mutex", WAITERS, used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, one, "minstret does not count");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      one, used, "the delete did not grow with the waiters of the mutex");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, used,
      "deleting a mutex with every task waiting is over the budget");
}

static const test_case_t s_cases[] = {
    CASE(tk_chg_pri_of_top_of_longest_chain_stays_within_budget),
    CASE(tk_rel_wai_of_top_of_longest_chain_stays_within_budget),
    CASE(tk_chg_pri_behind_many_waiters_stays_within_budget),
    CASE(tk_unl_mtx_costs_same_with_any_number_of_waiters),
    CASE(tk_del_mtx_with_many_waiters_stays_within_budget),
};

TEST_SUITE_MAIN("mutex-cost", s_cases, 20000)
