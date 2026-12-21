/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The fast lock and the fast multi-lock between real tasks: the exclusion, the
// order of the waiters, a lock that goes straight to the task that waits for
// it, the end of a wait by a delete, a release and a time limit, and a waiter
// that is served ahead of a task that locks next. The PC tests
// (test_fastlock.c) check the calls that do not wait and the refusals.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  ROUNDS = 4,
  HOLD_MS = 20,
  PAUSE_MS = 10,
  TIMEOUT_MS = 50,
  FIRST_PRIORITY = 2,
  SECOND_PRIORITY = 3,
  LATE_PRIORITY = 5
};
_Static_assert(SECOND_PRIORITY < TEST_CASE_PRIORITY,
               "a child must preempt the case, to start contending at once");
_Static_assert(LATE_PRIORITY > TEST_CASE_PRIORITY,
               "a late child must not run until the case blocks");

// ---- The fast lock ----------------------------------------------------------

typedef struct {
  FastLock lock;
  volatile INT inside; // Tasks in the critical section.
} lock_contest_t;

static lock_contest_t g_contest;

static void contender(void *arg) {
  lock_contest_t *contest = arg;
  for (INT round = 0; round < ROUNDS; ++round) {
    Lock(&contest->lock);
    contest->inside++;
    TEST_ASSERT_EQUAL(1, contest->inside);
    tk_dly_tsk(HOLD_MS);
    contest->inside--;
    Unlock(&contest->lock);
    tk_dly_tsk(PAUSE_MS);
  }
  test_checkpoint();
}

static void
a_fast_lock_keeps_two_tasks_out_of_the_critical_section_together(void) {
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_contest.lock, NULL));
  g_contest.inside = 0;
  test_spawn(contender, FIRST_PRIORITY, &g_contest);
  test_spawn(contender, SECOND_PRIORITY, &g_contest);
  test_join_expect(2);
  DeleteLock(&g_contest.lock);
}

static FastLock g_order_lock;
static volatile INT g_order[2];
static volatile INT g_order_count;
static INT g_order_ids[] = {1, 2};

static void ordered_waiter(void *arg) {
  const INT *id = arg;
  Lock(&g_order_lock);
  g_order[g_order_count++] = *id;
  Unlock(&g_order_lock);
  test_checkpoint();
}

// The task of the higher priority arrives second and is served first.
static void unlock_serves_the_waiter_of_the_highest_priority_first(void) {
  g_order_count = 0;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_order_lock, NULL));
  Lock(&g_order_lock);
  test_spawn(ordered_waiter, SECOND_PRIORITY, &g_order_ids[0]);
  test_spawn(ordered_waiter, FIRST_PRIORITY, &g_order_ids[1]);
  Unlock(&g_order_lock);
  test_join_expect(2);
  TEST_ASSERT_EQUAL(2, g_order[0]);
  TEST_ASSERT_EQUAL(1, g_order[1]);
  DeleteLock(&g_order_lock);
}

static FastLock g_handover_lock;
static volatile BOOL g_handover_done;

static void late_critical_section(void *arg) {
  (void)arg;
  Lock(&g_handover_lock);
  tk_dly_tsk(HOLD_MS);
  g_handover_done = TRUE;
  Unlock(&g_handover_lock);
  test_checkpoint();
}

// The waiter has the lock from the Unlock() on, though it has not run yet: a
// task that locks next waits for the waiter, however soon it comes.
static void unlock_hands_the_lock_to_a_waiter_that_has_not_run_yet(void) {
  g_handover_done = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_handover_lock, NULL));
  Lock(&g_handover_lock);
  test_spawn(late_critical_section, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS); // The child runs and waits for the lock.
  Unlock(&g_handover_lock);
  Lock(&g_handover_lock);
  TEST_ASSERT_TRUE_MESSAGE(g_handover_done,
                           "the lock was taken ahead of the waiter");
  Unlock(&g_handover_lock);
  test_join_expect(1);
  DeleteLock(&g_handover_lock);
}

static volatile BOOL g_retry_entered;

