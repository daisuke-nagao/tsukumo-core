/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task exception handlers on the target: the codes as bits of a 32-bit UINT,
// the codes raised for a task that sleeps, the handler that starts in a task
// that raises a code on itself and in one that wakes up (released by a call, or
// at the end of its timeout), the codes that tk_end_tex() takes in or leaves
// pending, a handler that returns without it, the pattern that a flag wait
// returns after a handler that waits for another flag, the registers of a task
// that a higher one preempts while a code is raised for it, code 0 that starts
// over another handler, what a task that ends by tk_ext_tsk() keeps of its
// handler, the refusal of a task made with TA_RNG0, and the calls from an alarm
// handler, which the real timer trap runs in the task-independent portion. The
// PC cannot check the start of a handler or the end of a task: its fake
// schedule() never runs a task on. The order of the checks, the states and the
// table entries are checked on the PC (test/host/test_task_exception.c). Every
// case ends the tasks it made.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "spin_with_registers.h"

enum { CHILD_PRIORITY = 2 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

// The task that spins runs below the child and above the case: the child
// preempts it, and the case waits until both have ended.
enum { SPINNER_PRIORITY = 3 };
_Static_assert(CHILD_PRIORITY < SPINNER_PRIORITY &&
                   SPINNER_PRIORITY < TEST_CASE_PRIORITY,
               "the child must preempt the spinner, and the spinner must run "
               "before its parent resumes");

// The codes 0 and 31 are the ends of the pattern.
enum {
  CODE_0 = 0x00000001,
  CODE_2 = 0x00000004,
  CODE_3 = 0x00000008,
  CODE_5 = 0x00000020,
  CODE_7 = 0x00000080,
  CODE_31 = 0x80000000
};

static void handler(INT texcd) { (void)texcd; }

static CONST T_DTEX s_dtex = {.texatr = TA_HLNG, .texhdr = (FP)handler};

// A handler that starts takes a record and a frame of its task's stack, besides
// the frames of its own calls, and a handler that waits takes the frame of a
// trap too.
static _Alignas(16) UW s_stack[512 * TEST_STACK_SCALE];

// The stack of the task that spins, which is in use while the child's is.
static _Alignas(16) UW s_spinner_stack[512 * TEST_STACK_SCALE];

static ID create_task_on(void (*entry)(INT, void *), ATR ring, PRI priority,
                         void *stack, SZ size) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF | ring,
                                     .task = (FP)entry,
                                     .itskpri = priority,
                                     .stksz = size,
                                     .bufptr = stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

// A task of the case, dormant. All of them share one stack, and no two run at
// once.
static ID create_dormant_task(void (*entry)(INT, void *), ATR ring) {
  return create_task_on(entry, ring, CHILD_PRIORITY, s_stack, sizeof(s_stack));
}

static void never_run(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

// Sleeps from its first run on, so that a raise finds it waiting.
static void sleep_forever(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  (void)tk_slp_tsk(TMO_FEVR);
}

// The handlers of the cases that start one record what they were called with.
static volatile UINT s_handler_runs;
static volatile INT s_handler_code;

static void record_code(INT texcd) {
  s_handler_code = texcd;
  ++s_handler_runs;
}

static CONST T_DTEX s_recording = {.texatr = TA_HLNG,
                                   .texhdr = (FP)record_code};

enum { DELAY_MS = 20 };

// A handler that makes a wait of its own, which ends as a wait does when
// nothing went wrong.
static void record_code_and_delay(INT texcd) {
  record_code(texcd);
  (void)tk_dly_tsk(DELAY_MS);
}

static CONST T_DTEX s_delaying = {.texatr = TA_HLNG,
                                  .texhdr = (FP)record_code_and_delay};

// tk_ena_tex() adds codes and tk_dis_tex() takes them away, as bits of a UINT
// that has 32 of them: code 31 is the top bit. tk_ref_tex() and tk_ref_tsk()
// show the result, and a call that removes the handler disables every code.
static void
tk_ena_tex_and_tk_dis_tex_change_texmask_of_tk_ref_tex_and_tk_ref_tsk(void) {
  const ID id = create_dormant_task(never_run, TA_RNG1);
  T_RTEX all_on = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  T_RTEX low_off = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  T_RTSK top_off;
  T_RTEX removed_off = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};

  const ER defined = tk_def_tex(id, &s_dtex);
  const ER enabled = tk_ena_tex(id, CODE_0 | CODE_2 | CODE_31);
  const ER referred_on = tk_ref_tex(id, &all_on);
  const ER disabled_low = tk_dis_tex(id, CODE_2);
  const ER referred_low = tk_ref_tex(id, &low_off);
  const ER disabled_top = tk_dis_tex(id, CODE_31);
  const ER referred_task = tk_ref_tsk(id, &top_off);
  const ER removed = tk_def_tex(id, NULL);
  const ER referred_removed = tk_ref_tex(id, &removed_off);
  const ER deleted = tk_del_tsk(id);

  TEST_ASSERT_EQUAL(E_OK, defined);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_EQUAL(E_OK, referred_on);
  TEST_ASSERT_EQUAL_HEX32(0, all_on.pendtex);
  TEST_ASSERT_EQUAL_HEX32(CODE_0 | CODE_2 | CODE_31, all_on.texmask);
  TEST_ASSERT_EQUAL(E_OK, disabled_low);
  TEST_ASSERT_EQUAL(E_OK, referred_low);
  TEST_ASSERT_EQUAL_HEX32(CODE_0 | CODE_31, low_off.texmask);
  TEST_ASSERT_EQUAL(E_OK, disabled_top);
  TEST_ASSERT_EQUAL(E_OK, referred_task);
  TEST_ASSERT_EQUAL_HEX32(CODE_0, top_off.texmask);
  TEST_ASSERT_EQUAL(E_OK, removed);
  TEST_ASSERT_EQUAL(E_OK, referred_removed);
  TEST_ASSERT_EQUAL_HEX32(0, removed_off.texmask);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile UINT s_runs;
static volatile ER s_defined;
static volatile ER s_enabled;
static volatile UINT s_mask_while_running;

// Defines a handler, enables two codes, records what tk_ref_tex() shows, and
// ends through the ra that tk_sta_tsk() set, which is tk_ext_tsk().
static void define_enable_and_end(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTEX rtex = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  s_defined = tk_def_tex(TSK_SELF, &s_dtex);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_0 | CODE_31);
  s_mask_while_running =
      tk_ref_tex(TSK_SELF, &rtex) == E_OK ? rtex.texmask : 0xdeadbeef;
  ++s_runs;
}

// The task outranks the case, so it has ended when tk_sta_tsk() returns.
static void tk_ext_tsk_removes_handler_and_enabled_codes_of_task(void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_mask_while_running = 0xdeadbeef;
  const ID id = create_dormant_task(define_enable_and_end, TA_RNG1);

  const ER started = tk_sta_tsk(id, 0);

  T_RTEX rtex = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred = tk_ref_tex(id, &rtex);
  T_RTSK rtsk;
  const ER referred_task = tk_ref_tsk(id, &rtsk);
  const ER enabled_again = tk_ena_tex(id, CODE_0);
  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL_UINT(1, s_runs);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL_HEX32(CODE_0 | CODE_31, s_mask_while_running);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX32(0, rtex.pendtex);
  TEST_ASSERT_EQUAL_HEX32(0, rtex.texmask);
  TEST_ASSERT_EQUAL(E_OK, referred_task);
  TEST_ASSERT_EQUAL_HEX(TTS_DMT, rtsk.tskstat);
  TEST_ASSERT_EQUAL_HEX32(0, rtsk.texmask);
  TEST_ASSERT_EQUAL(E_NOEXS, enabled_again);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

// A code that the task has enabled stays pending while the task sleeps: its
// handler starts only when the task runs, and the raise does not wake the
// task. A code that is not enabled is ignored, and so is a second raise of a
// pending code. A code outside the 32 bits of a UINT is refused. tk_dis_tex()
// drops the pending codes it disables, and tk_ter_tsk() drops the rest.
static void
tk_ras_tex_keeps_enabled_codes_of_task_that_sleeps_and_ignores_the_others(
    void) {
  const ID id = create_dormant_task(sleep_forever, TA_RNG1);
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(id, &s_dtex));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(id, CODE_0 | CODE_31));

