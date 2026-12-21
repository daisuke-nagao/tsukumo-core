/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Subsystem calls on the target: tk_ref_ssy() reports the priority of a
// defined subsystem; tk_evt_ssy() calls the event
// function in the calling task, as its quasi-task part (TSS_QTSK in
// tk_ref_sys); with ssid 0 it calls every defined subsystem in the order of the
// priorities; and a task exception raised for a task in an event function
// starts its handler after the function returns, before tk_evt_ssy() returns,
// whether the task raised the code on itself or sleeps in the function. The PC
// cannot check the last two: its fake schedule() never runs a task on, so no
// handler starts. The order of the checks and the definitions are checked on
// the PC (test/host/test_subsystem.c). Every case removes the subsystems it
// defined and ends the tasks it made.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { CHILD_PRIORITY = 2 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

// The subsystem IDs of the cases, and what each case defines them as.
enum { SSY_A = 1, SSY_B = 2, SSY_C = 3, SSY_D = 4, SSY_COUNT = 4 };

static void remove_all_subsystems(void) {
  for (ID ssid = 1; ssid <= CFN_MAX_SSYID; ++ssid) {
    (void)tk_def_ssy(ssid, NULL);
  }
}

static void define_subsystem(ID ssid, PRI ssypri, FP eventfn) {
  T_DSSY packet = {.ssyatr = 0,
                   .ssypri = ssypri,
                   .svchdr = NULL,
                   .breakfn = NULL,
                   .eventfn = eventfn};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(ssid, &packet));
}

// What the event functions record, in the order of the events.
enum { LOG_SIZE = 16 };
static volatile INT s_log[LOG_SIZE];
static volatile UINT s_log_count;

static void log_event(INT event) {
  if (s_log_count < LOG_SIZE) {
    s_log[s_log_count] = event;
  }
  ++s_log_count;
}

static void reset_log(void) {
  s_log_count = 0;
  for (UINT i = 0; i < LOG_SIZE; ++i) {
    s_log[i] = -1;
  }
}

static volatile INT s_tskid_in_function;
static volatile UINT s_sysstat_in_function;
static volatile INT s_evttyp_in_function;
static volatile INT s_info_in_function;

static UINT sysstat_now(void) {
  T_RSYS packet = {.sysstat = 0xdeadbeef};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_sys(&packet));
  return packet.sysstat;
}

static ER record_where_it_runs(INT evttyp, INT info) {
  s_tskid_in_function = tk_get_tid();
  s_sysstat_in_function = sysstat_now();
  s_evttyp_in_function = evttyp;
  s_info_in_function = info;
  return E_LIMIT;
}

// The event function runs in the calling task, in its quasi-task part, with
// what the caller passed, and tk_evt_ssy() returns what it returns. The task
// is in the task part again afterwards.
static void
tk_evt_ssy_runs_event_function_in_calling_task_as_quasi_task_part(void) {
  remove_all_subsystems();
  s_tskid_in_function = -1;
  s_sysstat_in_function = 0xdeadbeef;
  define_subsystem(SSY_B, 3, (FP)record_where_it_runs);

  T_RSSY referred = {.ssypri = -1};
  const ER ref_defined = tk_ref_ssy(SSY_B, &referred);
  const PRI priority = referred.ssypri;
  const ER ref_undefined = tk_ref_ssy(SSY_C, &referred);
  const ER returned = tk_evt_ssy(SSY_B, 7, -42);

  const UINT after = sysstat_now();
  const ID self = tk_get_tid();
  remove_all_subsystems();
  TEST_ASSERT_EQUAL(E_OK, ref_defined);
  TEST_ASSERT_EQUAL(3, priority);
  TEST_ASSERT_EQUAL(E_NOEXS, ref_undefined);
  TEST_ASSERT_EQUAL(E_LIMIT, returned);
  TEST_ASSERT_EQUAL(self, s_tskid_in_function);
  TEST_ASSERT_EQUAL_UINT(TSS_QTSK, s_sysstat_in_function);
  TEST_ASSERT_EQUAL(7, s_evttyp_in_function);
  TEST_ASSERT_EQUAL(-42, s_info_in_function);
  TEST_ASSERT_EQUAL_UINT(TSS_TSK, after);
}

