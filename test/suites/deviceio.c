/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Device I/O between real tasks: a driver whose start and wait functions block
// on a semaphore, as a driver that waits for an interrupt does. What the PC
// tests (test_deviceio.c) cannot show is checked here: a task exception aborts
// an active driver function and its handler waits until the function returns,
// tk_cls_dev() waits for aborted calls to leave, tk_sus_dev() runs the suspend
// in the order of the specification with the board's off_pow(), and a handler
// of the task-independent portion is refused.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  CHILD_PRIORITY = 3,
  LATE_PRIORITY = 5,
  SSYID = 12,
  LOG_SIZE = 16,
  PAUSE_MS = 20,
  ABORTED_WAIT = 1000, // The abort of a wait, in the log of the driver
};
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "a child must preempt the case, to start at once");
_Static_assert(LATE_PRIORITY > TEST_CASE_PRIORITY,
               "a child must wait until the case blocks");

// ---- The driver
// ---------------------------------------------------------------

static volatile ID s_sem;          // Signalled by complete() and abortfn()
static volatile BOOL s_block_exec; // The start function waits like a wait does
static volatile BOOL s_abort_pending;
static volatile UINT s_abort_calls;
static volatile INT s_abort_nreq;
static volatile ID s_abort_tskid;
static T_DEVREQ *volatile s_abort_req;
static volatile BOOL s_abort_flag;
static volatile BOOL s_aborted_in_wait;
static volatile UINT s_abort_waits; // Waits that began with the abort flag set
static volatile UINT s_closes;
static volatile BOOL s_left_driver; // A task came out of a driver function
static volatile BOOL s_left_driver_at_close;
static volatile UINT s_left_count; // Tasks that came out of a polling wait
static volatile UINT s_polls;      // Rounds of the polling wait
static volatile UINT s_left_count_at_close;
static volatile BOOL s_exec_accepts_after_abort;
static volatile ID s_closer; // The task that closes, for the polling driver
static volatile BOOL s_child_returned;
static T_DEVREQ *volatile s_last_req;
static volatile ID s_hold; // Never signalled: a driver function that waits
                           // on it does not return
static volatile BOOL s_hold_open;  // The open function waits on s_hold
static volatile BOOL s_hold_close; // The close function waits on s_hold

static void complete(T_DEVREQ *req, SZ size) {
  req->asize = size;
  req->error = E_OK;
  req->exinf = (void *)1; // The packet's exinf is the driver's: 1 means done
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_sem, 1));
}

static ER qda_open(ID devid, UINT omode, void *exinf) {
  (void)devid;
  (void)omode;
  (void)exinf;
  if (s_hold_open) {
    tk_wai_sem(s_hold, 1, TMO_FEVR);
  }
  return E_OK;
}

static ER qda_close(ID devid, UINT option, void *exinf) {
  (void)devid;
  (void)option;
  (void)exinf;
  s_closes = s_closes + 1;
  s_left_driver_at_close = s_left_driver;
  s_left_count_at_close = s_left_count;
  if (s_hold_close) {
    tk_wai_sem(s_hold, 1, TMO_FEVR);
  }
  return E_OK;
}

static ER qda_exec(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  (void)tmout;
  (void)exinf;
  s_last_req = devreq;
  if (s_block_exec) {
    tk_wai_sem(s_sem, 1, TMO_FEVR);
    if (s_abort_pending) {
      s_abort_pending = FALSE;
      s_left_driver = TRUE;
      return s_exec_accepts_after_abort ? E_OK : E_ABORT;
    }
  }
  return E_OK;
}

static INT qda_wait(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf) {
  (void)exinf;
  if (devreq->abort) {
    s_abort_waits = s_abort_waits + 1;
    return E_ABORT;
  }
  for (;;) {
    INT index = 0;
    for (T_DEVREQ *d = devreq; d != NULL && index < nreq; d = d->next) {
      if (d->exinf != NULL) {
        return index;
      }
      ++index;
    }
    const ER ercd = tk_wai_sem(s_sem, 1, tmout);
    if (ercd == E_TMOUT) {
      return E_TMOUT;
    }
    if (s_abort_pending) {
      s_abort_pending = FALSE;
      for (T_DEVREQ *d = devreq; d != NULL; d = d->next) {
        s_aborted_in_wait |= d->abort;
      }
      s_left_driver = TRUE;
      return E_ABORT;
    }
  }
}

static ER qda_abort(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf) {
  (void)exinf;
  s_abort_calls = s_abort_calls + 1;
  s_abort_nreq = nreq;
  s_abort_tskid = tskid;
  s_abort_req = devreq;
  s_abort_flag = devreq->abort;
  s_abort_pending = TRUE;
  tk_sig_sem(s_sem, 1);
  return E_OK;
}

static INT qda_event(INT evttyp, void *evtinf, void *exinf);

static T_DDEV driver(UINT devatr) {
  return (T_DDEV){.exinf = NULL,
                  .drvatr = 0,
                  .devatr = devatr,
                  .nsub = 0,
                  .blksz = 512,
                  .openfn = (FP)qda_open,
                  .closefn = (FP)qda_close,
                  .execfn = (FP)qda_exec,
                  .waitfn = (FP)qda_wait,
                  .abortfn = (FP)qda_abort,
                  .eventfn = (FP)qda_event};
}

static void setup(void) {
  s_block_exec = FALSE;
  s_hold_open = FALSE;
  s_hold_close = FALSE;
  s_abort_pending = FALSE;
  s_abort_calls = 0;
  s_abort_nreq = 0;
  s_abort_tskid = 0;
  s_abort_req = NULL;
  s_abort_flag = FALSE;
  s_aborted_in_wait = FALSE;
  s_abort_waits = 0;
  s_closes = 0;
  s_child_returned = FALSE;
  s_left_driver = FALSE;
  s_left_driver_at_close = FALSE;
  s_left_count = 0;
  s_polls = 0;
  s_left_count_at_close = 0;
  s_exec_accepts_after_abort = FALSE;
  s_last_req = NULL;
  s_sem = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 8});
  TEST_ASSERT_GREATER_THAN(0, s_sem);
  T_DDEV ddev = driver(TDK_DISK_RAM);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", &ddev, NULL));
}