  // The task outranks the case, so it sleeps when tk_sta_tsk() returns.
  const ER started = tk_sta_tsk(id, 0);
  T_RTSK asleep;
  const ER referred_asleep = tk_ref_tsk(id, &asleep);
  const ER raised_top = tk_ras_tex(id, 31);
  const ER raised_not_enabled = tk_ras_tex(id, 2);
  const ER raised_low = tk_ras_tex(id, 0);
  const ER raised_top_again = tk_ras_tex(id, 31);
  const ER raised_past_top = tk_ras_tex(id, 32);
  const ER raised_negative = tk_ras_tex(id, -1);
  T_RTEX raised = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred_raised = tk_ref_tex(id, &raised);
  T_RTSK still_asleep;
  const ER referred_still_asleep = tk_ref_tsk(id, &still_asleep);
  const ER disabled = tk_dis_tex(id, CODE_0);
  T_RTEX dropped = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred_dropped = tk_ref_tex(id, &dropped);
  const ER terminated = tk_ter_tsk(id);
  T_RTEX ended = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred_ended = tk_ref_tex(id, &ended);
  const ER deleted = tk_del_tsk(id);

  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL(E_OK, referred_asleep);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, asleep.tskstat);
  TEST_ASSERT_EQUAL_HEX(TTW_SLP, asleep.tskwait);
  TEST_ASSERT_EQUAL(E_OK, raised_top);
  TEST_ASSERT_EQUAL(E_OK, raised_not_enabled);
  TEST_ASSERT_EQUAL(E_OK, raised_low);
  TEST_ASSERT_EQUAL(E_OK, raised_top_again);
  TEST_ASSERT_EQUAL(E_PAR, raised_past_top);
  TEST_ASSERT_EQUAL(E_PAR, raised_negative);
  TEST_ASSERT_EQUAL(E_OK, referred_raised);
  TEST_ASSERT_EQUAL_HEX32(CODE_0 | CODE_31, raised.pendtex);
  TEST_ASSERT_EQUAL_HEX32(CODE_0 | CODE_31, raised.texmask);
  TEST_ASSERT_EQUAL(E_OK, referred_still_asleep);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, still_asleep.tskstat);
  TEST_ASSERT_EQUAL_HEX(TTW_SLP, still_asleep.tskwait);
  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL(E_OK, referred_dropped);
  TEST_ASSERT_EQUAL_HEX32(CODE_31, dropped.pendtex);
  TEST_ASSERT_EQUAL_HEX32(CODE_31, dropped.texmask);
  TEST_ASSERT_EQUAL(E_OK, terminated);
  TEST_ASSERT_EQUAL(E_OK, referred_ended);
  TEST_ASSERT_EQUAL_HEX32(0, ended.pendtex);
  TEST_ASSERT_EQUAL_HEX32(0, ended.texmask);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile ER s_raised;
static volatile UINT s_runs_when_raise_returned;
static volatile UINT s_pendtex_when_raise_returned;