static ER event_a(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  log_event(SSY_A);
  return E_OBJ;
}
static ER event_b(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  log_event(SSY_B);
  return E_OK;
}
static ER event_c(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  log_event(SSY_C);
  return E_OK;
}
static ER event_d(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  log_event(SSY_D);
  return E_LIMIT;
}

// ssid 0 calls every defined subsystem. An odd event type goes from the
// highest priority (the smallest number) down, an even one from the lowest up.
// Every function is called though two return errors, and the first error in
// the order of the calls is what tk_evt_ssy() returns.
static void tk_evt_ssy_with_id_0_calls_functions_in_order_of_priorities(void) {
  // Priorities: B 2, D 5, A 7, C 11.
  static const INT ODD_ORDER[SSY_COUNT] = {SSY_B, SSY_D, SSY_A, SSY_C};
  static const INT EVEN_ORDER[SSY_COUNT] = {SSY_C, SSY_A, SSY_D, SSY_B};
  remove_all_subsystems();
  define_subsystem(SSY_A, 7, (FP)event_a);
  define_subsystem(SSY_B, 2, (FP)event_b);
  define_subsystem(SSY_C, 11, (FP)event_c);
  define_subsystem(SSY_D, 5, (FP)event_d);

  reset_log();
  const ER odd = tk_evt_ssy(0, 1, 0);
  const UINT odd_count = s_log_count;
  INT odd_log[SSY_COUNT];
  for (UINT i = 0; i < SSY_COUNT; ++i) {
    odd_log[i] = s_log[i];
  }

  reset_log();
  const ER even = tk_evt_ssy(0, 2, 0);
  const UINT even_count = s_log_count;
  INT even_log[SSY_COUNT];
  for (UINT i = 0; i < SSY_COUNT; ++i) {
    even_log[i] = s_log[i];
  }

  remove_all_subsystems();
  // Odd: D (E_LIMIT) is called before A (E_OBJ). Even: A before D.
  TEST_ASSERT_EQUAL(E_LIMIT, odd);
  TEST_ASSERT_EQUAL_UINT(SSY_COUNT, odd_count);
  TEST_ASSERT_EQUAL_INT_ARRAY(ODD_ORDER, odd_log, SSY_COUNT);
  TEST_ASSERT_EQUAL(E_OBJ, even);
  TEST_ASSERT_EQUAL_UINT(SSY_COUNT, even_count);
  TEST_ASSERT_EQUAL_INT_ARRAY(EVEN_ORDER, even_log, SSY_COUNT);
}

// The task exceptions of the cases below: the handler logs its code.
enum { LOG_FUNCTION_ENTER = 100, LOG_FUNCTION_EXIT = 101, LOG_HANDLER = 102 };

static void log_handler(INT texcd) {
  (void)texcd;
  log_event(LOG_HANDLER);
}

static CONST T_DTEX s_dtex = {.texatr = TA_HLNG, .texhdr = (FP)log_handler};

static volatile ER s_raised;

static ER raise_on_itself_and_return(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  log_event(LOG_FUNCTION_ENTER);
  s_raised = tk_ras_tex(TSK_SELF, 2);
  log_event(LOG_FUNCTION_EXIT);
  return E_OK;
}

static volatile ER s_evt_result;
static volatile UINT s_log_count_at_return;

static void call_evt_with_handler_and_record(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(TSK_SELF, &s_dtex));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(TSK_SELF, 1U << 2));
  s_evt_result = tk_evt_ssy((ID)(INT)exinf, 1, 0);
  s_log_count_at_return = s_log_count;
}

static _Alignas(16) UW s_stack[TEST_STACK_WORDS];

