/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Which trap switches tasks. A task that a timer interrupt wakes must run after
// the switch made inside that timer trap, not after a second trap that the
// timer trap only requests (the machine software interrupt, MSIP). A task that
// wakes another by a call, or blocks, still switches in the software
// interrupt.
//
// schedule() is the one function that every task switch of the RV32 trap
// entries goes through. It is wrapped at link time (--wrap=schedule), and the
// wrapper keeps the mcause of the trap it runs in. A task that a trap switches
// to reads the value left by that switch, since no other switch can come
// between that one and the task's first instruction. A task that the end of
// another resumes is switched to without schedule() and reads an older value;
// none of the tasks that read it here is resumed that way.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "dispatch.h"
#include "qemu_virt.h"
#include "runner.h"

__typeof__(schedule) __real_schedule, __wrap_schedule;

enum {
  CHILD_PRIORITY = 2,
  SLEEPS = 4,
  // An odd number of ticks (40 ms is 4, plus one tick for the timer edge, see
  // tkmc_ms_to_ticks() in kernel/timer.h). The runner polls every other tick
  // (tk_dly_tsk(1) in test/runner.c), so two wake-ups an odd number of ticks
  // apart cannot both fall on a tick where the runner wakes too. If either
  // number changes so that every wake-up shares a tick, case 1 fails.
  SLEEP_MS = 40,
  LONG_SLEEP_MS = 1000, // The longest the child of case 2 may sleep.
  SPIN_MS = 2000        // The longest case 1 waits for its child.
};
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must preempt the case, to sleep before it goes on");

static volatile UW s_last_mcause;
static volatile UINT s_schedule_calls;

void *__wrap_schedule(void *sp) {
  const UW cause = test_read_mcause();
  s_last_mcause = cause;
  s_schedule_calls = s_schedule_calls + 1;
  return __real_schedule(sp);
}

static volatile BOOL s_done;
static volatile UW s_wake_cause[SLEEPS];

static BOOL wait_until_done(void) {
  UW start = test_mtime();
  while (!s_done) {
    if ((UW)(test_mtime() - start) > SPIN_MS * TEST_MTIME_PER_MS) {
      return FALSE;
    }
  }
  return TRUE;
}

static void timer_sleeping_child(void *arg) {
  (void)arg;
  for (UINT i = 0; i < SLEEPS; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(SLEEP_MS));
    s_wake_cause[i] = s_last_mcause;
  }
  s_done = TRUE;
  test_checkpoint();
}

// The case spins, so the timer trap that ends a sleep interrupts a task that
// the child outranks. The runner can wake in the same trap and run first, so
// not every wake-up has to be switched to in the timer trap; the sleeps are
// spaced so that it cannot be all of them.
static void timer_wake_switches_inside_timer_trap(void) {
  s_done = FALSE;
  test_spawn(timer_sleeping_child, CHILD_PRIORITY, NULL);
  TEST_ASSERT_TRUE_MESSAGE(wait_until_done(), "the child never finished");
  test_join_expect(1);

  UINT in_timer_trap = 0;
  for (UINT i = 0; i < SLEEPS; ++i) {
    TEST_ASSERT_TRUE_MESSAGE(s_wake_cause[i] == MCAUSE_TIMER ||
                                 s_wake_cause[i] == MCAUSE_SOFTWARE,
                             "a switch came from a trap other than the timer "
                             "or software interrupt");
    if (s_wake_cause[i] == MCAUSE_TIMER) {
      in_timer_trap += 1;
    }
  }
  TEST_ASSERT_GREATER_OR_EQUAL_UINT_MESSAGE(
      1, in_timer_trap, "no timer wake-up switched inside the timer trap");
}

static volatile UW s_cause_after_wakeup;

static void wakeup_sleeping_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(LONG_SLEEP_MS));
  s_cause_after_wakeup = s_last_mcause;
  test_checkpoint();
}

