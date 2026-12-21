/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The fast lock and the fast multi-lock: exclusion that takes the kernel in
// only to wait. The tests here run one task at a time on the fake machine, so
// they check what does not need a second task to resume: the calls that do not
// wait, the refusals, the state of a task that does wait, and what ends its
// wait. The take-over of a lock by a waiter that runs again is checked on the
// target (the `fastlock` suite).

#include <limits.h>
#include <stdint.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "timer.h"

// What the lock calls take of the specification's UINT width.
enum { LOCK_NUMBERS = sizeof(UINT) * CHAR_BIT };

static const UB *NAME = (const UB *)"test";

static FastLock s_lock;
static FastMLock s_mlock;

// ---- The fast lock ----------------------------------------------------------

static void
test_a_free_fast_lock_is_taken_and_given_back_without_waiting(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  for (UINT i = 0; i < 3; ++i) {
    BOOL waited;
    HOST_TRY_WAIT(waited, Lock(&s_lock));
    TEST_ASSERT_FALSE(waited);
    Unlock(&s_lock);
  }
  DeleteLock(&s_lock);
}

static void test_a_task_that_locks_a_held_fast_lock_waits(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);

  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTW_SEM, host_tcb(other)->tskwait);
  host_check_kernel_state();
}

static void test_unlock_makes_the_waiting_task_ready(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));

  host_set_current(holder);
  Unlock(&s_lock);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(other)->wupcause);
  host_check_kernel_state();
}

// The queue of waiters is in the order of task priority, not of arrival.
static void test_unlock_serves_the_waiter_of_the_highest_priority_first(void) {
  const ID holder = host_make_task(2);
  const ID low = host_make_task(8);
  const ID high = host_make_task(6);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(low);
  HOST_EXPECT_WAIT(Lock(&s_lock));
  host_set_current(high);
  HOST_EXPECT_WAIT(Lock(&s_lock));

  host_set_current(holder);
  Unlock(&s_lock);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(high)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(low)->tskstat);
  host_check_kernel_state();
}

// Giving a lock back with nobody waiting leaves nothing behind that lets the
// next contender through.
static void test_a_lock_given_back_still_holds_off_the_next_contender(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  Unlock(&s_lock);
  Lock(&s_lock);
  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));
  host_check_kernel_state();
}

// A fast lock costs a semaphore of the system, so the table of semaphores
// bounds the fast locks, and deleting one gives the semaphore back.
static void test_a_fast_lock_takes_a_semaphore_and_delete_gives_it_back(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  static FastLock locks[CFN_MAX_SEMID];
  for (UINT i = 0; i < CFN_MAX_SEMID; ++i) {
    TEST_ASSERT_EQUAL(E_OK, CreateLock(&locks[i], NAME));
  }
  FastLock extra;
  TEST_ASSERT_EQUAL(E_LIMIT, CreateLock(&extra, NAME));
  DeleteLock(&locks[3]);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&extra, NAME));
  TEST_ASSERT_EQUAL(E_LIMIT, CreateLock(&locks[3], NAME));
}

// The kernel never mixes a fast lock with a semaphore of the program.
static void test_a_fast_lock_does_not_disturb_a_semaphore_of_the_program(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID semid = tk_cre_sem(&(T_CSEM){.maxsem = 1, .isemcnt = 1});
  TEST_ASSERT_GREATER_THAN(0, semid);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  Lock(&s_lock);
  Unlock(&s_lock);
  DeleteLock(&s_lock);
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(semid, 1, TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_wai_sem(semid, 1, TMO_POL));
}

static void test_delete_lock_ends_the_wait_of_a_task_with_e_dlt(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));

  host_set_current(holder);
  DeleteLock(&s_lock);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL(E_DLT, host_tcb(other)->wupcause);
  host_check_kernel_state();
}