static ID create_task_with_handler_rights(void) {
  const ID id =
      tk_cre_tsk(&(T_CTSK){.exinf = (void *)SSY_A,
                           .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                           .task = (FP)call_evt_with_handler_and_record,
                           .itskpri = CHILD_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

// A code that the task raises on itself in the event function does not start
// its handler there: the handler runs when the function has returned, and
// before tk_evt_ssy() returns.
static void
exception_raised_on_itself_in_event_function_runs_after_it_returns(void) {
  remove_all_subsystems();
  reset_log();
  s_raised = E_SYS;
  s_evt_result = E_SYS;
  s_log_count_at_return = 0;
  define_subsystem(SSY_A, 3, (FP)raise_on_itself_and_return);
  const ID id = create_task_with_handler_rights();

  // The task outranks the case, so it has ended when tk_sta_tsk() returns.
  const ER started = tk_sta_tsk(id, 0);

  const ER deleted = tk_del_tsk(id);
  remove_all_subsystems();
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL(E_OK, s_raised);
  TEST_ASSERT_EQUAL(E_OK, s_evt_result);
  TEST_ASSERT_EQUAL_UINT(3, s_log_count_at_return);
  TEST_ASSERT_EQUAL(LOG_FUNCTION_ENTER, s_log[0]);
  TEST_ASSERT_EQUAL(LOG_FUNCTION_EXIT, s_log[1]);
  TEST_ASSERT_EQUAL(LOG_HANDLER, s_log[2]);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static ER sleep_in_function(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  log_event(LOG_FUNCTION_ENTER);
  (void)tk_slp_tsk(TMO_FEVR);
  log_event(LOG_FUNCTION_EXIT);
  return E_OK;
}

// A task that sleeps in an event function has a code raised for it by another
// task. When the wake-up ends the sleep, the handler does not start ahead of
// the rest of the function: it starts after the function returns.
static void
exception_raised_for_task_that_sleeps_in_event_function_waits_for_it(void) {
  remove_all_subsystems();
  reset_log();
  s_evt_result = E_SYS;
  s_log_count_at_return = 0;
  define_subsystem(SSY_A, 3, (FP)sleep_in_function);
  const ID id = create_task_with_handler_rights();
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  // The task has defined its handler and sleeps in the function.
  const BOOL asleep = TEST_WAIT_UNTIL(test_task_state(id) == TTS_WAI, 1000);
  TEST_ASSERT_TRUE(asleep);
  // The quasi-task part is the state of the task in the function, not of the
  // system.
  const UINT sysstat_of_case = sysstat_now();

  const ER raised = tk_ras_tex(id, 2);
  const UINT log_after_raise = s_log_count;
  const ER woken = tk_wup_tsk(id);
  // The task outranks the case: it has ended when tk_wup_tsk() returns.

  const ER deleted = tk_del_tsk(id);
  remove_all_subsystems();
  TEST_ASSERT_EQUAL_UINT(TSS_TSK, sysstat_of_case);
  TEST_ASSERT_EQUAL(E_OK, raised);
  TEST_ASSERT_EQUAL_UINT(1, log_after_raise);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL(E_OK, s_evt_result);
  TEST_ASSERT_EQUAL_UINT(3, s_log_count_at_return);
  TEST_ASSERT_EQUAL(LOG_FUNCTION_ENTER, s_log[0]);
  TEST_ASSERT_EQUAL(LOG_FUNCTION_EXIT, s_log[1]);
  TEST_ASSERT_EQUAL(LOG_HANDLER, s_log[2]);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static const test_case_t s_cases[] = {
    CASE(tk_evt_ssy_runs_event_function_in_calling_task_as_quasi_task_part),
    CASE(tk_evt_ssy_with_id_0_calls_functions_in_order_of_priorities),
    CASE(exception_raised_on_itself_in_event_function_runs_after_it_returns),
    CASE(exception_raised_for_task_that_sleeps_in_event_function_waits_for_it),
};

TEST_SUITE_MAIN("subsystem", s_cases, 5000)