// The child is asleep when test_spawn() returns, since it outranks the case.
// tk_wup_tsk() asks for the switch with dispatch(), and the software interrupt
// takes it as soon as the call enables interrupts again.
static void tk_wup_tsk_dispatch_still_switches_in_software_interrupt(void) {
  s_cause_after_wakeup = 0;
  ID child = test_spawn(wakeup_sleeping_child, CHILD_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_HEX32(MCAUSE_SOFTWARE, s_cause_after_wakeup);
}

enum { NOTIFICATIONS = 1000, MIE_MTIE = 1u << 7 };

static volatile UINT s_notified;
static volatile ER s_wait_end;

static void notified_child(void *arg) {
  const ID semid = *(const ID *)arg;
  ER ercd;
  while ((ercd = tk_wai_sem(semid, 1, TMO_FEVR)) == E_OK) {
    s_notified = s_notified + 1;
  }
  s_wait_end = ercd;
  test_checkpoint();
}

// A signal to a waiting task of higher priority takes two software interrupts:
// one to that task, and one back when it waits again. A request that is lost
// leaves the task behind the case, and one that is served twice makes a third
// trap. The timer interrupt is off meanwhile, as it would add traps of its own;
// with it the runner cannot stop the case, which has no wait. Nothing is
// asserted before it is on again.
static void each_signal_makes_exactly_two_switches(void) {
  ID semid = tk_cre_sem(
      &(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = NOTIFICATIONS});
  TEST_ASSERT_GREATER_THAN(0, semid);
  s_notified = 0;
  s_wait_end = E_OK;
  test_spawn(notified_child, CHILD_PRIORITY, &semid);

  UINT refused = 0, behind = 0, not_two = 0;
  UW saved_mie;
  __asm__ volatile("csrrc %0, mie, %1"
                   : "=r"(saved_mie)
                   : "r"(MIE_MTIE)
                   : "memory");
  for (UINT i = 1; i <= NOTIFICATIONS; ++i) {
    const UINT calls = s_schedule_calls;
    refused += tk_sig_sem(semid, 1) != E_OK;
    behind += s_notified != i;
    not_two += s_schedule_calls - calls != 2;
  }
  __asm__ volatile("csrs mie, %0" ::"r"(saved_mie & MIE_MTIE) : "memory");

  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(semid));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_DLT, s_wait_end);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, refused, "a signal was refused");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, behind,
                                 "the woken task did not run before the case");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, not_two,
                                 "a signal did not make two switches");
}

// Every register that the trap frame holds, except ra, s0, a0 and a1, holds a
// value of its own, which ends in the number of the register in hexadecimal,
// for as long as a task spins. On RV64 the upper half has the number too, so
// that a trap that keeps only 32 bits of a register shows. a0 holds the address
// of the flag, then the count of the registers that differ at the end, and a1
// is a scratch.
#if __riscv_xlen == 64
#define PATTERN_VALUE(number) "0x5ca100" #number "a50000" #number
#else
#define PATTERN_VALUE(number) "0xa50000" #number
#endif
#define PATTERN_REGS(X)                                                        \
  X(t0, 05)                                                                    \
  X(t1, 06)                                                                    \
  X(t2, 07)                                                                    \
  X(s1, 09)                                                                    \
  X(a2, 0c)                                                                    \
  X(a3, 0d)                                                                    \
  X(a4, 0e)                                                                    \
  X(a5, 0f)                                                                    \
  X(a6, 10)                                                                    \
  X(a7, 11)                                                                    \
  X(s2, 12)                                                                    \
  X(s3, 13)                                                                    \
  X(s4, 14)                                                                    \
  X(s5, 15)                                                                    \
  X(s6, 16)                                                                    \
  X(s7, 17)                                                                    \
  X(s8, 18)                                                                    \
  X(s9, 19)                                                                    \
  X(s10, 1a)                                                                   \
  X(s11, 1b)                                                                   \
  X(t3, 1c)                                                                    \
  X(t4, 1d)                                                                    \
  X(t5, 1e)                                                                    \
  X(t6, 1f)

#define SET_PATTERN(reg, value) "li " #reg ", " PATTERN_VALUE(value) "\n"
#define COUNT_IF_CHANGED(reg, value)                                           \
  "li a1, " PATTERN_VALUE(value) "\n"                                          \
                                 "xor a1, a1, " #reg "\n"                      \
                                 "snez a1, a1\n"                               \
                                 "add a0, a0, a1\n"
