/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Device registration on the target: tasks that register at the same time, the
// event that the subsystems get, and a handler of the task-independent portion
// that is refused. The PC tests (test_device.c) check the names, the limits,
// every refusal and a long random run against a model.

#include <tk/tkernel.h>
#include <unity.h>

#include "device.h"
#include "runner.h"

enum {
  ROUNDS = 6,
  PAUSE_MS = 10,
  FIRST_PRIORITY = 2,
  SECOND_PRIORITY = 3,
  SSYID = 12
};
_Static_assert(SECOND_PRIORITY < TEST_CASE_PRIORITY,
               "a child must preempt the case, to start at once");

static T_DDEV driver(INT nsub) {
  return (T_DDEV){.drvatr = TDA_OPENREQ,
                  .devatr = TDK_DISK_RAM,
                  .nsub = nsub,
                  .blksz = 512};
}

// ---- Tasks that register together
// --------------------------------------------

typedef struct {
  const char *name;
  volatile ID devid;
} registrant_t;

static void registrant(void *arg) {
  registrant_t *r = arg;
  for (INT round = 0; round < ROUNDS; ++round) {
    T_DDEV ddev = driver(round);
    const ID devid = tk_def_dev((UB *)r->name, &ddev, NULL);
    TEST_ASSERT_GREATER_THAN(0, devid);
    if (r->devid != 0) {
      TEST_ASSERT_EQUAL_INT(r->devid, devid);
    }
    r->devid = devid;
    tk_dly_tsk(PAUSE_MS);
  }
  test_checkpoint();
}

static registrant_t s_registrants[] = {{"rsa", 0}, {"rsb", 0}, {"rsc", 0}};

static void tasks_that_register_different_devices_get_different_ids(void) {
  for (UINT i = 0; i < 3; ++i) {
    s_registrants[i].devid = 0;
  }
  test_spawn(registrant, FIRST_PRIORITY, &s_registrants[0]);
  test_spawn(registrant, SECOND_PRIORITY, &s_registrants[1]);
  test_spawn(registrant, SECOND_PRIORITY, &s_registrants[2]);
  test_join_expect(3);
  TEST_ASSERT_NOT_EQUAL(s_registrants[0].devid, s_registrants[1].devid);
  TEST_ASSERT_NOT_EQUAL(s_registrants[0].devid, s_registrants[2].devid);
  TEST_ASSERT_NOT_EQUAL(s_registrants[1].devid, s_registrants[2].devid);
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_INT(s_registrants[i].devid,
                          tk_def_dev((UB *)s_registrants[i].name, NULL, NULL));
  }
}

static registrant_t s_shared = {"hda", 0};

static void tasks_that_register_one_name_share_one_entry(void) {
  s_shared.devid = 0;
  test_spawn(registrant, FIRST_PRIORITY, &s_shared);
  test_spawn(registrant, SECOND_PRIORITY, &s_shared);
  test_join_expect(2);
  TEST_ASSERT_EQUAL_INT(s_shared.devid,
                        tk_def_dev((UB *)s_shared.name, NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((UB *)s_shared.name, NULL, NULL));
}

// ---- The event
// ---------------------------------------------------------------

static volatile INT s_events;
static volatile INT s_evttyp[4];
static volatile INT s_info[4];

static ER recording_event_function(INT evttyp, INT info) {
  if (s_events < 4) {
    s_evttyp[s_events] = evttyp;
    s_info[s_events] = info;
  }
  s_events = s_events + 1;
  return E_OK;
}

static void a_registration_and_a_delete_call_the_event_function(void) {
  s_events = 0;
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)recording_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  T_DDEV ddev = driver(0);
  const ID devid = tk_def_dev((UB *)"fla", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((UB *)"fla", NULL, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL_INT(2, s_events);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_REGIST, s_evttyp[0]);
  TEST_ASSERT_EQUAL_INT(devid, s_info[0]);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_DELETE, s_evttyp[1]);
  TEST_ASSERT_EQUAL_INT(devid, s_info[1]);
}

// ---- The order of the events
// ----------------------------------------------------

enum { LOG_SIZE = 8, A_BEGIN = 1, A_END = 2, B_EVENT = 3 };