static void teardown(void) {
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", NULL, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_sem));
}

// ---- A task that waits in a driver function
// ----------------------------------

static volatile ID s_dd;
static volatile ID s_req;
static volatile ER s_child_result;
static volatile SZ s_child_asize;
static volatile ER s_child_ioer;
static volatile BOOL s_wait_any;
static char s_buffer[8];

static void waiter_for_one_request(void *arg) {
  (void)arg;
  SZ asize = 0;
  ER ioer = 0;
  s_child_result = tk_wai_dev(s_dd, s_req, &asize, &ioer, TMO_FEVR);
  s_child_asize = asize;
  s_child_ioer = ioer;
  s_child_returned = TRUE;
  test_checkpoint();
}

static void waiter_for_any_request(void *arg) {
  (void)arg;
  SZ asize = 0;
  ER ioer = 0;
  s_child_result = tk_wai_dev(s_dd, 0, &asize, &ioer, TMO_FEVR);
  s_child_asize = asize;
  s_child_ioer = ioer;
  s_child_returned = TRUE;
  test_checkpoint();
}

static void synchronous_reader(void *arg) {
  (void)arg;
  SZ asize = 0;
  s_child_result = tk_srea_dev(s_dd, 0, s_buffer, 8, &asize);
  s_child_asize = asize;
  s_child_returned = TRUE;
  test_checkpoint();
}

static void synchronous_writer(void *arg) {
  (void)arg;
  SZ asize = 0;
  s_child_result = tk_swri_dev(s_dd, 0, s_buffer, 8, &asize);
  s_child_asize = asize;
  s_child_returned = TRUE;
  test_checkpoint();
}

static void starter(void *arg) {
  (void)arg;
  s_child_result = tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_FEVR);
  s_child_returned = TRUE;
  test_checkpoint();
}

static void
a_task_blocked_in_the_wait_function_is_woken_by_the_completion(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  T_DEVREQ *const packet = s_last_req;
  test_spawn(waiter_for_one_request, CHILD_PRIORITY, NULL);
  TEST_ASSERT_FALSE_MESSAGE(s_child_returned,
                            "the wait returned before the completion");
  complete(packet, 5);
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(s_req, s_child_result);
  TEST_ASSERT_EQUAL_INT(5, s_child_asize);
  TEST_ASSERT_EQUAL_INT(E_OK, s_child_ioer);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  teardown();
}

static void the_synchronous_calls_return_when_the_completion_comes(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  static void (*const children[])(void *) = {synchronous_reader,
                                             synchronous_writer};
  for (UINT i = 0; i < 2; ++i) {
    s_child_returned = FALSE;
    s_child_result = E_SYS;
    s_last_req = NULL;
    test_spawn(children[i], CHILD_PRIORITY, NULL);
    TEST_ASSERT_FALSE_MESSAGE(s_child_returned,
                              "the call returned before the completion");
    TEST_ASSERT_NOT_NULL(s_last_req);
    complete(s_last_req, 7);
    test_join_expect(i + 1);
    TEST_ASSERT_EQUAL_INT(E_OK, s_child_result);
    TEST_ASSERT_EQUAL_INT(7, s_child_asize);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_abort_waits, "a request was left");
  teardown();
}

static void closing_aborts_a_task_that_waits_for_one_request(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  const ID child = test_spawn(waiter_for_one_request, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);
  TEST_ASSERT_EQUAL_INT(1, s_abort_nreq);
  TEST_ASSERT_EQUAL_INT(child, s_abort_tskid);
  TEST_ASSERT_EQUAL_UINT(1, s_closes);
  TEST_ASSERT_TRUE_MESSAGE(s_left_driver_at_close,
                           "the close function ran before the task left the "
                           "wait function");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_abort_waits,
                                 "the request that nobody got was not ended");
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(s_dd, s_req, &(SZ){0}, &(ER){0}, 0));
  teardown();
}

static void closing_aborts_a_task_that_waits_for_any_request(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR));
  TEST_ASSERT_GREATER_THAN(0, tk_wri_dev(s_dd, 1, s_buffer, 8, TMO_FEVR));
  const ID child = test_spawn(waiter_for_any_request, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_abort_calls,
                                 "one abort for the whole wait");
  TEST_ASSERT_EQUAL_INT(2, s_abort_nreq);
  TEST_ASSERT_FALSE(s_aborted_in_wait);
  TEST_ASSERT_EQUAL_INT(child, s_abort_tskid);
  TEST_ASSERT_TRUE(s_left_driver_at_close);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(2, s_abort_waits,
                                 "each request was ended at the close");
  teardown();
}

static void closing_aborts_a_task_that_is_in_the_start_function(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_block_exec = TRUE;
  const ID child = test_spawn(starter, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(1);
  s_block_exec = FALSE;
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);
  TEST_ASSERT_EQUAL_INT(1, s_abort_nreq);
  TEST_ASSERT_EQUAL_INT(child, s_abort_tskid);
  TEST_ASSERT_TRUE(s_left_driver_at_close);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_abort_waits,
                                 "a request that was refused was waited for");
  teardown();
}

static void a_close_ends_the_requests_that_nobody_waited_for(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_FEVR));
  }
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL_UINT(3, s_abort_waits);
  TEST_ASSERT_EQUAL_UINT(0, s_abort_calls);
  TEST_ASSERT_EQUAL_UINT(1, s_closes);
  teardown();
}

// ---- Closing with several tasks in driver functions
// ----------------------------------

static void redefine_driver(FP waitfn, FP abortfn) {
  T_DDEV ddev = driver(TDK_DISK_RAM);
  if (waitfn != NULL) {
    ddev.waitfn = waitfn;
  }
  if (abortfn != NULL) {
    ddev.abortfn = abortfn;
  }
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", &ddev, NULL));
}