// Lock() has no error code for a wait that cannot happen: it returns, and the
// holder keeps the lock. A lock that is free needs no wait at all.
static void
test_a_lock_that_cannot_wait_returns_and_a_free_one_works_in_a_handler(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);

  host_set_current(other);
  tk_dis_dsp();
  BOOL waited;
  HOST_TRY_WAIT(waited, Lock(&s_lock));
  TEST_ASSERT_FALSE(waited);
  tk_ena_dsp();
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, host_tcb(other)->tskstat);
  host_check_kernel_state();

  static FastLock free_lock;
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&free_lock, NAME));
  host_context_t entered = host_enter(TRUE, FALSE);
  HOST_TRY_WAIT(waited, Lock(&free_lock));
  TEST_ASSERT_FALSE(waited);
  Unlock(&free_lock);
  host_leave(entered);
}

// A task that has banned waits for semaphores still waits for a fast lock,
// which has no error to report the ban with.
static void test_a_task_with_waits_disabled_still_waits_for_a_lock(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 2));

  host_set_current(other);
  TEST_ASSERT_GREATER_OR_EQUAL(0, tk_dis_wai(TSK_SELF, TTW_SEM | TTW_FLG));
  HOST_EXPECT_WAIT(Lock(&s_lock));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(other)->tskstat);
  const ID third = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(third);
  TEST_ASSERT_GREATER_OR_EQUAL(0, tk_dis_wai(TSK_SELF, TTW_SEM | TTW_FLG));
  HOST_EXPECT_WAIT(MLock(&s_mlock, 2));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(third)->tskstat);

  // A ban that comes while a task waits does not end the wait either.
  const ID late = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(late);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 2));
  host_set_current(holder);
  TEST_ASSERT_GREATER_OR_EQUAL(0, tk_dis_wai(late, TTW_SEM | TTW_FLG));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(late)->tskstat);
  host_check_kernel_state();
}

static void test_a_deleted_fast_lock_can_be_created_again(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  Lock(&s_lock);
  DeleteLock(&s_lock);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NULL));
  BOOL waited;
  HOST_TRY_WAIT(waited, Lock(&s_lock));
  TEST_ASSERT_FALSE_MESSAGE(waited, "the new lock was still locked");
}

// ---- A task that is terminated while it waits
// --------------------------------

// The waiter's place in the lock is kernel bookkeeping, not something the task
// took, so it goes with the wait: the lock, once free, is taken even where a
// wait is impossible, and holds off the next contender.
static void expect_free_lock_is_taken_where_waiting_is_impossible(void) {
  T_RSEM rsem;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_sem(s_lock.id, &rsem));
  TEST_ASSERT_EQUAL_MESSAGE(0, rsem.semcnt, "a unit is left for a dead waiter");

  TEST_ASSERT_EQUAL(E_OK, tk_dis_dsp());
  BOOL waited;
  HOST_TRY_WAIT(waited, Lock(&s_lock));
  TEST_ASSERT_FALSE(waited);
  TEST_ASSERT_EQUAL(E_OK, tk_ena_dsp());

  const ID next = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(next);
  HOST_EXPECT_WAIT(Lock(&s_lock));
}

static void test_a_lock_stays_usable_after_its_waiter_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  Unlock(&s_lock);
  expect_free_lock_is_taken_where_waiting_is_impossible();
  host_check_kernel_state();
}

static void
test_a_lock_stays_usable_after_a_suspended_waiter_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(other));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  Unlock(&s_lock);
  expect_free_lock_is_taken_where_waiting_is_impossible();
  host_check_kernel_state();
}

// A waiter that tk_rel_wai() ended is ready to retry the wait. Terminated
// before it runs, it has no place in the lock left, whether the holder gives
// the lock back afterwards or before.
static void
test_a_lock_stays_usable_after_a_released_waiter_is_terminated(void) {
  for (UINT unlock_first = 0; unlock_first < 2; ++unlock_first) {
    host_reset();
    const ID holder = host_make_task(HOST_HIGH_PRIORITY);
    const ID other = host_make_task(HOST_LOW_PRIORITY);
    TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
    host_set_current(holder);
    Lock(&s_lock);
    host_set_current(other);
    HOST_EXPECT_WAIT(Lock(&s_lock));

    host_set_current(holder);
    TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(other));
    if (unlock_first) {
      Unlock(&s_lock);
    }
    TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
    if (!unlock_first) {
      Unlock(&s_lock);
    }
    expect_free_lock_is_taken_where_waiting_is_impossible();
    host_check_kernel_state();
  }
}

