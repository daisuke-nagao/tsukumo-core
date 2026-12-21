/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The trace hooks of the debugger: td_hok_int() sets the routines that run
// before and after a TA_HLNG interrupt handler, td_hok_dsp() those that run
// when a task stops and another starts, and td_hok_svc() those around
// a system call. schedule(), which calls the dispatch
// hook, is replaced in the PC tests, so they call the hook as schedule() does,
// with the tasks it switches between; the QEMU suite timer_switch tests the
// call from schedule().

#include <limits.h>
#include <stdarg.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "task.h"

enum { TRACE_SIZE = 8, SRC_A = HOST_OUTER_SOURCE, SRC_B = HOST_INNER_SOURCE };
enum { ENTER = 1, HANDLER = 2, LEAVE = 3 };

typedef struct {
  UINT what;
  UINT intno;
} step_t;

static step_t s_trace[TRACE_SIZE];
static UINT s_steps;

static void record(UINT what, UINT intno) {
  if (s_steps < TRACE_SIZE) {
    s_trace[s_steps++] = (step_t){what, intno};
  }
}

static void hook_enter(UINT intno) { record(ENTER, intno); }
static void hook_leave(UINT intno) { record(LEAVE, intno); }
static void handler(UINT intno) { record(HANDLER, intno); }

static void other_enter(UINT intno) { record(ENTER + 10, intno); }

static void start_with(UINT src) {
  s_steps = 0;
  TEST_ASSERT_EQUAL_INT(
      E_OK,
      tk_def_int(src, &(T_DINT){.intatr = TA_HLNG, .inthdr = (FP)handler}));
  EnableInt(src, 1);
}

static void interrupt(UINT src) {
  host_plic_raise(src);
  host_external_interrupt();
}

static void expect_steps(UINT count, const step_t *want, const char *what) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(count, s_steps, what);
  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE(want[i].what, s_trace[i].what, what);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(want[i].intno, s_trace[i].intno, what);
  }
}

// The enter routine runs before the handler and the leave routine after it,
// each with the interrupt number the handler gets.
static void test_the_hook_runs_before_and_after_a_handler(void) {
  start_with(SRC_A);
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  interrupt(SRC_A);
  expect_steps(3, (step_t[]){{ENTER, SRC_A}, {HANDLER, SRC_A}, {LEAVE, SRC_A}},
               "one interrupt");
  host_check_kernel_state();
}

// One pair of routines serves every source, as the specification says: it
// cannot be set for one.
static void test_one_hook_serves_every_source(void) {
  start_with(SRC_A);
  TEST_ASSERT_EQUAL_INT(
      E_OK,
      tk_def_int(SRC_B, &(T_DINT){.intatr = TA_HLNG, .inthdr = (FP)handler}));
  EnableInt(SRC_B, 1);
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  interrupt(SRC_B);
  interrupt(SRC_A);
  expect_steps(6,
               (step_t[]){{ENTER, SRC_B},
                          {HANDLER, SRC_B},
                          {LEAVE, SRC_B},
                          {ENTER, SRC_A},
                          {HANDLER, SRC_A},
                          {LEAVE, SRC_A}},
               "two sources");
}

// A NULL pointer clears the hook; a new pair replaces the old one.
static void test_a_hook_is_cleared_by_null_and_replaced_by_a_new_pair(void) {
  start_with(SRC_A);
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)other_enter,
                                                    .leave = (FP)hook_leave}));
  interrupt(SRC_A);
  expect_steps(
      3, (step_t[]){{ENTER + 10, SRC_A}, {HANDLER, SRC_A}, {LEAVE, SRC_A}},
      "the second pair");

  s_steps = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(NULL));
  interrupt(SRC_A);
  expect_steps(1, (step_t[]){{HANDLER, SRC_A}}, "after the clear");
}

