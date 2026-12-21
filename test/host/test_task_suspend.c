/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The forced wait: tk_sus_tsk() suspends a task other than the caller, which
// does not run until tk_rsm_tsk() or tk_frsm_tsk() resumes it. SUSPENDED is a
// state of its own, and it leaves the priorities and the queued wake-up
// requests of the task as they are.

#include <limits.h>
#include <stdio.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { LEVEL_A = 3, LEVEL_B = 6, LEVEL_C = 9 };

// The kernel's limit on nested forced-wait requests (TK_SUSPEND_MAXCNT),
// written out on purpose: a test that used the constant would pass whatever its
// value.
enum { SUSPEND_LIMIT = 4095 };

// A ready task is suspended: it leaves the ready queue, and nothing else about
// it changes. The caller keeps the processor. With a task's interrupts off they
// stay off.
static void
test_tk_sus_tsk_suspends_ready_task_and_keeps_its_other_state(void) {
  for (UINT i = 0; i < 2; ++i) {
    const BOOL interrupts_off = i == 1;
    const char *where = interrupts_off ? "interrupts off" : "interrupts on";

    host_reset();
    const ID caller = host_make_task(LEVEL_A);
    const ID target = host_make_task(LEVEL_C);
    host_set_current(caller);
    host_tcb(target)->wupcnt = 2;
    const UINT requests = host_write_count(HOST_MSIP);

    const ER result =
        host_call_in_context(tk_sus_tsk, target, interrupts_off, FALSE);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, where);
    const T_RTSK state = host_refer(target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, state.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, state.suscnt, where);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, state.tskwait, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, state.wid, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LEVEL_C, state.tskpri, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LEVEL_C, state.tskbpri, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, state.wupcnt, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(caller), next, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   where);
    host_check_kernel_state();
  }
}

// Each call of a task adds a request, up to the limit; one more is refused and
// changes nothing.
static void
test_tk_sus_tsk_nests_requests_up_to_limit_and_refuses_one_more(void) {
  const ID caller = host_make_task(LEVEL_A);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(caller);

  for (INT count = 1; count <= SUSPEND_LIMIT; ++count) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(target),
                              "a request within the limit");
  }
  const T_RTSK state = host_refer(target);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, state.tskstat);
  TEST_ASSERT_EQUAL_INT(SUSPEND_LIMIT, state.suscnt);
  host_check_kernel_state();

  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_QOVR, tk_sus_tsk(target));
  host_assert_unchanged(&before, "a request over the limit changes nothing");
  host_check_kernel_state();
}

// An ISR may suspend the task it interrupted, with a handler's interrupts on or
// off: the switch at the end of the handler goes to the next ready task, and
// what the handler asks the kernel about the task is that it is suspended.
static void
test_tk_sus_tsk_in_isr_suspends_interrupted_task_and_chooses_next_task(void) {
  for (UINT i = 0; i < 2; ++i) {
    const BOOL interrupts_off = i == 1;
    const char *where = interrupts_off ? "interrupts off" : "interrupts on";

    host_reset();
    const host_scene_t scene = host_build_scene(HOST_CALLER_ISR);
    const UINT requests = host_write_count(HOST_MSIP);

    host_context_t context = host_enter(TRUE, interrupts_off);
    const ER result = tk_sus_tsk(scene.running);
    const T_RTSK seen_by_isr = host_refer(scene.running);
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, seen_by_isr.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, seen_by_isr.suscnt, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene.ready), next, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + 1, host_write_count(HOST_MSIP),
                                   where);
    host_check_kernel_state();
  }
}

