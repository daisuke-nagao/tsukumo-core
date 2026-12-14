/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of mutexes from a task: creating and deleting them (tk_cre_mtx,
// tk_del_mtx), locking and unlocking them (tk_loc_mtx, tk_unl_mtx) between
// tasks, tk_ref_mtx, and the priority that a holder runs at under TA_CEILING
// and TA_INHERIT. The PC unit tests check every refusal and the queues; these
// cases check that the calls work on the target: the order in which waiting
// tasks get a mutex, how a wait ends, a mutex that a task holds when it ends,
// and a priority inversion that TA_INHERIT ends.
//
// Every case deletes the mutexes it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MTXID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  OUTRANKS_CASE = 2,
  ALSO_OUTRANKS_CASE = 3,
  CLEANUP = -1,
  // A sleep of the case, for the tasks below it to run up to their first wait.
  LET_CHILDREN_RUN_MS = 20,
  // The limit of the wait that ends by time-out; the wait takes at least this
  // less one tick, since it may begin just before an edge.
  LOCK_LIMIT_MS = 30,
  TICK_MS = 10
};
_Static_assert(ALSO_OUTRANKS_CASE < TEST_CASE_PRIORITY,
               "the children must run before the case resumes");

static ID create_mutex(ATR mtxatr, PRI ceilpri) {
  return tk_cre_mtx(&(T_CMTX){.mtxatr = mtxatr, .ceilpri = ceilpri});
}

// Deleting an ID makes it E_NOEXS, and creation still works after it.
static void mutex_deleted_id_reports_no_object(void) {
  ID mtxid = create_mutex(TA_TFIFO, 0);
  TEST_ASSERT_GREATER_THAN(E_OK, mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mtx(mtxid));

  ID again = create_mutex(TA_CEILING, 1);
  TEST_ASSERT_GREATER_THAN(E_OK, again);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(again));
}

// Every slot can be in use at once; one more is E_LIMIT, and a deleted slot's
// ID is the one the next creation gets.
static void mutex_slots_run_out_and_come_back_on_delete(void) {
  ID ids[CFN_MAX_MTXID];
  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    ids[i] = create_mutex(TA_INHERIT, 0);
    TEST_ASSERT_GREATER_THAN(E_OK, ids[i]);
    for (UINT j = 0; j < i; ++j) {
      TEST_ASSERT_NOT_EQUAL(ids[j], ids[i]);
    }
  }
  TEST_ASSERT_EQUAL(E_LIMIT, create_mutex(TA_TFIFO, 0));

  enum { FREED = CFN_MAX_MTXID / 2 };
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(ids[FREED]));
  TEST_ASSERT_EQUAL(ids[FREED], create_mutex(TA_TPRI, 0));

  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(ids[i]));
  }
}

// The attributes the kernel does not support are refused, and so is a ceiling
// outside the priorities.
static void mutex_refuses_unsupported_attributes_and_ceilings(void) {
  TEST_ASSERT_EQUAL(E_RSATR, create_mutex(TA_DSNAME, 0));
  TEST_ASSERT_EQUAL(E_RSATR, create_mutex(TA_NODISWAI, 0));
  TEST_ASSERT_EQUAL(E_PAR, create_mutex(TA_CEILING, 0));
  TEST_ASSERT_EQUAL(E_PAR, create_mutex(TA_CEILING, CFN_MAX_PRI + 1));
  TEST_ASSERT_EQUAL(E_PAR, tk_cre_mtx(NULL));
}

// Only an interrupt handler is refused: a task may create and delete with
// interrupts disabled, and the calls leave them disabled.
static void mutex_task_with_interrupts_disabled_creates_and_deletes(void) {
  UINT intsts;
  DI(intsts);
  ID mtxid = create_mutex(TA_TFIFO, 0);
  BOOL off_after_create = !test_irq_enabled();
  ER deleted = mtxid > 0 ? tk_del_mtx(mtxid) : E_SYS;
  BOOL off_after_delete = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_GREATER_THAN(E_OK, mtxid);
  TEST_ASSERT_TRUE(off_after_create);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_TRUE(off_after_delete);
}