// A routine of the pair that is NULL is not called, and the other one is.
static void test_a_null_routine_of_the_pair_is_not_called(void) {
  start_with(SRC_A);
  TEST_ASSERT_EQUAL_INT(
      E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter, .leave = NULL}));
  interrupt(SRC_A);
  expect_steps(2, (step_t[]){{ENTER, SRC_A}, {HANDLER, SRC_A}}, "enter only");

  s_steps = 0;
  TEST_ASSERT_EQUAL_INT(
      E_OK, td_hok_int(&(TD_HINT){.enter = NULL, .leave = (FP)hook_leave}));
  interrupt(SRC_A);
  expect_steps(2, (step_t[]){{HANDLER, SRC_A}, {LEAVE, SRC_A}}, "leave only");
}

// The hook does not change what the handler sees or the order of the
// completion: the hooked and the plain handler leave the PLIC alike.
static void test_a_hooked_interrupt_ends_as_a_plain_one_does(void) {
  start_with(SRC_A);
  interrupt(SRC_A);
  const UD plain = host_last_write(host_plic_claim_port());
  const UW threshold = host_plic_threshold();

  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  interrupt(SRC_A);
  TEST_ASSERT_EQUAL_UINT(plain, host_last_write(host_plic_claim_port()));
  TEST_ASSERT_EQUAL_UINT(threshold, host_plic_threshold());
  host_check_kernel_state();
}

static struct {
  UINT enters, leaves;
  FN entered, left;
  BOOL caller_info;
  UINT state;
  ID id;
  INT count;
  TMO_U timeout;
  INT result;
  void *cookie;
} s_svc;

static void *svc_enter(FN code, TD_CALINF *info, ...) {
  ++s_svc.enters;
  s_svc.entered = code;
  s_svc.caller_info = info != NULL && info->pc != NULL && info->sp != NULL;
  TD_RSYS sys;
  if (td_ref_sys(&sys) == E_OK) {
    s_svc.state = sys.sysstat;
  }
  if (code == TFN_WAI_SEM_U) {
    va_list args;
    va_start(args, info);
    s_svc.id = va_arg(args, ID);
    s_svc.count = va_arg(args, INT);
    s_svc.timeout = va_arg(args, TMO_U);
    va_end(args);
  }
  return &s_svc;
}

static void svc_leave(FN code, INT result, void *cookie) {
  ++s_svc.leaves;
  s_svc.left = code;
  s_svc.result = result;
  s_svc.cookie = cookie;
}

static void test_the_svc_hook_sees_the_public_call_and_its_result_once(void) {
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  const TMO_U limit = ((TMO_U)1 << 35) + 7;
  TD_HSVC pair = {.enter = (FP)svc_enter, .leave = (FP)svc_leave};
  s_svc.enters = s_svc.leaves = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&pair));
  pair = (TD_HSVC){0};
  const ER result = tk_wai_sem_u(-3, 5, limit);
  TD_RSYS sys;
  TEST_ASSERT_EQUAL_INT(E_OK, td_ref_sys(&sys));
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(NULL));
  TEST_ASSERT_EQUAL_INT(caller, tk_get_tid());
  TEST_ASSERT_EQUAL_INT(E_ID, result);
  TEST_ASSERT_EQUAL_UINT(1, s_svc.enters);
  TEST_ASSERT_EQUAL_UINT(1, s_svc.leaves);
  TEST_ASSERT_TRUE(s_svc.caller_info);
  TEST_ASSERT_BITS_HIGH(TSS_QTSK, s_svc.state);
  TEST_ASSERT_BITS_LOW(TSS_QTSK, sys.sysstat);
  TEST_ASSERT_LESS_THAN_INT(0, s_svc.entered);
  TEST_ASSERT_EQUAL_INT(TFN_WAI_SEM_U, s_svc.entered);
  TEST_ASSERT_EQUAL_INT(-3, s_svc.id);
  TEST_ASSERT_EQUAL_INT(5, s_svc.count);
  TEST_ASSERT_EQUAL_INT64(limit, s_svc.timeout);
  TEST_ASSERT_EQUAL_INT(TFN_WAI_SEM_U, s_svc.left);
  TEST_ASSERT_EQUAL_INT(result, s_svc.result);
  TEST_ASSERT_EQUAL_PTR(&s_svc, s_svc.cookie);
}