// The switch that a task in DI state asked for goes to the task chosen when
// interrupts come back. When that task is suspended, the one chosen has to
// change.
static void
test_tk_sus_tsk_picks_next_task_again_when_it_suspends_chosen_one(void) {
  const ID caller = host_make_task(LEVEL_B);
  const ID chosen = host_create_dormant_task(LEVEL_A, NULL);
  host_set_current(caller);

  host_context_t context = host_enter(FALSE, TRUE);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(chosen, 0));
  TEST_ASSERT_EQUAL_PTR(host_tcb(chosen), next);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(chosen));
  const TCB *picked = next;
  host_leave(context);

  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), picked);
  host_check_kernel_state();
}

// Before the first task the start-up code picks the first one and switches to
// it: tk_sus_tsk() picks no next task and asks for no switch.
static void
test_tk_sus_tsk_without_current_task_picks_no_next_and_requests_no_switch(
    void) {
  const ID target = host_make_task(LEVEL_B);
  // A choice the kernel never makes while a task is ready.
  next = NULL;
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(target));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, host_refer(target).tskstat);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_NULL(next);
  host_check_kernel_state();
}

// A call is refused in this order: the ID (E_ID, and E_OBJ for the calling
// task, as tk_sta_tsk() does), then the task (E_NOEXS, E_OBJ). A refusal
// changes nothing and leaves interrupts as the caller had them. A ready task,
// and the task that an ISR interrupted, are not refusals: no row names them.
static void test_tk_sus_tsk_refuses_bad_calls_and_changes_nothing(void) {
  static const struct {
    const char *name;
    host_caller_t caller;
    host_target_t target;
    ID literal; // Used by HOST_TARGET_LITERAL
    ER expected;
  } rows[] = {
      {"a negative ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, -1, E_ID},
      {"the smallest ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, INT_MIN, E_ID},
      {"an ID past the table", HOST_CALLER_TASK, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"TSK_SELF from a task", HOST_CALLER_TASK, HOST_TARGET_LITERAL, TSK_SELF,
       E_OBJ},
      {"the ID of the calling task", HOST_CALLER_TASK, HOST_TARGET_RUNNING, 0,
       E_OBJ},
      {"a task that does not exist", HOST_CALLER_TASK, HOST_TARGET_MISSING, 0,
       E_NOEXS},
      {"a dormant task", HOST_CALLER_TASK, HOST_TARGET_DORMANT, 0, E_OBJ},
      {"TSK_SELF from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL, TSK_SELF,
       E_ID},
      {"an ID past the table from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"a task that does not exist from an ISR", HOST_CALLER_ISR,
       HOST_TARGET_MISSING, 0, E_NOEXS},
      {"a dormant task from an ISR", HOST_CALLER_ISR, HOST_TARGET_DORMANT, 0,
       E_OBJ},
      {"TSK_SELF before the first task", HOST_CALLER_NONE, HOST_TARGET_LITERAL,
       TSK_SELF, E_ID},
      {"a dormant task before the first task", HOST_CALLER_NONE,
       HOST_TARGET_DORMANT, 0, E_OBJ},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(rows);
    const UINT row = i % HOST_COUNT(rows);
    char where[96];
    snprintf(where, sizeof(where), "%s, interrupts %s", rows[row].name,
             interrupts_off ? "off" : "on");

    host_reset();
    const host_scene_t scene = host_build_scene(rows[row].caller);
    const ID id = host_target_id(&scene, rows[row].target, rows[row].literal);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER result = host_call_in_context(tk_sus_tsk, id, interrupts_off,
                                           rows[row].caller == HOST_CALLER_ISR);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

// While dispatch is disabled the running task cannot leave the running state,
// so an ISR that names it gets E_CTX and nothing changes. A task that names
// itself still gets E_OBJ, and any other task is suspended as usual.
static void
test_tk_sus_tsk_refuses_running_task_from_isr_with_e_ctx_while_dispatch_is_disabled(
    void) {
  static const struct {
    const char *name;
    host_caller_t caller;
    host_target_t target;
    ER expected;
    UINT state; // Of the target after a call that is accepted.
  } rows[] = {
      {"an ISR names the running task", HOST_CALLER_ISR, HOST_TARGET_RUNNING,
       E_CTX, 0},
      {"an ISR names a ready task", HOST_CALLER_ISR, HOST_TARGET_READY, E_OK,
       TTS_SUS},
      {"an ISR names a waiting task", HOST_CALLER_ISR, HOST_TARGET_WAITING,
       E_OK, TTS_WAS},
      {"a task names a ready task", HOST_CALLER_TASK, HOST_TARGET_READY, E_OK,
       TTS_SUS},
      {"a task names itself", HOST_CALLER_TASK, HOST_TARGET_RUNNING, E_OBJ, 0},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(rows);
    const UINT row = i % HOST_COUNT(rows);
    char where[96];
    snprintf(where, sizeof(where), "%s, interrupts %s", rows[row].name,
             interrupts_off ? "off" : "on");

    host_reset();
    const host_scene_t scene = host_build_scene(rows[row].caller);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_dsp(), where);
    const ID id = host_target_id(&scene, rows[row].target, 0);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER result = host_call_in_context(tk_sus_tsk, id, interrupts_off,
                                           rows[row].caller == HOST_CALLER_ISR);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, where);
    if (rows[row].expected == E_OK) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(rows[row].state, host_refer(id).tskstat,
                                     where);
    } else {
      host_assert_unchanged(&before, where);
    }
    host_check_kernel_state();
  }
}

// The two calls that resume a task, for the tests that check both.
static const struct {
  const char *name;
  ER (*call)(ID);
} s_resumes[] = {
    {"tk_rsm_tsk", tk_rsm_tsk},
    {"tk_frsm_tsk", tk_frsm_tsk},
};

// The task that outranked the caller before it was suspended is ready again, as
// it was, and a switch to it is asked for. The tests give it a wake-up request
// that no resume may touch.
static void assert_resumed_and_switch_asked(ID target, UINT requests) {
  const T_RTSK state = host_refer(target);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, state.tskstat);
  TEST_ASSERT_EQUAL_INT(0, state.suscnt);
  TEST_ASSERT_EQUAL_INT(2, state.wupcnt);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, state.tskpri);
  TEST_ASSERT_EQUAL_PTR(host_tcb(target), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

// Each tk_rsm_tsk() undoes one request. The task is suspended until the last
// one is undone, and no call before that asks for a switch.
static void test_tk_rsm_tsk_undoes_one_request_at_a_time(void) {
  enum { REQUESTS = 3 };
  const ID caller = host_make_task(LEVEL_B);
  const ID target = host_make_task(LEVEL_A);
  host_set_current(caller);
  host_tcb(target)->wupcnt = 2;
  for (INT i = 0; i < REQUESTS; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(target));
  }
  const UINT requests = host_write_count(HOST_MSIP);

  for (INT left = REQUESTS - 1; left >= 1; --left) {
    char where[32];
    snprintf(where, sizeof(where), "%d requests left", left);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rsm_tsk(target), where);
    const T_RTSK state = host_refer(target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, state.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(left, state.suscnt, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   where);
    host_check_kernel_state();
  }

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(target));
  assert_resumed_and_switch_asked(target, requests);
}