// The terminated waiter's place goes, and only that one: the other waiter is
// still served.
static void
test_unlock_serves_the_waiter_left_after_another_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID gone = host_make_task(HOST_LOW_PRIORITY);
  const ID stays = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(gone);
  HOST_EXPECT_WAIT(Lock(&s_lock));
  host_set_current(stays);
  HOST_EXPECT_WAIT(Lock(&s_lock));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(gone));
  Unlock(&s_lock);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(stays)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(stays)->wupcause);
  host_check_kernel_state();
}

// A waiter that is handed the lock holds it, though it has not run. Terminated
// later, while it waits on a semaphore of its own, it keeps the lock as any
// holder does: the next contender waits.
static void
test_a_holder_that_waits_on_a_semaphore_and_is_terminated_keeps_the_lock(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateLock(&s_lock, NAME));
  const ID semid = tk_cre_sem(&(T_CSEM){.maxsem = 1, .isemcnt = 0});
  TEST_ASSERT_GREATER_THAN(0, semid);
  host_set_current(holder);
  Lock(&s_lock);
  host_set_current(other);
  HOST_EXPECT_WAIT(Lock(&s_lock));
  host_set_current(holder);
  Unlock(&s_lock);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(other)->wupcause);
  host_set_current(other);
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 1, TMO_FEVR));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  HOST_EXPECT_WAIT(Lock(&s_lock));
  host_check_kernel_state();
}

// ---- The fast multi-lock ----------------------------------------------------

static void test_every_lock_number_of_a_multi_lock_is_independent(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  for (INT no = 0; no < LOCK_NUMBERS; ++no) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, MLockTmo(&s_mlock, no, TMO_POL), "lock");
  }
  for (INT no = 0; no < LOCK_NUMBERS; ++no) {
    TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, MLockTmo(&s_mlock, no, TMO_POL),
                              "a number that is held");
  }
  // Giving one back frees that number and no other.
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 5));
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&s_mlock, 5, TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&s_mlock, 4, TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&s_mlock, 6, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&s_mlock));
}

// The specification marks the task-independent portion as unavailable without
// an error code: a number that is free is still taken, and one that is held,
// which would need a wait, is E_CTX and stays with its holder.
static void
test_a_handler_takes_a_free_number_and_gets_e_ctx_for_a_held_one(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 3));
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 4));
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, MLock(&s_mlock, 3));
  TEST_ASSERT_EQUAL(E_CTX, MLockTmo(&s_mlock, 3, HOST_WAIT_MS));
  host_assert_unchanged(&before, "the refused waits");
  host_leave(entered);
  TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, MLockTmo(&s_mlock, 3, TMO_POL),
                            "the holder lost its number");
  TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, MLockTmo(&s_mlock, 4, TMO_POL),
                            "the handler lost its number");
}

static void test_a_free_multi_lock_is_taken_without_waiting(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  BOOL waited;
  ER ercd = E_SYS;
  HOST_TRY_WAIT(waited, ercd = MLock(&s_mlock, 0));
  TEST_ASSERT_FALSE(waited);
  TEST_ASSERT_EQUAL(E_OK, ercd);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 0));
  HOST_TRY_WAIT(waited, ercd = MLock(&s_mlock, LOCK_NUMBERS - 1));
  TEST_ASSERT_FALSE(waited);
  TEST_ASSERT_EQUAL(E_OK, ercd);
}

static void test_a_lock_number_outside_the_width_of_uint_is_e_par(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  static const INT bad[] = {-1, LOCK_NUMBERS, LOCK_NUMBERS + 1, INT_MIN,
                            INT_MAX};
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, MLock(&s_mlock, bad[i]), "MLock");
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, MLockTmo(&s_mlock, bad[i], TMO_POL),
                              "MLockTmo");
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, MLockTmo_u(&s_mlock, bad[i], 0),
                              "MLockTmo_u");
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, MUnlock(&s_mlock, bad[i]), "MUnlock");
  }
  host_assert_unchanged(&before, "the refusals");
  // None of the refusals took a number.
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&s_mlock, 0, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&s_mlock, LOCK_NUMBERS - 1, TMO_POL));
}