// Raises a code on itself, and records what the call did by the time it
// returned.
static void raise_on_itself(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTEX rtex = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  s_defined = tk_def_tex(TSK_SELF, &s_recording);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_2 | CODE_31);
  s_raised = tk_ras_tex(TSK_SELF, 2);
  s_runs_when_raise_returned = s_handler_runs;
  s_pendtex_when_raise_returned =
      tk_ref_tex(TSK_SELF, &rtex) == E_OK ? rtex.pendtex : 0xdeadbeef;
  ++s_runs;
}

// A task that raises a code on itself runs the handler for it, with the code,
// before the call returns, and nothing is left pending.
static void tk_ras_tex_on_calling_task_runs_handler_before_it_returns(void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_raised = E_SYS;
  s_handler_runs = 0;
  s_handler_code = -1;
  s_runs_when_raise_returned = 0xdeadbeef;
  s_pendtex_when_raise_returned = 0xdeadbeef;
  const ID id = create_dormant_task(raise_on_itself, TA_RNG1);

  // The task outranks the case, so it has ended when tk_sta_tsk() returns.
  const ER started = tk_sta_tsk(id, 0);

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL_UINT(1, s_runs);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL(E_OK, s_raised);
  TEST_ASSERT_EQUAL_UINT(1, s_runs_when_raise_returned);
  TEST_ASSERT_EQUAL_UINT(1, s_handler_runs);
  TEST_ASSERT_EQUAL_INT(2, s_handler_code);
  TEST_ASSERT_EQUAL_HEX32(0, s_pendtex_when_raise_returned);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile ER s_slept;
static volatile UINT s_runs_when_wait_returned;

// Sleeps with a handler that waits for itself, and records what the sleep
// returned.
static void sleep_with_delaying_handler(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  s_defined = tk_def_tex(TSK_SELF, &s_delaying);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_2);
  s_slept = tk_slp_tsk(TMO_FEVR);
  s_runs_when_wait_returned = s_handler_runs;
  ++s_runs;
}

// A code raised for a task that sleeps starts its handler when the task runs
// again, ahead of the rest of the wait call. The call still returns why the
// wait ended, though the handler made a wait of its own, which ended with E_OK.
static void
task_with_code_raised_while_it_sleeps_runs_handler_before_wait_call_returns(
    void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_slept = E_SYS;
  s_handler_runs = 0;
  s_handler_code = -1;
  s_runs_when_wait_returned = 0xdeadbeef;
  const ID id = create_dormant_task(sleep_with_delaying_handler, TA_RNG1);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  const ER raised = tk_ras_tex(id, 2);
  const UINT runs_after_raise = s_handler_runs;
  const ER released = tk_rel_wai(id);
  const BOOL done = TEST_WAIT_UNTIL(s_runs == 1, DELAY_MS * 20);

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, raised);
  TEST_ASSERT_EQUAL_UINT(0, runs_after_raise);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_TRUE_MESSAGE(done, "the task did not end");
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL_UINT(1, s_handler_runs);
  TEST_ASSERT_EQUAL_INT(2, s_handler_code);
  TEST_ASSERT_EQUAL_UINT(1, s_runs_when_wait_returned);
  TEST_ASSERT_EQUAL(E_RLWAI, s_slept);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

enum { SLEEP_MS = DELAY_MS * 10 };

// Sleeps with a timeout and with a handler that only records its call, and
// records what the sleep returned.
static void sleep_with_timeout_and_recording_handler(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  s_defined = tk_def_tex(TSK_SELF, &s_recording);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_2);
  s_slept = tk_slp_tsk(SLEEP_MS);
  s_runs_when_wait_returned = s_handler_runs;
  ++s_runs;
}

// The timer ends the wait of a task that has a code raised, in a timer trap,
// and the exit of that trap resumes the task in its handler. The wait call
// returns E_TMOUT after the handler, as it would have without it.
static void
task_with_code_raised_while_it_sleeps_runs_handler_when_timer_ends_the_wait(
    void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_slept = E_SYS;
  s_handler_runs = 0;
  s_handler_code = -1;
  s_runs_when_wait_returned = 0xdeadbeef;
  const ID id =
      create_dormant_task(sleep_with_timeout_and_recording_handler, TA_RNG1);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  const ER raised = tk_ras_tex(id, 2);
  const UINT runs_after_raise = s_handler_runs;
  const BOOL done = TEST_WAIT_UNTIL(s_runs == 1, SLEEP_MS * 10);

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, raised);
  TEST_ASSERT_EQUAL_UINT(0, runs_after_raise);
  TEST_ASSERT_TRUE_MESSAGE(done, "the task did not end");
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL_UINT(1, s_handler_runs);
  TEST_ASSERT_EQUAL_INT(2, s_handler_code);
  TEST_ASSERT_EQUAL_UINT(1, s_runs_when_wait_returned);
  TEST_ASSERT_EQUAL(E_TMOUT, s_slept);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

// What the handlers that end themselves by tk_end_tex() record: the code of
// each handler that started or was taken in, and what the call that ended it
// returned.
enum { LOG_SIZE = 8 };
static volatile UINT s_log_count;
static volatile INT s_codes[LOG_SIZE];
static volatile INT s_ended[LOG_SIZE];

// Puts values in the log that the handlers must overwrite.
static void reset_log(void) {
  s_log_count = 0;
  for (UINT i = 0; i < LOG_SIZE; ++i) {
    s_codes[i] = -1;
    s_ended[i] = E_SYS;
  }
}