// A wait that polls the packets: exinf 1 is a completion and exinf 2 an abort,
// each for its own packet, so that the tasks of one descriptor are woken one by
// one. The closing task, which waits for the requests that nobody got, is told
// to end at once by the abort flag.
static INT polling_wait(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf) {
  (void)exinf;
  (void)tmout;
  const BOOL closer = tk_get_tid() == s_closer;
  if (closer && devreq->abort) {
    s_abort_waits = s_abort_waits + 1;
    return E_ABORT;
  }
  for (;;) {
    INT index = 0;
    for (T_DEVREQ *d = devreq; d != NULL && index < nreq; d = d->next) {
      if (d->exinf == (void *)1 || d->exinf == (void *)2) {
        s_left_count = s_left_count + 1;
        return d->exinf == (void *)1 ? index : E_ABORT;
      }
      ++index;
    }
    s_polls = s_polls + 1;
    tk_wai_sem(s_sem, 1, 10);
  }
}

static T_DEVREQ *volatile s_second_packet;

// Completes the packet of the other task, waits until that task has left, and
// only then aborts the packet it was called for.
static ER completing_other_abort(ID tskid, T_DEVREQ *devreq, INT nreq,
                                 void *exinf) {
  (void)tskid;
  (void)nreq;
  (void)exinf;
  s_abort_calls = s_abort_calls + 1;
  s_second_packet->exinf = (void *)1;
  tk_dly_tsk(5 * PAUSE_MS);
  devreq->exinf = (void *)2;
  return E_OK;
}

static volatile ID s_reqs[2];
static volatile ER s_results[2];

static void waiter_of_slot(void *arg) {
  const UINT slot = (UINT)(UW)arg;
  SZ asize = 0;
  ER ioer = 0;
  s_results[slot] = tk_wai_dev(s_dd, s_reqs[slot], &asize, &ioer, TMO_FEVR);
  test_checkpoint();
}

static void
a_close_waits_for_a_task_that_was_not_aborted_and_left_during_the_abort(void) {
  setup();
  redefine_driver((FP)polling_wait, (FP)completing_other_abort);
  s_closer = tk_get_tid();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_reqs[0] = tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_reqs[0]);
  s_reqs[1] = tk_rea_dev(s_dd, 1, s_buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_reqs[1]);
  s_second_packet = s_last_req;
  test_spawn(waiter_of_slot, LATE_PRIORITY, (void *)0);
  test_spawn(waiter_of_slot, LATE_PRIORITY, (void *)1);
  // The wait of a task is a timed one, so that it wakes at the same tick as the
  // case: the case counts the rounds instead of looking at the state.
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_polls >= 4, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      2, s_left_count_at_close,
      "the close function ran while a task was in the wait function");
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_results[0]);
  TEST_ASSERT_EQUAL_INT(s_reqs[1], s_results[1]);
  teardown();
}

// ---- A close that is released
// ----------------------------------------------------

static void releaser(void *arg) {
  (void)arg;
  TEST_WAIT_UNTIL(test_task_state(s_closer) == TTS_WAI, 1000);
  tk_rel_wai(s_closer);
  tk_dly_tsk(PAUSE_MS);
  s_abort_pending = TRUE;
  tk_sig_sem(s_sem, 1);
  test_checkpoint();
}

static void aborter(void *arg) {
  (void)arg;
  TEST_WAIT_UNTIL(test_task_state(s_closer) == TTS_WAI, 1000);
  s_second_packet->exinf = (void *)2;
  test_checkpoint();
}

static void
close_of_a_driver_without_an_abort_function(void (*waiter)(void *)) {
  setup();
  T_DDEV ddev = driver(TDK_DISK_RAM);
  ddev.waitfn = (FP)polling_wait;
  ddev.abortfn = NULL;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", &ddev, NULL));
  s_closer = tk_get_tid();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  s_second_packet = s_last_req;
  test_spawn(waiter, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_polls >= 2, 1000));
  test_spawn(aborter, CHILD_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_UINT(1, s_left_count_at_close);
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  teardown();
}

static void a_close_without_an_abort_function_waits_for_a_wait_for_one(void) {
  close_of_a_driver_without_an_abort_function(waiter_for_one_request);
}

static void a_close_without_an_abort_function_waits_for_a_wait_for_any(void) {
  close_of_a_driver_without_an_abort_function(waiter_for_any_request);
}

static ER silent_abort(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf) {
  (void)tskid;
  (void)devreq;
  (void)nreq;
  (void)exinf;
  s_abort_calls = s_abort_calls + 1;
  return E_OK;
}

static void a_close_that_is_released_from_its_wait_goes_on_waiting(void) {
  setup();
  redefine_driver(NULL, (FP)silent_abort);
  s_closer = tk_get_tid();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  const ID child = test_spawn(waiter_for_one_request, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  test_spawn(releaser, CHILD_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(2);
  TEST_ASSERT_TRUE_MESSAGE(s_left_driver_at_close,
                           "the close function ran while a task was in the "
                           "wait function");
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  teardown();
}

static volatile UINT s_closes_at_handler;
static volatile BOOL s_handler_ran;
static volatile ER s_close_result;

static void closing_handler(INT texcd) {
  (void)texcd;
  s_closes_at_handler = s_closes;
  s_handler_ran = TRUE;
}

static CONST T_DTEX s_dtex_closing = {.texatr = TA_HLNG,
                                      .texhdr = (FP)closing_handler};

static void closing_child(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(TSK_SELF, &s_dtex_closing));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(TSK_SELF, 1U << 2));
  s_close_result = tk_cls_dev(s_dd, 0);
}

static _Alignas(16) UW s_closer_stack[TEST_STACK_WORDS];

