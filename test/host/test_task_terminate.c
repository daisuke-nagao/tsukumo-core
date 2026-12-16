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
#include "timer.h"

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

// What a task that has ended looks like: dormant, at the priority of
// tk_cre_tsk(), waiting for nothing and with no forced-wait request. where
// names the case in a failure.
static void assert_dormant(ID tskid, PRI itskpri, const char *where) {
  const T_RTSK state = host_refer(tskid);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_DMT, state.tskstat, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(itskpri, state.tskpri, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(itskpri, state.tskbpri, where);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, state.tskwait, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, state.wid, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, state.suscnt, where);
}

// The entry of a deleted task goes back to the table: a table that was full has
// room for one more task, and for no more.
static void test_tk_del_tsk_gives_table_entry_back_to_tk_cre_tsk(void) {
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
    host_caller_t caller;
    host_target_t target;
    ID literal;     // Used by HOST_TARGET_LITERAL
    ER expected[2]; // For tk_del_tsk and tk_ter_tsk
  } rows[] = {
      {"a negative ID",
       HOST_CALLER_TASK,
       HOST_TARGET_LITERAL,
       -1,
       {E_ID, E_ID}},
      {"the smallest ID",
       HOST_CALLER_TASK,
       HOST_TARGET_LITERAL,
       INT_MIN,
       {E_ID, E_ID}},
      {"an ID past the table",
       HOST_CALLER_TASK,
       HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1,
       {E_ID, E_ID}},
      {"TSK_SELF from a task",
       HOST_CALLER_TASK,
       HOST_TARGET_LITERAL,
       TSK_SELF,
       {E_OBJ, E_OBJ}},
      {"the ID of the calling task",
       HOST_CALLER_TASK,
       HOST_TARGET_RUNNING,
       0,
       {E_OBJ, E_OBJ}},
      {"a task that does not exist",
       HOST_CALLER_TASK,
       HOST_TARGET_MISSING,
       0,
       {E_NOEXS, E_NOEXS}},
      {"a dormant task",
       HOST_CALLER_TASK,
       HOST_TARGET_DORMANT,
       0,
       {SUCCEEDS, E_OBJ}},
      {"a ready task",
       HOST_CALLER_TASK,
       HOST_TARGET_READY,
       0,
       {E_OBJ, SUCCEEDS}},
      {"a waiting task",
       HOST_CALLER_TASK,
       HOST_TARGET_WAITING,
       0,
       {E_OBJ, SUCCEEDS}},
      {"TSK_SELF from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_LITERAL,
       TSK_SELF,
       {E_ID, E_ID}},
      {"an ID past the table from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_LITERAL,
       CFN_MAX_TSKID + 1,
       {E_ID, E_ID}},
      {"a dormant task from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_DORMANT,
       0,
       {E_CTX, E_CTX}},
      {"a ready task from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_READY,
       0,
       {E_CTX, E_CTX}},
      {"a waiting task from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_WAITING,
       0,
       {E_CTX, E_CTX}},
      {"a task that does not exist from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_MISSING,
       0,
       {E_CTX, E_CTX}},
      {"the interrupted task from an ISR",
       HOST_CALLER_ISR,
       HOST_TARGET_RUNNING,
       0,
       {E_CTX, E_CTX}},
      {"TSK_SELF before the first task",
       HOST_CALLER_NONE,
       HOST_TARGET_LITERAL,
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
    const host_scene_t scene = host_build_scene(rows[row].caller);
    const ID id = host_target_id(&scene, rows[row].target, rows[row].literal);
    host_snapshot_t before;
    host_take_snapshot(&before);

    host_context_t context =
        host_enter(rows[row].caller == HOST_CALLER_ISR, interrupts_off);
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
static void test_tk_ter_tsk_makes_ready_task_dormant_and_startable(void) {
  const ID caller = host_make_task(LEVEL_A);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(caller);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(target, LEVEL_B));
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, LEVEL_C, "a ready task that ended");
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), next);
  host_disarm_wait();
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(target, 0));
  const T_RTSK restarted = host_refer(target);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, restarted.tskstat);
  TEST_ASSERT_EQUAL_INT(LEVEL_C, restarted.tskpri);
  host_check_kernel_state();
}