static void test_leave_without_enter_gets_a_null_cookie(void) {
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  s_svc.cookie = &s_svc;
  s_svc.leaves = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&(TD_HSVC){.leave = (FP)svc_leave}));
  const ID id = tk_get_tid();
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(NULL));
  TEST_ASSERT_EQUAL_INT(caller, id);
  TEST_ASSERT_EQUAL_UINT(1, s_svc.leaves);
  TEST_ASSERT_EQUAL_INT(TFN_GET_TID, s_svc.left);
  TEST_ASSERT_EQUAL_INT(id, s_svc.result);
  TEST_ASSERT_NULL(s_svc.cookie);
}

// An interrupt handler that installs a pair and then the original pair again
// leaves the hooks as they were, but the leave is not the one that saw the
// enter of this call, so it gets NULL.
static TD_HSVC s_reinstall_a;

static void *reinstalling_enter(FN code, TD_CALINF *info, ...) {
  (void)code;
  (void)info;
  td_hok_svc(&(TD_HSVC){.leave = (FP)svc_leave});
  td_hok_svc(&s_reinstall_a);
  return &s_svc;
}

static void
test_the_same_pair_installed_again_during_a_call_gets_a_null_cookie(void) {
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  s_svc.cookie = &s_svc;
  s_svc.leaves = 0;
  s_reinstall_a =
      (TD_HSVC){.enter = (FP)reinstalling_enter, .leave = (FP)svc_leave};
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&s_reinstall_a));
  const ID id = tk_get_tid();
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(NULL));
  TEST_ASSERT_EQUAL_INT(caller, id);
  TEST_ASSERT_EQUAL_UINT(1, s_svc.leaves);
  TEST_ASSERT_NULL(s_svc.cookie);
}

// An interrupt that installs a new pair just before the wrapper reads the
// hooks: the wrapper reads the pair and its generation together, so it sees
// the new pair whole, and the new leave gets the cookie of the new enter.
static int s_cookie_a, s_cookie_b;
static UINT s_a_enters, s_b_enters;
static UINT s_b_leaves;
static void *s_b_cookie;

static void *enter_a(FN code, TD_CALINF *info, ...) {
  (void)code;
  (void)info;
  ++s_a_enters;
  return &s_cookie_a;
}
static void *enter_b(FN code, TD_CALINF *info, ...) {
  (void)code;
  (void)info;
  ++s_b_enters;
  return &s_cookie_b;
}
static void leave_b(FN code, INT result, void *cookie) {
  (void)code;
  (void)result;
  ++s_b_leaves;
  s_b_cookie = cookie;
}
static void install_pair_b(void) {
  td_hok_svc(&(TD_HSVC){.enter = (FP)enter_b, .leave = (FP)leave_b});
}

static void
test_a_pair_installed_just_before_the_wrapper_reads_the_hooks_is_seen_whole(
    void) {
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  s_a_enters = s_b_enters = s_b_leaves = 0;
  s_b_cookie = NULL;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&(TD_HSVC){.enter = (FP)enter_a}));
  host_run_before_next_di(install_pair_b);
  const ID id = tk_get_tid();
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(NULL));
  TEST_ASSERT_EQUAL_INT(caller, id);
  TEST_ASSERT_EQUAL_UINT(0, s_a_enters);
  TEST_ASSERT_EQUAL_UINT(1, s_b_enters);
  TEST_ASSERT_EQUAL_UINT(1, s_b_leaves);
  TEST_ASSERT_EQUAL_PTR(&s_cookie_b, s_b_cookie);
}