static volatile INT s_log[LOG_SIZE];
static volatile UINT s_log_count;
static volatile ID s_gate; // The event of the first registration waits for it
static volatile BOOL s_second_returned;

static void log_event(INT code) {
  if (s_log_count < LOG_SIZE) {
    s_log[s_log_count] = code;
  }
  s_log_count = s_log_count + 1;
}

static ER blocking_event_function(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  if (s_log_count == 0) {
    log_event(A_BEGIN);
    tk_wai_sem(s_gate, 1, TMO_FEVR);
    log_event(A_END);
  } else {
    log_event(B_EVENT);
  }
  return E_OK;
}

static void first_registrant(void *arg) {
  (void)arg;
  T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", &ddev, NULL));
  test_checkpoint();
}

static volatile BOOL s_deleter_returned;

static void deleter_of_an_unknown_name(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_def_dev((UB *)"nox", NULL, NULL));
  s_deleter_returned = TRUE;
  test_checkpoint();
}

static void second_registrant(void *arg) {
  (void)arg;
  T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", &ddev, NULL));
  s_second_returned = TRUE;
  test_checkpoint();
}

// The events reach the subsystems in the order of the changes of the table: a
// task that changes the table while another one has changed it and not yet
// told the subsystems waits, also when tk_rel_wai() ends its wait.
static void the_events_arrive_in_the_order_of_the_changes(void) {
  s_log_count = 0;
  s_second_returned = FALSE;
  s_gate = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_gate);
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  test_spawn(first_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count); // The first event waits for the gate
  const ID second = test_spawn(second_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(
      s_second_returned || (test_task_state(second) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(second));
  TEST_ASSERT_FALSE(TEST_WAIT_UNTIL(s_second_returned, 3 * PAUSE_MS));
  // The wait cannot be disabled either: it ends only when the lock is free.
  TEST_ASSERT_GREATER_OR_EQUAL_INT(0, tk_dis_wai(second, TTW_SEM));
  TEST_ASSERT_FALSE(TEST_WAIT_UNTIL(s_second_returned, 3 * PAUSE_MS));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_log_count,
                                 "the second event came before the first");
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_UINT(3, s_log_count);
  TEST_ASSERT_EQUAL_INT(A_BEGIN, s_log[0]);
  TEST_ASSERT_EQUAL_INT(A_END, s_log[1]);
  TEST_ASSERT_EQUAL_INT(B_EVENT, s_log[2]);
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_gate));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", NULL, NULL));
}

// A task that ends in an event function never releases the lock. The kernel
// does it when the task ends: the task that waits for the lock goes on, and a
// later call does not wait.
static void
the_lock_of_a_task_that_ends_in_an_event_function_is_released(void) {
  s_log_count = 0;
  s_second_returned = FALSE;
  s_gate = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_gate);
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  const ID first = test_spawn(first_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count); // The first event waits for the gate
  const ID second = test_spawn(second_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(
      s_second_returned || (test_task_state(second) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_FALSE(s_second_returned);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(first));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(first)); // test_join() waits for it
  TEST_ASSERT_TRUE_MESSAGE(TEST_WAIT_UNTIL(s_second_returned, 1000),
                           "the waiter stayed asleep after the owner ended");
  test_join_expect(1); // Only the second task reaches its checkpoint
  T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, tk_def_dev((UB *)"rsc", &ddev, NULL),
                                   "a later call");
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_gate));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsc", NULL, NULL));
}

typedef struct {
  const char *name;
  volatile BOOL done;
} named_registrant_t;

static void named_registrant(void *arg) {
  named_registrant_t *r = arg;
  T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)r->name, &ddev, NULL));
  r->done = TRUE;
  test_checkpoint();
}