// A time limit below TMO_FEVR is refused whether or not the number is free.
static void test_a_time_limit_below_tmo_fevr_is_e_par(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo(&s_mlock, 0, TMO_FEVR - 1));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo(&s_mlock, 0, INT_MIN));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo_u(&s_mlock, 0, TMO_FEVR - 1));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo_u(&s_mlock, 0, INT64_MIN));
  host_assert_unchanged(&before, "the refusals");
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, MLockTmo(&s_mlock, 0, TMO_POL),
                            "a refusal took the number");
}

static void test_a_multi_lock_that_is_not_created_or_is_deleted_is_e_par(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  FastMLock never = {0};
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_PAR, MLock(&never, 0));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo(&never, 0, TMO_POL));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo_u(&never, 0, 0));
  TEST_ASSERT_EQUAL(E_PAR, MUnlock(&never, 0));
  TEST_ASSERT_EQUAL(E_PAR, DeleteMLock(&never));
  TEST_ASSERT_EQUAL(E_PAR, MLock(NULL, 0));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo(NULL, 0, TMO_POL));
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo_u(NULL, 0, 0));
  TEST_ASSERT_EQUAL(E_PAR, MUnlock(NULL, 0));
  TEST_ASSERT_EQUAL(E_PAR, DeleteMLock(NULL));
  host_assert_unchanged(&before, "the refusals of a lock that is not created");

  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&s_mlock));
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_PAR, MLockTmo(&s_mlock, 0, TMO_POL));
  TEST_ASSERT_EQUAL(E_PAR, MUnlock(&s_mlock, 0));
  TEST_ASSERT_EQUAL(E_PAR, DeleteMLock(&s_mlock));
  host_assert_unchanged(&before, "the refusals");
}

static void
test_a_task_that_locks_a_held_number_waits_and_unlock_readies_it(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));

  host_set_current(other);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTW_FLG, host_tcb(other)->tskwait);

  host_tcb(other)->wupcause = E_SYS;
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 7));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(other)->wupcause);
  // The number is the waiter's from the unlock on, though it has not run.
  TEST_ASSERT_EQUAL(E_TMOUT, MLockTmo(&s_mlock, 7, TMO_POL));
  host_check_kernel_state();
}

// The queue of waiters for a number is in the order of task priority.
static void
test_unlock_serves_the_waiter_of_the_highest_priority_for_a_number(void) {
  const ID holder = host_make_task(2);
  const ID low = host_make_task(8);
  const ID high = host_make_task(6);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 3));
  host_set_current(low);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 3));
  host_set_current(high);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 3));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 3));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(high)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(low)->tskstat);
  host_check_kernel_state();
}

// Tasks that wait for different numbers of one multi-lock wait together.
static void test_tasks_wait_for_different_numbers_of_one_multi_lock(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID first = host_make_task(HOST_LOW_PRIORITY);
  const ID second = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 1));
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 2));
  host_set_current(first);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 1));
  host_set_current(second);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 2));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(first)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(second)->tskstat);

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 2));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(first)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(second)->tskstat);
  host_check_kernel_state();
}

// A task waits for its own number only: giving back another number leaves it.
static void test_unlock_of_another_number_leaves_the_waiter_waiting(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 8));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 8));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(other)->tskstat);
  // Nobody waits for number 8, so it is free to take at once although a task
  // waits for the lock.
  TEST_ASSERT_EQUAL(E_OK, MLockTmo(&s_mlock, 8, TMO_POL));
  host_check_kernel_state();
}

// The end of the time limit is the semantics of tk_wai_flg(), checked by its
// own tests and, with a lock, on the target.
static void test_a_timed_multi_lock_wait_has_a_time_limit(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 1));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLockTmo(&s_mlock, 1, HOST_WAIT_MS));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(other)->tskstat);
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_timer_queue, &host_tcb(other)->head));
  // The same wait in microseconds.
  const ID third = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(third);
  HOST_EXPECT_WAIT(MLockTmo_u(&s_mlock, 1, (TMO_U)HOST_WAIT_MS * 1000));
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_timer_queue, &host_tcb(third)->head));
  host_check_kernel_state();
}

