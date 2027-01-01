/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The task register calls on the target, where a task really runs on the
// registers that tk_set_reg() gives it and where the registers that
// tk_get_reg() reads are the ones the task had when it stopped. The PC tests
// check what the calls return and refuse, but never run a task on. The same
// goes for td_get_reg() and td_set_reg() from a handler of the task-independent
// portion, which a real interrupt calls, and for the td_ref_ calls that a
// debugger makes there. Every case ends the tasks it made.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { HIGH_PRIORITY = 2, LOW_PRIORITY = 6 };
_Static_assert(HIGH_PRIORITY < TEST_CASE_PRIORITY,
               "a task of HIGH_PRIORITY must run before its parent resumes");
_Static_assert(LOW_PRIORITY > TEST_CASE_PRIORITY,
               "a task of LOW_PRIORITY must wait until its parent blocks");

static _Alignas(16) UW s_stack[TEST_STACK_WORDS];

static ID create_child(FP entry, PRI priority, void *exinf) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = exinf,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = entry,
                                     .itskpri = priority,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static UW stack_top(void) { return (UW)s_stack + sizeof(s_stack); }

// ---- A task that has not run
// ---------------------------------------------------------

static volatile UW s_first_stacd;
static volatile UW s_first_exinf;
static volatile UW s_second_stacd;
static volatile UW s_second_exinf;
static volatile UW s_first_ran;
static volatile UW s_second_ran;

static void first_entry(INT stacd, void *exinf) {
  s_first_stacd = (UW)stacd;
  s_first_exinf = (UW)exinf;
  s_first_ran = 1;
}

static void second_entry(INT stacd, void *exinf) {
  s_second_stacd = (UW)stacd;
  s_second_exinf = (UW)exinf;
  s_second_ran = 1;
}

// The registers of a task that was started and has not run are those of its
// start. When another pc and other arguments are set, the task starts there
// with them, and ends when the function returns, as every task does.
static void
a_task_that_has_not_run_starts_where_and_with_what_it_was_given(void) {
  s_first_ran = s_second_ran = 0;
  const ID id = create_child((FP)first_entry, LOW_PRIORITY, (void *)0x1111);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 5));

  T_REGS regs;
  T_EIT eit;
  T_CREGS cregs;
  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(id, &regs, &eit, &cregs));
  TEST_ASSERT_EQUAL_HEX32(5, regs.a0);
  TEST_ASSERT_EQUAL_HEX32(0x1111, regs.a1);
  TEST_ASSERT_EQUAL_HEX32((UW)first_entry, eit.pc);
  TEST_ASSERT_EQUAL_HEX32((UW)tk_ext_tsk, regs.ra);
  TEST_ASSERT_EQUAL_HEX32(stack_top(), cregs.sp);

  // A register keeps all of its bits through both calls. No code is at the
  // address, and the next call replaces it before the task runs.
  const T_REGS start = regs;
  const tkm_ureg wide = (tkm_ureg)0x5ca1000213579bdeu;
  TEST_ASSERT_EQUAL(
      E_OK, tk_set_reg(id, &(T_REGS){.ra = wide, .a0 = wide, .t6 = wide},
                       &(T_EIT){.pc = wide}, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(id, &regs, &eit, NULL));
  TEST_ASSERT_TRUE(regs.ra == wide && regs.a0 == wide && regs.t6 == wide);
  TEST_ASSERT_TRUE(eit.pc == wide);

  regs = start;
  regs.a0 = 77;
  regs.a1 = 0x5555;
  eit.pc = (UW)second_entry;
  TEST_ASSERT_EQUAL(E_OK, tk_set_reg(id, &regs, &eit, &cregs));

  // The task is below the case: it runs when the case sleeps.
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_second_ran != 0, 1000));
  const BOOL dormant = TEST_WAIT_UNTIL(test_task_state(id) == TTS_DMT, 1000);
  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_TRUE(dormant);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_EQUAL_HEX32(0, s_first_ran);
  TEST_ASSERT_EQUAL_HEX32(77, s_second_stacd);
  TEST_ASSERT_EQUAL_HEX32(0x5555, s_second_exinf);
}

// ---- A task that waits
// -------------------------------------------------------------

static volatile tkm_ureg s_seen;
static volatile UW s_woke;
static volatile UW s_sleeper_sp;

// s2 is a register that a task switch has to keep: the task puts a value in it,
// sleeps, and reads it back. The clobber makes the compiler keep its own use of
// s2 out of the way, and nothing of the task lives in s2 across the call.
// On RV64 the upper half of the values differs from a sign-extended lower half.
#define SLEEPER_VALUE ((tkm_ureg)0x5ca100012468ace0u)
#define WOKEN_VALUE ((tkm_ureg)0x5ca1000213579bdfu)

