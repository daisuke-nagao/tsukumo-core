/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_ter_tsk() and tk_del_tsk() on the target: what the tasks around a task
// that has ended can see. A task that tk_ter_tsk() ends does not run again
// until it is started, whether the scheduler had preempted it, it waited for a
// semaphore or for a time limit, or a switch to it was already asked for; the
// mutex it held goes to its first waiter, which runs before the call returns.
// tk_del_tsk() takes a dormant task out of the system, and its stack and entry
// in the task table can be used again. A handler gets E_CTX from both.
//
// The order in which the calls check their arguments, the queues a task leaves
// and what the end of a wait does to the other tasks are checked on the PC
// (test/host/test_task_terminate.c).
//
// The suite also runs on the host clock, so a time is only waited for, never
// measured.

#include <tk/tkernel.h>
#include <unity.h>

#include "idl_tsk.h"
#include "runner.h"
#include "task.h"

enum {
  AHEAD_OF_CASE = 2,
  BEHIND_CASE = 6,
  DELAY_MS = 20,
  LIMIT_MS = 30,
  PAST_LIMIT_MS = 100,
  ALARM_MS = 10,
  SPIN_MS = 1000
};
_Static_assert(AHEAD_OF_CASE < TEST_CASE_PRIORITY,
               "this child runs before the case goes on, to reach its wait");
_Static_assert(BEHIND_CASE > TEST_CASE_PRIORITY,
               "this child runs only while the case blocks");

// A task for the cases that create one themselves. They share one stack, so at
// most one such task exists at a time, and each case deletes the task it makes.
static _Alignas(16) UW s_stack[256 * TEST_STACK_SCALE];
static volatile UINT s_ran;

static void end_at_once(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  ++s_ran;
  tk_ext_tsk();
}

static ID create_task(void) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)end_at_once,
                                     .itskpri = AHEAD_OF_CASE,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static ID own_id(void) { return (ID)(current - tkmc_tcbs) + 1; }

static volatile UW s_progress;
static volatile UINT s_entries;

static void spin(void *arg) {
  (void)arg;
  ++s_entries;
  for (;;) {
    ++s_progress;
  }
}

// The spinner runs while the case sleeps, and the case takes the processor back
// when its sleep ends: the spinner is then ready, with a context to resume.
// tk_ter_tsk() throws that context away, so the spinner does not run again, and
// the next start begins at the entry of the task.
static void tk_ter_tsk_stops_preempted_task_and_restart_begins_at_entry(void) {
  s_entries = 0;
  s_progress = 0;
  const ID id = test_spawn(spin, BEHIND_CASE, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, test_task_state(id));
  TEST_ASSERT_EQUAL_UINT(1, s_entries);
  TEST_ASSERT_GREATER_THAN_UINT32(0, s_progress);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
  const UW stopped_at = s_progress;
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT32(stopped_at, s_progress);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(2, s_entries);
  TEST_ASSERT_GREATER_THAN_UINT32(stopped_at, s_progress);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

static ID s_sem;
static volatile BOOL s_woke;

static void take_a_unit(void *arg) {
  (void)arg;
  tk_wai_sem(s_sem, 1, TMO_FEVR);
  s_woke = TRUE;
  test_checkpoint();
}

// A signal that comes after the task has ended stays in the semaphore: it wakes
// nobody, and the task does not run.
static void tk_ter_tsk_ends_semaphore_wait_and_signal_stays_in_semaphore(void) {
  s_woke = FALSE;
  s_sem = tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_sem);
  const ID id = test_spawn(take_a_unit, AHEAD_OF_CASE, NULL);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
  T_RSEM state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_sem(s_sem, &state));
  TEST_ASSERT_EQUAL_INT(0, state.wtsk);
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_sem, 1));
  TEST_ASSERT_FALSE(s_woke);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(s_sem, 1, TMO_POL));

  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_sem));
}

static void sleep_with_limit(void *arg) {
  (void)arg;
  tk_slp_tsk(LIMIT_MS);
  s_woke = TRUE;
  test_checkpoint();
}

// The time limit of the wait that ended does not make the task ready later.
static void tk_ter_tsk_cancels_time_limit_of_sleeping_task(void) {
  s_woke = FALSE;
  const ID id = test_spawn(sleep_with_limit, AHEAD_OF_CASE, NULL);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(PAST_LIMIT_MS));
  TEST_ASSERT_FALSE(s_woke);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

