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
// The last three cases measure the timer handler: a time-out of a mutex waiter
// ends the wait with the walk of the holders as for tk_rel_wai(), and a tick
// that ends many of them in one call runs the walk for each, in the handler.
// The link wrap of tkmc_timer_handler() reads the counter around the call on
// the trap path, as timer-cost does.
//
// Every measured call is followed by checks that it did what the case means it
// to do: a case that measured a call that took another path would otherwise
// pass for the wrong reason.

#include <tk/tkernel.h>
#include <unity.h>

#include "cost.h"
#include "runner.h"
#include "task.h"

extern void __real_tkmc_timer_handler(void);

enum {
  // The longest chain the mutexes allow: each hop is a task that holds one
  // mutex and waits for the one before it.
  CHAIN_DEPTH = CFN_MAX_MTXID,
  // In the cases that lift or lower a chain, the task at the bottom has the
  // lowest priority and each task above it has a priority one higher. All of
  // them are below the cases, so that a call that changes them makes no task
  // switch inside the measurement.
  CHAIN_LOW_PRIORITY = 15,
  CHAIN_RAISED_PRIORITY = 5,
  // Tasks that wait for a mutex that the case holds: all of the tasks but the
  // idle task, the runner and the case.
  WAITERS = CFN_MAX_TSKID - 3,
  WAITER_PRIORITY = 5,
  // A waiter that goes behind the others.
  LAST_PRIORITY = 6,
  // What the unlock may cost more with many waiters than with one.
  SLACK = 100,
  // In the time-out case every task of the chain has the lowest level the
  // kernel has, and the waiters have a level of their own each, from the best
  // one the suite lets run (the runner has 1) down to the level above the
  // chain, so that each time-out that ends the first wait of the queue changes
  // the priority of the holders, which is what makes the walk go on.
  TIMEOUT_CHAIN_PRIORITY = CFN_MAX_PRI,
  TIMEOUT_FIRST_PRIORITY = 2,
  // The levels and the tasks the kernel has both bound the waiters.
  TIMEOUT_WAITERS_BY_LEVEL = TIMEOUT_CHAIN_PRIORITY - TIMEOUT_FIRST_PRIORITY,
  TIMEOUT_WAITERS_BY_TASK = CFN_MAX_TSKID - 3 - (CHAIN_DEPTH + 1),
  TIMEOUT_WAITERS = TIMEOUT_WAITERS_BY_LEVEL < TIMEOUT_WAITERS_BY_TASK
      ? TIMEOUT_WAITERS_BY_LEVEL
      : TIMEOUT_WAITERS_BY_TASK,
  // The limit of every waiter of the time-out case, in ms: 5 ticks.
  TIMEOUT_MS = 50,
  // The tasks that are left sleep, and the chain and the case wait, with a
  // limit that ends long after the measurement, which puts an entry for each
  // on the timer queue that the handler scans for every wait it ends.
  TIMEOUT_FILLERS = CFN_MAX_TSKID - 3 - (CHAIN_DEPTH + 1) - TIMEOUT_WAITERS,
  LONG_LIMIT_MS = 1000
};
_Static_assert(CHAIN_LOW_PRIORITY - CHAIN_DEPTH > TEST_CASE_PRIORITY,
               "the chain tasks must stay below the case");
_Static_assert(TIMEOUT_FIRST_PRIORITY > TEST_RUNNER_PRIORITY,
               "a waiter must not outrank the runner");
_Static_assert(TIMEOUT_WAITERS >= 2,
               "the idle task, the runner, the case and the chain leave too "
               "few tasks in the kernel for the waiters of the time-out case");

// Waits for a tick edge, so that no tick handler runs inside the measurement
// that follows: the next tick is 10 ms, far more than any call here, away.
static void start_on_a_tick_edge(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
}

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
// The limit of the waits of the chain tasks.
static TMO s_chain_limit;

// Task i of a chain holds mutex i, and waits for mutex i-1; task 0 sleeps, and
// the top task holds nothing.
static void chain_task(void *arg) {
  const UINT i = (UINT)(UW)arg;
  if (i < s_depth) {
    TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtx[i], TMO_POL));
  }
  if (i == 0) {
    (void)tk_slp_tsk(s_chain_limit);
  } else {
    (void)tk_loc_mtx(s_mtx[i - 1], s_chain_limit);
  }
  test_checkpoint();
}