// The hook calls work from a task, an ISR and with interrupts disabled, and
// leave the interrupt state as they found it.
static void test_the_hook_calls_work_in_every_context(void) {
  start_with(SRC_A);
  for (UINT c = 0; c < 4; ++c) {
    const BOOL in_isr = (c & 1U) != 0;
    const BOOL off = (c & 2U) != 0;
    const host_context_t entered = host_enter(in_isr, off);
    TEST_ASSERT_EQUAL_INT(E_OK,
                          td_hok_int(&(TD_HINT){.enter = (FP)hook_enter}));
    TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(NULL));
    TEST_ASSERT_EQUAL_INT(E_OK,
                          td_hok_dsp(&(TD_HDSP){.exec = NULL, .stop = NULL}));
    TEST_ASSERT_EQUAL_INT(E_OK, td_hok_dsp(NULL));
    TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&(TD_HSVC){0}));
    TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(NULL));
    const BOOL enabled = host_interrupts_enabled();
    const BOOL still_in_isr = tkmc_in_isr();
    host_leave(entered);
    TEST_ASSERT_EQUAL_MESSAGE(!off, enabled, "the interrupt state");
    TEST_ASSERT_EQUAL_MESSAGE(in_isr, still_in_isr, "the context");
  }
  host_check_kernel_state();
}

static step_t s_dsp_trace[TRACE_SIZE];
static UINT s_dsp_steps;

static void dsp_exec(ID tskid) {
  if (s_dsp_steps < TRACE_SIZE) {
    s_dsp_trace[s_dsp_steps++] = (step_t){ENTER, (UINT)tskid};
  }
}
static void dsp_stop(ID tskid, UINT tskstat) {
  if (s_dsp_steps < TRACE_SIZE) {
    s_dsp_trace[s_dsp_steps++] = (step_t){tskstat, (UINT)tskid};
  }
}

// A switch calls stop() with the task that stops and the state it is in, and
// then exec() with the task that starts, and nothing when no hook is set, when
// one routine is NULL, or after td_hok_dsp(NULL).
static void test_the_dispatch_hook_gets_the_stopped_and_the_started_task(void) {
  const ID a = host_make_task(HOST_HIGH_PRIORITY);
  const ID b = host_make_task(HOST_HIGH_PRIORITY + 1);
  TCB *from = &tkmc_tcbs[a - 1];
  TCB *to = &tkmc_tcbs[b - 1];

  s_dsp_steps = 0;
  tkmc_run_dispatch_hooks(from, to);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_dsp_steps, "no hook set");

  TEST_ASSERT_EQUAL_INT(
      E_OK, td_hok_dsp(&(TD_HDSP){.exec = (FP)dsp_exec, .stop = (FP)dsp_stop}));
  static const UINT states[] = {TTS_RDY, TTS_WAI, TTS_SUS,
                                TTS_WAS, TTS_DMT, TTS_NOEXS};
  for (UINT i = 0; i < HOST_COUNT(states); ++i) {
    from->tskstat = states[i];
    s_dsp_steps = 0;
    tkmc_run_dispatch_hooks(from, to);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, s_dsp_steps, "stop then exec");
    TEST_ASSERT_EQUAL_UINT(states[i], s_dsp_trace[0].what);
    TEST_ASSERT_EQUAL_UINT(a, s_dsp_trace[0].intno);
    TEST_ASSERT_EQUAL_UINT(ENTER, s_dsp_trace[1].what);
    TEST_ASSERT_EQUAL_UINT(b, s_dsp_trace[1].intno);
  }

  s_dsp_steps = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_dsp(&(TD_HDSP){.exec = (FP)dsp_exec}));
  tkmc_run_dispatch_hooks(from, to);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_dsp_steps, "exec only");
  TEST_ASSERT_EQUAL_UINT(ENTER, s_dsp_trace[0].what);

  s_dsp_steps = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_dsp(NULL));
  tkmc_run_dispatch_hooks(from, to);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_dsp_steps, "after the clear");
}

static void set_hook_in_handler(UINT intno) {
  record(HANDLER, intno);
  td_hok_int(&(TD_HINT){.enter = (FP)hook_enter, .leave = (FP)hook_leave});
}
static void clear_hook_in_handler(UINT intno) {
  record(HANDLER, intno);
  td_hok_int(NULL);
}