// Handles the code, then takes in the next pending one with tk_end_tex(FALSE)
// until none is left. The handler of code 7 waits first, so that the case can
// raise the other codes while it runs.
static void take_in_codes(INT texcd) {
  while (s_log_count < LOG_SIZE) {
    const UINT n = s_log_count;
    s_codes[n] = texcd;
    s_log_count = n + 1;
    if (texcd == 7) {
      (void)tk_dly_tsk(DELAY_MS);
    }
    texcd = tk_end_tex(FALSE);
    s_ended[n] = texcd;
    if (texcd <= 0) {
      return;
    }
  }
}

static CONST T_DTEX s_taking_in = {.texatr = TA_HLNG,
                                   .texhdr = (FP)take_in_codes};

static volatile UINT s_log_when_slept;
static volatile ER s_raised_again;
static volatile UINT s_log_after_raised_again;

// Sleeps with a handler that takes in codes, and then raises a code on itself,
// which starts a handler at once only if the last one has ended.
static void sleep_with_handler_that_takes_in_codes(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  s_defined = tk_def_tex(TSK_SELF, &s_taking_in);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_3 | CODE_5 | CODE_7);
  s_slept = tk_slp_tsk(TMO_FEVR);
  s_log_when_slept = s_log_count;
  s_raised_again = tk_ras_tex(TSK_SELF, 5);
  s_log_after_raised_again = s_log_count;
  ++s_runs;
}

// Codes raised while a handler runs wait for it. tk_end_tex(FALSE) then takes
// them in one at a time, the lowest first, each as the handler that goes on,
// and returns 0 once none is left: the handler has ended, so that a code raised
// afterwards starts a handler at once. The wait call that the handlers
// interrupted returns after all of them.
static void
tk_end_tex_false_takes_in_pending_codes_lowest_first_and_ends_handler_when_none_is_left(
    void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_slept = E_SYS;
  reset_log();
  s_log_when_slept = 0xdeadbeef;
  s_raised_again = E_SYS;
  s_log_after_raised_again = 0xdeadbeef;
  const ID id =
      create_dormant_task(sleep_with_handler_that_takes_in_codes, TA_RNG1);
  // The task outranks the case, so it sleeps when tk_sta_tsk() returns.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  const ER raised_7 = tk_ras_tex(id, 7);
  // The task runs ahead of the case: the handler of code 7 starts and waits.
  const ER woken = tk_wup_tsk(id);
  const UINT runs_while_it_waits = s_log_count;
  const ER raised_3 = tk_ras_tex(id, 3);
  const ER raised_5 = tk_ras_tex(id, 5);
  T_RTEX held = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred = tk_ref_tex(id, &held);
  const BOOL done = TEST_WAIT_UNTIL(s_runs == 1, DELAY_MS * 20);

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, raised_7);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL_UINT(1, runs_while_it_waits);
  TEST_ASSERT_EQUAL(E_OK, raised_3);
  TEST_ASSERT_EQUAL(E_OK, raised_5);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX32(CODE_3 | CODE_5, held.pendtex);
  TEST_ASSERT_TRUE_MESSAGE(done, "the task did not end");
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL(E_OK, s_slept);
  TEST_ASSERT_EQUAL_UINT(3, s_log_when_slept);
  TEST_ASSERT_EQUAL(E_OK, s_raised_again);
  TEST_ASSERT_EQUAL_UINT(4, s_log_after_raised_again);
  TEST_ASSERT_EQUAL_UINT(4, s_log_count);
  TEST_ASSERT_EQUAL_INT(7, s_codes[0]);
  TEST_ASSERT_EQUAL_INT(3, s_codes[1]);
  TEST_ASSERT_EQUAL_INT(5, s_codes[2]);
  TEST_ASSERT_EQUAL_INT(5, s_codes[3]);
  TEST_ASSERT_EQUAL_INT(3, s_ended[0]);
  TEST_ASSERT_EQUAL_INT(5, s_ended[1]);
  TEST_ASSERT_EQUAL_INT(0, s_ended[2]);
  TEST_ASSERT_EQUAL_INT(0, s_ended[3]);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile ER s_raised_code_0;
static volatile UINT s_reached;

// The handler of code 2 raises code 0 on its own task. The handler of code 0
// starts over it before that call returns, asks tk_end_tex() to end itself,
// which it may not do, and ends the task. Neither handler returns.
static void nest_handler_of_code_0(INT texcd) {
  const UINT n = s_log_count;
  s_codes[n] = texcd;
  s_log_count = n + 1;
  if (texcd == 2) {
    s_raised_code_0 = tk_ras_tex(TSK_SELF, 0);
    return;
  }
  s_ended[n] = tk_end_tex(FALSE);
  tk_ext_tsk();
}

static CONST T_DTEX s_nesting = {.texatr = TA_HLNG,
                                 .texhdr = (FP)nest_handler_of_code_0};

// Raises code 2 on itself, which sets the handlers going. The task ends in the
// handler of code 0, so it does not reach the end of its own code.
static void raise_code_2_for_nested_handlers(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  s_defined = tk_def_tex(TSK_SELF, &s_nesting);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_0 | CODE_2);
  (void)tk_ras_tex(TSK_SELF, 2);
  ++s_reached;
}