// tk_frsm_tsk() undoes every request in one call.
static void test_tk_frsm_tsk_undoes_every_request_at_once(void) {
  const ID caller = host_make_task(LEVEL_B);
  const ID target = host_make_task(LEVEL_A);
  host_set_current(caller);
  host_tcb(target)->wupcnt = 2;
  for (INT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(target));
  }
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_frsm_tsk(target));
  assert_resumed_and_switch_asked(target, requests);
}

// A resumed task goes behind the tasks of its priority that are ready, as the
// specification's example says, though it was ahead of them before.
static void
test_tk_rsm_tsk_and_tk_frsm_tsk_put_resumed_task_behind_its_peers(void) {
  for (UINT i = 0; i < HOST_COUNT(s_resumes); ++i) {
    host_reset();
    const ID caller = host_make_task(LEVEL_A);
    const ID resumed = host_make_task(LEVEL_C);
    const ID peer = host_make_task(LEVEL_C);
    host_set_current(caller);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(resumed), s_resumes[i].name);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, s_resumes[i].call(resumed),
                              s_resumes[i].name);

    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(peer), host_first_ready(LEVEL_C),
                                  s_resumes[i].name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(resumed), host_last_ready(LEVEL_C),
                                  s_resumes[i].name);
    host_check_kernel_state();
  }
}