// A task that waited for the lock, woke up, ran and ended leaves nothing in the
// count of waiters. A count that stayed one too low makes a later release
// signal one waiter too few, and a task of a later contention sleeps for good
// although the lock is free. A hang ends the case with a message: the waiter is
// ended instead of being waited for.
static void a_waiter_that_ran_and_ended_does_not_starve_a_later_waiter(void) {
  static named_registrant_t first_owner = {"rsa", FALSE};
  static named_registrant_t first_waiter = {"rsb", FALSE};
  static named_registrant_t second_owner = {"rsc", FALSE};
  static named_registrant_t second_waiter = {"rsd", FALSE};
  first_owner.done = first_waiter.done = FALSE;
  second_owner.done = second_waiter.done = FALSE;
  s_log_count = 0;
  s_gate = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_gate);
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));

  test_spawn(named_registrant, SECOND_PRIORITY, &first_owner);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count); // Its event waits for the gate
  const ID waiter =
      test_spawn(named_registrant, SECOND_PRIORITY, &first_waiter);
  TEST_ASSERT_TRUE(
      TEST_WAIT_UNTIL((test_task_state(waiter) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  test_join_expect(2); // The waiter woke up, registered and ended
  TEST_ASSERT_TRUE(first_owner.done && first_waiter.done);

  s_log_count = 0;
  test_spawn(named_registrant, SECOND_PRIORITY, &second_owner);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count);
  const ID later =
      test_spawn(named_registrant, SECOND_PRIORITY, &second_waiter);
  TEST_ASSERT_TRUE(
      TEST_WAIT_UNTIL((test_task_state(later) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  const BOOL woke = TEST_WAIT_UNTIL(second_waiter.done, 1000);
  if (!woke) {
    tk_ter_tsk(later);
    tk_del_tsk(later); // test_join() waits for it
  }
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_gate));
  TEST_ASSERT_TRUE_MESSAGE(woke,
                           "a waiter of a later contention stayed asleep");
  test_join_expect(4); // Counts the first two as well
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsc", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsd", NULL, NULL));
}

static volatile BOOL s_raised;
static volatile BOOL s_handler_ran;
static volatile BOOL s_returned_from_def;

static ER raising_event_function(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  if (!s_raised) {
    s_raised = TRUE;
    TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(TSK_SELF, 2));
  }
  return E_OK;
}

static void ending_handler(INT texcd) {
  (void)texcd;
  s_handler_ran = TRUE;
  tk_ext_tsk();
}

static CONST T_DTEX s_dtex_ending = {.texatr = TA_HLNG,
                                     .texhdr = (FP)ending_handler};

static void registrant_with_ending_handler(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(TSK_SELF, &s_dtex_ending));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(TSK_SELF, 1U << 2));
  T_DDEV ddev = driver(0);
  tk_def_dev((UB *)"rsa", &ddev, NULL);
  s_returned_from_def = TRUE;
}

static _Alignas(16) UW s_registrant_stack[TEST_STACK_WORDS];

// A task exception that an event function raises for its own task starts a
// handler only when the call has told every subsystem and released the lock,
// so that a handler that ends the task cannot leave the registry locked.
static void
a_task_exception_raised_in_an_event_function_runs_after_the_call(void) {
  s_raised = FALSE;
  s_handler_ran = FALSE;
  s_returned_from_def = FALSE;
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)raising_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  const ID registrant =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)registrant_with_ending_handler,
                           .itskpri = SECOND_PRIORITY,
                           .stksz = sizeof(s_registrant_stack),
                           .bufptr = s_registrant_stack});
  TEST_ASSERT_GREATER_THAN(0, registrant);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(registrant, 0));
  TEST_ASSERT_TRUE(
      TEST_WAIT_UNTIL(test_task_state(registrant) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(registrant));
  TEST_ASSERT_TRUE(s_raised);
  TEST_ASSERT_TRUE_MESSAGE(s_handler_ran, "the handler did not run");
  TEST_ASSERT_FALSE_MESSAGE(s_returned_from_def,
                            "the call returned before the handler ran");
  T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", &ddev, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", NULL, NULL));
}

static volatile BOOL s_nested_started;
static volatile BOOL s_nested_done;

static void nested_waiting_handler(INT texcd) {
  (void)texcd;
  s_nested_started = TRUE;
  T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsc", &ddev, NULL));
  s_nested_done = TRUE;
  tk_slp_tsk(TMO_FEVR); // The case ends the task here
}

static CONST T_DTEX s_dtex_nested = {.texatr = TA_HLNG,
                                     .texhdr = (FP)nested_waiting_handler};

static void registrant_with_nested_waiting_handler(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(TSK_SELF, &s_dtex_nested));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(TSK_SELF, 1U << 2));
  T_DDEV ddev = driver(0);
  tk_def_dev((UB *)"rsb", &ddev, NULL);
}