// A suspended task that ends is no longer suspended, however many requests were
// nested: it is dormant, and when it starts again it is an ordinary ready task.
static void
test_tk_ter_tsk_ends_suspended_task_with_all_its_forced_wait_requests(void) {
  const ID caller = host_make_task(LEVEL_A);
  const ID target = host_make_task(LEVEL_C);
  host_set_current(caller);
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(target));
  }
  TEST_ASSERT_EQUAL_INT(3, host_refer(target).suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, LEVEL_C, "a suspended task that ended");
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(target, 0));
  const T_RTSK restarted = host_refer(target);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, restarted.tskstat);
  TEST_ASSERT_EQUAL_INT(0, restarted.suscnt);
  host_check_kernel_state();
}

// A dormant task that tk_ter_tsk() made can be deleted.
static void test_tk_ter_tsk_leaves_task_that_tk_del_tsk_deletes(void) {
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
test_tk_ter_tsk_picks_next_task_again_when_it_ends_chosen_one(void) {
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
  assert_dormant(target, LEVEL_B, "before the first task");
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_NULL(next);
  host_check_kernel_state();
}

// A task that waits with a time limit leaves the timer queue, so the limit does
// not make it ready after it ended.
static void test_tk_ter_tsk_cancels_time_limit_of_waiting_task(void) {
  const ID target = host_sleep_for(5);
  host_set_current(host_make_task(LEVEL_B));

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, HOST_HIGH_PRIORITY, "after the call");
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
  host_check_kernel_state();

  host_tick(10);
  assert_dormant(target, HOST_HIGH_PRIORITY, "after the time limit");
  host_check_kernel_state();
}

// What the task took stays taken: the specification leaves it to the user to
// give the resources back before the task ends.
static void test_tk_ter_tsk_does_not_return_semaphore_units_task_took(void) {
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

// The task waits for the mutex, and is the running task.
static void wait_with(ID tskid, ID mtxid) {
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_loc_mtx(mtxid, TMO_FEVR));
}

// A new task that waits for the mutex, and is the running task.
static ID wait_as(PRI prio, ID mtxid) {
  const ID tskid = host_make_task(prio);
  wait_with(tskid, mtxid);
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
static void test_tk_ter_tsk_unlocks_every_mutex_task_holds(void) {
  const ID fifo = create_mutex(TA_TFIFO);
  const ID free_one = create_mutex(TA_TPRI);
  const ID inherit = create_mutex(TA_INHERIT);
  const ID target = lock_as(LEVEL_C, fifo);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(free_one, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(inherit, TMO_POL));
  const ID fifo_waiter = wait_as(LEVEL_B, fifo);
  const ID inherit_waiter = wait_as(LEVEL_B, inherit);
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, host_refer(target).tskpri);
  host_tcb(fifo_waiter)->wupcause = E_SYS;
  host_tcb(inherit_waiter)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(target));
  assert_dormant(target, LEVEL_C, "a task that held mutexes");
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
static void test_tk_ter_tsk_switches_to_waiter_that_takes_mutex(void) {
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

// A task ends a ready task, and a waiting one that holds a mutex, with its
// interrupts on or off, and they stay as they were. The table above covers the
// refusals only.
static void test_tk_ter_tsk_keeps_interrupt_state_of_caller_on_success(void) {
  for (UINT i = 0; i < 2; ++i) {
    const BOOL interrupts_off = i == 1;
    const char *where = interrupts_off ? "interrupts off" : "interrupts on";

    host_reset();
    const ID mtxid = create_mutex(TA_TFIFO);
    const ID holder = lock_as(LEVEL_C, mtxid);
    const ID waiter = wait_as(LEVEL_B, mtxid);
    host_set_current(holder);
    HOST_EXPECT_WAIT(tk_slp_tsk(TMO_FEVR));
    const ID ready = host_make_task(LEVEL_C);
    host_set_current(host_make_task(LEVEL_A));

    host_context_t context = host_enter(FALSE, interrupts_off);
    const ER ended_ready = tk_ter_tsk(ready);
    const BOOL off_after_ready = !host_interrupts_enabled();
    const ER ended_holder = tk_ter_tsk(holder);
    const BOOL off_after_holder = !host_interrupts_enabled();
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, ended_ready, where);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, off_after_ready, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, ended_holder, where);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, off_after_holder, where);
    TEST_ASSERT_EQUAL_INT_MESSAGE(waiter, refer_mutex(mtxid).htsk, where);
    host_check_kernel_state();
  }
}