// Builds a chain of depth+1 tasks over depth TA_INHERIT mutexes. Each task is
// below the case, so it runs while the case sleeps, in the order of the calls.
// Task i has the priority low - i * step, and its waits end after limit.
static void build_chain(UINT depth, PRI low, PRI step, TMO limit) {
  s_depth = depth;
  s_chain_limit = limit;
  for (UINT i = 0; i < depth; ++i) {
    s_mtx[i] = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_INHERIT});
    TEST_ASSERT_GREATER_THAN(E_OK, s_mtx[i]);
  }
  for (UINT i = 0; i <= depth; ++i) {
    s_task[i] = test_spawn(chain_task, low - (PRI)i * step, (void *)(UW)i);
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
  build_chain(depth, CHAIN_LOW_PRIORITY, 1, TMO_FEVR);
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
  build_chain(depth, CHAIN_LOW_PRIORITY, 1, TMO_FEVR);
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

// What the wrapper of the timer handler saw. The counts are taken outside the
// instruction count.
static volatile BOOL s_active;
static volatile UW s_worst;   // Instructions of the most expensive call.
static volatile UINT s_ended; // The most waiters of the case one call ended.
// The level of the holders before and after the call that ended the most.
static volatile PRI s_holder_before;
static volatile PRI s_holder_after;
static UINT s_timed_count;
static ID s_timed[TIMEOUT_WAITERS];
static ID s_filler[TIMEOUT_FILLERS + 1];
static ER s_result[TIMEOUT_WAITERS];
static ID s_signal;
static ID s_done;

static UINT timed_waiters_in_wait(void) {
  UINT waiting = 0;
  for (UINT i = 0; i < s_timed_count; ++i) {
    const volatile TCB *tcb = &tkmc_tcbs[s_timed[i] - 1];
    if (tcb->tskstat == TTS_WAI && tcb->tskwait == TTW_MTX) {
      ++waiting;
    }
  }
  return waiting;
}

void __wrap_tkmc_timer_handler(void) {
  if (!s_active) {
    __real_tkmc_timer_handler();
    return;
  }
  const UINT waiting_before = timed_waiters_in_wait();
  const PRI holder_before = tkmc_tcbs[s_task[0] - 1].tskpri;
  const UW before = test_instret();
  __real_tkmc_timer_handler();
  const UW used = test_instret() - before;
  if (used > s_worst) {
    s_worst = used;
  }
  const UINT ended = waiting_before - timed_waiters_in_wait();
  if (ended > s_ended) {
    s_ended = ended;
    s_holder_before = holder_before;
    s_holder_after = tkmc_tcbs[s_task[0] - 1].tskpri;
  }
}

// Begins a wait for the mutex of the top hop, with a limit, right after the
// signal.
static void timed_waiter(void *arg) {
  const UINT i = (UINT)(UW)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(s_signal, 1, TMO_FEVR));
  s_result[i] = tk_loc_mtx(s_mtx[CHAIN_DEPTH - 1], TIMEOUT_MS);
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_done, 1));
  test_checkpoint();
}

// Sleeps with a time limit that ends long after the measurement.
static void filler(void *arg) {
  (void)arg;
  (void)tk_slp_tsk(LONG_LIMIT_MS);
  test_checkpoint();
}

static ID create_counting_semaphore(UINT count) {
  const ID id = tk_cre_sem(&(T_CSEM){
      .exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = (INT)count});
  TEST_ASSERT_GREATER_THAN(E_OK, id);
  return id;
}

// The case builds a chain whose tasks all have the lowest level, `count`
// waiters of one level each for the mutex of its top hop, which begin their
// waits in one tick, and, if `all_timed`, TIMEOUT_FILLERS sleepers and a time
// limit for the waits of the chain and of the case, so that every task but
// idle is on the timer queue. The best waiter is the first of the timer queue,
// and so the first to end, as every wait has the same limit: each time-out
// leaves the next waiter at the head of the mutex, and the holders move down
// one level, through every hop. The wrapper checks that one call ended every
// wait and that it took the holders from the best level to the level of the
// chain. Returns the instructions of the worst call of the handler, which is
// the one that ends them all.
static UW instructions_for_timeouts(UINT count, BOOL all_timed) {
  const UINT fillers = all_timed ? TIMEOUT_FILLERS : 0;
  const TMO rest_limit = all_timed ? LONG_LIMIT_MS : TMO_FEVR;
  build_chain(CHAIN_DEPTH, TIMEOUT_CHAIN_PRIORITY, 0, rest_limit);
  s_signal = create_counting_semaphore(count);
  s_done = create_counting_semaphore(count);
  s_timed_count = count;
  s_worst = 0;
  s_ended = 0;
  for (UINT i = 0; i < count; ++i) {
    s_timed[i] = test_spawn(timed_waiter, TIMEOUT_FIRST_PRIORITY + (PRI)i,
                            (void *)(UW)i);
  }
  for (UINT i = 0; i < fillers; ++i) {
    s_filler[i] = test_spawn(filler, TIMEOUT_CHAIN_PRIORITY, NULL);
  }
  // The tasks below the case run now: the fillers go to sleep, and the waiters
  // that do not outrank the case wait for the signal (the others have waited
  // already). The edge makes the burst after the signal fit in the tick that
  // follows.
  start_on_a_tick_edge();

  s_active = TRUE;
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_signal, (INT)count));
  // The case's own wait ends by the signals, not by time-out.
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(s_done, (INT)count, rest_limit));
  s_active = FALSE;
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_signal));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_done));

  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, s_result[i],
                              "a waiter did not end by time-out");
  }
  TEST_ASSERT_EQUAL_UINT_MESSAGE(count, s_ended,
                                 "the time-outs did not end in one call");
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      TIMEOUT_FIRST_PRIORITY, s_holder_before,
      "the holders were not at the level of the best waiter");
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      TIMEOUT_CHAIN_PRIORITY, s_holder_after,
      "the holders did not go back to the level of the chain");
  for (UINT i = 0; i < fillers; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_filler[i]));
  }
  // The waiters and the sleepers end together with the chain, which
  // end_chain() joins.
  s_reached += count + fillers;
  end_chain(CHAIN_DEPTH);
  return s_worst;
}