// A task that ends in an event function releases the lock, and a task that is
// woken from the wait for it counts out only when it runs again. A task
// exception handler starts when the task is dispatched, so between the two, and
// its tk_def_dev() waits for the lock a second time. The task that ends then
// leaves its count in the number of waiters, which makes every later release
// signal the semaphore once too often. A spare token is harmless to the
// waiters, so a later contention shows it: the semaphore holds none when that
// contention is over.
static void a_task_that_ends_in_nested_waits_leaves_no_token_behind(void) {
  s_log_count = 0;
  s_nested_started = FALSE;
  s_nested_done = FALSE;
  s_second_returned = FALSE;
  s_gate = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_gate);
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));

  test_spawn(first_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count); // Its event waits for the gate
  const ID nested =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)registrant_with_nested_waiting_handler,
                           .itskpri = SECOND_PRIORITY,
                           .stksz = sizeof(s_registrant_stack),
                           .bufptr = s_registrant_stack});
  TEST_ASSERT_GREATER_THAN(0, nested);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(nested, 0));
  TEST_ASSERT_TRUE(
      TEST_WAIT_UNTIL((test_task_state(nested) & TTS_WAI) != 0, 1000));
  // The handler starts when the released task is dispatched, before its call
  // counts the first wait out.
  TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(nested, 2));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(nested));
  TEST_ASSERT_TRUE_MESSAGE(TEST_WAIT_UNTIL(s_nested_started, 1000),
                           "the handler did not start");
  TEST_ASSERT_TRUE(
      TEST_WAIT_UNTIL((test_task_state(nested) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_FALSE(s_nested_done);
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, tkmc_devlock.waiters,
                                "the waits did not nest");

  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  TEST_ASSERT_TRUE_MESSAGE(TEST_WAIT_UNTIL(s_nested_done, 1000),
                           "the nested wait stayed asleep");
  test_join_expect(1); // The first registrant has finished
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(nested));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(nested));

  // A later contention: the waiter takes a token that the release of the first
  // contention left for the wait that ended, and waits again.
  static named_registrant_t owner = {"rsd", FALSE};
  static named_registrant_t waiter = {"rse", FALSE};
  owner.done = waiter.done = FALSE;
  s_log_count = 0;
  test_spawn(named_registrant, SECOND_PRIORITY, &owner);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count);
  const ID later = test_spawn(named_registrant, SECOND_PRIORITY, &waiter);
  TEST_ASSERT_TRUE(
      TEST_WAIT_UNTIL((test_task_state(later) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  const BOOL woke = TEST_WAIT_UNTIL(waiter.done, 1000);
  if (!woke) {
    tk_ter_tsk(later);
    tk_del_tsk(later); // test_join() waits for it
  }
  T_RSEM rsem = {.semcnt = -1};
  const ER refer = tk_ref_sem(tkmc_devlock.semid, &rsem);
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_gate));
  TEST_ASSERT_TRUE_MESSAGE(woke,
                           "the waiter of a later contention stayed asleep");
  TEST_ASSERT_EQUAL(E_OK, refer);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, rsem.semcnt,
                                "a release signaled for a task that had ended");
  test_join_expect(3);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsc", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsd", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rse", NULL, NULL));
}

// A task that wakes up and is refused hands the lock on: the next waiter wakes
// up too, although the lock is free and no task will release it again.
static void a_waiter_that_is_refused_does_not_stop_the_next_waiter(void) {
  s_log_count = 0;
  s_second_returned = FALSE;
  s_deleter_returned = FALSE;
  s_gate = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_gate);
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  test_spawn(first_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count);
  const ID deleter =
      test_spawn(deleter_of_an_unknown_name, SECOND_PRIORITY, NULL);
  const ID second = test_spawn(second_registrant, SECOND_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL((test_task_state(deleter) & TTS_WAI) != 0 &&
                                       (test_task_state(second) & TTS_WAI) != 0,
                                   1000));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_gate, 1));
  TEST_ASSERT_TRUE_MESSAGE(TEST_WAIT_UNTIL(s_second_returned, 1000),
                           "a waiter stayed asleep while the lock was free");
  test_join_expect(3);
  TEST_ASSERT_TRUE(s_deleter_returned);
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_gate));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsb", NULL, NULL));
}