static void retrying_critical_section(void *arg) {
  (void)arg;
  Lock(&g_handover_lock);
  g_retry_entered = TRUE;
  tk_dly_tsk(HOLD_MS);
  g_handover_done = TRUE;
  Unlock(&g_handover_lock);
  test_checkpoint();
}

// The child is released while the case holds the lock and runs only after the
// case gave the lock back, so its retry finds the lock free. The case checks
// that the child entered before it locks: if the child waits again, nobody
// would wake either of them.
static void a_released_waiter_takes_a_lock_given_back_before_it_retries(void) {
  g_retry_entered = FALSE;
  g_handover_done = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_handover_lock, NULL));
  Lock(&g_handover_lock);
  const ID child = test_spawn(retrying_critical_section, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS); // The child runs and waits for the lock.
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  Unlock(&g_handover_lock);
  tk_dly_tsk(PAUSE_MS); // The child retries and holds the lock for HOLD_MS.
  const BOOL entered = g_retry_entered;
  BOOL done = FALSE;
  if (entered) {
    Lock(&g_handover_lock);
    done = g_handover_done;
    Unlock(&g_handover_lock);
  }
  DeleteLock(&g_handover_lock);
  test_join_expect(1);
  TEST_ASSERT_TRUE_MESSAGE(entered, "the retry did not take the free lock");
  TEST_ASSERT_TRUE_MESSAGE(done, "the lock was taken from the released waiter");
}

static FastLock g_delete_lock;
static volatile BOOL g_delete_released;

static void blocked_locker(void *arg) {
  (void)arg;
  Lock(&g_delete_lock);
  g_delete_released = TRUE;
  test_checkpoint();
}

static void delete_lock_releases_the_tasks_that_wait(void) {
  g_delete_released = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_delete_lock, NULL));
  Lock(&g_delete_lock);
  test_spawn(blocked_locker, FIRST_PRIORITY, NULL);
  TEST_ASSERT_FALSE(g_delete_released);
  DeleteLock(&g_delete_lock);
  test_join_expect(1);
  TEST_ASSERT_TRUE(g_delete_released);
}

// Use every other semaphore so recreating the lock must reuse its ID.
static void a_released_locker_does_not_wait_on_a_recreated_lock(void) {
  static ID others[CFN_MAX_SEMID];
  UINT n = 0;
  g_delete_released = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_delete_lock, NULL));
  while (n < CFN_MAX_SEMID) {
    const ID id = tk_cre_sem(&(T_CSEM){.maxsem = 1});
    if (id == E_LIMIT) {
      break;
    }
    TEST_ASSERT_GREATER_THAN(0, id);
    others[n++] = id;
  }
  Lock(&g_delete_lock);
  const ID child = test_spawn(blocked_locker, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  DeleteLock(&g_delete_lock);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_delete_lock, NULL));
  while (n != 0) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_sem(others[--n]));
  }
  Lock(&g_delete_lock);
  tk_dly_tsk(PAUSE_MS);
  const BOOL returned = g_delete_released;
  DeleteLock(&g_delete_lock);
  test_join_expect(1);
  TEST_ASSERT_TRUE_MESSAGE(returned, "the old waiter joined the new lock");
}

static volatile BOOL g_new_lock_got;

static void new_locker(void *arg) {
  (void)arg;
  Lock(&g_delete_lock);
  g_new_lock_got = TRUE;
  Unlock(&g_delete_lock);
  test_checkpoint();
}

// The free list hands out the other semaphores before the one just deleted, so
// the new lock gets another ID, and the old semaphore stays deleted.
static void
a_released_locker_leaves_a_lock_recreated_under_another_id_alone(void) {
  g_delete_released = FALSE;
  g_new_lock_got = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_delete_lock, NULL));
  const ID old_id = g_delete_lock.id;
  Lock(&g_delete_lock);
  const ID child = test_spawn(blocked_locker, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  DeleteLock(&g_delete_lock);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_delete_lock, NULL));
  const ID new_id = g_delete_lock.id;
  tk_dly_tsk(PAUSE_MS); // The old waiter runs while the new lock is free.
  const BOOL returned = g_delete_released;
  test_spawn(new_locker, FIRST_PRIORITY, NULL);
  const BOOL got = g_new_lock_got;
  DeleteLock(&g_delete_lock);
  test_join_expect(2);
  TEST_ASSERT_NOT_EQUAL(old_id, new_id);
  TEST_ASSERT_TRUE(returned);
  TEST_ASSERT_TRUE_MESSAGE(got, "the old waiter took the new lock");
}

