/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The calls that end a task from outside: tk_del_tsk() takes a dormant task out
// of the system, and tk_ter_tsk() makes any other task but the caller dormant.

#include <limits.h>
#include <stdio.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { LEVEL_A = 3, LEVEL_B = 6, LEVEL_C = 9 };

static void never_run(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

// The kernel refuses with E_LIMIT when the table is full. All the tasks share
// one stack: none of them starts.
static ID create_dormant_or_error(void) {
  static _Alignas(16) UINT stack[256];
  return tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                              .tskatr = TA_HLNG | TA_USERBUF,
                              .task = (FP)never_run,
                              .itskpri = LEVEL_C,
                              .stksz = sizeof(stack),
                              .bufptr = stack});
}

static T_RTSK refer(ID tskid) {
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(tskid, &state));
  return state;
}

// What a task that has ended looks like: dormant, at the priority of
// tk_cre_tsk(), waiting for nothing.
static void assert_dormant(ID tskid, PRI itskpri) {
  const T_RTSK state = refer(tskid);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, state.tskstat);
  TEST_ASSERT_EQUAL_INT(itskpri, state.tskpri);
  TEST_ASSERT_EQUAL_INT(itskpri, state.tskbpri);
  TEST_ASSERT_EQUAL_UINT32(0, state.tskwait);
  TEST_ASSERT_EQUAL_INT(0, state.wid);
}

// The entry of a deleted task goes back to the table: a table that was full has
// room for one more task, and for no more.
static void test_tk_del_tsk_gives_the_table_entry_back_to_tk_cre_tsk(void) {
  TEST_ASSERT_EQUAL_UINT(
      CFN_MAX_TSKID,
      host_count_creatable_objects(create_dormant_or_error, CFN_MAX_TSKID));
  const ID doomed = CFN_MAX_TSKID / 2;

  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(doomed));
  TEST_ASSERT_EQUAL_UINT(TTS_NOEXS, host_tcb(doomed)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, host_tcb(doomed - 1)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, host_tcb(doomed + 1)->tskstat);
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_tsk(doomed, &state));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_sta_tsk(doomed, 0));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_tsk(doomed));

  TEST_ASSERT_EQUAL(doomed, create_dormant_or_error());
  TEST_ASSERT_EQUAL(E_LIMIT, create_dormant_or_error());
  host_check_kernel_state();
}

// A task may delete with its interrupts off, and they stay off.
static void test_tk_del_tsk_keeps_interrupts_off_in_task_di(void) {
  const ID id = host_create_dormant_task(LEVEL_C, NULL);

  host_context_t context = host_enter(FALSE, TRUE);
  const ER result = tk_del_tsk(id);
  const BOOL stayed_off = !host_interrupts_enabled();
  host_leave(context);

  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_TRUE(stayed_off);
  TEST_ASSERT_EQUAL_UINT(TTS_NOEXS, host_tcb(id)->tskstat);
  host_check_kernel_state();
}

typedef enum { CALLER_TASK, CALLER_ISR, CALLER_NONE } caller_t;
typedef enum { LITERAL, RUNNING, READY, WAITING, DORMANT, MISSING } target_t;

typedef struct {
  ID running, ready, waiting, dormant, missing;
} scene_t;

// One task in each state, the running one being the caller: the caller of
// CALLER_ISR is the task that the ISR interrupted. CALLER_NONE has no task yet,
// so no task is running or waiting.
static scene_t build_scene(caller_t caller) {
  scene_t scene = {0};
  scene.dormant = host_create_dormant_task(LEVEL_C, NULL);
  scene.ready = host_make_task(LEVEL_C);
  scene.missing = CFN_MAX_TSKID;
  if (caller != CALLER_NONE) {
    scene.waiting = host_sleep_for(5);
    scene.running = host_make_task(LEVEL_B);
    host_set_current(scene.running);
  }
  return scene;
}

static ID target_id(const scene_t *scene, target_t target, ID literal) {
  switch (target) {
  case RUNNING:
    return scene->running;
  case READY:
    return scene->ready;
  case WAITING:
    return scene->waiting;
  case DORMANT:
    return scene->dormant;
  case MISSING:
    return scene->missing;
  case LITERAL:
    break;
  }
  return literal;
}

// A call that is no refusal for the target in the row: the table does not check
// it, and the tests of the success cases do.
enum { SUCCEEDS = E_OK };