#define CLOBBER(reg, value) #reg,

// The memory that the spinning task shares: the flag it waits for, and two
// counters that every pass of its loop raises one after the other. A resume at
// the wrong instruction repeats or skips a raise, and the counters then differ
// by the time the loop ends; a loop of two idempotent instructions would not
// show a resume address that was off by one.
enum { STATE_FLAG, STATE_COUNT_A, STATE_COUNT_B, STATE_WORDS };
static volatile UW s_state[STATE_WORDS];

// Returns the number of registers that changed while the task waited for the
// flag.
static UW spin_holding_registers(volatile UW *state) {
  register volatile UW *address __asm__("a0") = state;
  __asm__ volatile(
      PATTERN_REGS(SET_PATTERN) "1: lw a1, 4(a0)\n"
                                "addi a1, a1, 1\n"
                                "sw a1, 4(a0)\n"
                                "lw a1, 8(a0)\n"
                                "addi a1, a1, 1\n"
                                "sw a1, 8(a0)\n"
                                "lw a1, 0(a0)\n"
                                "beqz a1, 1b\n"
                                "li a0, 0\n" PATTERN_REGS(COUNT_IF_CHANGED)
      : "+r"(address)
      :
      : PATTERN_REGS(CLOBBER) "a1", "memory");
  return (UW)address;
}

static void flag_setting_child(void *arg) {
  (void)arg;
  ER ercd = tk_dly_tsk(SLEEP_MS);
  // Before the assert, so that a failure here ends the spin of the case.
  s_state[STATE_FLAG] = 1;
  TEST_ASSERT_EQUAL(E_OK, ercd);
  test_checkpoint();
}

// A timer trap that switches away must save the registers and the resume
// address of the task it interrupts, as the software interrupt does. The case
// is resumed by the end of the child (__launch_task, not a trap exit): the
// child outranks it and the runner cannot be ready while the child runs, so
// this is also the check of that path. Keep it so.
static void timer_preempted_task_resumes_intact(void) {
  for (UINT i = 0; i < STATE_WORDS; ++i) {
    s_state[i] = 0;
  }
  test_spawn(flag_setting_child, CHILD_PRIORITY, NULL);
  UW changed = spin_holding_registers(s_state);
  test_join_expect(1);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, changed,
                                 "registers changed across a switch");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      s_state[STATE_COUNT_A], s_state[STATE_COUNT_B],
      "an instruction ran twice or not at all after a resume");
}

// td_hok_dsp(): a switch calls stop() for the task that leaves and exec() for
// the one that starts, as a pair, whether schedule() makes it or the end of a
// task does. The routines only log: they run with dispatch disabled and
// interrupts off.
enum { HOOK_LOG_SIZE = 256 };
typedef struct {
  BOOL is_stop;
  ID tskid;
  UINT tskstat;
} hook_entry_t;
static volatile hook_entry_t s_hook_log[HOOK_LOG_SIZE];
static volatile UINT s_hook_count;
static volatile BOOL s_hook_saw_interrupts_on;

static void log_hook(BOOL is_stop, ID tskid, UINT tskstat) {
  UW mstatus;
  __asm__ volatile("csrr %0, mstatus" : "=r"(mstatus));
  if ((mstatus & (1u << 3)) != 0) {
    s_hook_saw_interrupts_on = TRUE;
  }
  const UINT i = s_hook_count++;
  if (i < HOOK_LOG_SIZE) {
    s_hook_log[i].is_stop = is_stop;
    s_hook_log[i].tskid = tskid;
    s_hook_log[i].tskstat = tskstat;
  }
}
// exec() sees the task that starts as the running one: the state it logs comes
// from td_ref_tsk(), which a debugger calls from a hook.
static void hook_exec(ID tskid) {
  TD_RTSK rtsk;
  log_hook(FALSE, tskid, td_ref_tsk(tskid, &rtsk) == E_OK ? rtsk.tskstat : 0);
}
static void hook_stop(ID tskid, UINT tskstat) {
  log_hook(TRUE, tskid, tskstat);
}

static void sleeping_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(LONG_SLEEP_MS));
  test_checkpoint();
}