// A wait call is refused with interrupts disabled, even for a free mutex, and
// refusing it changes nothing; tk_unl_mtx() is not a wait call, and works.
static void
mutex_with_interrupts_disabled_refuses_a_lock_and_allows_an_unlock(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  TEST_ASSERT_GREATER_THAN(E_OK, mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(mtxid, TMO_POL));
  UINT intsts;
  DI(intsts);
  const ER unlocked = tk_unl_mtx(mtxid);
  const BOOL off_after_unlock = !test_irq_enabled();
  const ER locked = tk_loc_mtx(mtxid, TMO_POL);
  const BOOL off_after_lock = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_EQUAL(E_OK, unlocked);
  TEST_ASSERT_TRUE(off_after_unlock);
  TEST_ASSERT_EQUAL(E_CTX, locked);
  TEST_ASSERT_TRUE(off_after_lock);
  // The refused lock left the mutex free.
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
}

static ID s_mtxid;
static const UINT s_tag[3] = {0, 1, 2};
static volatile UINT s_order[4];
static volatile UINT s_taken;
static volatile ER s_result[4];
static _Alignas(16) UW s_stack[TEST_STACK_WORDS];

// Locks the mutex, notes who got it, and unlocks it.
static void claim_in_turn(void *arg) {
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_FEVR));
  s_order[s_taken++] = *(const UINT *)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  test_checkpoint();
}

// Two tasks wait for a mutex that the case holds; the first one to start
// outranks the second by less (a greater number) or by more, and the unlock
// hands the mutex over as the queue goes.
static void check_hand_over_order(ATR mtxatr, UINT first, UINT second) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = mtxatr});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  s_taken = 0;
  const ID a = test_spawn(claim_in_turn, ALSO_OUTRANKS_CASE, (void *)&s_tag[1]);
  const ID b = test_spawn(claim_in_turn, OUTRANKS_CASE, (void *)&s_tag[2]);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(a));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(b));

  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_UINT(2, s_taken);
  TEST_ASSERT_EQUAL_UINT(first, s_order[0]);
  TEST_ASSERT_EQUAL_UINT(second, s_order[1]);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

// Task 1 started first, task 2 outranks it.
static void mutex_tfifo_goes_to_waiters_in_arrival_order(void) {
  check_hand_over_order(TA_TFIFO, 1, 2);
}

static void mutex_tpri_goes_to_waiters_in_priority_order(void) {
  check_hand_over_order(TA_TPRI, 2, 1);
}

static void lock_for(void *arg) {
  const UINT slot = *(const UINT *)arg;
  s_result[slot] = tk_loc_mtx(s_mtxid, slot == 0 ? LOCK_LIMIT_MS : TMO_FEVR);
  test_checkpoint();
}

static void unlock_foreign(void *arg) {
  (void)arg;
  s_result[1] = tk_unl_mtx(s_mtxid);
  test_checkpoint();
}

// A task cannot lock a mutex twice, and cannot unlock one that it does not
// hold.
static void mutex_refuses_a_second_lock_and_an_unlock_by_another_task(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  TEST_ASSERT_EQUAL(E_ILUSE, tk_unl_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_ILUSE, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_ILUSE, tk_loc_mtx(s_mtxid, TMO_FEVR));

  s_result[1] = E_SYS;
  test_spawn(unlock_foreign, OUTRANKS_CASE, NULL);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_ILUSE, s_result[1]);
  // The refused unlock left the mutex with the case.
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

static void mutex_wait_ends_by_time_out(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  s_result[0] = E_SYS;
  const UW start = test_mtime();
  test_spawn(lock_for, OUTRANKS_CASE, (void *)&s_tag[0]);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_TMOUT, s_result[0]);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT((UW)(LOCK_LIMIT_MS - TICK_MS) *
                                        TEST_MTIME_PER_MS,
                                    (UW)(test_mtime() - start));
  // The time-out left the mutex with the case.
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

static void mutex_wait_ends_by_release_and_by_delete(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TPRI});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  s_result[1] = s_result[2] = E_SYS;
  const ID released = test_spawn(lock_for, OUTRANKS_CASE, (void *)&s_tag[1]);
  test_spawn(lock_for, ALSO_OUTRANKS_CASE, (void *)&s_tag[2]);

  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(released));
  TEST_ASSERT_EQUAL(E_RLWAI, s_result[1]);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
  test_join_expect(2);
  TEST_ASSERT_EQUAL(E_DLT, s_result[2]);
}