// A call is refused in this order: the ID (E_ID, and E_OBJ for the calling
// task, as tk_sta_tsk() does), then the context (E_CTX, in an ISR), then the
// task (E_NOEXS, E_OBJ). A refusal changes nothing and leaves interrupts as the
// caller had them.
static void test_task_end_calls_refuse_bad_calls_and_change_nothing(void) {
  static const struct {
    const char *name;
    ER (*call)(ID);
  } calls[] = {
      {"tk_del_tsk", tk_del_tsk},
      {"tk_ter_tsk", tk_ter_tsk},
  };
  static const struct {
    const char *name;
    caller_t caller;
    target_t target;
    ID literal;     // Used by LITERAL
    ER expected[2]; // For tk_del_tsk and tk_ter_tsk
  } rows[] = {
      {"a negative ID", CALLER_TASK, LITERAL, -1, {E_ID, E_ID}},
      {"the smallest ID", CALLER_TASK, LITERAL, INT_MIN, {E_ID, E_ID}},
      {"an ID past the table",
       CALLER_TASK,
       LITERAL,
       CFN_MAX_TSKID + 1,
       {E_ID, E_ID}},
      {"TSK_SELF from a task", CALLER_TASK, LITERAL, TSK_SELF, {E_OBJ, E_OBJ}},
      {"the ID of the calling task", CALLER_TASK, RUNNING, 0, {E_OBJ, E_OBJ}},
      {"a task that does not exist",
       CALLER_TASK,
       MISSING,
       0,
       {E_NOEXS, E_NOEXS}},
      {"a dormant task", CALLER_TASK, DORMANT, 0, {SUCCEEDS, E_OBJ}},
      {"a ready task", CALLER_TASK, READY, 0, {E_OBJ, SUCCEEDS}},
      {"a waiting task", CALLER_TASK, WAITING, 0, {E_OBJ, SUCCEEDS}},
      {"TSK_SELF from an ISR", CALLER_ISR, LITERAL, TSK_SELF, {E_ID, E_ID}},
      {"an ID past the table from an ISR",
       CALLER_ISR,
       LITERAL,
       CFN_MAX_TSKID + 1,
       {E_ID, E_ID}},
      {"a dormant task from an ISR", CALLER_ISR, DORMANT, 0, {E_CTX, E_CTX}},
      {"a ready task from an ISR", CALLER_ISR, READY, 0, {E_CTX, E_CTX}},
      {"a waiting task from an ISR", CALLER_ISR, WAITING, 0, {E_CTX, E_CTX}},
      {"a task that does not exist from an ISR",
       CALLER_ISR,
       MISSING,
       0,
       {E_CTX, E_CTX}},
      {"the interrupted task from an ISR",
       CALLER_ISR,
       RUNNING,
       0,
       {E_CTX, E_CTX}},
      {"TSK_SELF before the first task",
       CALLER_NONE,
       LITERAL,
       TSK_SELF,
       {E_ID, E_ID}},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(calls) * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(calls) * HOST_COUNT(rows);
    const UINT call = (i / HOST_COUNT(rows)) % HOST_COUNT(calls);
    const UINT row = i % HOST_COUNT(rows);
    if (rows[row].expected[call] == SUCCEEDS) {
      continue;
    }
    char where[96];
    snprintf(where, sizeof(where), "%s, %s, interrupts %s", calls[call].name,
             rows[row].name, interrupts_off ? "off" : "on");

    host_reset();
    const scene_t scene = build_scene(rows[row].caller);
    const ID id = target_id(&scene, rows[row].target, rows[row].literal);
    host_snapshot_t before;
    host_take_snapshot(&before);

    host_context_t context =
        host_enter(rows[row].caller == CALLER_ISR, interrupts_off);
    const ER result = calls[call].call(id);
    const BOOL left_off = !host_interrupts_enabled();
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected[call], result, where);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, left_off, where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

// A ready task ends: dormant, at the priority of tk_cre_tsk() whatever
// tk_chg_pri() set, and it starts again. The caller keeps the processor.
static void test_tk_ter_tsk_makes_a_ready_task_dormant_and_startable(void) {
  const ID caller = host_make_task(LEVEL_A);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(caller);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(target, LEVEL_B));
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, LEVEL_C);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), next);
  host_disarm_wait();
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(target, 0));
  const T_RTSK restarted = refer(target);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, restarted.tskstat);
  TEST_ASSERT_EQUAL_INT(LEVEL_C, restarted.tskpri);
  host_check_kernel_state();
}

// A dormant task that tk_ter_tsk() made can be deleted.
static void test_tk_ter_tsk_leaves_a_task_that_tk_del_tsk_deletes(void) {
  const ID caller = host_make_task(LEVEL_A);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(caller);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(target));
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_tsk(target, &state));
  host_check_kernel_state();
}

// The switch that a task in DI state asked for goes to the task chosen when
// interrupts come back. When that task ends, the one chosen has to change.
static void
test_tk_ter_tsk_picks_the_next_task_again_when_it_ends_the_chosen_one(void) {
  const ID caller = host_make_task(LEVEL_B);
  const ID chosen = host_create_dormant_task(LEVEL_A, NULL);
  host_set_current(caller);

  host_context_t context = host_enter(FALSE, TRUE);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(chosen, 0));
  TEST_ASSERT_EQUAL_PTR(host_tcb(chosen), next);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(chosen));
  const TCB *picked = next;
  host_leave(context);

  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), picked);
  host_check_kernel_state();
}

// Before the first task the start-up code picks the first one and switches to
// it: tk_ter_tsk() picks no next task and asks for no switch.
static void
test_tk_ter_tsk_without_current_task_picks_no_next_and_requests_no_switch(
    void) {
  const ID target = host_make_task(LEVEL_B);
  // A choice the kernel never makes while a task is ready.
  next = NULL;
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, LEVEL_B);
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_NULL(next);
  host_check_kernel_state();
}