// The child sleeps, is woken, and ends with tk_exd_tsk(): the hook sees it
// start, stop in the waiting state, start again and stop as a task that no
// longer exists, and every switch is a stop followed by the start of another
// task, also when a switch that was asked for is no longer needed. After
// td_hok_dsp(NULL) the hook is not called again.
static void dispatch_hook_reports_each_switch(void) {
  s_hook_count = 0;
  s_hook_saw_interrupts_on = FALSE;
  TEST_ASSERT_EQUAL(E_OK, td_hok_dsp(&(TD_HDSP){.exec = (FP)hook_exec,
                                                .stop = (FP)hook_stop}));
  ID child = test_spawn(sleeping_child, CHILD_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(child));
  test_join_expect(1);
  const UINT child_end = s_hook_count;

  // Waking a task that outranks this one asks for a switch, which suspending
  // the task takes back before interrupts are enabled again: the trap that
  // serves the request finds this task still the one to run.
  ID second = test_spawn(sleeping_child, CHILD_PRIORITY, NULL);
  UINT intsts;
  DI(intsts);
  ER woken = tk_wup_tsk(second);
  ER suspended = tk_sus_tsk(second);
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL(E_OK, suspended);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(2 * 10));
  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(second));
  test_join_expect(2);

  TEST_ASSERT_EQUAL(E_OK, td_hok_dsp(NULL));
  const UINT count = s_hook_count;
  TEST_ASSERT_FALSE_MESSAGE(s_hook_saw_interrupts_on,
                            "a hook ran with interrupts enabled");
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(3 * 10));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(count, s_hook_count,
                                 "the hook ran after it was cleared");

  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(HOOK_LOG_SIZE, count, "log full");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, count % 2, "a switch lacked its pair");
  for (UINT i = 0; i < count; i += 2) {
    TEST_ASSERT_TRUE_MESSAGE(s_hook_log[i].is_stop, "stop() comes first");
    TEST_ASSERT_FALSE_MESSAGE(s_hook_log[i + 1].is_stop, "exec() comes next");
    TEST_ASSERT_NOT_EQUAL_MESSAGE(s_hook_log[i].tskid, s_hook_log[i + 1].tskid,
                                  "a task was switched to itself");
    TEST_ASSERT_NOT_EQUAL_MESSAGE(TTS_RUN, s_hook_log[i].tskstat,
                                  "a task stopped while running");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RUN, s_hook_log[i + 1].tskstat,
                                   "a task started without running");
  }

  static const struct {
    BOOL is_stop;
    UINT tskstat;
  } want[] = {{FALSE, 0}, {TRUE, TTS_WAI}, {FALSE, 0}, {TRUE, TTS_NOEXS}};
  UINT seen = 0;
  for (UINT i = 0; i < child_end; ++i) {
    if (s_hook_log[i].tskid != child) {
      continue;
    }
    TEST_ASSERT_LESS_THAN_UINT_MESSAGE(4, seen, "too many hook calls");
    TEST_ASSERT_EQUAL_MESSAGE(want[seen].is_stop, s_hook_log[i].is_stop,
                              "child: stop/exec order");
    if (want[seen].is_stop) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(want[seen].tskstat, s_hook_log[i].tskstat,
                                     "child: state at stop");
    }
    ++seen;
  }
  TEST_ASSERT_EQUAL_UINT_MESSAGE(4, seen, "child: hook calls");
}

// Other tasks can issue calls between the two callbacks of this delay.
static volatile UINT s_delay_enters;
static volatile UINT s_delay_leaves;
static volatile ER s_delay_result;
static int s_delay_cookie;

static void *delay_enter(FN code, TD_CALINF *info, ...) {
  if (code != TFN_DLY_TSK_U) {
    return NULL;
  }
  __builtin_va_list args;
  __builtin_va_start(args, info);
  const RELTIM_U delay = __builtin_va_arg(args, RELTIM_U);
  __builtin_va_end(args);
  if (delay == 10001 && info != NULL && info->sp != NULL && info->pc != NULL) {
    ++s_delay_enters;
    return &s_delay_cookie;
  }
  return NULL;
}