// The calls below that wait keep the addresses of these buffers, and a task
// that woke up (only a failing kernel lets one) would write to them after the
// call that set them up has returned: they are not locals.
static unsigned char s_bytes[4];
static unsigned char s_ring[12];
static T_MSG *s_received;
static UINT s_flag_pattern;
static void *s_block;

static ID create_semaphore(ATR sematr, INT isemcnt) {
  const ID semid = tk_cre_sem(&(T_CSEM){
      .exinf = NULL, .sematr = sematr, .isemcnt = isemcnt, .maxsem = 4});
  TEST_ASSERT_GREATER_THAN(0, semid);
  return semid;
}

// A message in the ring takes this many bytes besides its size.
enum { MESSAGE_OVERHEAD = 4 };

// A message buffer for messages of up to 4 bytes. A ring of bufsz bytes keeps
// them; with bufsz 0 a message goes from a sender to a receiver and is not
// kept.
static ID create_message_buffer(SZ bufsz) {
  const ID mbfid = tk_cre_mbf(&(T_CMBF){.exinf = NULL,
                                        .mbfatr = TA_TFIFO | TA_USERBUF,
                                        .bufsz = bufsz,
                                        .maxmsz = sizeof(s_bytes),
                                        .bufptr = bufsz == 0 ? NULL : s_ring});
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  return mbfid;
}

// A pool of one block.
static ID create_memory_pool(void) {
  static _Alignas(16) unsigned char pool[sizeof(void *)];
  const ID mpfid = tk_cre_mpf(&(T_CMPF){.exinf = NULL,
                                        .mpfatr = TA_TFIFO | TA_USERBUF,
                                        .mpfcnt = 1,
                                        .blfsz = sizeof(pool),
                                        .bufptr = pool});
  TEST_ASSERT_GREATER_THAN(0, mpfid);
  return mpfid;
}

// A pool of one block: the least tk_cre_mpl() takes is a header and a block of
// the smallest size.
static ID create_variable_memory_pool(void) {
  static _Alignas(16) unsigned char pool[2 * TKMC_MPL_UNIT];
  const ID mplid = tk_cre_mpl(&(T_CMPL){.exinf = NULL,
                                        .mplatr = TA_TFIFO | TA_USERBUF,
                                        .mplsz = sizeof(pool),
                                        .bufptr = pool});
  TEST_ASSERT_GREATER_THAN(0, mplid);
  return mplid;
}

// What the tasks of the next test wait for. A call that waits on one of these
// finds nothing to take: no unit, flag, message, block or mutex, and no room in
// the ring.
typedef struct {
  ID semid, flgid, mbxid;
  ID full_mbfid;  // Has no room for a message of 4 bytes
  ID empty_mbfid; // Keeps no message, and has no ring
  ID mtxid;       // Locked by another task
  ID mpfid;       // Its one block is taken
  ID mplid;       // Likewise
} wait_objects_t;