static ID s_mutex;
static volatile BOOL s_held;
static volatile ER s_lock_result;

static void hold_mutex(void *arg) {
  (void)arg;
  if (tk_loc_mtx(s_mutex, TMO_FEVR) == E_OK) {
    s_held = TRUE;
  }
  tk_slp_tsk(TMO_FEVR);
}

static void lock_mutex_then_unlock(void *arg) {
  (void)arg;
  s_lock_result = tk_loc_mtx(s_mutex, TMO_FEVR);
  tk_unl_mtx(s_mutex);
  test_checkpoint();
}

// The waiter outranks the case, so it holds the mutex and runs before the call
// that ended the holder returns. The priority the waiter lent the holder goes
// with the task: it is back at the priority it was created with.
static void
tk_ter_tsk_gives_mutex_to_waiter_that_runs_before_call_returns(void) {
  s_held = FALSE;
  s_lock_result = E_SYS;
  s_mutex =
      tk_cre_mtx(&(T_CMTX){.exinf = NULL, .mtxatr = TA_INHERIT, .ceilpri = 0});
  TEST_ASSERT_GREATER_THAN(0, s_mutex);
  const ID holder = test_spawn(hold_mutex, BEHIND_CASE, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_held, 1000));
  const ID waiter = test_spawn(lock_mutex_then_unlock, AHEAD_OF_CASE, NULL);
  T_RTSK task;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(holder, &task));
  TEST_ASSERT_EQUAL_INT(AHEAD_OF_CASE, task.tskpri);
  T_RMTX mutex;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(s_mutex, &mutex));
  TEST_ASSERT_EQUAL_INT(holder, mutex.htsk);
  TEST_ASSERT_EQUAL_INT(waiter, mutex.wtsk);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(holder));
  TEST_ASSERT_EQUAL(E_OK, s_lock_result);
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(holder, &task));
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, task.tskstat);
  TEST_ASSERT_EQUAL_INT(BEHIND_CASE, task.tskpri);
  TEST_ASSERT_EQUAL_INT(BEHIND_CASE, task.tskbpri);

  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(holder));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mutex));
}

// tk_sta_tsk() with interrupts off asks for a switch to the task, which the
// processor takes when they are on again. When tk_ter_tsk() ends the task
// first, the switch must not go to it: a task that has ended would run. The
// call leaves interrupts off, as it found them.
static void
tk_ter_tsk_with_interrupts_off_cancels_switch_to_task_it_ends(void) {
  s_ran = 0;
  const ID id = create_task();
  UINT intsts, after;
  DI(intsts);
  const ER started = tk_sta_tsk(id, 0);
  const ER ended = tk_ter_tsk(id);
  DI(after);
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL(E_OK, ended);
  TEST_ASSERT_TRUE(isDI(after));

  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(0, s_ran);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

// A task that has ended itself is dormant: tk_del_tsk() takes it out of the
// system, and tk_cre_tsk() can use its entry in the task table and its stack
// again.
static void
tk_del_tsk_deletes_task_that_ended_and_its_stack_is_used_again(void) {
  enum { ROUNDS = 3 };
  s_ran = 0;
  for (UINT round = 0; round < ROUNDS; ++round) {
    const ID id = create_task();
    TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
    TEST_ASSERT_EQUAL_UINT(round + 1, s_ran);
    TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(id));
    TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
    TEST_ASSERT_EQUAL_UINT(TTS_NOEXS, test_task_state(id));
    TEST_ASSERT_EQUAL(E_NOEXS, tk_sta_tsk(id, 0));
  }
}

static volatile ER s_ter_interrupted, s_del_interrupted;
static volatile ER s_ter_dormant, s_del_dormant;
static volatile BOOL s_refused;
static volatile ID s_interrupted_id, s_dormant_id;

static void end_tasks(void *exinf) {
  (void)exinf;
  s_ter_interrupted = tk_ter_tsk(s_interrupted_id);
  s_del_interrupted = tk_del_tsk(s_interrupted_id);
  s_ter_dormant = tk_ter_tsk(s_dormant_id);
  s_del_dormant = tk_del_tsk(s_dormant_id);
  s_refused = TRUE;
}