// Code 0 starts over the handler of another code, though that handler has not
// ended. In the handler of code 0 tk_end_tex() returns E_CTX, as that handler
// ends only with the task. The handler of code 2 never gets back from raising
// code 0. Both handlers go with the task, so that a task started again has
// handlers again.
static void code_0_starts_over_handler_and_its_handler_ends_the_task(void) {
  s_defined = E_SYS;
  s_enabled = E_SYS;
  reset_log();
  s_raised_code_0 = E_SYS;
  s_reached = 0;
  const ID id = create_dormant_task(raise_code_2_for_nested_handlers, TA_RNG1);

  // The task outranks the case, so it has ended when tk_sta_tsk() returns.
  const ER started = tk_sta_tsk(id, 0);
  T_RTSK ended;
  const ER referred = tk_ref_tsk(id, &ended);
  const UINT runs_in_first_run = s_log_count;
  const ER started_again = tk_sta_tsk(id, 0);
  const UINT runs_in_both_runs = s_log_count;

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX(TTS_DMT, ended.tskstat);
  TEST_ASSERT_EQUAL_UINT(2, runs_in_first_run);
  TEST_ASSERT_EQUAL(E_OK, started_again);
  TEST_ASSERT_EQUAL_UINT(4, runs_in_both_runs);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL_INT(2, s_codes[0]);
  TEST_ASSERT_EQUAL_INT(0, s_codes[1]);
  TEST_ASSERT_EQUAL_INT(2, s_codes[2]);
  TEST_ASSERT_EQUAL_INT(0, s_codes[3]);
  TEST_ASSERT_EQUAL(E_CTX, s_ended[1]);
  TEST_ASSERT_EQUAL(E_CTX, s_ended[3]);
  TEST_ASSERT_EQUAL(E_SYS, s_raised_code_0);
  TEST_ASSERT_EQUAL_UINT(0, s_reached);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile ER s_raised_code_3;
static volatile ER s_dispatch_disabled;
static volatile ER s_dispatch_enabled;
static volatile UINT s_log_when_end_returned;
static volatile ER s_referred_system;
static volatile UINT s_state_in_handler_of_code_3;

// The handler of code 7 raises code 3 on its own task, which waits for it, and
// then ends itself by tk_end_tex(TRUE) with dispatch disabled. The handler of
// code 3 starts before that call returns, and records the state of the system.
static void end_handler_with_dispatch_disabled(INT texcd) {
  const UINT n = s_log_count;
  s_codes[n] = texcd;
  s_log_count = n + 1;
  if (texcd == 7) {
    s_raised_code_3 = tk_ras_tex(TSK_SELF, 3);
    s_dispatch_disabled = tk_dis_dsp();
    s_ended[n] = tk_end_tex(TRUE);
    s_log_when_end_returned = s_log_count;
    s_dispatch_enabled = tk_ena_dsp();
    return;
  }
  T_RSYS rsys = {.sysstat = 0xdeadbeef};
  s_referred_system = tk_ref_sys(&rsys);
  s_state_in_handler_of_code_3 = rsys.sysstat;
  s_ended[n] = tk_end_tex(FALSE);
}

static CONST T_DTEX s_ending_with_dispatch_disabled = {
    .texatr = TA_HLNG, .texhdr = (FP)end_handler_with_dispatch_disabled};

static void sleep_with_handler_that_ends_with_dispatch_disabled(INT stacd,
                                                                void *exinf) {
  (void)stacd;
  (void)exinf;
  s_defined = tk_def_tex(TSK_SELF, &s_ending_with_dispatch_disabled);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_3 | CODE_7);
  s_slept = tk_slp_tsk(TMO_FEVR);
  s_log_when_slept = s_log_count;
  ++s_runs;
}

// A task with dispatch disabled still runs, so its handlers start. The pending
// code that tk_end_tex(TRUE) leaves starts a handler before the call returns,
// and that handler runs with dispatch still disabled.
static void
tk_end_tex_true_with_dispatch_disabled_starts_pending_handler_before_it_returns(
    void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_slept = E_SYS;
  reset_log();
  s_log_when_slept = 0xdeadbeef;
  s_raised_code_3 = E_SYS;
  s_dispatch_disabled = E_SYS;
  s_dispatch_enabled = E_SYS;
  s_log_when_end_returned = 0xdeadbeef;
  s_referred_system = E_SYS;
  s_state_in_handler_of_code_3 = 0xdeadbeef;
  const ID id = create_dormant_task(
      sleep_with_handler_that_ends_with_dispatch_disabled, TA_RNG1);
  // The task outranks the case, so it sleeps when tk_sta_tsk() returns.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  const ER raised = tk_ras_tex(id, 7);
  // The task outranks the case, so it has ended when tk_wup_tsk() returns.
  const ER woken = tk_wup_tsk(id);

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, raised);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL(E_OK, s_raised_code_3);
  TEST_ASSERT_EQUAL(E_OK, s_dispatch_disabled);
  TEST_ASSERT_EQUAL_UINT(2, s_log_count);
  TEST_ASSERT_EQUAL_INT(7, s_codes[0]);
  TEST_ASSERT_EQUAL_INT(3, s_codes[1]);
  TEST_ASSERT_EQUAL_INT(3, s_ended[0]);
  TEST_ASSERT_EQUAL_INT(0, s_ended[1]);
  TEST_ASSERT_EQUAL_UINT(2, s_log_when_end_returned);
  TEST_ASSERT_EQUAL(E_OK, s_referred_system);
  TEST_ASSERT_EQUAL_HEX(TSS_DDSP, s_state_in_handler_of_code_3);
  TEST_ASSERT_EQUAL(E_OK, s_dispatch_enabled);
  TEST_ASSERT_EQUAL(E_OK, s_slept);
  TEST_ASSERT_EQUAL_UINT(2, s_log_when_slept);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile UINT s_log_after_raise;
static volatile UINT s_pendtex_after_raise;

// Records its code and returns, without tk_end_tex().
static void return_without_ending(INT texcd) {
  const UINT n = s_log_count;
  s_codes[n] = texcd;
  s_log_count = n + 1;
}