// The close keeps the closing task in the quasi-task part until the descriptor
// is free, so that a handler that ends the task cannot leave it half closed.
static void a_code_raised_for_the_closing_task_runs_after_the_close(void) {
  setup();
  redefine_driver(NULL, (FP)silent_abort);
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  s_handler_ran = FALSE;
  s_closes_at_handler = 99;
  s_close_result = E_SYS;
  const ID waiter = test_spawn(waiter_for_one_request, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(waiter) == TTS_WAI, 1000));
  const ID closer =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)closing_child,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_closer_stack),
                           .bufptr = s_closer_stack});
  TEST_ASSERT_GREATER_THAN(0, closer);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(closer, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(closer) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(closer, 2));
  TEST_ASSERT_FALSE(s_handler_ran);
  s_abort_pending = TRUE;
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_sem, 1));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(closer) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(closer));
  test_join_expect(1);
  TEST_ASSERT_TRUE(s_handler_ran);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_closes_at_handler,
                                 "the handler ran before the close function");
  TEST_ASSERT_EQUAL_INT(E_OK, s_close_result);
  teardown();
}

static void tk_oref_dev_names_the_open_device_until_it_is_closed(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  T_RDEV rdev = {.devatr = 0xdead, .blksz = -7, .nsub = -7, .subno = -7};
  const ID devid = tk_ref_dev((UB *)"qda", NULL);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_INT(devid, tk_oref_dev(s_dd, &rdev));
  TEST_ASSERT_EQUAL_UINT(TDK_DISK_RAM, rdev.devatr);
  TEST_ASSERT_EQUAL_INT(512, rdev.blksz);
  TEST_ASSERT_EQUAL_INT(0, rdev.nsub);
  TEST_ASSERT_EQUAL_INT(0, rdev.subno);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_oref_dev(s_dd, &rdev));
  teardown();
}

// ---- A request that ends or is accepted while it is aborted
// ----------------------

static ER completing_abort(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf) {
  (void)tskid;
  (void)nreq;
  (void)exinf;
  s_abort_calls = s_abort_calls + 1;
  complete(devreq, 9);
  return E_OK;
}

static void
a_request_that_the_driver_completes_instead_of_aborting_is_kept(void) {
  setup();
  redefine_driver(NULL, (FP)completing_abort);
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  const ID child = test_spawn(waiter_for_one_request, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(s_req, s_child_result);
  TEST_ASSERT_EQUAL_INT(9, s_child_asize);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_abort_waits,
                                 "a request that had ended was waited for");
  TEST_ASSERT_EQUAL_UINT(1, s_closes);
  teardown();
}

static void
a_start_function_that_accepts_the_request_during_the_close_is_waited_for(void) {
  setup();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_block_exec = TRUE;
  s_exec_accepts_after_abort = TRUE;
  const ID child = test_spawn(starter, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  test_join_expect(1);
  s_block_exec = FALSE;
  TEST_ASSERT_GREATER_THAN(0, s_child_result);
  TEST_ASSERT_TRUE(s_left_driver_at_close);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      1, s_abort_waits, "the request that the driver accepted was not ended");
  teardown();
}

// ---- A code raised for a task in a driver function
// ---------------------------------

enum { LOG_WAIT_ENTER = 100, LOG_WAIT_EXIT = 101, LOG_HANDLER = 102 };

static volatile INT s_log[LOG_SIZE];
static volatile UINT s_log_count;

static void log_event(INT code) {
  if (s_log_count < LOG_SIZE) {
    s_log[s_log_count] = code;
  }
  s_log_count = s_log_count + 1;
}

static void log_handler(INT texcd) {
  (void)texcd;
  log_event(LOG_HANDLER);
}

static CONST T_DTEX s_dtex = {.texatr = TA_HLNG, .texhdr = (FP)log_handler};

static INT logging_wait(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf) {
  log_event(LOG_WAIT_ENTER);
  const INT result = qda_wait(devreq, nreq, tmout, exinf);
  log_event(LOG_WAIT_EXIT);
  return result;
}

static void handler_child(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(TSK_SELF, &s_dtex));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(TSK_SELF, 1U << 2));
  SZ asize = 0;
  ER ioer = 0;
  s_child_result =
      tk_wai_dev(s_dd, s_wait_any ? 0 : s_req, &asize, &ioer, TMO_FEVR);
  log_event(s_child_result);
  s_child_returned = TRUE;
}

static _Alignas(16) UW s_stack[TEST_STACK_WORDS];

static void
a_code_raised_in_the_wait_function_runs_after_the_function_returns(void) {
  setup();
  T_DDEV ddev = driver(TDK_DISK_RAM);
  ddev.waitfn = (FP)logging_wait;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", &ddev, NULL));
  s_log_count = 0;
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  T_DEVREQ *const packet = s_last_req;
  const ID other_req = tk_rea_dev(s_dd, 1, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, other_req);
  s_wait_any = TRUE;
  const ID child =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)handler_child,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, child);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(child, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(child, 2));
  // The abort wakes the wait, and the handler starts only after it returns.
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(child));
  s_wait_any = FALSE;
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);
  TEST_ASSERT_EQUAL_INT(2, s_abort_nreq);
  TEST_ASSERT_FALSE(s_aborted_in_wait);
  TEST_ASSERT_EQUAL_INT(child, s_abort_tskid);
  TEST_ASSERT_EQUAL_PTR(packet, s_abort_req);
  TEST_ASSERT_FALSE(s_abort_flag);
  TEST_ASSERT_EQUAL_UINT(4, s_log_count);
  TEST_ASSERT_EQUAL(LOG_WAIT_ENTER, s_log[0]);
  TEST_ASSERT_EQUAL(LOG_WAIT_EXIT, s_log[1]);
  TEST_ASSERT_EQUAL(LOG_HANDLER, s_log[2]);
  TEST_ASSERT_EQUAL(E_ABORT, s_log[3]);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL_UINT(2, s_abort_waits);
  teardown();
}

static void ending_handler(INT texcd) {
  (void)texcd;
  tk_ext_tsk();
}