// The running task afterwards is the one that locked the mutex, sent the
// message and took the blocks.
static wait_objects_t make_wait_objects(void) {
  const host_objects_t basic = host_make_objects();
  const wait_objects_t objects = {
      .semid = basic.semid,
      .flgid = basic.flgid,
      .mbxid = basic.mbxid,
      .full_mbfid = create_message_buffer(sizeof(s_ring)),
      .empty_mbfid = create_message_buffer(0),
      .mtxid = create_mutex(TA_TFIFO),
      .mpfid = create_memory_pool(),
      .mplid = create_variable_memory_pool(),
  };
  lock_as(LEVEL_C, objects.mtxid);
  // 5 of the 12 bytes are taken. The 7 that are left hold a message of 1 byte,
  // and not one of 4 bytes, which needs 8.
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(objects.full_mbfid, s_bytes, 1, TMO_POL));
  void *taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(objects.mpfid, &taken, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK,
                    tk_get_mpl(objects.mplid, TKMC_MPL_UNIT, &taken, TMO_POL));
  return objects;
}

static void wait_to_sleep(const wait_objects_t *objects, TMO tmout) {
  (void)objects;
  HOST_EXPECT_WAIT(tk_slp_tsk(tmout));
}

static void wait_to_delay(const wait_objects_t *objects, TMO tmout) {
  (void)objects;
  HOST_EXPECT_WAIT(tk_dly_tsk((RELTIM)tmout));
}

static void wait_for_a_unit(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(tk_wai_sem(objects->semid, 1, tmout));
}

static void wait_for_a_flag(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(
      tk_wai_flg(objects->flgid, 1, TWF_ORW, &s_flag_pattern, tmout));
}

static void wait_for_a_message(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(tk_rcv_mbx(objects->mbxid, &s_received, tmout));
}

static void wait_to_send(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(tk_snd_mbf(objects->full_mbfid, s_bytes, 4, tmout));
}

static void wait_to_receive(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(tk_rcv_mbf(objects->empty_mbfid, s_bytes, tmout));
}

static void wait_for_the_mutex(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(tk_loc_mtx(objects->mtxid, tmout));
}

static void wait_for_a_block(const wait_objects_t *objects, TMO tmout) {
  HOST_EXPECT_WAIT(tk_get_mpf(objects->mpfid, &s_block, tmout));
}

static void wait_for_a_variable_block(const wait_objects_t *objects,
                                      TMO tmout) {
  HOST_EXPECT_WAIT(tk_get_mpl(objects->mplid, TKMC_MPL_UNIT, &s_block, tmout));
}

// Whatever the task waits for, and whether or not it is also suspended, it
// leaves the wait for good: dormant at the priority of tk_cre_tsk(), on no
// queue of the object and not on the timer queue, so that the time limit
// passing does not make it ready.
static void test_tk_ter_tsk_ends_every_kind_of_wait(void) {
  static const struct {
    const char *name;
    void (*wait)(const wait_objects_t *, TMO);
    UINT tskwait;     // What tk_ref_tsk() reports during the wait
    BOOL needs_limit; // The call has no wait for ever
  } kinds[] = {
      {"tk_slp_tsk", wait_to_sleep, TTW_SLP, FALSE},
      {"tk_dly_tsk", wait_to_delay, TTW_DLY, TRUE},
      {"tk_wai_sem", wait_for_a_unit, TTW_SEM, FALSE},
      {"tk_wai_flg", wait_for_a_flag, TTW_FLG, FALSE},
      {"tk_rcv_mbx", wait_for_a_message, TTW_MBX, FALSE},
      {"tk_snd_mbf", wait_to_send, TTW_SMBF, FALSE},
      {"tk_rcv_mbf", wait_to_receive, TTW_RMBF, FALSE},
      {"tk_loc_mtx", wait_for_the_mutex, TTW_MTX, FALSE},
      {"tk_get_mpf", wait_for_a_block, TTW_MPF, FALSE},
      {"tk_get_mpl", wait_for_a_variable_block, TTW_MPL, FALSE},
  };
  static const TMO limits[] = {TMO_FEVR, HOST_WAIT_MS};
  for (UINT i = 0; i < HOST_COUNT(kinds); ++i) {
    for (UINT j = 0; j < HOST_COUNT(limits); ++j) {
      if (limits[j] == TMO_FEVR && kinds[i].needs_limit) {
        continue;
      }
      for (UINT k = 0; k < 2; ++k) {
        const BOOL suspended = k == 1;
        char where[80];
        snprintf(where, sizeof(where), "%s, %s, %s", kinds[i].name,
                 limits[j] == TMO_FEVR ? "no time limit" : "a time limit",
                 suspended ? "suspended" : "not suspended");

        host_reset();
        const wait_objects_t objects = make_wait_objects();
        const ID waiter = host_make_task(LEVEL_B);
        const ID caller = host_make_task(LEVEL_A);
        host_set_current(waiter);
        kinds[i].wait(&objects, limits[j]);
        host_set_current(caller);
        if (suspended) {
          TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(waiter), where);
        }
        TEST_ASSERT_EQUAL_UINT_MESSAGE(suspended ? TTS_WAS : TTS_WAI,
                                       host_refer(waiter).tskstat, where);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(kinds[i].tskwait,
                                         host_refer(waiter).tskwait, where);

        TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ter_tsk(waiter), where);
        assert_dormant(waiter, LEVEL_B, where);
        host_check_kernel_state();

        host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS));
        assert_dormant(waiter, LEVEL_B, where);
        host_check_kernel_state();
      }
    }
  }
}