// ---- The initial information
// -------------------------------------------------

static void the_initial_information_is_the_same_from_both_calls(void) {
  T_DDEV ddev = driver(0);
  T_IDEV from_def = {.evtmbfid = -1};
  T_IDEV from_ref = {.evtmbfid = -2};
  const ID devid = tk_def_dev((UB *)"kba", &ddev, &from_def);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL(E_OK, tk_ref_idv(&from_ref));
  TEST_ASSERT_EQUAL_INT(from_def.evtmbfid, from_ref.evtmbfid);
  TEST_ASSERT_EQUAL_INT(0, from_ref.evtmbfid);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((UB *)"kba", NULL, NULL));
}

// ---- The information calls
// -----------------------------------------------------

static void the_information_calls_read_what_the_registration_wrote(void) {
  T_DDEV ddev = driver(3);
  const ID devid = tk_def_dev((UB *)"ifa", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, devid);
  UB devnm[L_DEVNM + 1];
  TEST_ASSERT_EQUAL_INT(devid, tk_get_dev(devid + 2, devnm));
  TEST_ASSERT_EQUAL_STRING("ifa1", (const char *)devnm);
  T_RDEV rdev;
  TEST_ASSERT_EQUAL_INT(devid + 2, tk_ref_dev((UB *)"ifa1", &rdev));
  TEST_ASSERT_EQUAL_UINT(TDK_DISK_RAM, rdev.devatr);
  TEST_ASSERT_EQUAL_INT(512, rdev.blksz);
  TEST_ASSERT_EQUAL_INT(3, rdev.nsub);
  TEST_ASSERT_EQUAL_INT(2, rdev.subno);
  T_LDEV list[CFN_MAX_REGDEV];
  const INT count = tk_lst_dev(list, 0, CFN_MAX_REGDEV);
  TEST_ASSERT_GREATER_THAN(0, count);
  BOOL listed = FALSE;
  for (INT i = 0; i < count && i < CFN_MAX_REGDEV; ++i) {
    listed = listed || (list[i].devnm[0] == 'i' && list[i].devnm[1] == 'f' &&
                        list[i].devnm[2] == 'a' && list[i].nsub == 3);
  }
  TEST_ASSERT_TRUE(listed);
  TEST_ASSERT_EQUAL_INT(E_ID, tk_oref_dev(1, NULL)); // Nothing is open
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((UB *)"ifa", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_dev(devid, devnm));
}

// ---- A handler
// ---------------------------------------------------------------

static volatile INT s_result;
static volatile UINT s_calls;

static void registering_handler(void *exinf) {
  (void)exinf;
  T_DDEV ddev = driver(0);
  s_result = tk_def_dev((UB *)"rsa", &ddev, NULL);
  s_calls = s_calls + 1;
}

static void a_handler_of_the_task_independent_portion_is_refused(void) {
  s_calls = 0;
  s_result = E_SYS;
  const ID almid = tk_cre_alm(
      &(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)registering_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL_INT(E_CTX, s_result);
  // Nothing was registered.
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((UB *)"rsa", NULL, NULL));
}

static const test_case_t s_cases[] = {
    CASE(tasks_that_register_different_devices_get_different_ids),
    CASE(tasks_that_register_one_name_share_one_entry),
    CASE(a_registration_and_a_delete_call_the_event_function),
    CASE(the_events_arrive_in_the_order_of_the_changes),
    CASE(a_waiter_that_is_refused_does_not_stop_the_next_waiter),
    CASE(a_waiter_that_ran_and_ended_does_not_starve_a_later_waiter),
    CASE(the_lock_of_a_task_that_ends_in_an_event_function_is_released),
    CASE(a_task_exception_raised_in_an_event_function_runs_after_the_call),
    CASE(a_task_that_ends_in_nested_waits_leaves_no_token_behind),
    CASE(the_initial_information_is_the_same_from_both_calls),
    CASE(the_information_calls_read_what_the_registration_wrote),
    CASE(a_handler_of_the_task_independent_portion_is_refused),
};

TEST_SUITE_MAIN("device", s_cases, 5000)
