/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The calls that end a task from outside: tk_del_tsk() takes a dormant task out
// of the system.

#include <limits.h>
#include <stdio.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { LEVEL_B = 6, LEVEL_C = 9 };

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

// A call is refused in this order: the ID (E_ID, and E_OBJ for the calling
// task, as tk_sta_tsk() does), then the context (E_CTX, in an ISR), then the
// task (E_NOEXS, E_OBJ). A refusal changes nothing and leaves interrupts as the
// caller had them.
static void test_tk_del_tsk_refuses_bad_calls_and_changes_nothing(void) {
  static const struct {
    const char *name;
    caller_t caller;
    target_t target;
    ID literal; // Used by LITERAL
    ER expected;
  } rows[] = {
      {"a negative ID", CALLER_TASK, LITERAL, -1, E_ID},
      {"the smallest ID", CALLER_TASK, LITERAL, INT_MIN, E_ID},
      {"an ID past the table", CALLER_TASK, LITERAL, CFN_MAX_TSKID + 1, E_ID},
      {"TSK_SELF from a task", CALLER_TASK, LITERAL, TSK_SELF, E_OBJ},
      {"the ID of the calling task", CALLER_TASK, RUNNING, 0, E_OBJ},
      {"a task that does not exist", CALLER_TASK, MISSING, 0, E_NOEXS},
      {"a ready task", CALLER_TASK, READY, 0, E_OBJ},
      {"a waiting task", CALLER_TASK, WAITING, 0, E_OBJ},
      {"TSK_SELF from an ISR", CALLER_ISR, LITERAL, TSK_SELF, E_ID},
      {"an ID past the table from an ISR", CALLER_ISR, LITERAL,
       CFN_MAX_TSKID + 1, E_ID},
      {"a dormant task from an ISR", CALLER_ISR, DORMANT, 0, E_CTX},
      {"a task that does not exist from an ISR", CALLER_ISR, MISSING, 0, E_CTX},
      {"the interrupted task from an ISR", CALLER_ISR, RUNNING, 0, E_CTX},
      {"TSK_SELF before the first task", CALLER_NONE, LITERAL, TSK_SELF, E_ID},
  };
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(rows);
    const UINT row = i % HOST_COUNT(rows);
    char where[96];
    snprintf(where, sizeof(where), "%s, interrupts %s", rows[row].name,
             interrupts_off ? "off" : "on");

    host_reset();
    const scene_t scene = build_scene(rows[row].caller);
    const ID id = target_id(&scene, rows[row].target, rows[row].literal);
    host_snapshot_t before;
    host_take_snapshot(&before);

    host_context_t context =
        host_enter(rows[row].caller == CALLER_ISR, interrupts_off);
    const ER result = tk_del_tsk(id);
    const BOOL left_off = !host_interrupts_enabled();
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, where);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, left_off, where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

void run_task_terminate_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_del_tsk_gives_the_table_entry_back_to_tk_cre_tsk);
  RUN_TEST(test_tk_del_tsk_keeps_interrupts_off_in_task_di);
  RUN_TEST(test_tk_del_tsk_refuses_bad_calls_and_changes_nothing);
}