static void sleeper(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  tkm_ureg seen;
  s_sleeper_sp = test_read_sp();
  __asm__ volatile("mv s2, %0" ::"r"(SLEEPER_VALUE) : "s2");
  (void)tk_slp_tsk(TMO_FEVR);
  __asm__ volatile("mv %0, s2" : "=r"(seen));
  s_seen = seen;
  s_woke = 1;
}

// A task that sleeps has saved the registers it had: tk_get_reg() reads them,
// the sp a little below the one the task had before the call, and the pc in the
// call. tk_set_reg() gives back what was read, which the task can only go on
// with if the pc is the one it needs (the sp is checked, not written), and
// changes one register, which the task wakes with.
static void
a_task_that_sleeps_has_and_wakes_with_the_registers_it_is_given(void) {
  s_seen = 0;
  s_woke = 0;
  const ID id = create_child((FP)sleeper, HIGH_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));

  T_REGS regs;
  T_EIT eit;
  T_CREGS cregs;
  TEST_ASSERT_EQUAL(E_OK, tk_get_reg(id, &regs, &eit, &cregs));
  TEST_ASSERT_TRUE(regs.s2 == SLEEPER_VALUE);
  TEST_ASSERT_NOT_EQUAL((UW)sleeper, eit.pc);
  TEST_ASSERT_TRUE_MESSAGE(cregs.sp <= s_sleeper_sp &&
                               cregs.sp + 512 > s_sleeper_sp,
                           "the sp is that of the sleep, in the stack");

  regs.s2 = WOKEN_VALUE;
  TEST_ASSERT_EQUAL(E_OK, tk_set_reg(id, &regs, &eit, &cregs));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));

  // The task outranks the case: it has run on and ended.
  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL_UINT(1, s_woke);
  TEST_ASSERT_TRUE(s_seen == WOKEN_VALUE);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

// ---- A handler
// ---------------------------------------------------------------------

static volatile ER s_handler_get;
static volatile ER s_handler_set;
static volatile ID s_handler_target;

static void register_handler(void *exinf) {
  (void)exinf;
  T_REGS regs;
  T_EIT eit = {.pc = 0};
  s_handler_get = tk_get_reg(s_handler_target, &regs, &eit, NULL);
  s_handler_set = tk_set_reg(s_handler_target, &regs, &eit, NULL);
}

static void a_handler_of_the_task_independent_portion_is_refused(void) {
  s_handler_get = s_handler_set = E_SYS;
  const ID id = create_child((FP)sleeper, HIGH_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  s_handler_target = id;
  const ID alm =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)register_handler});
  TEST_ASSERT_GREATER_THAN(0, alm);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(alm, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_handler_get != E_SYS, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(alm));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
  TEST_ASSERT_EQUAL_INT(E_CTX, s_handler_get);
  TEST_ASSERT_EQUAL_INT(E_CTX, s_handler_set);
}

static volatile ER s_td_get;
static volatile ER s_td_set;
static volatile ER s_td_self;
static volatile ER s_td_interrupted;
static volatile tkm_ureg s_td_read_s2;

enum { TD_SET_VALUE = 0x0badf00d };

static void debugger_handler(void *exinf) {
  (void)exinf;
  T_REGS regs;
  T_EIT eit;
  T_CREGS cregs;
  s_td_get = td_get_reg(s_handler_target, &regs, &eit, &cregs);
  s_td_read_s2 = regs.s2;
  regs.s2 = TD_SET_VALUE;
  s_td_set = td_set_reg(s_handler_target, &regs, &eit, &cregs);
  s_td_self = td_get_reg(TSK_SELF, &regs, &eit, &cregs);
  // The task the handler interrupted is the one that runs.
  s_td_interrupted = td_get_reg(tk_get_tid(), &regs, &eit, &cregs);
}