// The holder ends without unlocking: the waiter gets the mutex, and ends
// without unlocking too, which frees it.
static void hold_and_sleep(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  test_checkpoint();
}

static void lock_and_end(void *arg) {
  (void)arg;
  s_result[3] = tk_loc_mtx(s_mtxid, TMO_FEVR);
  test_checkpoint();
}

static void mutex_of_an_ending_task_goes_to_its_waiter(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  s_result[3] = E_SYS;
  const ID holder = test_spawn(hold_and_sleep, ALSO_OUTRANKS_CASE, NULL);
  test_spawn(lock_and_end, OUTRANKS_CASE, NULL);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(holder));

  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(holder));
  test_join_expect(2);
  TEST_ASSERT_EQUAL(E_OK, s_result[3]);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

// A task that ends with tk_ext_tsk() (not the runner's tk_exd_tsk()) frees what
// it holds as well.
static void hold_two_and_exit(INT stacd, void *exinf) {
  (void)exinf;
  if (stacd == CLEANUP) {
    tk_exd_tsk();
  }
  s_result[0] = tk_loc_mtx(s_mtxid, TMO_POL);
  s_result[1] = tk_loc_mtx(s_mtxid + 1, TMO_POL);
  tk_ext_tsk();
}

static void mutex_of_a_task_that_exits_is_unlocked(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  const ID second = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TPRI});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  TEST_ASSERT_EQUAL(s_mtxid + 1, second);
  s_result[0] = s_result[1] = E_SYS;
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)hold_two_and_exit,
                                     .itskpri = OUTRANKS_CASE,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(E_OK, id);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, s_result[0]);
  TEST_ASSERT_EQUAL(E_OK, s_result[1]);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(second, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(second));

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, CLEANUP));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(second));
}

static T_RMTX refer_to_mutex(void) {
  T_RMTX state = {.exinf = NULL, .htsk = -1, .wtsk = -1};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(s_mtxid, &state));
  return state;
}

// tk_ref_mtx() names the holder and the task that the next unlock serves, and
// a task with interrupts disabled may call it.
static void mutex_reference_names_holder_and_first_waiter(void) {
  static int s_info;
  s_mtxid = tk_cre_mtx(&(T_CMTX){.exinf = &s_info, .mtxatr = TA_TPRI});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  T_RMTX state = refer_to_mutex();
  TEST_ASSERT_EQUAL_PTR(&s_info, state.exinf);
  TEST_ASSERT_EQUAL(0, state.htsk);
  TEST_ASSERT_EQUAL(0, state.wtsk);

  const ID holder = test_spawn(hold_and_sleep, ALSO_OUTRANKS_CASE, NULL);
  state = refer_to_mutex();
  TEST_ASSERT_EQUAL(holder, state.htsk);
  TEST_ASSERT_EQUAL(0, state.wtsk);
  const ID low = test_spawn(lock_and_end, ALSO_OUTRANKS_CASE, NULL);
  state = refer_to_mutex();
  TEST_ASSERT_EQUAL(low, state.wtsk);
  const ID high = test_spawn(lock_and_end, OUTRANKS_CASE, NULL);
  UINT intsts = 0;
  DI(intsts);
  state = refer_to_mutex();
  const BOOL off = !test_irq_enabled();
  EI(intsts);
  TEST_ASSERT_TRUE(off);
  TEST_ASSERT_EQUAL(holder, state.htsk);
  TEST_ASSERT_EQUAL(high, state.wtsk);

  // The holder ends, and the mutex passes to each waiter in turn.
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(holder));
  test_join_expect(3);
  state = refer_to_mutex();
  TEST_ASSERT_EQUAL(0, state.htsk);
  TEST_ASSERT_EQUAL(0, state.wtsk);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

enum { CEILING = 3, HOLDER_BASE = 6, NEW_BASE = 5 };
static T_RTSK s_seen[2];

// Locks the ceiling mutex, notes its own priorities, sleeps, then unlocks and
// notes them again.
static void hold_the_ceiling_mutex(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &s_seen[0]));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &s_seen[1]));
  test_checkpoint();
}