static void test_delete_multi_lock_ends_the_wait_of_a_task_with_e_dlt(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 2));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 2));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&s_mlock));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL(E_DLT, host_tcb(other)->wupcause);
  host_check_kernel_state();
}

// A task that reaches the wait after the lock was deleted (a copy of the
// control block stands for it) finds the event flag gone and gets the E_DLT of
// a task that the delete released.
static void test_a_wait_for_an_event_flag_that_is_gone_ends_with_e_dlt(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 6));
  FastMLock stale = s_mlock;
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&s_mlock));
  TEST_ASSERT_EQUAL(E_DLT, MLockTmo(&stale, 6, TMO_POL));
}

// A multi-lock costs an event flag of the system.
static void
test_a_multi_lock_takes_an_event_flag_and_delete_gives_it_back(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  static FastMLock locks[CFN_MAX_FLGID];
  for (UINT i = 0; i < CFN_MAX_FLGID; ++i) {
    TEST_ASSERT_EQUAL(E_OK, CreateMLock(&locks[i], NAME));
  }
  FastMLock extra;
  TEST_ASSERT_EQUAL(E_LIMIT, CreateMLock(&extra, NAME));
  TEST_ASSERT_EQUAL(E_OK, DeleteMLock(&locks[2]));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&extra, NAME));
}

// A lock that is given back with nobody waiting is free at once, however often
// it is taken.
static void test_a_lock_given_back_with_no_waiter_can_be_taken_at_once(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  for (UINT i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL(E_OK, MLockTmo(&s_mlock, 9, TMO_POL));
    TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 9));
  }
}

// ---- A task that is terminated while it waits
// --------------------------------

// As for the fast lock: the count of waiters is the kernel's, so the number is
// free after the holder gives it back, also where a wait is impossible.
static void expect_free_number_is_taken_where_waiting_is_impossible(ID holder) {
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 7));
  TEST_ASSERT_EQUAL(E_OK, tk_dis_dsp());
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, MLockTmo(&s_mlock, 7, TMO_POL),
                            "the number stayed held for a dead waiter");
  TEST_ASSERT_EQUAL(E_OK, tk_ena_dsp());
  TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, MLockTmo(&s_mlock, 7, TMO_POL),
                            "the number was not taken");

  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 7));
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, MLock(&s_mlock, 7),
                            "a handler cannot take a free number");
  host_leave(entered);
}

static void
test_a_multi_lock_stays_usable_after_its_waiter_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  expect_free_number_is_taken_where_waiting_is_impossible(holder);
  host_check_kernel_state();
}

static void
test_a_multi_lock_stays_usable_after_a_suspended_waiter_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(other));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  expect_free_number_is_taken_where_waiting_is_impossible(holder);
  host_check_kernel_state();
}

static void
test_munlock_serves_the_waiter_left_after_another_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID gone = host_make_task(HOST_LOW_PRIORITY);
  const ID stays = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));
  host_set_current(gone);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));
  host_set_current(stays);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(gone));
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 7));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(stays)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(stays)->wupcause);
  host_check_kernel_state();
}

// A waiter whose time limit ran out is ready to return E_TMOUT. Terminated
// before it runs, it is no longer counted as a waiter.
static void
test_a_multi_lock_stays_usable_after_a_timed_out_waiter_is_terminated(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLockTmo(&s_mlock, 7, HOST_WAIT_MS));

  host_set_current(holder);
  host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS));
  TEST_ASSERT_EQUAL(E_TMOUT, host_tcb(other)->wupcause);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  expect_free_number_is_taken_where_waiting_is_impossible(holder);
  host_check_kernel_state();
}