// A debugger calls td_get_reg() and td_set_reg() from an interrupt handler: the
// calls work on a task that waits, which then wakes with what was set, and
// refuse the task that the handler interrupted.
static void
a_handler_of_the_task_independent_portion_can_use_the_td_calls(void) {
  s_td_get = s_td_set = s_td_self = s_td_interrupted = E_SYS;
  s_seen = 0;
  s_woke = 0;
  const ID id = create_child((FP)sleeper, HIGH_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));
  s_handler_target = id;
  const ID alm =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)debugger_handler});
  TEST_ASSERT_GREATER_THAN(0, alm);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(alm, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_td_interrupted != E_SYS, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(alm));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  const ER deleted = tk_del_tsk(id);
  TEST_ASSERT_EQUAL_INT(E_OK, s_td_get);
  TEST_ASSERT_TRUE(s_td_read_s2 == SLEEPER_VALUE);
  TEST_ASSERT_EQUAL_INT(E_OK, s_td_set);
  TEST_ASSERT_EQUAL_INT(E_ID, s_td_self);
  TEST_ASSERT_EQUAL_INT(E_OBJ, s_td_interrupted);
  TEST_ASSERT_EQUAL_UINT(1, s_woke);
  TEST_ASSERT_EQUAL_HEX32(TD_SET_VALUE, s_seen);
  TEST_ASSERT_EQUAL(E_OK, deleted);
}

static volatile ER s_ref_tk_mtx;
static volatile ER s_ref_mtx;
static volatile ER s_ref_tsk;
static volatile ER s_ref_self;
static volatile ER s_ref_sys;
static volatile ID s_ref_holder;
static volatile ID s_ref_mtxid;
static volatile UW s_ref_stksz;
static volatile UW s_ref_istack;
static volatile UW s_ref_task;
static volatile UW s_ref_tskstat;
static volatile UW s_ref_sysstat;

static void state_handler(void *exinf) {
  (void)exinf;
  TD_RMTX rmtx = {0};
  TD_RTSK rtsk = {0};
  TD_RSYS rsys = {0};
  s_ref_tk_mtx = tk_ref_mtx(s_ref_mtxid, &rmtx);
  s_ref_mtx = td_ref_mtx(s_ref_mtxid, &rmtx);
  s_ref_holder = rmtx.htsk;
  s_ref_tsk = td_ref_tsk(s_handler_target, &rtsk);
  s_ref_task = (UW)rtsk.task;
  s_ref_stksz = (UW)rtsk.stksz;
  s_ref_istack = (UW)rtsk.istack;
  s_ref_tskstat = rtsk.tskstat;
  s_ref_self = td_ref_tsk(TSK_SELF, &rtsk);
  s_ref_sys = td_ref_sys(&rsys);
  s_ref_sysstat = rsys.sysstat;
}

// A debugger calls td_ref_tsk(), td_ref_mtx() and td_ref_sys() from an
// interrupt handler. tk_ref_mtx() refuses the handler and td_ref_mtx() does
// not. The task that waits has the start address it was given and, as its
// stack, the buffer it was given.
static void
a_handler_of_the_task_independent_portion_can_use_the_td_ref_calls(void) {
  s_ref_tk_mtx = s_ref_mtx = s_ref_tsk = s_ref_self = s_ref_sys = E_SYS;
  const ID mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(mtxid, TMO_FEVR));
  s_ref_mtxid = mtxid;
  s_seen = 0;
  s_woke = 0;
  const ID id = create_child((FP)sleeper, HIGH_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));
  s_handler_target = id;
  const ID alm =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)state_handler});
  TEST_ASSERT_GREATER_THAN(0, alm);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(alm, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_ref_sys != E_SYS, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(alm));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL_INT(E_CTX, s_ref_tk_mtx);
  TEST_ASSERT_EQUAL_INT(E_OK, s_ref_mtx);
  TEST_ASSERT_EQUAL_INT(tk_get_tid(), s_ref_holder);
  TEST_ASSERT_EQUAL_INT(E_OK, s_ref_tsk);
  TEST_ASSERT_EQUAL_HEX32((UW)sleeper, s_ref_task);
  TEST_ASSERT_EQUAL_UINT(sizeof(s_stack), s_ref_stksz);
  TEST_ASSERT_EQUAL_HEX32(stack_top(), s_ref_istack);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, s_ref_tskstat);
  TEST_ASSERT_EQUAL_INT(E_ID, s_ref_self);
  TEST_ASSERT_EQUAL_INT(E_OK, s_ref_sys);
  TEST_ASSERT_EQUAL_UINT(TSS_INDP, s_ref_sysstat);
}

static const test_case_t s_cases[] = {
    CASE(a_task_that_has_not_run_starts_where_and_with_what_it_was_given),
    CASE(a_task_that_sleeps_has_and_wakes_with_the_registers_it_is_given),
    CASE(a_handler_of_the_task_independent_portion_is_refused),
    CASE(a_handler_of_the_task_independent_portion_can_use_the_td_calls),
    CASE(a_handler_of_the_task_independent_portion_can_use_the_td_ref_calls),
};

TEST_SUITE_MAIN("regops", s_cases, 5000)