static FastLock g_release_lock;
static volatile BOOL g_released_returned;
static volatile BOOL g_next_got;

static void released_locker(void *arg) {
  (void)arg;
  Lock(&g_release_lock);
  g_released_returned = TRUE;
  Unlock(&g_release_lock);
  test_checkpoint();
}

static void next_locker(void *arg) {
  (void)arg;
  Lock(&g_release_lock);
  g_next_got = TRUE;
  Unlock(&g_release_lock);
  test_checkpoint();
}

// The released task runs immediately at higher priority.
static void
a_released_waiter_retries_before_entering_the_critical_section(void) {
  g_released_returned = FALSE;
  g_next_got = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_release_lock, NULL));
  Lock(&g_release_lock);
  const ID released = test_spawn(released_locker, FIRST_PRIORITY, NULL);
  TEST_ASSERT_FALSE(g_released_returned);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(released));
  TEST_ASSERT_FALSE(g_released_returned);

  test_spawn(next_locker, FIRST_PRIORITY, NULL);
  TEST_ASSERT_FALSE_MESSAGE(g_next_got, "the lock was taken from its holder");
  Unlock(&g_release_lock);
  test_join_expect(2);
  TEST_ASSERT_TRUE(g_released_returned);
  TEST_ASSERT_TRUE(g_next_got);
  Lock(&g_release_lock);
  Unlock(&g_release_lock);
  DeleteLock(&g_release_lock);
}

static void unlocker(void *arg) {
  Unlock(arg);
  test_checkpoint();
}

static FastLock g_other_lock;

static void any_task_may_unlock(void) {
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&g_other_lock, NULL));
  Lock(&g_other_lock);
  test_spawn(unlocker, FIRST_PRIORITY, &g_other_lock);
  test_join_expect(1);
  Lock(&g_other_lock); // Waits for ever if the lock was not given back.
  Unlock(&g_other_lock);
  DeleteLock(&g_other_lock);
}

// ---- The fast multi-lock ----------------------------------------------------

typedef struct {
  FastMLock lock;
  INT no;
  volatile INT inside;
} mlock_contest_t;

static mlock_contest_t g_mcontest;

static void mcontender(void *arg) {
  mlock_contest_t *contest = arg;
  for (INT round = 0; round < ROUNDS; ++round) {
    TEST_ASSERT_EQUAL(E_OK, MLock(&contest->lock, contest->no));
    contest->inside++;
    TEST_ASSERT_EQUAL(1, contest->inside);
    tk_dly_tsk(HOLD_MS);
    contest->inside--;
    TEST_ASSERT_EQUAL(E_OK, MUnlock(&contest->lock, contest->no));
    tk_dly_tsk(PAUSE_MS);
  }
  test_checkpoint();
}

static void a_number_of_a_multi_lock_keeps_two_tasks_out_together(void) {
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_mcontest.lock, NULL));
  g_mcontest.no = 9;
  g_mcontest.inside = 0;
  test_spawn(mcontender, FIRST_PRIORITY, &g_mcontest);
  test_spawn(mcontender, SECOND_PRIORITY, &g_mcontest);
  test_join_expect(2);
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_mcontest.lock));
}

static FastMLock g_independent_lock;

static void takes_another_number(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&g_independent_lock, 2, TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&g_independent_lock, 1, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_independent_lock, 2));
  test_checkpoint();
}

static void a_held_number_does_not_hold_up_another(void) {
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_independent_lock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_independent_lock, 1));
  test_spawn(takes_another_number, FIRST_PRIORITY, NULL);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_independent_lock, 1));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_independent_lock));
}

static FastMLock g_handover_mlock;
static volatile BOOL g_holds;