// A switch is asked for when the resumed task outranks the caller, and not for
// a task of the caller's priority (the caller keeps the processor) or below.
// The calls leave a task's interrupts as they were.
static void
test_tk_rsm_tsk_and_tk_frsm_tsk_ask_for_switch_only_to_task_that_outranks_caller(
    void) {
  static const struct {
    const char *name;
    PRI level;
    BOOL switches;
  } rows[] = {
      {"a task that outranks the caller", LEVEL_A, TRUE},
      {"a task of the caller's priority", LEVEL_B, FALSE},
      {"a task that the caller outranks", LEVEL_C, FALSE},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(rows) * HOST_COUNT(s_resumes); ++i) {
    const BOOL interrupts_off = i % 2 == 1;
    const UINT row = (i / 2) % HOST_COUNT(rows);
    const UINT call = i / (2 * HOST_COUNT(rows));
    char where[96];
    snprintf(where, sizeof(where), "%s of %s, interrupts %s",
             s_resumes[call].name, rows[row].name,
             interrupts_off ? "off" : "on");

    host_reset();
    const ID caller = host_make_task(LEVEL_B);
    const ID target = host_make_task(rows[row].level);
    host_set_current(caller);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(target), where);
    const UINT requests = host_write_count(HOST_MSIP);

    const ER result = host_call_in_context(s_resumes[call].call, target,
                                           interrupts_off, FALSE);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_refer(target).tskstat, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(rows[row].switches ? target : caller), next, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + (rows[row].switches ? 1 : 0),
                                   host_write_count(HOST_MSIP), where);
    host_check_kernel_state();
  }
}

// Before the first task the start-up code picks the first one and switches to
// it: a resume picks no next task and asks for no switch.
static void
test_tk_rsm_tsk_and_tk_frsm_tsk_without_current_task_pick_no_next_and_request_no_switch(
    void) {
  for (UINT i = 0; i < HOST_COUNT(s_resumes); ++i) {
    host_reset();
    const ID target = host_make_task(LEVEL_B);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(target), s_resumes[i].name);
    // A choice the kernel never makes while a task is ready.
    next = NULL;
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, s_resumes[i].call(target),
                              s_resumes[i].name);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_refer(target).tskstat,
                                   s_resumes[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   s_resumes[i].name);
    TEST_ASSERT_NULL_MESSAGE(next, s_resumes[i].name);
    host_check_kernel_state();
  }
}