static CONST T_DTEX s_returning = {.texatr = TA_HLNG,
                                   .texhdr = (FP)return_without_ending};

// Sleeps, and raises code 5 on itself once the handler of code 3 has run and
// returned.
static void sleep_with_handler_that_returns_without_ending(INT stacd,
                                                           void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTEX rtex = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  s_defined = tk_def_tex(TSK_SELF, &s_returning);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_3 | CODE_5);
  s_slept = tk_slp_tsk(TMO_FEVR);
  s_log_when_slept = s_log_count;
  s_raised = tk_ras_tex(TSK_SELF, 5);
  s_log_after_raise = s_log_count;
  s_pendtex_after_raise =
      tk_ref_tex(TSK_SELF, &rtex) == E_OK ? rtex.pendtex : 0xdeadbeef;
  ++s_runs;
}

// Only tk_end_tex() ends a handler. One that returns without it is still the
// handler that runs, so a code that the task raises on itself afterwards waits,
// and the end of the task drops it.
static void
handler_that_returns_without_tk_end_tex_still_holds_back_codes_raised_after_it(
    void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_slept = E_SYS;
  s_raised = E_SYS;
  reset_log();
  s_log_when_slept = 0xdeadbeef;
  s_log_after_raise = 0xdeadbeef;
  s_pendtex_after_raise = 0xdeadbeef;
  const ID id = create_dormant_task(
      sleep_with_handler_that_returns_without_ending, TA_RNG1);
  // The task outranks the case, so it sleeps when tk_sta_tsk() returns.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  const ER raised = tk_ras_tex(id, 3);
  // The task outranks the case, so it has ended when tk_wup_tsk() returns.
  const ER woken = tk_wup_tsk(id);
  T_RTEX ended = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred = tk_ref_tex(id, &ended);

  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL(E_OK, raised);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL(E_OK, s_slept);
  TEST_ASSERT_EQUAL_UINT(1, s_log_when_slept);
  TEST_ASSERT_EQUAL(E_OK, s_raised);
  TEST_ASSERT_EQUAL_UINT(1, s_log_after_raise);
  TEST_ASSERT_EQUAL_HEX32(CODE_5, s_pendtex_after_raise);
  TEST_ASSERT_EQUAL_UINT(1, s_log_count);
  TEST_ASSERT_EQUAL_INT(3, s_codes[0]);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX32(0, ended.pendtex);
  TEST_ASSERT_EQUAL_HEX32(0, ended.texmask);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static ID s_first_flag;
static ID s_second_flag;
static volatile ER s_waited;
static volatile UINT s_pattern;
static volatile ER s_handler_waited;
static volatile UINT s_handler_pattern;

// Waits for the second flag, and records what that wait returned.
static void wait_for_second_flag(INT texcd) {
  UINT ptn = 0xdeadbeef;
  record_code(texcd);
  s_handler_waited = tk_wai_flg(s_second_flag, 0x02, TWF_ANDW, &ptn, TMO_FEVR);
  s_handler_pattern = ptn;
}

static CONST T_DTEX s_waiting_for_second_flag = {
    .texatr = TA_HLNG, .texhdr = (FP)wait_for_second_flag};

// Waits for the first flag, with a handler that waits for the second one, and
// records what its own wait returned.
static void
wait_for_first_flag_with_handler_that_waits_for_second(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  UINT ptn = 0xdeadbeef;
  s_defined = tk_def_tex(TSK_SELF, &s_waiting_for_second_flag);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_2);
  s_waited = tk_wai_flg(s_first_flag, 0x01, TWF_ANDW, &ptn, TMO_FEVR);
  s_pattern = ptn;
  ++s_runs;
}

// The pattern that ends a wait for an event flag is part of what the wait call
// returns. The handler that starts when that wait has ended waits for a second
// flag and gets another pattern, and the first call still returns the pattern
// of its own flag once the handler has returned.
static void
tk_wai_flg_returns_pattern_of_its_flag_after_handler_waited_for_another_flag(
    void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_waited = E_SYS;
  s_pattern = 0xdeadbeef;
  s_handler_waited = E_SYS;
  s_handler_pattern = 0xdeadbeef;
  s_handler_runs = 0;
  s_handler_code = -1;
  s_first_flag =
      tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WSGL, .iflgptn = 0});
  s_second_flag =
      tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WSGL, .iflgptn = 0});
  TEST_ASSERT_GREATER_THAN(0, s_first_flag);
  TEST_ASSERT_GREATER_THAN(0, s_second_flag);
  const ID id = create_dormant_task(
      wait_for_first_flag_with_handler_that_waits_for_second, TA_RNG1);
  // The task outranks the case, so it waits when tk_sta_tsk() returns.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  const ER raised = tk_ras_tex(id, 2);
  // The task runs ahead of the case: the handler starts and waits.
  const ER set_first = tk_set_flg(s_first_flag, 0x11);
  const UINT runs_while_it_waits = s_handler_runs;
  T_RTSK waiting;
  const ER referred = tk_ref_tsk(id, &waiting);
  // The task outranks the case, so it has ended when tk_set_flg() returns.
  const ER set_second = tk_set_flg(s_second_flag, 0x22);

  const ER deleted = tk_del_tsk(id);
  const ER deleted_first = tk_del_flg(s_first_flag);
  const ER deleted_second = tk_del_flg(s_second_flag);
  TEST_ASSERT_EQUAL(E_OK, raised);
  TEST_ASSERT_EQUAL(E_OK, set_first);
  TEST_ASSERT_EQUAL_UINT(1, runs_while_it_waits);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, waiting.tskstat);
  TEST_ASSERT_EQUAL_HEX(TTW_FLG, waiting.tskwait);
  TEST_ASSERT_EQUAL_INT(s_second_flag, waiting.wid);
  TEST_ASSERT_EQUAL(E_OK, set_second);
  TEST_ASSERT_EQUAL_UINT(1, s_runs);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL_UINT(1, s_handler_runs);
  TEST_ASSERT_EQUAL_INT(2, s_handler_code);
  TEST_ASSERT_EQUAL(E_OK, s_handler_waited);
  TEST_ASSERT_EQUAL_HEX32(0x22, s_handler_pattern);
  TEST_ASSERT_EQUAL(E_OK, s_waited);
  TEST_ASSERT_EQUAL_HEX32(0x11, s_pattern);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_EQUAL(E_OK, deleted_first);
  TEST_ASSERT_EQUAL(E_OK, deleted_second);
}