static CONST T_DTEX s_dtex_ending = {.texatr = TA_HLNG,
                                     .texhdr = (FP)ending_handler};

static volatile BOOL s_ending_in_start; // The child is in the start function

static void ending_child(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(TSK_SELF, &s_dtex_ending));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(TSK_SELF, 1U << 2));
  if (s_ending_in_start) {
    tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_FEVR);
    return;
  }
  SZ asize = 0;
  ER ioer = 0;
  tk_wai_dev(s_dd, s_req, &asize, &ioer, TMO_FEVR);
}

static ER completing_abort(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf);

static void
a_handler_that_ends_the_task_after_a_wait_leaves_nothing_behind(void) {
  setup();
  redefine_driver(NULL, (FP)completing_abort);
  s_ending_in_start = FALSE;
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  const ID child =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)ending_child,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, child);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(child, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(child, 2));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(child));
  // Nothing of the finished wait is left: the request is gone, and the close
  // has no task to wait for.
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(s_dd, s_req, &(SZ){0}, &(ER){0}, 0));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);
  teardown();
}

static void
a_handler_that_ends_the_task_after_a_start_leaves_nothing_behind(void) {
  setup();
  s_ending_in_start = TRUE;
  s_block_exec = TRUE;
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  const ID child =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)ending_child,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, child);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(child, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(child, 2));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(child));
  s_block_exec = FALSE;
  s_ending_in_start = FALSE;
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);
  TEST_ASSERT_EQUAL_INT(child, s_abort_tskid);
  TEST_ASSERT_TRUE(s_abort_flag);
  // The start function refused the aborted request, so the close has nothing
  // to wait for.
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL_UINT(0, s_abort_waits);
  teardown();
}

// ---- A close that began while another task was aborting
// -----------------------------------

// The abort function of the task that raises the task exception never returns,
// as when the driver waits for the hardware there: the task is ended instead.
// The calls of the target that it had marked are then not aborted, and the
// close that skipped them must abort them itself.
static volatile ID s_raiser;
static volatile ID s_target;
static volatile ER s_close_result_of_closer;

static ER raiser_blocks_in_the_abort(ID tskid, T_DEVREQ *devreq, INT nreq,
                                     void *exinf) {
  if (tk_get_tid() != s_raiser) {
    return qda_abort(tskid, devreq, nreq, exinf);
  }
  s_abort_calls = s_abort_calls + 1;
  tk_wai_sem(s_hold, 1, TMO_FEVR);
  return E_OK;
}

static void raiser_of_the_target(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  tk_ras_tex(s_target, 2);
}

static void closer_of_the_descriptor(void *arg) {
  (void)arg;
  s_close_result_of_closer = tk_cls_dev(s_dd, 0);
  test_checkpoint();
}

static _Alignas(16) UW s_raiser_stack[TEST_STACK_WORDS];

static void
a_close_aborts_the_target_when_the_raiser_ends_in_the_abort(BOOL wait_any) {
  setup();
  redefine_driver(NULL, (FP)raiser_blocks_in_the_abort);
  s_hold = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_hold);
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 8, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  TEST_ASSERT_GREATER_THAN(0, tk_wri_dev(s_dd, 1, s_buffer, 8, TMO_FEVR));
  s_wait_any = wait_any;
  s_log_count = 0;
  s_close_result_of_closer = E_SYS;
  s_target = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                  .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                                  .task = (FP)handler_child,
                                  .itskpri = LATE_PRIORITY,
                                  .stksz = sizeof(s_stack),
                                  .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, s_target);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(s_target, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(s_target) == TTS_WAI, 1000));
  s_raiser = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                  .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                                  .task = (FP)raiser_of_the_target,
                                  .itskpri = CHILD_PRIORITY,
                                  .stksz = sizeof(s_raiser_stack),
                                  .bufptr = s_raiser_stack});
  TEST_ASSERT_GREATER_THAN(0, s_raiser);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(s_raiser, 0));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(s_raiser));
  TEST_ASSERT_EQUAL_UINT(1, s_abort_calls);

  const ID closer = test_spawn(closer_of_the_descriptor, CHILD_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(closer));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_abort_calls,
                                 "the close aborted what the raiser had");
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(s_raiser));
  TEST_ASSERT_TRUE_MESSAGE(
      TEST_WAIT_UNTIL(s_close_result_of_closer != E_SYS, 1000),
      "the close waits for a call that nobody aborts");
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_OK, s_close_result_of_closer);
  TEST_ASSERT_EQUAL_UINT(2, s_abort_calls);
  TEST_ASSERT_EQUAL_INT(s_target, s_abort_tskid);
  TEST_ASSERT_EQUAL_INT(wait_any ? 2 : 1, s_abort_nreq);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(s_target) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(s_target));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(s_raiser));
  s_wait_any = FALSE;
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_hold));
  teardown();
}

static void
a_close_aborts_a_task_in_a_wait_for_one_when_the_raiser_ends_in_the_abort(
    void) {
  a_close_aborts_the_target_when_the_raiser_ends_in_the_abort(FALSE);
}

static void
a_close_aborts_a_task_in_a_wait_for_any_when_the_raiser_ends_in_the_abort(
    void) {
  a_close_aborts_the_target_when_the_raiser_ends_in_the_abort(TRUE);
}

// ---- tk_sus_dev()
// -------------------------------------------------------------

static volatile UINT s_off_pow_calls;
static volatile BOOL s_off_pow_saw_interrupts_off;

// Returns at once, as a suspend does when its resume cause is already there.
void off_pow(void) {
  s_off_pow_calls = s_off_pow_calls + 1;
  s_off_pow_saw_interrupts_off = !test_irq_enabled();
  log_event(300);
}

static volatile BOOL s_event_interrupts_on;

static INT qda_event(INT evttyp, void *evtinf, void *exinf) {
  (void)evtinf;
  (void)exinf;
  s_event_interrupts_on = test_irq_enabled();
  log_event(100 + evttyp);
  return 0;
}