// A call is refused in this order: the ID (E_ID, and E_OBJ for the calling
// task, as tk_sus_tsk() does), then the context (E_CTX in an ISR, which the
// specification does not allow here), then the task (E_NOEXS, and E_OBJ for the
// calling task, suspended or not, and for a task that is not suspended: a
// dormant one, a ready one and one that waits). A refusal changes nothing and
// leaves interrupts as the caller had them.
static void
test_tk_rsm_tsk_and_tk_frsm_tsk_refuse_bad_calls_and_change_nothing(void) {
  static const struct {
    const char *name;
    host_caller_t caller;
    host_target_t target;
    ID literal;     // Used by HOST_TARGET_LITERAL
    BOOL suspended; // The target is suspended before the call
    ER expected;
  } rows[] = {
      {"a negative ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, -1, FALSE, E_ID},
      {"the smallest ID", HOST_CALLER_TASK, HOST_TARGET_LITERAL, INT_MIN, FALSE,
       E_ID},
      {"an ID past the table", HOST_CALLER_TASK, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, FALSE, E_ID},
      {"TSK_SELF from a task", HOST_CALLER_TASK, HOST_TARGET_LITERAL, TSK_SELF,
       FALSE, E_OBJ},
      {"the ID of the calling task", HOST_CALLER_TASK, HOST_TARGET_RUNNING, 0,
       FALSE, E_OBJ},
      {"a task that does not exist", HOST_CALLER_TASK, HOST_TARGET_MISSING, 0,
       FALSE, E_NOEXS},
      {"a dormant task", HOST_CALLER_TASK, HOST_TARGET_DORMANT, 0, FALSE,
       E_OBJ},
      {"a ready task", HOST_CALLER_TASK, HOST_TARGET_READY, 0, FALSE, E_OBJ},
      {"a task that waits", HOST_CALLER_TASK, HOST_TARGET_WAITING, 0, FALSE,
       E_OBJ},
      {"TSK_SELF from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL, TSK_SELF,
       FALSE, E_ID},
      {"an ID past the table from an ISR", HOST_CALLER_ISR, HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1, FALSE, E_ID},
      {"a suspended task from an ISR", HOST_CALLER_ISR, HOST_TARGET_READY, 0,
       TRUE, E_CTX},
      {"a ready task from an ISR", HOST_CALLER_ISR, HOST_TARGET_READY, 0, FALSE,
       E_CTX},
      {"the interrupted task from an ISR", HOST_CALLER_ISR, HOST_TARGET_RUNNING,
       0, FALSE, E_CTX},
      {"a task that does not exist from an ISR", HOST_CALLER_ISR,
       HOST_TARGET_MISSING, 0, FALSE, E_CTX},
      {"a dormant task from an ISR", HOST_CALLER_ISR, HOST_TARGET_DORMANT, 0,
       FALSE, E_CTX},
      {"TSK_SELF before the first task", HOST_CALLER_NONE, HOST_TARGET_LITERAL,
       TSK_SELF, FALSE, E_ID},
      {"a ready task before the first task", HOST_CALLER_NONE,
       HOST_TARGET_READY, 0, FALSE, E_OBJ},
      {"a dormant task before the first task", HOST_CALLER_NONE,
       HOST_TARGET_DORMANT, 0, FALSE, E_OBJ},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(rows) * HOST_COUNT(s_resumes); ++i) {
    const BOOL interrupts_off = i % 2 == 1;
    const UINT row = (i / 2) % HOST_COUNT(rows);
    const UINT call = i / (2 * HOST_COUNT(rows));
    char where[96];
    snprintf(where, sizeof(where), "%s, %s, interrupts %s",
             s_resumes[call].name, rows[row].name,
             interrupts_off ? "off" : "on");

    host_reset();
    const host_scene_t scene = host_build_scene(rows[row].caller);
    const ID id = host_target_id(&scene, rows[row].target, rows[row].literal);
    if (rows[row].suspended) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(id), where);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER result =
        host_call_in_context(s_resumes[call].call, id, interrupts_off,
                             rows[row].caller == HOST_CALLER_ISR);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

// The ways a task begins to wait, and what ends each wait, for the tests of a
// task that waits and is suspended. The target outranks the caller, so a wait
// that wrongly made it ready would show as a switch.
enum { TICKS_PAST_LIMIT = 12 }; // More than HOST_WAIT_MS lasts

static ER call_sleep(ID semid) {
  (void)semid;
  return tk_slp_tsk(TMO_FEVR);
}
static ER call_timed_sleep(ID semid) {
  (void)semid;
  return tk_slp_tsk(HOST_WAIT_MS);
}
static ER call_delay(ID semid) {
  (void)semid;
  return tk_dly_tsk(HOST_WAIT_MS);
}
static ER call_semaphore(ID semid) { return tk_wai_sem(semid, 1, TMO_FEVR); }
static ER call_timed_semaphore(ID semid) {
  return tk_wai_sem(semid, 1, HOST_WAIT_MS);
}

static void end_by_wakeup(ID target, ID semid) {
  (void)semid;
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(target));
}
static void end_by_release(ID target, ID semid) {
  (void)semid;
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(target));
}
static void end_by_time_limit(ID target, ID semid) {
  (void)target;
  (void)semid;
  host_tick(TICKS_PAST_LIMIT);
}
// The unit goes to the waiter, which takes it, so none is left.
static void end_by_signal(ID target, ID semid) {
  (void)target;
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));
  T_RSEM state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_sem(semid, &state));
  TEST_ASSERT_EQUAL_INT(0, state.semcnt);
  TEST_ASSERT_EQUAL_INT(0, state.wtsk);
}
static void end_by_delete(ID target, ID semid) {
  (void)target;
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(semid));
}