static void number_holder(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_handover_mlock, 5));
  g_holds = TRUE;
  tk_slp_tsk(TMO_FEVR);
  g_holds = FALSE;
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_handover_mlock, 5));
  test_checkpoint();
}

// The waiter takes the number when it is given back, and holds it.
static void munlock_gives_the_number_to_the_waiter_which_then_holds_it(void) {
  g_holds = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_handover_mlock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_handover_mlock, 5));
  const ID child = test_spawn(number_holder, FIRST_PRIORITY, NULL);
  TEST_ASSERT_FALSE(g_holds);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_handover_mlock, 5));
  TEST_ASSERT_TRUE(g_holds);
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&g_handover_mlock, 5, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&g_handover_mlock, 5, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_handover_mlock));
}

static FastMLock g_retry_mlock;
static volatile BOOL g_retry_got;

enum { LONG_TIMEOUT_MS = 1000 };

static void late_waiter(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&g_retry_mlock, 4, LONG_TIMEOUT_MS));
  g_retry_got = TRUE;
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_retry_mlock, 4));
  test_checkpoint();
}

// The waiter has the number from the MUnlock() on, though it has not run yet,
// as a waiter for a fast lock has: a task that locks next waits for the
// waiter, however soon it comes, and the waiter does not time out.
static void munlock_hands_the_number_to_a_waiter_that_has_not_run_yet(void) {
  g_retry_got = FALSE;
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_retry_mlock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_retry_mlock, 4));
  test_spawn(late_waiter, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS); // The child runs and waits for number 4.
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_retry_mlock, 4));
  TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, MLockTmo(&g_retry_mlock, 4, TMO_POL),
                            "the number was taken ahead of the waiter");
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_retry_mlock, 4)); // Waits for the waiter.
  TEST_ASSERT_TRUE_MESSAGE(g_retry_got, "the number was not the waiter's");
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_retry_mlock, 4));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_retry_mlock));
}

static FastMLock g_recreated_mlock;
static volatile ER g_deleted_wait_result;

static void waiter_of_a_deleted_lock(void *arg) {
  (void)arg;
  g_deleted_wait_result = MLock(&g_recreated_mlock, 1);
  test_checkpoint();
}

static void timed_waiter_of_a_deleted_lock(void *arg) {
  (void)arg;
  g_deleted_wait_result = MLockTmo(&g_recreated_mlock, 1, LONG_TIMEOUT_MS);
  test_checkpoint();
}

static void waiter_of_the_new_lock(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&g_recreated_mlock, 1, LONG_TIMEOUT_MS));
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_recreated_mlock, 1));
  test_checkpoint();
}

// A task whose wait has ended, by a delete or by a release, runs after the lock
// is created again in the same control block, and must leave the new lock
// alone. The case runs before the child, which has the lower priority.
static void recreate_while_a_released_waiter_has_not_run(void (*waiter)(void *),
                                                         BOOL release_first,
                                                         ER expected) {
  static ID others[CFN_MAX_FLGID];
  UINT n = 0;
  g_deleted_wait_result = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_recreated_mlock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_recreated_mlock, 1));
  while (n < CFN_MAX_FLGID) {
    const ID id = tk_cre_flg(&(T_CFLG){0});
    if (id == E_LIMIT) {
      break;
    }
    TEST_ASSERT_GREATER_THAN(0, id);
    others[n++] = id;
  }
  const ID child = test_spawn(waiter, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS); // The child runs and waits for number 1.
  if (release_first) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  }
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_recreated_mlock));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_recreated_mlock, NULL));
  while (n != 0) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_flg(others[--n]));
  }
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_recreated_mlock, 1));
  tk_dly_tsk(PAUSE_MS); // The child runs.
  TEST_ASSERT_EQUAL(expected, g_deleted_wait_result);

  test_spawn(waiter_of_the_new_lock, LATE_PRIORITY, NULL);
  tk_dly_tsk(PAUSE_MS); // The child runs and waits for number 1.
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_recreated_mlock, 1));
  test_join_expect(2);
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_recreated_mlock));
}

static void a_waiter_released_by_a_delete_leaves_a_new_lock_alone(void) {
  recreate_while_a_released_waiter_has_not_run(waiter_of_a_deleted_lock, FALSE,
                                               E_DLT);
}