// A waiter that is handed a number holds it, though it has not run. Terminated
// later, while it waits on an event flag of its own, it keeps the number as any
// holder does, and is no longer counted as a waiter: the number is free once it
// is given back.
static void
test_a_holder_that_waits_on_a_flag_and_is_terminated_keeps_the_number(void) {
  const ID holder = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL(E_OK, CreateMLock(&s_mlock, NAME));
  const ID flgid = tk_cre_flg(&(T_CFLG){.flgatr = TA_WMUL});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MLock(&s_mlock, 7));
  host_set_current(other);
  HOST_EXPECT_WAIT(MLock(&s_mlock, 7));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, MUnlock(&s_mlock, 7));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(other)->wupcause);
  host_set_current(other);
  UINT flgptn;
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 1, TWF_ORW, &flgptn, TMO_FEVR));

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(other));
  TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, MLockTmo(&s_mlock, 7, TMO_POL),
                            "the terminated holder lost its number");
  expect_free_number_is_taken_where_waiting_is_impossible(holder);
  host_check_kernel_state();
}

void run_fastlock_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_free_fast_lock_is_taken_and_given_back_without_waiting);
  RUN_TEST(test_a_task_that_locks_a_held_fast_lock_waits);
  RUN_TEST(test_unlock_makes_the_waiting_task_ready);
  RUN_TEST(test_unlock_serves_the_waiter_of_the_highest_priority_first);
  RUN_TEST(test_a_lock_given_back_still_holds_off_the_next_contender);
  RUN_TEST(test_a_fast_lock_takes_a_semaphore_and_delete_gives_it_back);
  RUN_TEST(test_a_fast_lock_does_not_disturb_a_semaphore_of_the_program);
  RUN_TEST(test_delete_lock_ends_the_wait_of_a_task_with_e_dlt);
  RUN_TEST(
      test_a_lock_that_cannot_wait_returns_and_a_free_one_works_in_a_handler);
  RUN_TEST(test_a_task_with_waits_disabled_still_waits_for_a_lock);
  RUN_TEST(test_a_deleted_fast_lock_can_be_created_again);
  RUN_TEST(test_a_lock_stays_usable_after_its_waiter_is_terminated);
  RUN_TEST(test_a_lock_stays_usable_after_a_suspended_waiter_is_terminated);
  RUN_TEST(test_unlock_serves_the_waiter_left_after_another_is_terminated);
  RUN_TEST(test_a_lock_stays_usable_after_a_released_waiter_is_terminated);
  RUN_TEST(
      test_a_holder_that_waits_on_a_semaphore_and_is_terminated_keeps_the_lock);
  RUN_TEST(test_every_lock_number_of_a_multi_lock_is_independent);
  RUN_TEST(test_a_handler_takes_a_free_number_and_gets_e_ctx_for_a_held_one);
  RUN_TEST(test_a_free_multi_lock_is_taken_without_waiting);
  RUN_TEST(test_a_lock_number_outside_the_width_of_uint_is_e_par);
  RUN_TEST(test_a_time_limit_below_tmo_fevr_is_e_par);
  RUN_TEST(test_a_multi_lock_that_is_not_created_or_is_deleted_is_e_par);
  RUN_TEST(test_a_task_that_locks_a_held_number_waits_and_unlock_readies_it);
  RUN_TEST(test_unlock_serves_the_waiter_of_the_highest_priority_for_a_number);
  RUN_TEST(test_tasks_wait_for_different_numbers_of_one_multi_lock);
  RUN_TEST(test_unlock_of_another_number_leaves_the_waiter_waiting);
  RUN_TEST(test_a_timed_multi_lock_wait_has_a_time_limit);
  RUN_TEST(test_delete_multi_lock_ends_the_wait_of_a_task_with_e_dlt);
  RUN_TEST(test_a_wait_for_an_event_flag_that_is_gone_ends_with_e_dlt);
  RUN_TEST(test_a_multi_lock_takes_an_event_flag_and_delete_gives_it_back);
  RUN_TEST(test_a_lock_given_back_with_no_waiter_can_be_taken_at_once);
  RUN_TEST(test_a_multi_lock_stays_usable_after_its_waiter_is_terminated);
  RUN_TEST(
      test_a_multi_lock_stays_usable_after_a_suspended_waiter_is_terminated);
  RUN_TEST(test_munlock_serves_the_waiter_left_after_another_is_terminated);
  RUN_TEST(
      test_a_multi_lock_stays_usable_after_a_timed_out_waiter_is_terminated);
  RUN_TEST(
      test_a_holder_that_waits_on_a_flag_and_is_terminated_keeps_the_number);
}