static const struct {
  const char *name;
  ER (*call)(ID semid); // What the target calls to wait
  UW tskwait;           // What tk_ref_tsk() says the wait is for
  void (*end)(ID target, ID semid);
  ER cause; // What the call that ends the wait leaves in the task
} s_waits[] = {
    {"sleeping, woken", call_sleep, TTW_SLP, end_by_wakeup, E_OK},
    {"sleeping, released", call_sleep, TTW_SLP, end_by_release, E_RLWAI},
    {"sleeping with a time limit, which passes", call_timed_sleep, TTW_SLP,
     end_by_time_limit, E_TMOUT},
    {"delaying, which passes", call_delay, TTW_DLY, end_by_time_limit, E_TMOUT},
    {"waiting for a semaphore, which is signalled", call_semaphore, TTW_SEM,
     end_by_signal, E_OK},
    {"waiting for a semaphore, which is deleted", call_semaphore, TTW_SEM,
     end_by_delete, E_DLT},
    {"waiting for a semaphore with a time limit, which passes",
     call_timed_semaphore, TTW_SEM, end_by_time_limit, E_TMOUT},
};

typedef struct {
  ID semid, target, caller;
} waiting_scene_t;

// The target begins the wait of a row and waits. The caller is the running
// task.
static waiting_scene_t make_waiting_scene(UINT row) {
  waiting_scene_t scene;
  scene.semid = host_create_semaphore();
  scene.target = host_make_task(LEVEL_A);
  host_set_current(scene.target);
  HOST_EXPECT_WAIT(s_waits[row].call(scene.semid));
  scene.caller = host_make_task(LEVEL_B);
  host_set_current(scene.caller);
  return scene;
}

// A task that waits is suspended without leaving its wait: it waits for the
// same thing, and the caller keeps the processor.
static void
test_tk_sus_tsk_makes_waiting_task_waiting_suspended_and_keeps_its_wait(void) {
  for (UINT row = 0; row < HOST_COUNT(s_waits); ++row) {
    const char *where = s_waits[row].name;
    host_reset();
    const waiting_scene_t scene = make_waiting_scene(row);
    const T_RTSK before = host_refer(scene.target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, before.tskstat, where);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(s_waits[row].tskwait, before.tskwait,
                                     where);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(scene.target), where);

    const T_RTSK state = host_refer(scene.target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAS, state.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, state.suscnt, where);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(before.tskwait, state.tskwait, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(before.wid, state.wid, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene.caller), next, where);
    host_check_kernel_state();
  }
}