static INT serial_event(INT evttyp, void *evtinf, void *exinf) {
  (void)evtinf;
  (void)exinf;
  log_event(200 + evttyp);
  return 0;
}

static ER ssy_event(INT evttyp, INT info) {
  (void)info;
  log_event(400 + evttyp);
  return E_OK;
}

static void a_suspend_runs_the_events_and_off_pow_in_the_specified_order(void) {
  setup();
  T_DDEV serial = driver(TDK_UNDEF);
  serial.eventfn = (FP)serial_event;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", &serial, NULL));
  T_DSSY dssy = {.ssyatr = 0, .ssypri = 1, .eventfn = (FP)ssy_event};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  s_log_count = 0;
  s_off_pow_calls = 0;
  s_event_interrupts_on = FALSE;
  TEST_ASSERT_EQUAL_INT(0, tk_sus_dev(TD_SUSPEND));
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL_UINT(1, s_off_pow_calls);
  TEST_ASSERT_TRUE(s_off_pow_saw_interrupts_off);
  TEST_ASSERT_TRUE_MESSAGE(s_event_interrupts_on,
                           "an event function ran with interrupts off");
  static const INT expected[] = {
      400 + TSEVT_SUSPEND_BEGIN,
      200 + TDV_SUSPEND,
      100 + TDV_SUSPEND,
      400 + TSEVT_SUSPEND_DONE,
      300,
      400 + TSEVT_RESUME_BEGIN,
      100 + TDV_RESUME,
      200 + TDV_RESUME,
      400 + TSEVT_RESUME_DONE,
  };
  TEST_ASSERT_EQUAL_UINT(sizeof expected / sizeof expected[0], s_log_count);
  TEST_ASSERT_EQUAL_INT_ARRAY(expected, s_log, 9);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"rsa", NULL, NULL));
  teardown();
}

// ---- Exclusive open between tasks
// ---------------------------------------------------

static volatile ID s_child_dd;

static void opener(void *arg) {
  (void)arg;
  s_child_result = tk_opn_dev((UB *)"qda", TD_READ);
  s_child_dd = s_child_result;
  test_checkpoint();
}

static void
an_exclusive_open_is_busy_for_another_task_until_it_is_closed(void) {
  setup();
  const ID dd = tk_opn_dev((UB *)"qda", TD_UPDATE | TD_EXCL);
  TEST_ASSERT_GREATER_THAN(0, dd);
  test_spawn(opener, CHILD_PRIORITY, NULL);
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_BUSY, s_child_result);
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_def_dev((UB *)"qda", NULL, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(dd, 0));
  test_spawn(opener, CHILD_PRIORITY, NULL);
  test_join_expect(2); // The checkpoints of the case: one for each child
  TEST_ASSERT_GREATER_THAN(0, s_child_dd);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_child_dd, 0));
  teardown();
}

// ---- A task that ends inside the open or close function
// -----------------------------------

// How many semaphores the kernel can still create: a descriptor that is not
// freed keeps its own.
static UINT creatable_semaphores(void) {
  ID ids[CFN_MAX_SEMID];
  UINT n = 0;
  for (; n < CFN_MAX_SEMID; ++n) {
    ids[n] = tk_cre_sem(&(T_CSEM){
        .exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
    if (ids[n] < 0) {
      break;
    }
  }
  for (UINT i = 0; i < n; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_sem(ids[i]));
  }
  return n;
}

static void stuck_caller(INT stacd, void *exinf) {
  (void)exinf;
  if (stacd != 0) {
    tk_opn_dev((UB *)"qda", TD_UPDATE);
  } else {
    tk_cls_dev(s_dd, 0);
  }
}

// The task cannot return from the driver function, and the application cannot
// close what the call left: the kernel frees it when the task ends.
static void ends_in_a_driver_function(BOOL in_open) {
  setup();
  s_hold = tk_cre_sem(
      &(T_CSEM){.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_hold);
  const UINT semaphores = creatable_semaphores();
  if (in_open) {
    s_hold_open = TRUE;
  } else {
    s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
    TEST_ASSERT_GREATER_THAN(0, s_dd);
    s_hold_close = TRUE;
  }
  const ID child =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)stuck_caller,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, child);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(child, in_open ? 1 : 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(child));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(child));
  s_hold_open = FALSE;
  s_hold_close = FALSE;
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores, creatable_semaphores(),
                                 "the semaphore of the descriptor was kept");
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_hold));

  // The unit is not busy any more, and the application cannot close the
  // descriptor that the task left.
  TEST_ASSERT_EQUAL_INT(E_ID, in_open ? tk_cls_dev(1, 0) : tk_cls_dev(s_dd, 0));
  const ID dd = tk_opn_dev((UB *)"qda", TD_UPDATE | TD_EXCL);
  TEST_ASSERT_GREATER_THAN(0, dd);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(dd, 0));
  teardown(); // The device can be deleted: no descriptor is left.
}

static void a_task_that_ends_in_the_open_function_leaves_nothing_behind(void) {
  ends_in_a_driver_function(TRUE);
}

static void a_task_that_ends_in_the_close_function_leaves_nothing_behind(void) {
  ends_in_a_driver_function(FALSE);
}