// The alarm handler runs in the timer trap that interrupts the case, while it
// spins: the task it could end is the one it interrupted. Without the refusal
// the switch at the end of the trap would save the context of that task, once
// ended, over a restart. A dormant task is the one that tk_del_tsk() would
// delete without the refusal.
static void tk_ter_tsk_and_tk_del_tsk_are_refused_in_handler(void) {
  s_refused = FALSE;
  s_ter_interrupted = s_del_interrupted = E_SYS;
  s_ter_dormant = s_del_dormant = E_SYS;
  s_interrupted_id = own_id();
  s_dormant_id = create_task();
  const ID almid = tk_cre_alm(
      &(T_CALM){.exinf = NULL, .almatr = TA_HLNG, .almhdr = (FP)end_tasks});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, ALARM_MS));
  const UW start = test_mtime();
  while (!s_refused &&
         (UW)(test_mtime() - start) < (UW)SPIN_MS * TEST_MTIME_PER_MS) {
  }
  TEST_ASSERT_TRUE(s_refused);
  TEST_ASSERT_EQUAL(E_CTX, s_ter_interrupted);
  TEST_ASSERT_EQUAL(E_CTX, s_del_interrupted);
  TEST_ASSERT_EQUAL(E_CTX, s_ter_dormant);
  TEST_ASSERT_EQUAL(E_CTX, s_del_dormant);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(s_dormant_id));

  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(s_dormant_id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static void sleep_for_ever(void *arg) {
  (void)arg;
  tk_slp_tsk(TMO_FEVR);
}

// What a task is told when it asks for what is not allowed: its own ID and
// TSK_SELF are E_OBJ, an ID out of range E_ID, a task that does not exist
// E_NOEXS. A task that waits cannot be deleted and a dormant one cannot be
// ended. Every refusal leaves the tasks as they were.
static void
tk_ter_tsk_and_tk_del_tsk_refuse_bad_calls_and_change_nothing(void) {
  static const struct {
    const char *name;
    ER (*call)(ID);
  } calls[] = {
      {"tk_del_tsk", tk_del_tsk},
      {"tk_ter_tsk", tk_ter_tsk},
  };
  const ID unused = CFN_MAX_TSKID;
  T_RTSK probe;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_tsk(unused, &probe));
  const ID sleeper = test_spawn(sleep_for_ever, AHEAD_OF_CASE, NULL);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(sleeper));
  for (UINT i = 0; i < sizeof(calls) / sizeof(calls[0]); ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, calls[i].call(TSK_SELF), calls[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, calls[i].call(own_id()), calls[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_ID, calls[i].call(-1), calls[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_ID, calls[i].call(CFN_MAX_TSKID + 1),
                              calls[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, calls[i].call(unused), calls[i].name);
  }

  TEST_ASSERT_EQUAL(E_OBJ, tk_del_tsk(sleeper));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(sleeper));
  const ID dormant = create_task();
  TEST_ASSERT_EQUAL(E_OBJ, tk_ter_tsk(dormant));
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(dormant));

  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(dormant));
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(sleeper));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(sleeper));
}

static void tk_ter_tsk_keeps_the_idle_task_ready(void) {
  for (UINT i = 0; i < CFN_MAX_TSKID; ++i) {
    if (tkmc_tcbs[i].task == (FP)tkmc_idl_tsk) {
      const ID idle = (ID)i + 1;
      const ER result = tk_ter_tsk(idle);
      if (result == E_OK) {
        // The runner must still be able to block after a failed check.
        TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(idle, 0));
      }
      TEST_ASSERT_EQUAL(E_OBJ, result);
      TEST_ASSERT_EQUAL_UINT(TTS_RDY, test_task_state(idle));
      return;
    }
  }
  TEST_FAIL_MESSAGE("idle task missing");
}

static const test_case_t s_cases[] = {
    CASE(tk_ter_tsk_keeps_the_idle_task_ready),
    CASE(tk_ter_tsk_stops_preempted_task_and_restart_begins_at_entry),
    CASE(tk_ter_tsk_ends_semaphore_wait_and_signal_stays_in_semaphore),
    CASE(tk_ter_tsk_cancels_time_limit_of_sleeping_task),
    CASE(tk_ter_tsk_gives_mutex_to_waiter_that_runs_before_call_returns),
    CASE(tk_ter_tsk_with_interrupts_off_cancels_switch_to_task_it_ends),
    CASE(tk_del_tsk_deletes_task_that_ended_and_its_stack_is_used_again),
    CASE(tk_ter_tsk_and_tk_del_tsk_are_refused_in_handler),
    CASE(tk_ter_tsk_and_tk_del_tsk_refuse_bad_calls_and_change_nothing),
};

TEST_SUITE_MAIN("task-terminate", s_cases, 5000)