static void delay_leave(FN code, INT result, void *cookie) {
  if (code == TFN_DLY_TSK_U && cookie == &s_delay_cookie) {
    ++s_delay_leaves;
    s_delay_result = result;
  }
}

static void svc_hook_keeps_the_cookie_across_a_task_switch(void) {
  s_delay_enters = s_delay_leaves = 0;
  s_delay_result = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, td_hok_svc(&(TD_HSVC){.enter = (FP)delay_enter,
                                                .leave = (FP)delay_leave}));
  const ER result = tk_dly_tsk_u(10001);
  TEST_ASSERT_EQUAL(E_OK, td_hok_svc(NULL));
  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL_UINT(1, s_delay_enters);
  TEST_ASSERT_EQUAL_UINT(1, s_delay_leaves);
  TEST_ASSERT_EQUAL(result, s_delay_result);
}

// A hook that replaces the pair during a call is the one that gets its leave.
// The cookie belongs to the installation that made it: a pair installed during
// the call never saw that call's enter and gets NULL, even when its enter is
// the same one.
static volatile UINT s_replacement_leaves;
static void *volatile s_replacement_cookie;
static TD_HSVC s_replacement;

static void replacement_leave(FN code, INT result, void *cookie) {
  (void)result;
  if (code == TFN_DLY_TSK_U) {
    ++s_replacement_leaves;
    s_replacement_cookie = cookie;
  }
}

static void *other_enter(FN code, TD_CALINF *info, ...) {
  (void)code;
  (void)info;
  return NULL;
}

enum { REPLACER_PRIORITY = TEST_CASE_PRIORITY + 1 };

static void replace_hook_while_the_case_delays(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, td_hok_svc(&s_replacement));
  test_checkpoint();
}

// Runs a delay under delay_enter and delay_leave, which a task of lower
// priority replaces with replacement_leave and replacement_enter, and checks
// what the delay itself shows of that.
static void delay_while_the_hook_is_replaced(FP replacement_enter) {
  s_delay_enters = s_delay_leaves = 0;
  s_replacement_leaves = 0;
  s_replacement_cookie = &s_delay_cookie;
  s_replacement =
      (TD_HSVC){.enter = replacement_enter, .leave = (FP)replacement_leave};
  test_spawn(replace_hook_while_the_case_delays, REPLACER_PRIORITY, NULL);
  TEST_ASSERT_EQUAL(E_OK, td_hok_svc(&(TD_HSVC){.enter = (FP)delay_enter,
                                                .leave = (FP)delay_leave}));
  const ER result = tk_dly_tsk_u(10001);
  TEST_ASSERT_EQUAL(E_OK, td_hok_svc(NULL));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL_UINT(1, s_delay_enters);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_delay_leaves,
                                 "the replaced leave was called");
  TEST_ASSERT_EQUAL_UINT(1, s_replacement_leaves);
}

static void
svc_hook_replaced_with_another_enter_during_a_call_gets_no_cookie(void) {
  delay_while_the_hook_is_replaced((FP)other_enter);
  TEST_ASSERT_NULL_MESSAGE(s_replacement_cookie,
                           "the new leave got the old enter's cookie");
}

static void
svc_hook_replaced_with_the_same_enter_during_a_call_gets_no_cookie(void) {
  delay_while_the_hook_is_replaced((FP)delay_enter);
  TEST_ASSERT_NULL_MESSAGE(s_replacement_cookie,
                           "the pair installed again got the old cookie");
}

static const test_case_t s_cases[] = {
    CASE(dispatch_hook_reports_each_switch),
    CASE(svc_hook_keeps_the_cookie_across_a_task_switch),
    CASE(svc_hook_replaced_with_another_enter_during_a_call_gets_no_cookie),
    CASE(svc_hook_replaced_with_the_same_enter_during_a_call_gets_no_cookie),
    CASE(timer_wake_switches_inside_timer_trap),
    CASE(tk_wup_tsk_dispatch_still_switches_in_software_interrupt),
    CASE(each_signal_makes_exactly_two_switches),
    CASE(timer_preempted_task_resumes_intact),
};

TEST_SUITE_MAIN("timer-switch", s_cases, 5000)