static ID s_spinner;
static volatile UW s_spin_flag;
static volatile UB s_spin_arm;
static volatile UW s_changed_registers;
static volatile UB s_armed_when_raised;
static volatile UINT s_log_when_raised_again;

enum { SPIN_MS = DELAY_MS * 20 };

// Spins with a pattern in every register that a trap could change, until the
// raiser lets it go, and records which of them changed. Its handler takes in
// codes, and here none is left to take in.
static void spin_with_handler_that_takes_in_codes(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  s_defined = tk_def_tex(TSK_SELF, &s_taking_in);
  s_enabled = tk_ena_tex(TSK_SELF, CODE_2 | CODE_3);
  s_changed_registers = test_spin_with_registers(
      &s_spin_flag, test_mtime() + SPIN_MS * TEST_MTIME_PER_MS, &s_spin_arm, 1);
  ++s_runs;
}

// Raises code 2 for the spinner and waits, then raises code 3, lets the spinner
// go and ends. The spinner gets the processor back once by the wait and once by
// the end of the raiser.
static void raise_codes_for_spinner(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  (void)tk_dly_tsk(DELAY_MS);
  s_armed_when_raised = s_spin_arm;
  s_raised = tk_ras_tex(s_spinner, 2);
  (void)tk_dly_tsk(DELAY_MS);
  s_log_when_raised_again = s_log_count;
  s_raised_again = tk_ras_tex(s_spinner, 3);
  s_spin_flag = 1;
}

// A task that a higher one preempts in the middle of its code runs the handler
// of a code raised meanwhile once it has the processor back, and goes on with
// every register as it was. The raiser gives it the processor back in the two
// ways that start a handler: it waits after the first code and ends after the
// second.
static void
preempted_task_with_raised_codes_runs_handlers_and_keeps_every_register(void) {
  s_runs = 0;
  s_defined = E_SYS;
  s_enabled = E_SYS;
  s_raised = E_SYS;
  s_raised_again = E_SYS;
  reset_log();
  s_log_when_raised_again = 0xdeadbeef;
  s_armed_when_raised = 0;
  s_spin_flag = 0;
  s_spin_arm = 0;
  s_changed_registers = 0xdeadbeef;
  const ID raiser = create_dormant_task(raise_codes_for_spinner, TA_RNG1);
  s_spinner = create_task_on(spin_with_handler_that_takes_in_codes, TA_RNG1,
                             SPINNER_PRIORITY, s_spinner_stack,
                             sizeof(s_spinner_stack));

  // The raiser outranks the case, so it waits when tk_sta_tsk() returns.
  const ER started_raiser = tk_sta_tsk(raiser, 0);
  // The spinner outranks the case too, so both have ended when tk_sta_tsk()
  // returns.
  const ER started_spinner = tk_sta_tsk(s_spinner, 0);

  const ER deleted_raiser = tk_del_tsk(raiser);
  const ER deleted_spinner = tk_del_tsk(s_spinner);
  TEST_ASSERT_EQUAL(E_OK, started_raiser);
  TEST_ASSERT_EQUAL(E_OK, started_spinner);
  TEST_ASSERT_EQUAL_UINT(1, s_runs);
  TEST_ASSERT_EQUAL(E_OK, s_defined);
  TEST_ASSERT_EQUAL(E_OK, s_enabled);
  TEST_ASSERT_EQUAL_UINT(1, s_armed_when_raised);
  TEST_ASSERT_EQUAL(E_OK, s_raised);
  TEST_ASSERT_EQUAL_UINT(1, s_log_when_raised_again);
  TEST_ASSERT_EQUAL(E_OK, s_raised_again);
  TEST_ASSERT_EQUAL_UINT(2, s_log_count);
  TEST_ASSERT_EQUAL_INT(2, s_codes[0]);
  TEST_ASSERT_EQUAL_INT(3, s_codes[1]);
  TEST_ASSERT_EQUAL_INT(0, s_ended[0]);
  TEST_ASSERT_EQUAL_INT(0, s_ended[1]);
  TEST_ASSERT_EQUAL_HEX32(0, s_changed_registers);
  TEST_ASSERT_EQUAL(E_OK, deleted_raiser);
  TEST_ASSERT_EQUAL(E_OK, deleted_spinner);
}