// A new task that waits for count units of the semaphore, and is the running
// task.
static ID wait_for_units(PRI prio, ID semid, INT count) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_wai_sem(semid, count, TMO_FEVR));
  return tskid;
}

// A new task that waits to send a message of size bytes, and is the running
// task.
static ID send_as(PRI prio, ID mbfid, INT size) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, s_bytes, size, TMO_FEVR));
  return tskid;
}

// A waiter whose request the units do not cover holds back the waiters behind
// it (TA_FIRST). When it ends, they go on as when it leaves by tk_rel_wai(),
// and one that outranks the caller takes the processor.
static void
test_tk_ter_tsk_serves_semaphore_waiters_held_back_by_ended_task(void) {
  const ID semid = create_semaphore(TA_TFIFO | TA_FIRST, 1);
  const ID big = wait_for_units(LEVEL_B, semid, 3);
  const ID small = wait_for_units(LEVEL_A, semid, 1);
  host_set_current(host_make_task(LEVEL_C));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(small)->tskstat);
  host_tcb(small)->wupcause = E_SYS;
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(big));
  assert_dormant(big, LEVEL_B, "the waiter that held others back");
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(small)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  T_RSEM state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_sem(semid, &state));
  TEST_ASSERT_EQUAL_INT(0, state.semcnt);
  TEST_ASSERT_EQUAL_INT(0, state.wtsk);
  TEST_ASSERT_EQUAL_PTR(host_tcb(small), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_disarm_wait();
  host_check_kernel_state();
}

// The first sender of a message buffer, whose message does not fit, holds back
// the senders behind it. When it ends, their messages go into the ring.
static void
test_tk_ter_tsk_sends_messages_held_back_by_ended_first_sender(void) {
  const ID mbfid = create_message_buffer(sizeof(s_ring));
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  // 7 bytes are left: a message of 4 bytes does not fit, one of 1 byte does.
  const ID big = send_as(LEVEL_B, mbfid, 4);
  const ID small = send_as(LEVEL_C, mbfid, 1);
  host_set_current(host_make_task(CFN_MAX_PRI));
  T_RMBF state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(big, state.stsk);
  const SZ free_before = state.frbufsz;
  host_tcb(small)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(big));
  assert_dormant(big, LEVEL_B, "the first sender");
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(0, state.stsk);
  TEST_ASSERT_EQUAL_UINT(free_before - (1 + MESSAGE_OVERHEAD), state.frbufsz);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(small)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  host_check_kernel_state();
}