// The closer ends in the abort wait while another task is in the start
// function; the driver has no abort function, so only that task's return lets
// the close go on. The return frees what the closer left.
static void
a_close_whose_task_ended_is_freed_when_the_last_driver_call_returns(void) {
  setup();
  T_DDEV ddev = driver(TDK_DISK_RAM);
  ddev.abortfn = NULL;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", &ddev, NULL));
  const UINT semaphores = creatable_semaphores();
  s_dd = tk_opn_dev((UB *)"qda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_block_exec = TRUE;
  s_child_result = E_SYS;
  const ID child = test_spawn(starter, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  const ID closer =
      tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)stuck_caller,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, closer);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(closer, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(closer) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(closer));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(closer));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores - 1, creatable_semaphores(),
                                 "freed under a task in a driver function");

  s_abort_pending = TRUE; // The start function refuses the request
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_sem, 1));
  test_join_expect(1);
  s_block_exec = FALSE;
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores, creatable_semaphores(),
                                 "the semaphore of the descriptor was kept");
  TEST_ASSERT_EQUAL_INT(E_ID, tk_cls_dev(s_dd, 0));
  const ID dd = tk_opn_dev((UB *)"qda", TD_UPDATE | TD_EXCL);
  TEST_ASSERT_GREATER_THAN(0, dd);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(dd, 0));
  teardown(); // The device can be deleted: no descriptor is left.
}

// ---- A handler
// ---------------------------------------------------------------

static volatile ER s_handler_results[5];
static volatile UINT s_calls;

static void calling_handler(void *exinf) {
  (void)exinf;
  s_handler_results[0] = tk_opn_dev((UB *)"qda", TD_READ);
  s_handler_results[1] = tk_cls_dev(1, 0);
  s_handler_results[2] = tk_sus_dev(TD_CHECK);
  s_handler_results[3] = tk_evt_dev(1 << 8, 0, NULL);
  s_handler_results[4] = tk_rea_dev(1, 0, s_buffer, 1, TMO_POL);
  s_calls = s_calls + 1;
}

static void a_handler_of_the_task_independent_portion_is_refused(void) {
  setup();
  s_calls = 0;
  for (UINT i = 0; i < 5; ++i) {
    s_handler_results[i] = E_SYS;
  }
  const ID almid =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)calling_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  for (UINT i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL_INT(E_CTX, s_handler_results[i]);
  }
  teardown();
}

// ---- A driver with TDA_DEV_D and TDA_TMO_U
// ------------------------------------------------

// The 64-bit start number and the 64-bit limit cross the target's calling
// convention (two registers each on RV32) and the packet has the 64-bit layout
// (an 8-byte aligned start_d), which the PC tests, built for a 64-bit host,
// cannot show.
static volatile D s_large_start;
static volatile TMO_U s_large_exec_limit;
static volatile TMO_U s_large_wait_limit;
static volatile BOOL s_large_wait_abort;
static volatile BOOL s_large_abort_pending;
static volatile D s_large_abort_start;
static volatile INT s_large_abort_nreq;
static volatile ID s_large_abort_tskid;

// A start number that the driver does not complete, above 32 bits so that a
// start_d cut to a W would complete it.
#define NEVER_DONE 0x100000001LL

static ER large_exec(T_DEVREQ_D *devreq, TMO_U tmout_u, void *exinf) {
  (void)exinf;
  s_large_start = devreq->start_d;
  s_large_exec_limit = tmout_u;
  if (devreq->start_d != NEVER_DONE) {
    devreq->asize = devreq->size;
    devreq->error = E_OK;
    devreq->exinf = (void *)1;
  }
  return E_OK;
}

static INT large_wait(T_DEVREQ_D *devreq, INT nreq, TMO_U tmout_u,
                      void *exinf) {
  (void)nreq;
  (void)exinf;
  s_large_wait_limit = tmout_u;
  s_large_wait_abort = devreq->abort;
  if (devreq->abort) {
    return E_ABORT;
  }
  if (devreq->exinf != NULL) {
    return 0;
  }
  if (tmout_u == TMO_POL) {
    return E_TMOUT;
  }
  tk_wai_sem_u(s_sem, 1, tmout_u); // The abort function wakes it
  return s_large_abort_pending ? E_ABORT : E_TMOUT;
}

static ER large_abort(ID tskid, T_DEVREQ_D *devreq, INT nreq, void *exinf) {
  (void)exinf;
  s_large_abort_start = devreq->start_d;
  s_large_abort_nreq = nreq;
  s_large_abort_tskid = tskid;
  s_large_abort_pending = TRUE;
  tk_sig_sem(s_sem, 1);
  return E_OK;
}

static void large_waiter(void *arg) {
  (void)arg;
  SZ asize = 0;
  ER ioer = 0;
  s_child_result = tk_wai_dev_u(s_dd, s_req, &asize, &ioer, 123456789012LL);
  s_child_returned = TRUE;
  test_checkpoint();
}

static ID open_large_device(void) {
  setup();
  T_DDEV ddev = driver(TDK_DISK_RAM);
  ddev.drvatr = TDA_DEV_D | TDA_TMO_U;
  ddev.openfn = NULL;
  ddev.closefn = NULL;
  ddev.execfn = (FP)large_exec;
  ddev.waitfn = (FP)large_wait;
  ddev.abortfn = (FP)large_abort;
  ddev.eventfn = NULL;
  s_large_abort_pending = FALSE;
  s_large_abort_start = 0;
  s_large_abort_nreq = 0;
  s_large_abort_tskid = 0;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qdl", &ddev, NULL));
  const ID dd = tk_opn_dev((UB *)"qdl", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, dd);

  return dd;
}

static void a_task_exception_aborts_a_wait_on_a_64_bit_request(void) {
  s_dd = open_large_device();
  s_req = tk_rea_dev_du(s_dd, NEVER_DONE, s_buffer, 2, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  s_log_count = 0;
  const ID child =
      tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)handler_child,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, child);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(child, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_ras_tex(child, 2));
  // A close can also abort the wait. Record the outcome first.
  const BOOL aborted = s_large_abort_pending;
  const D start = s_large_abort_start;
  const ID target = s_large_abort_tskid;
  const INT count = s_large_abort_nreq;
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_DMT, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(child));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qdl", NULL, NULL));
  teardown();
  TEST_ASSERT_TRUE_MESSAGE(aborted, "the exception did not call abortfn");
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL_INT(1, count);
  TEST_ASSERT_EQUAL_INT(child, target);
  TEST_ASSERT_TRUE_MESSAGE(start == NEVER_DONE,
                           "the abort lost the 64-bit start number");
}