// tk_def_tex() refuses a task made with TA_RNG0, and a task made with any
// other level may have a handler.
static void
tk_def_tex_refuses_task_made_with_ta_rng0_and_accepts_ta_rng3(void) {
  const ID rng0 = create_dormant_task(never_run, TA_RNG0);
  const ID rng3 = create_dormant_task(never_run, TA_RNG3);

  const ER defined_rng0 = tk_def_tex(rng0, &s_dtex);
  const ER removed_rng0 = tk_def_tex(rng0, NULL);
  const ER enabled_rng0 = tk_ena_tex(rng0, CODE_0);
  const ER defined_rng3 = tk_def_tex(rng3, &s_dtex);
  const ER enabled_rng3 = tk_ena_tex(rng3, CODE_0);

  const ER deleted_rng0 = tk_del_tsk(rng0);
  const ER deleted_rng3 = tk_del_tsk(rng3);
  TEST_ASSERT_EQUAL(E_OBJ, defined_rng0);
  TEST_ASSERT_EQUAL(E_OBJ, removed_rng0);
  TEST_ASSERT_EQUAL(E_NOEXS, enabled_rng0);
  TEST_ASSERT_EQUAL(E_OK, defined_rng3);
  TEST_ASSERT_EQUAL(E_OK, enabled_rng3);
  TEST_ASSERT_EQUAL(E_OK, deleted_rng0);
  TEST_ASSERT_EQUAL(E_OK, deleted_rng3);
}

// An alarm handler calls each of the five calls for a task that has a handler,
// and for TSK_SELF, which is no task in a handler.
enum { ALARM_MS = 50, CALL_COUNT = 5 };
static const char *const CALL_NAMES[CALL_COUNT] = {
    "tk_def_tex", "tk_ena_tex", "tk_dis_tex", "tk_ref_tex", "tk_ras_tex"};

static ID s_target;
static volatile BOOL s_handler_done;
static volatile ER s_for_target[CALL_COUNT];
static volatile ER s_for_self[CALL_COUNT];

static void call_all(ID tskid, volatile ER *results) {
  T_RTEX rtex;
  results[0] = tk_def_tex(tskid, &s_dtex);
  results[1] = tk_ena_tex(tskid, CODE_2);
  results[2] = tk_dis_tex(tskid, CODE_0);
  results[3] = tk_ref_tex(tskid, &rtex);
  results[4] = tk_ras_tex(tskid, 0);
}

static void call_all_in_handler(void *exinf) {
  (void)exinf;
  call_all(s_target, s_for_target);
  call_all(TSK_SELF, s_for_self);
  s_handler_done = TRUE;
}

// The calls are refused, and the codes of the task stay as they were.
static void
task_exception_calls_in_alarm_handler_return_e_ctx_and_refuse_tsk_self(void) {
  for (UINT i = 0; i < CALL_COUNT; ++i) {
    s_for_target[i] = E_SYS;
    s_for_self[i] = E_SYS;
  }
  s_handler_done = FALSE;
  s_target = create_dormant_task(never_run, TA_RNG1);
  TEST_ASSERT_EQUAL(E_OK, tk_def_tex(s_target, &s_dtex));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_tex(s_target, CODE_0));
  CONST T_CALM pk = {
      .exinf = NULL, .almatr = TA_HLNG, .almhdr = (FP)call_all_in_handler};
  const ID almid = tk_cre_alm(&pk);
  TEST_ASSERT_GREATER_THAN(0, almid);

  const ER started = tk_sta_alm(almid, ALARM_MS);
  const BOOL done = TEST_WAIT_UNTIL(s_handler_done, ALARM_MS * 20);

  T_RTEX rtex = {.pendtex = 0xdeadbeef, .texmask = 0xdeadbeef};
  const ER referred = tk_ref_tex(s_target, &rtex);
  const ER deleted_alarm = tk_del_alm(almid);
  const ER deleted_task = tk_del_tsk(s_target);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_TRUE_MESSAGE(done, "the alarm handler did not run");
  for (UINT i = 0; i < CALL_COUNT; ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(E_CTX, s_for_target[i], CALL_NAMES[i]);
    TEST_ASSERT_EQUAL_MESSAGE(E_ID, s_for_self[i], CALL_NAMES[i]);
  }
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX32(CODE_0, rtex.texmask);
  TEST_ASSERT_EQUAL_HEX32(0, rtex.pendtex);
  TEST_ASSERT_EQUAL(E_OK, deleted_alarm);
  TEST_ASSERT_EQUAL(E_OK, deleted_task);
}

static const test_case_t s_cases[] = {
    CASE(tk_ena_tex_and_tk_dis_tex_change_texmask_of_tk_ref_tex_and_tk_ref_tsk),
    CASE(
        tk_ras_tex_keeps_enabled_codes_of_task_that_sleeps_and_ignores_the_others),
    CASE(tk_ras_tex_on_calling_task_runs_handler_before_it_returns),
    CASE(
        task_with_code_raised_while_it_sleeps_runs_handler_before_wait_call_returns),
    CASE(
        task_with_code_raised_while_it_sleeps_runs_handler_when_timer_ends_the_wait),
    CASE(
        tk_end_tex_false_takes_in_pending_codes_lowest_first_and_ends_handler_when_none_is_left),
    CASE(code_0_starts_over_handler_and_its_handler_ends_the_task),
    CASE(
        tk_end_tex_true_with_dispatch_disabled_starts_pending_handler_before_it_returns),
    CASE(
        handler_that_returns_without_tk_end_tex_still_holds_back_codes_raised_after_it),
    CASE(
        tk_wai_flg_returns_pattern_of_its_flag_after_handler_waited_for_another_flag),
    CASE(
        preempted_task_with_raised_codes_runs_handlers_and_keeps_every_register),
    CASE(tk_ext_tsk_removes_handler_and_enabled_codes_of_task),
    CASE(tk_def_tex_refuses_task_made_with_ta_rng0_and_accepts_ta_rng3),
    CASE(
        task_exception_calls_in_alarm_handler_return_e_ctx_and_refuse_tsk_self),
};

TEST_SUITE_MAIN("task-exception", s_cases, 5000)