// A waiter that ends no longer lends its priority to the holder of the mutex.
static void test_tk_ter_tsk_takes_back_priority_that_mutex_waiter_lent(void) {
  const ID mtxid = create_mutex(TA_INHERIT);
  const ID holder = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_A, mtxid);
  host_set_current(host_make_task(LEVEL_B));
  TEST_ASSERT_EQUAL_INT(LEVEL_A, host_refer(holder).tskpri);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(waiter));
  assert_dormant(waiter, LEVEL_A, "the waiter that lent its priority");
  const T_RTSK state = host_refer(holder);
  TEST_ASSERT_EQUAL_INT(LEVEL_C, state.tskpri);
  TEST_ASSERT_EQUAL_INT(LEVEL_C, state.tskbpri);
  TEST_ASSERT_EQUAL_INT(holder, refer_mutex(mtxid).htsk);
  TEST_ASSERT_EQUAL_INT(0, refer_mutex(mtxid).wtsk);
  host_check_kernel_state();
}

// Two tasks wait for the mutexes that the other holds, and neither goes on.
// Ending one gives its mutex to the other. The other no longer holds a
// priority that the ended task lent through the second mutex.
static void test_tk_ter_tsk_breaks_deadlock_of_two_mutexes(void) {
  const ID first = create_mutex(TA_INHERIT);
  const ID second = create_mutex(TA_INHERIT);
  const ID stuck = lock_as(LEVEL_A, first);
  const ID other = lock_as(LEVEL_C, second);
  wait_with(stuck, second);
  wait_with(other, first);
  host_set_current(host_make_task(LEVEL_B));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(other)->tskstat);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, host_refer(other).tskpri);
  host_tcb(other)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(stuck));
  assert_dormant(stuck, LEVEL_A, "the task that ended");
  const T_RTSK state = host_refer(other);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, state.tskstat);
  TEST_ASSERT_EQUAL_INT(LEVEL_C, state.tskpri);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(other)->wupcause);
  TEST_ASSERT_EQUAL_INT(other, refer_mutex(first).htsk);
  TEST_ASSERT_EQUAL_INT(0, refer_mutex(first).wtsk);
  TEST_ASSERT_EQUAL_INT(other, refer_mutex(second).htsk);
  TEST_ASSERT_EQUAL_INT(0, refer_mutex(second).wtsk);
  host_check_kernel_state();
}

void run_task_terminate_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_del_tsk_gives_table_entry_back_to_tk_cre_tsk);
  RUN_TEST(test_tk_del_tsk_keeps_interrupts_off_in_task_di);
  RUN_TEST(test_task_end_calls_refuse_bad_calls_and_change_nothing);
  RUN_TEST(test_tk_ter_tsk_makes_ready_task_dormant_and_startable);
  RUN_TEST(
      test_tk_ter_tsk_ends_suspended_task_with_all_its_forced_wait_requests);
  RUN_TEST(test_tk_ter_tsk_leaves_task_that_tk_del_tsk_deletes);
  RUN_TEST(test_tk_ter_tsk_picks_next_task_again_when_it_ends_chosen_one);
  RUN_TEST(
      test_tk_ter_tsk_without_current_task_picks_no_next_and_requests_no_switch);
  RUN_TEST(test_tk_ter_tsk_cancels_time_limit_of_waiting_task);
  RUN_TEST(test_tk_ter_tsk_does_not_return_semaphore_units_task_took);
  RUN_TEST(test_tk_ter_tsk_unlocks_every_mutex_task_holds);
  RUN_TEST(test_tk_ter_tsk_switches_to_waiter_that_takes_mutex);
  RUN_TEST(test_tk_ter_tsk_keeps_interrupt_state_of_caller_on_success);
  RUN_TEST(test_tk_ter_tsk_ends_every_kind_of_wait);
  RUN_TEST(test_tk_ter_tsk_serves_semaphore_waiters_held_back_by_ended_task);
  RUN_TEST(test_tk_ter_tsk_sends_messages_held_back_by_ended_first_sender);
  RUN_TEST(test_tk_ter_tsk_takes_back_priority_that_mutex_waiter_lent);
  RUN_TEST(test_tk_ter_tsk_breaks_deadlock_of_two_mutexes);
}