// What the case with one waiter leaves for the cases with many: the cost of
// the handler's call, and of lowering a chain by tk_rel_wai(), which is the
// walk that each time-out repeats. A case has CFN_MAX_TSKID children at most,
// which the cases with many waiters need for themselves.
static UW s_one_time_out;
static UW s_lowering_a_chain;
// The cost of the call with the most waiters and nothing else on the timer
// queue, for the case with every task timed to compare with.
static UW s_many_time_outs;

static void time_out_of_one_waiter_in_the_handler_stays_within_budget(void) {
  s_reached = 0;
  s_lowering_a_chain = instructions_to_lower_a_chain(CHAIN_DEPTH);
  s_one_time_out = instructions_for_timeouts(1, FALSE);
  report("the timer handler ending time-outs", 1, s_one_time_out);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, s_lowering_a_chain,
                                        "minstret does not count");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, s_one_time_out,
                                        "minstret does not count");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, s_one_time_out,
      "the time-out of one waiter is over the budget");
}

// Each time-out but the first walks the whole chain, as tk_rel_wai() on its top
// task does, so the call costs at least three quarters of that walk for each of
// them. This fails when the handler ends the waits in another order than the
// best level first, where each time-out but the last stops at the first hop.
static void
time_outs_of_many_waiters_in_one_handler_call_stay_within_budget(void) {
  s_reached = 0;
  s_many_time_outs = instructions_for_timeouts(TIMEOUT_WAITERS, FALSE);
  report("the timer handler ending time-outs", TIMEOUT_WAITERS,
         s_many_time_outs);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      0, s_one_time_out, "the case with one waiter did not run before");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      s_one_time_out, s_many_time_outs,
      "the handler did not grow with the time-outs it ended");
  TEST_ASSERT_GREATER_OR_EQUAL_UINT_MESSAGE(
      s_one_time_out + (TIMEOUT_WAITERS - 1) * (s_lowering_a_chain * 3 / 4),
      s_many_time_outs, "the time-outs did not each walk the chain");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, s_many_time_outs,
      "the time-outs of the most waiters in one call are over the budget");
}

// The same with every task but idle on the timer queue: the handler scans the
// timer queue twice for each wait it ends, so each entry on it costs the call
// more. Without optimization the compiler emits several times the
// instructions, and the call is over the budget (see mutex-di-budget.md); the
// count is still reported.
static void
time_outs_with_every_task_timed_stay_within_budget_when_optimized(void) {
  s_reached = 0;
  const UW used = instructions_for_timeouts(TIMEOUT_WAITERS, TRUE);
  report("the timer handler ending time-outs, every task timed",
         TIMEOUT_WAITERS, used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      0, s_many_time_outs, "the case with many waiters did not run before");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(
      s_many_time_outs, used,
      "the handler did not grow with the entries on the timer queue");
#ifdef __OPTIMIZE__
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      BUDGET_INSTRUCTIONS, used,
      "the time-outs of the most waiters with a full timer queue are over the "
      "budget");
#endif
}

static const test_case_t s_cases[] = {
    CASE(tk_chg_pri_of_top_of_longest_chain_stays_within_budget),
    CASE(tk_rel_wai_of_top_of_longest_chain_stays_within_budget),
    CASE(tk_chg_pri_behind_many_waiters_stays_within_budget),
    CASE(tk_unl_mtx_costs_same_with_any_number_of_waiters),
    CASE(tk_del_mtx_with_many_waiters_stays_within_budget),
    CASE(time_out_of_one_waiter_in_the_handler_stays_within_budget),
    CASE(time_outs_of_many_waiters_in_one_handler_call_stay_within_budget),
    CASE(time_outs_with_every_task_timed_stay_within_budget_when_optimized),
};

TEST_SUITE_MAIN("mutex-cost", s_cases, 20000)