// A task that waits with a time limit leaves the timer queue, so the limit does
// not make it ready after it ended.
static void test_tk_ter_tsk_cancels_the_time_limit_of_a_waiting_task(void) {
  const ID target = host_sleep_for(5);
  host_set_current(host_make_task(LEVEL_B));

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, HOST_HIGH_PRIORITY);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
  host_check_kernel_state();

  host_tick(10);
  assert_dormant(target, HOST_HIGH_PRIORITY);
  host_check_kernel_state();
}

// What the task took stays taken: the specification leaves it to the user to
// give the resources back before the task ends.
static void
test_tk_ter_tsk_does_not_return_semaphore_units_the_task_took(void) {
  const ID semid = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 3, .maxsem = 3});
  TEST_ASSERT_GREATER_THAN(0, semid);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(target);
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(semid, 2, TMO_POL));
  host_set_current(host_make_task(LEVEL_A));

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  T_RSEM state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_sem(semid, &state));
  TEST_ASSERT_EQUAL_INT(1, state.semcnt);
  host_check_kernel_state();
}

static ID create_mutex(ATR mtxatr) {
  const ID mtxid =
      tk_cre_mtx(&(T_CMTX){.exinf = NULL, .mtxatr = mtxatr, .ceilpri = 0});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  return mtxid;
}

// A new task that locks the mutex, and is the running task.
static ID lock_as(PRI prio, ID mtxid) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(mtxid, TMO_FEVR));
  return tskid;
}

// A new task that waits for the mutex, and is the running task.
static ID wait_as(PRI prio, ID mtxid) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_loc_mtx(mtxid, TMO_FEVR));
  return tskid;
}

static T_RMTX refer_mutex(ID mtxid) {
  T_RMTX state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(mtxid, &state));
  return state;
}

// Each mutex the task holds goes to the first task that waits for it, which
// becomes ready and holds it; a mutex without a waiter becomes free. The task
// itself gets back the priority that a waiter lent it.
static void test_tk_ter_tsk_unlocks_every_mutex_the_task_holds(void) {
  const ID fifo = create_mutex(TA_TFIFO);
  const ID free_one = create_mutex(TA_TPRI);
  const ID inherit = create_mutex(TA_INHERIT);
  const ID target = lock_as(LEVEL_C, fifo);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(free_one, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(inherit, TMO_POL));
  const ID fifo_waiter = wait_as(LEVEL_B, fifo);
  const ID inherit_waiter = wait_as(LEVEL_B, inherit);
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, refer(target).tskpri);
  host_tcb(fifo_waiter)->wupcause = E_SYS;
  host_tcb(inherit_waiter)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, LEVEL_C);
  TEST_ASSERT_EQUAL_INT(fifo_waiter, refer_mutex(fifo).htsk);
  TEST_ASSERT_EQUAL_INT(0, refer_mutex(fifo).wtsk);
  TEST_ASSERT_EQUAL_INT(0, refer_mutex(free_one).htsk);
  TEST_ASSERT_EQUAL_INT(inherit_waiter, refer_mutex(inherit).htsk);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(fifo_waiter)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(inherit_waiter)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(fifo_waiter)->wupcause);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(inherit_waiter)->wupcause);
  host_check_kernel_state();
}

// A waiter that outranks the caller takes the processor from it, as after
// tk_unl_mtx().
static void test_tk_ter_tsk_switches_to_a_waiter_that_takes_a_mutex(void) {
  const ID mtxid = create_mutex(TA_TFIFO);
  const ID target = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_A, mtxid);
  host_set_current(host_make_task(LEVEL_B));
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  TEST_ASSERT_EQUAL_PTR(host_tcb(waiter), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_disarm_wait();
  host_check_kernel_state();
}

void run_task_terminate_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_del_tsk_gives_the_table_entry_back_to_tk_cre_tsk);
  RUN_TEST(test_tk_del_tsk_keeps_interrupts_off_in_task_di);
  RUN_TEST(test_task_end_calls_refuse_bad_calls_and_change_nothing);
  RUN_TEST(test_tk_ter_tsk_makes_a_ready_task_dormant_and_startable);
  RUN_TEST(test_tk_ter_tsk_leaves_a_task_that_tk_del_tsk_deletes);
  RUN_TEST(
      test_tk_ter_tsk_picks_the_next_task_again_when_it_ends_the_chosen_one);
  RUN_TEST(
      test_tk_ter_tsk_without_current_task_picks_no_next_and_requests_no_switch);
  RUN_TEST(test_tk_ter_tsk_cancels_the_time_limit_of_a_waiting_task);
  RUN_TEST(test_tk_ter_tsk_does_not_return_semaphore_units_the_task_took);
  RUN_TEST(test_tk_ter_tsk_unlocks_every_mutex_the_task_holds);
  RUN_TEST(test_tk_ter_tsk_switches_to_a_waiter_that_takes_a_mutex);
}