static void
the_64_bit_and_microsecond_calls_reach_a_driver_with_both_attributes(void) {
  const ID dd = open_large_device();
  SZ asize = 0;
  s_large_start = 0;
  s_large_exec_limit = 0;
  s_large_wait_limit = 0;
  TEST_ASSERT_EQUAL(E_OK,
                    tk_srea_dev_d(dd, 0x123456789LL, s_buffer, 8, &asize));
  TEST_ASSERT_TRUE_MESSAGE(s_large_start == 0x123456789LL, "start_d of a read");
  TEST_ASSERT_EQUAL_INT(8, asize);
  TEST_ASSERT_TRUE_MESSAGE(s_large_exec_limit == TMO_FEVR,
                           "the limit of the start function");
  TEST_ASSERT_TRUE_MESSAGE(s_large_wait_limit == TMO_FEVR,
                           "the limit of the wait function");
  asize = 0;
  TEST_ASSERT_EQUAL(E_OK,
                    tk_swri_dev_d(dd, -0x123456789LL, s_buffer, 4, &asize));
  TEST_ASSERT_TRUE_MESSAGE(s_large_start == -0x123456789LL,
                           "start_d of a write");
  TEST_ASSERT_EQUAL_INT(4, asize);

  // A request that is started and waited for in two calls.
  ER ioer = 0;
  asize = 0;
  const ID wreq = tk_wri_dev_du(dd, 0x7fffffffffLL, s_buffer, 2, 1500000);
  TEST_ASSERT_GREATER_THAN(0, wreq);
  TEST_ASSERT_TRUE_MESSAGE(s_large_start == 0x7fffffffffLL, "start_d, started");
  TEST_ASSERT_TRUE_MESSAGE(s_large_exec_limit == 1500000, "limit, started");
  TEST_ASSERT_EQUAL_INT(wreq, tk_wai_dev_u(dd, wreq, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(2, asize);
  TEST_ASSERT_EQUAL_INT(E_OK, ioer);

  // A limit above 32 bits reaches the start and the wait function whole.
  s_dd = dd;
  s_req = tk_rea_dev_du(dd, NEVER_DONE, s_buffer, 2, 7000000000LL);
  TEST_ASSERT_GREATER_THAN(0, s_req);
  TEST_ASSERT_TRUE_MESSAGE(s_large_exec_limit == 7000000000LL,
                           "a limit above 32 bits at start");
  TEST_ASSERT_EQUAL_INT(E_TMOUT,
                        tk_wai_dev_u(dd, s_req, &asize, &ioer, TMO_POL));
  const ID child = test_spawn(large_waiter, LATE_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(child) == TTS_WAI, 1000));
  TEST_ASSERT_TRUE_MESSAGE(s_large_wait_limit == 123456789012LL,
                           "a limit above 32 bits at wait");

  // The close aborts the task in the wait function, through the abort function
  // of the driver and its 64-bit packet, and ends the request with the abort
  // flag.
  s_large_wait_abort = FALSE;
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(dd, 0));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_ABORT, s_child_result);
  TEST_ASSERT_EQUAL_INT(1, s_large_abort_nreq);
  TEST_ASSERT_EQUAL_INT(child, s_large_abort_tskid);
  TEST_ASSERT_TRUE_MESSAGE(s_large_abort_start == NEVER_DONE,
                           "start_d in the packet of the abort function");
  TEST_ASSERT_TRUE(s_large_wait_abort);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qdl", NULL, NULL));
  teardown();
}

static const test_case_t s_cases[] = {
    CASE(a_task_blocked_in_the_wait_function_is_woken_by_the_completion),
    CASE(the_synchronous_calls_return_when_the_completion_comes),
    CASE(closing_aborts_a_task_that_waits_for_one_request),
    CASE(closing_aborts_a_task_that_waits_for_any_request),
    CASE(closing_aborts_a_task_that_is_in_the_start_function),
    CASE(a_close_ends_the_requests_that_nobody_waited_for),
    CASE(
        a_close_waits_for_a_task_that_was_not_aborted_and_left_during_the_abort),
    CASE(a_close_that_is_released_from_its_wait_goes_on_waiting),
    CASE(a_close_without_an_abort_function_waits_for_a_wait_for_one),
    CASE(a_close_without_an_abort_function_waits_for_a_wait_for_any),
    CASE(a_code_raised_for_the_closing_task_runs_after_the_close),
    CASE(tk_oref_dev_names_the_open_device_until_it_is_closed),
    CASE(the_64_bit_and_microsecond_calls_reach_a_driver_with_both_attributes),
    CASE(a_task_exception_aborts_a_wait_on_a_64_bit_request),
    CASE(a_request_that_the_driver_completes_instead_of_aborting_is_kept),
    CASE(
        a_start_function_that_accepts_the_request_during_the_close_is_waited_for),
    CASE(a_code_raised_in_the_wait_function_runs_after_the_function_returns),
    CASE(a_handler_that_ends_the_task_after_a_wait_leaves_nothing_behind),
    CASE(a_handler_that_ends_the_task_after_a_start_leaves_nothing_behind),
    CASE(
        a_close_aborts_a_task_in_a_wait_for_one_when_the_raiser_ends_in_the_abort),
    CASE(
        a_close_aborts_a_task_in_a_wait_for_any_when_the_raiser_ends_in_the_abort),
    CASE(a_task_that_ends_in_the_open_function_leaves_nothing_behind),
    CASE(a_task_that_ends_in_the_close_function_leaves_nothing_behind),
    CASE(a_close_whose_task_ended_is_freed_when_the_last_driver_call_returns),
    CASE(a_suspend_runs_the_events_and_off_pow_in_the_specified_order),
    CASE(an_exclusive_open_is_busy_for_another_task_until_it_is_closed),
    CASE(a_handler_of_the_task_independent_portion_is_refused),
};

TEST_SUITE_MAIN("deviceio", s_cases, 5000)