// An ISR may suspend the task it interrupted when that task has called a wait
// call whose switch is not taken yet. The task is then suspended and waiting,
// which the ISR sees, and not the running task it would otherwise see.
static void
test_tk_sus_tsk_in_isr_suspends_interrupted_task_that_has_begun_to_wait(void) {
  const ID other = host_make_task(LEVEL_B);
  const ID target = host_make_task(LEVEL_A);
  host_set_current(target);
  HOST_EXPECT_WAIT(tk_slp_tsk(TMO_FEVR));
  TEST_ASSERT_EQUAL_PTR(host_tcb(other), next);

  host_context_t context = host_enter(TRUE, FALSE);
  const ER result = tk_sus_tsk(target);
  const T_RTSK seen_by_isr = host_refer(target);
  host_leave(context);

  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, seen_by_isr.tskstat);
  TEST_ASSERT_EQUAL_INT(1, seen_by_isr.suscnt);
  TEST_ASSERT_EQUAL_UINT32(TTW_SLP, seen_by_isr.tskwait);
  TEST_ASSERT_EQUAL_PTR(host_tcb(other), next);
  host_check_kernel_state();
}

// The wait of a suspended task ends as any wait does, by the call or the time
// limit that would have ended it. The task is then suspended, not ready: it is
// on no queue, and keeps the cause until it runs again. A resume readies it.
static void test_wait_of_waiting_suspended_task_ends_in_suspended_state(void) {
  for (UINT row = 0; row < HOST_COUNT(s_waits); ++row) {
    const char *where = s_waits[row].name;
    host_reset();
    const waiting_scene_t scene = make_waiting_scene(row);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(scene.target), where);
    // A cause that no wait ends with, so a wait that ends without writing one
    // fails the checks below.
    host_tcb(scene.target)->wupcause = E_SYS;
    const UINT requests = host_write_count(HOST_MSIP);

    s_waits[row].end(scene.target, scene.semid);

    const T_RTSK state = host_refer(scene.target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, state.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, state.suscnt, where);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, state.tskwait, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, state.wid, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_waits[row].cause,
                                  host_tcb(scene.target)->wupcause, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene.caller), next, where);
    host_check_kernel_state();

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rsm_tsk(scene.target), where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_refer(scene.target).tskstat,
                                   where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_waits[row].cause,
                                  host_tcb(scene.target)->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene.target), next, where);
    host_check_kernel_state();
  }
}

// After the last request is undone the task waits as it did before the
// suspension, with no switch asked for, and the call that ends the wait makes
// it ready with the cause it ends with.
static void assert_waits_as_before(const char *where, UINT row,
                                   const waiting_scene_t *scene,
                                   UINT requests) {
  const T_RTSK state = host_refer(scene->target);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, state.tskstat, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, state.suscnt, where);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(s_waits[row].tskwait, state.tskwait, where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP), where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene->caller), next, where);
  host_check_kernel_state();

  host_tcb(scene->target)->wupcause = E_SYS;
  s_waits[row].end(scene->target, scene->semid);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_refer(scene->target).tskstat,
                                 where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(s_waits[row].cause,
                                host_tcb(scene->target)->wupcause, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(scene->target), next, where);
  host_check_kernel_state();
}

// A suspended task that waits stays suspended until the last request is
// undone, however its wait goes on.
static void
test_tk_rsm_tsk_returns_waiting_suspended_task_to_waiting_one_request_at_a_time(
    void) {
  for (UINT row = 0; row < HOST_COUNT(s_waits); ++row) {
    const char *where = s_waits[row].name;
    host_reset();
    const waiting_scene_t scene = make_waiting_scene(row);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(scene.target), where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(scene.target), where);
    const T_RTSK both = host_refer(scene.target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAS, both.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, both.suscnt, where);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rsm_tsk(scene.target), where);
    const T_RTSK one_left = host_refer(scene.target);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAS, one_left.tskstat, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, one_left.suscnt, where);
    host_check_kernel_state();

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rsm_tsk(scene.target), where);
    assert_waits_as_before(where, row, &scene, requests);
  }
}

static void
test_tk_frsm_tsk_returns_waiting_suspended_task_to_waiting_at_once(void) {
  for (UINT row = 0; row < HOST_COUNT(s_waits); ++row) {
    const char *where = s_waits[row].name;
    host_reset();
    const waiting_scene_t scene = make_waiting_scene(row);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(scene.target), where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(scene.target), where);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_frsm_tsk(scene.target), where);
    assert_waits_as_before(where, row, &scene, requests);
  }
}