static void takes_the_ceiling_mutex_above_it(void *arg) {
  (void)arg;
  s_result[0] = tk_loc_mtx(s_mtxid, TMO_POL);
  test_checkpoint();
}

// A task that holds a TA_CEILING mutex runs at its ceiling, and goes back to
// its base priority at the unlock. tk_chg_pri() changes only the base
// priority meanwhile, and refuses one above the ceiling. A task of a priority
// above the ceiling cannot lock it.
static void mutex_ceiling_raises_the_holder_until_the_unlock(void) {
  s_mtxid = create_mutex(TA_CEILING, CEILING);
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  s_result[0] = E_SYS;
  test_spawn(takes_the_ceiling_mutex_above_it, CEILING - 1, NULL);
  TEST_ASSERT_EQUAL(E_ILUSE, s_result[0]);

  const ID holder = test_spawn(hold_the_ceiling_mutex, HOLDER_BASE, NULL);
  // The holder is below the case: it runs while the case sleeps.
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(LET_CHILDREN_RUN_MS));
  TEST_ASSERT_EQUAL_INT(CEILING, s_seen[0].tskpri);
  TEST_ASSERT_EQUAL_INT(HOLDER_BASE, s_seen[0].tskbpri);

  TEST_ASSERT_EQUAL(E_ILUSE, tk_chg_pri(holder, CEILING - 1));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(holder, NEW_BASE));
  T_RTSK now;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(holder, &now));
  TEST_ASSERT_EQUAL_INT(CEILING, now.tskpri);
  TEST_ASSERT_EQUAL_INT(NEW_BASE, now.tskbpri);

  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(holder));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_INT(NEW_BASE, s_seen[1].tskpri);
  TEST_ASSERT_EQUAL_INT(NEW_BASE, s_seen[1].tskbpri);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

enum { EVENT_UNLOCK = 1, EVENT_WAITER_GOT = 2, EVENT_MEDIUM_RAN = 3 };
enum { INHERIT_LOW = 7, INHERIT_MEDIUM = 5 };

static void note(UINT event) { s_order[s_taken++] = event; }

// The low-priority holder: locks, sleeps, and unlocks when it is woken.
static void inherit_holder(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  note(EVENT_UNLOCK);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  test_checkpoint();
}

static void inherit_waiter(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_FEVR));
  note(EVENT_WAITER_GOT);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_mtxid));
  test_checkpoint();
}

static void medium_task(void *arg) {
  (void)arg;
  note(EVENT_MEDIUM_RAN);
  test_checkpoint();
}

// Priority inversion: a task of high priority waits for a mutex that a task
// of low priority holds, and a task of medium priority is ready. Under
// TA_INHERIT the holder runs at the priority of the waiter, so it unlocks
// before the medium task gets the processor; under TA_TPRI the medium task
// runs first.
static void check_inversion(ATR mtxatr, const UINT expected[3]) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = mtxatr});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  s_taken = 0;
  const ID holder = test_spawn(inherit_holder, INHERIT_LOW, NULL);
  // The holder is below the case: it runs while the case sleeps.
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(LET_CHILDREN_RUN_MS));
  test_spawn(medium_task, INHERIT_MEDIUM, NULL);
  test_spawn(inherit_waiter, ALSO_OUTRANKS_CASE, NULL);

  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(holder));
  test_join_expect(3);
  TEST_ASSERT_EQUAL_UINT(3, s_taken);
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_UINT(expected[i], s_order[i]);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

static void mutex_inherit_ends_a_priority_inversion(void) {
  check_inversion(TA_INHERIT, (const UINT[]){EVENT_UNLOCK, EVENT_WAITER_GOT,
                                             EVENT_MEDIUM_RAN});
}

// The same tasks without inheritance: the medium task goes first. This is what
// the previous case would show if the holder did not inherit.
static void mutex_tpri_lets_a_medium_task_delay_the_holder(void) {
  check_inversion(TA_TPRI, (const UINT[]){EVENT_MEDIUM_RAN, EVENT_UNLOCK,
                                          EVENT_WAITER_GOT});
}