static void a_released_waiter_leaves_a_lock_created_again_alone(void) {
  recreate_while_a_released_waiter_has_not_run(timed_waiter_of_a_deleted_lock,
                                               TRUE, E_RLWAI);
}

// Only a lower bound is checked: a stalled host makes a wait longer, never
// shorter.
static void a_timed_wait_returns_e_tmout_not_before_the_limit(void) {
  static FastMLock lock;
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&lock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&lock, 3));

  UW start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&lock, 3, TIMEOUT_MS));
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TIMEOUT_MS * TEST_MTIME_PER_MS,
                                      (UW)(test_mtime() - start));

  start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo_u(&lock, 3, (TMO_U)TIMEOUT_MS * 1000));
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TIMEOUT_MS * TEST_MTIME_PER_MS,
                                      (UW)(test_mtime() - start));

  // The waits that gave up left the number with its holder.
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&lock, 3, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&lock, 3));
  // They also left no waiter behind: a number given back is free, which a task
  // that cannot wait (dispatch disabled) can show, as it can take only that.
  TEST_ASSERT_EQUAL(E_OK, tk_dis_dsp());
  const ER taken = MLock(&lock, 3);
  TEST_ASSERT_EQUAL(E_OK, tk_ena_dsp());
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, taken, "a waiter was left counted");
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&lock, 3));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&lock));
}

static FastMLock g_end_lock;
static volatile ER g_wait_result;

static void number_waiter(void *arg) {
  (void)arg;
  g_wait_result = MLock(&g_end_lock, 6);
  test_checkpoint();
}

static void delete_multi_lock_ends_a_wait_with_e_dlt(void) {
  g_wait_result = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_end_lock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_end_lock, 6));
  test_spawn(number_waiter, FIRST_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_SYS, g_wait_result);
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_end_lock));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_DLT, g_wait_result);
}

static void tk_rel_wai_ends_a_multi_lock_wait_with_e_rlwai(void) {
  g_wait_result = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&g_end_lock, NULL));
  TEST_ASSERT_EQUAL(E_OK, MLock(&g_end_lock, 6));
  const ID child = test_spawn(number_waiter, FIRST_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_SYS, g_wait_result);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(child));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_RLWAI, g_wait_result);
  TEST_ASSERT_EQUAL_MESSAGE(
      E_TMOUT, MLockTmo(&g_end_lock, 6, TMO_POL),
      "the released wait took the number from its holder");
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&g_end_lock, 6));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&g_end_lock));
}

static const test_case_t s_cases[] = {
    CASE(a_fast_lock_keeps_two_tasks_out_of_the_critical_section_together),
    CASE(unlock_serves_the_waiter_of_the_highest_priority_first),
    CASE(unlock_hands_the_lock_to_a_waiter_that_has_not_run_yet),
    CASE(a_released_waiter_takes_a_lock_given_back_before_it_retries),
    CASE(delete_lock_releases_the_tasks_that_wait),
    CASE(a_released_locker_does_not_wait_on_a_recreated_lock),
    CASE(a_released_locker_leaves_a_lock_recreated_under_another_id_alone),
    CASE(a_released_waiter_retries_before_entering_the_critical_section),
    CASE(any_task_may_unlock),
    CASE(a_number_of_a_multi_lock_keeps_two_tasks_out_together),
    CASE(a_held_number_does_not_hold_up_another),
    CASE(munlock_gives_the_number_to_the_waiter_which_then_holds_it),
    CASE(munlock_hands_the_number_to_a_waiter_that_has_not_run_yet),
    CASE(a_waiter_released_by_a_delete_leaves_a_new_lock_alone),
    CASE(a_released_waiter_leaves_a_lock_created_again_alone),
    CASE(a_timed_wait_returns_e_tmout_not_before_the_limit),
    CASE(delete_multi_lock_ends_a_wait_with_e_dlt),
    CASE(tk_rel_wai_ends_a_multi_lock_wait_with_e_rlwai),
};

TEST_SUITE_MAIN("fastlock", s_cases, 5000)