// An alarm handler that a task with interrupts off starts with a time of 0
// suspends that task, which goes on running, suspended, until it enables
// interrupts. In that time the task is still the calling task: naming itself in
// a resume call is E_OBJ, and the suspension stays.
static ID s_suspended_by_alarm;

static void suspend_task_alarm_handler(void *exinf) {
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(s_suspended_by_alarm));
}

static void
test_tk_rsm_tsk_and_tk_frsm_tsk_refuse_calling_task_suspended_by_alarm_handler(
    void) {
  for (UINT i = 0; i < HOST_COUNT(s_resumes); ++i) {
    host_reset();
    const ID caller = host_make_task(LEVEL_B);
    host_set_current(caller);
    s_suspended_by_alarm = caller;
    const T_CALM alarm = {.exinf = NULL,
                          .almatr = TA_HLNG,
                          .almhdr = (FP)suspend_task_alarm_handler};
    const ID almid = tk_cre_alm(&alarm);
    TEST_ASSERT_GREATER_THAN(0, almid);

    host_context_t context = host_enter(FALSE, TRUE);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sta_alm(almid, 0), s_resumes[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, host_refer(caller).tskstat,
                                   s_resumes[i].name);
    const ER result = s_resumes[i].call(caller);
    const T_RTSK state = host_refer(caller);
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, result, s_resumes[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, state.tskstat, s_resumes[i].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, state.suscnt, s_resumes[i].name);
    host_check_kernel_state();
  }
}

void run_task_suspend_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_sus_tsk_suspends_ready_task_and_keeps_its_other_state);
  RUN_TEST(test_tk_sus_tsk_nests_requests_up_to_limit_and_refuses_one_more);
  RUN_TEST(
      test_tk_sus_tsk_in_isr_suspends_interrupted_task_and_chooses_next_task);
  RUN_TEST(test_tk_sus_tsk_picks_next_task_again_when_it_suspends_chosen_one);
  RUN_TEST(
      test_tk_sus_tsk_without_current_task_picks_no_next_and_requests_no_switch);
  RUN_TEST(test_tk_sus_tsk_refuses_bad_calls_and_changes_nothing);
  RUN_TEST(
      test_tk_sus_tsk_refuses_running_task_from_isr_with_e_ctx_while_dispatch_is_disabled);
  RUN_TEST(test_tk_rsm_tsk_undoes_one_request_at_a_time);
  RUN_TEST(test_tk_frsm_tsk_undoes_every_request_at_once);
  RUN_TEST(test_tk_rsm_tsk_and_tk_frsm_tsk_put_resumed_task_behind_its_peers);
  RUN_TEST(
      test_tk_rsm_tsk_and_tk_frsm_tsk_ask_for_switch_only_to_task_that_outranks_caller);
  RUN_TEST(
      test_tk_rsm_tsk_and_tk_frsm_tsk_without_current_task_pick_no_next_and_request_no_switch);
  RUN_TEST(test_tk_rsm_tsk_and_tk_frsm_tsk_refuse_bad_calls_and_change_nothing);
  RUN_TEST(
      test_tk_rsm_tsk_and_tk_frsm_tsk_refuse_calling_task_suspended_by_alarm_handler);
  RUN_TEST(
      test_tk_sus_tsk_makes_waiting_task_waiting_suspended_and_keeps_its_wait);
  RUN_TEST(
      test_tk_sus_tsk_in_isr_suspends_interrupted_task_that_has_begun_to_wait);
  RUN_TEST(test_wait_of_waiting_suspended_task_ends_in_suspended_state);
  RUN_TEST(
      test_tk_rsm_tsk_returns_waiting_suspended_task_to_waiting_one_request_at_a_time);
  RUN_TEST(test_tk_frsm_tsk_returns_waiting_suspended_task_to_waiting_at_once);
}