// When a task ends, the waiter that gets its mutex outranks a ready task of the
// ending task's priority, so the waiter runs first: the next task is chosen
// after the mutexes are handed over. tk_exd_tsk() and tk_ext_tsk() each choose
// it, so each gets a case.
static ID s_peer;

static void ending_holder(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  // The peer becomes ready at the priority of this task, which keeps running.
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_peer));
  test_checkpoint();
}

static void ending_waiter(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_FEVR));
  note(EVENT_WAITER_GOT);
  test_checkpoint();
}

static void sleeping_peer(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  note(EVENT_MEDIUM_RAN);
  test_checkpoint();
}

// Wakes the holder, which ends after it wakes the peer, and checks who ran
// first. `checkpoints` is the number of children that report to the case.
static void check_the_waiter_runs_first(ID holder, UINT checkpoints) {
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(holder));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(s_peer));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(holder));
  test_join_expect(checkpoints);
  TEST_ASSERT_EQUAL_UINT(2, s_taken);
  TEST_ASSERT_EQUAL_UINT(EVENT_WAITER_GOT, s_order[0]);
  TEST_ASSERT_EQUAL_UINT(EVENT_MEDIUM_RAN, s_order[1]);
}

static void mutex_of_an_ending_task_runs_its_waiter_before_a_peer(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  s_taken = 0;
  const ID holder = test_spawn(ending_holder, ALSO_OUTRANKS_CASE, NULL);
  test_spawn(ending_waiter, OUTRANKS_CASE, NULL);
  s_peer = test_spawn(sleeping_peer, ALSO_OUTRANKS_CASE, NULL);
  check_the_waiter_runs_first(holder, 3);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

// The holder of this case ends with tk_ext_tsk(), which the runner's tasks do
// not, so it is created here and does not report to the case.
static void ext_holder(INT stacd, void *exinf) {
  (void)exinf;
  if (stacd == CLEANUP) {
    tk_exd_tsk();
  }
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_peer));
  tk_ext_tsk();
}

static void mutex_of_an_exiting_task_runs_its_waiter_before_a_peer(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(E_OK, s_mtxid);
  s_taken = 0;
  const ID holder = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                         .tskatr = TA_HLNG | TA_USERBUF,
                                         .task = (FP)ext_holder,
                                         .itskpri = ALSO_OUTRANKS_CASE,
                                         .stksz = sizeof(s_stack),
                                         .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(E_OK, holder);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(holder, 0));
  test_spawn(ending_waiter, OUTRANKS_CASE, NULL);
  s_peer = test_spawn(sleeping_peer, ALSO_OUTRANKS_CASE, NULL);
  check_the_waiter_runs_first(holder, 2);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(holder));

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(holder, CLEANUP));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid));
}

static const test_case_t s_cases[] = {
    CASE(mutex_deleted_id_reports_no_object),
    CASE(mutex_slots_run_out_and_come_back_on_delete),
    CASE(mutex_refuses_unsupported_attributes_and_ceilings),
    CASE(mutex_task_with_interrupts_disabled_creates_and_deletes),
    CASE(mutex_with_interrupts_disabled_refuses_a_lock_and_allows_an_unlock),
    CASE(mutex_tfifo_goes_to_waiters_in_arrival_order),
    CASE(mutex_tpri_goes_to_waiters_in_priority_order),
    CASE(mutex_refuses_a_second_lock_and_an_unlock_by_another_task),
    CASE(mutex_wait_ends_by_time_out),
    CASE(mutex_wait_ends_by_release_and_by_delete),
    CASE(mutex_of_an_ending_task_goes_to_its_waiter),
    CASE(mutex_of_a_task_that_exits_is_unlocked),
    CASE(mutex_reference_names_holder_and_first_waiter),
    CASE(mutex_ceiling_raises_the_holder_until_the_unlock),
    CASE(mutex_inherit_ends_a_priority_inversion),
    CASE(mutex_tpri_lets_a_medium_task_delay_the_holder),
    CASE(mutex_of_an_ending_task_runs_its_waiter_before_a_peer),
    CASE(mutex_of_an_exiting_task_runs_its_waiter_before_a_peer),
};

TEST_SUITE_MAIN("mutex", s_cases, 5000)