// A hook set by a handler applies from the next interrupt: the handler that
// sets it was not started with it, so it gets no leave() without an enter().
static void test_a_hook_set_by_a_handler_applies_to_the_next_interrupt(void) {
  s_steps = 0;
  TEST_ASSERT_EQUAL_INT(
      E_OK, tk_def_int(SRC_A, &(T_DINT){.intatr = TA_HLNG,
                                        .inthdr = (FP)set_hook_in_handler}));
  EnableInt(SRC_A, 1);
  interrupt(SRC_A);
  expect_steps(1, (step_t[]){{HANDLER, SRC_A}}, "the handler that sets it");
  s_steps = 0;
  interrupt(SRC_A);
  expect_steps(3, (step_t[]){{ENTER, SRC_A}, {HANDLER, SRC_A}, {LEAVE, SRC_A}},
               "the next interrupt");
}

// A hooked handler that clears the hook still gets its leave(), and the next
// interrupt runs unhooked.
static void test_a_hooked_handler_that_clears_the_hook_still_gets_leave(void) {
  s_steps = 0;
  TEST_ASSERT_EQUAL_INT(
      E_OK, tk_def_int(SRC_A, &(T_DINT){.intatr = TA_HLNG,
                                        .inthdr = (FP)clear_hook_in_handler}));
  EnableInt(SRC_A, 1);
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  interrupt(SRC_A);
  expect_steps(3, (step_t[]){{ENTER, SRC_A}, {HANDLER, SRC_A}, {LEAVE, SRC_A}},
               "the handler that clears it");
  s_steps = 0;
  interrupt(SRC_A);
  expect_steps(1, (step_t[]){{HANDLER, SRC_A}}, "the next interrupt");
}

// The kernel starts without hooks, also when it is initialized again.
static void test_the_hooks_do_not_survive_kernel_initialization(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  TEST_ASSERT_EQUAL_INT(
      E_OK, td_hok_dsp(&(TD_HDSP){.exec = (FP)dsp_exec, .stop = (FP)dsp_stop}));
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_svc(&(TD_HSVC){.leave = (FP)svc_leave}));
  host_reset();
  s_svc.leaves = 0;
  (void)tk_get_tid();
  TEST_ASSERT_EQUAL_UINT(0, s_svc.leaves);

  start_with(SRC_A);
  interrupt(SRC_A);
  expect_steps(1, (step_t[]){{HANDLER, SRC_A}}, "after the initialization");

  const ID a = host_make_task(HOST_HIGH_PRIORITY);
  const ID b = host_make_task(HOST_HIGH_PRIORITY + 1);
  s_dsp_steps = 0;
  tkmc_run_dispatch_hooks(&tkmc_tcbs[a - 1], &tkmc_tcbs[b - 1]);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_dsp_steps, "a switch after the reset");
}

void run_dbgspt_hook_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_the_hook_runs_before_and_after_a_handler);
  RUN_TEST(test_one_hook_serves_every_source);
  RUN_TEST(test_a_hook_is_cleared_by_null_and_replaced_by_a_new_pair);
  RUN_TEST(test_a_null_routine_of_the_pair_is_not_called);
  RUN_TEST(test_a_hooked_interrupt_ends_as_a_plain_one_does);
  RUN_TEST(test_the_dispatch_hook_gets_the_stopped_and_the_started_task);
  RUN_TEST(test_a_hook_set_by_a_handler_applies_to_the_next_interrupt);
  RUN_TEST(test_a_hooked_handler_that_clears_the_hook_still_gets_leave);
  RUN_TEST(test_the_hooks_do_not_survive_kernel_initialization);
  RUN_TEST(test_the_hook_calls_work_in_every_context);
  RUN_TEST(test_the_svc_hook_sees_the_public_call_and_its_result_once);
  RUN_TEST(test_leave_without_enter_gets_a_null_cookie);
  RUN_TEST(test_the_same_pair_installed_again_during_a_call_gets_a_null_cookie);
  RUN_TEST(
      test_a_pair_installed_just_before_the_wrapper_reads_the_hooks_is_seen_whole);
}
