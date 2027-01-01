/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>
#include <unity.h>

#include "asm/rv32/address.h"
#include "context.h"
#include "dispatch.h"
#include "finish.h"
#include "isr_probes.h"
#include "panic.h"
#include "putstring.h"
#include "qemu_virt.h"
#include "runner.h"

// The modes, by the name CMakeLists.txt passes as CONTEXT_TEST_MODE. Macros,
// not an enum, so that #if can test them. The order matters: the checks below
// compare against RET_TASK and RET_NO_CURRENT, and an odd mode ends with
// tk_exd_tsk().
#define LIVE_ISR 0
#define NO_CURRENT_WAIT 1
#define DI_EXT 2
#define DI_EXD 3
#define ISR_EXT 4
#define ISR_EXD 5
#define NO_CURRENT_EXT 6
#define NO_CURRENT_EXD 7
#define RET_TASK 8
#define RET_TASK_DI 9
#define RET_HLNG 10
#define RET_TIMER 11
#define RET_SOFTWARE 12
#define RET_ASM_TASK_DI 13
#define RET_NO_CURRENT 14
_Static_assert(CONTEXT_TEST_MODE >= LIVE_ISR &&
                   CONTEXT_TEST_MODE <= RET_NO_CURRENT,
               "unknown context fixture");

extern ID __real_tk_cre_tsk(CONST T_CTSK *packet);
extern void __real_tkmc_timer_handler(void);
__typeof__(schedule) __real_schedule, __wrap_schedule;
#if CONTEXT_TEST_MODE == RET_ASM_TASK_DI
extern void asm_task_di_ret_entry(void);
#endif

// The longest a case spins for an event that a trap or another task brings.
enum { SPIN_MS = 2000 };
enum {
  // The child of the ISR case runs as soon as it starts.
  CHILD_PRIORITY = 2,
  // The TA_ASM task of the RET_ASM_TASK_DI run, which usermain starts; it
  // ranks below the initial task, of priority 1, so it runs once usermain
  // sleeps.
  ASM_TASK_PRIORITY = 2,
};
_Static_assert(TEST_RUNNER_PRIORITY < CHILD_PRIORITY &&
                   CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must outrank the case and not the runner");
static ID gate;
static volatile BOOL armed, observed, child_done, child_in_isr;
static volatile ER child_result, notified;
static volatile UINT dispatches;
static volatile BOOL quiet_armed, quiet_seen;
static volatile UINT quiet_dispatches;
static TCB *expected_current;
static BOOL startup_probed;

static __attribute__((__noreturn__)) void fail(const char *reason) {
  test_fail("TASK CONTEXT :FAIL: ", reason);
}

// A probe step that cannot assert reports its failure as a reason.
static void require(const char *failure) {
  if (failure != NULL) {
    fail(failure);
  }
}

static __attribute__((__noreturn__)) void terminate_invalid(void) {
  isr_probes_capture();
  if (CONTEXT_TEST_MODE == DI_EXD || CONTEXT_TEST_MODE == ISR_EXD ||
      CONTEXT_TEST_MODE == NO_CURRENT_EXD) {
    tk_exd_tsk();
  } else {
    tk_ext_tsk();
  }
  fail("invalid termination returned");
}

__attribute__((__noreturn__)) void tkmc_context_panic(tkmc_context_api api) {
  if (CONTEXT_TEST_MODE >= RET_TASK) {
    tkmc_context_api expected = CONTEXT_TEST_MODE == RET_ASM_TASK_DI
                                    ? TKMC_CONTEXT_EXT_TSK
                                    : TKMC_CONTEXT_RET_INT;
    if (api != expected || tkmc_last_context_failure.api != expected ||
        tkmc_last_context_failure.error != E_CTX || test_irq_enabled() ||
        !isr_probes_unchanged()) {
      fail("invalid return context failure or state mismatch");
    }
    putstring("CONTEXT STOP OK\n");
    test_exit(0);
  }
  tkmc_context_api expected =
      CONTEXT_TEST_MODE % 2 ? TKMC_CONTEXT_EXD_TSK : TKMC_CONTEXT_EXT_TSK;
  if (CONTEXT_TEST_MODE < DI_EXT || api != expected ||
      tkmc_last_context_failure.api != expected ||
      tkmc_last_context_failure.error != E_CTX || test_irq_enabled() ||
      !isr_probes_unchanged()) {
    fail("wrong context failure or task state changed before stop");
  }
  putstring("CONTEXT STOP OK\n");
  test_exit(0);
}

void asm_task_di_ret_capture(void) { isr_probes_capture(); }

__attribute__((__noreturn__)) void tkmc_panic(tkm_ureg cause, tkm_ureg epc,
                                              tkm_ureg value) {
  (void)cause;
  (void)epc;
  (void)value;
  fail("unexpected CPU exception");
}

ID __wrap_tk_cre_tsk(CONST T_CTSK *packet) {
  if (!startup_probed) {
    startup_probed = TRUE;
    if (CONTEXT_TEST_MODE == NO_CURRENT_WAIT) {
      require(isr_probes_make_objects());
      require(isr_probes_waits());
      observed = TRUE;
    } else if (CONTEXT_TEST_MODE >= RET_NO_CURRENT) {
      isr_probes_capture();
      tk_ret_int();
      fail("tk_ret_int returned before current task existed");
    } else if (CONTEXT_TEST_MODE == NO_CURRENT_EXT ||
               CONTEXT_TEST_MODE == NO_CURRENT_EXD) {
      // Exercise current==NULL independently of the entry interrupt state.
      __asm__ volatile("csrw mie, zero" ::: "memory");
      EI(0);
      terminate_invalid();
    }
  }
  return __real_tk_cre_tsk(packet);
}

void *__wrap_schedule(void *sp) {
  if (!tkmc_in_isr()) {
    fail("dispatch entry missing ISR state");
  }
  ++dispatches;
  if (CONTEXT_TEST_MODE == RET_SOFTWARE) {
    isr_probes_capture();
    tk_ret_int();
    fail("tk_ret_int returned from software interrupt");
  }
  return __real_schedule(sp);
}

void __wrap_tkmc_timer_handler(void) {
  if (!tkmc_in_isr()) {
    fail("timer entry missing ISR state");
  }
  __real_tkmc_timer_handler();
  if (CONTEXT_TEST_MODE == RET_TIMER) {
    isr_probes_capture();
    tk_ret_int();
    fail("tk_ret_int returned from timer interrupt");
  }
  if (quiet_armed && current == expected_current && in_w(PROBE_MSIP) == 0) {
    quiet_armed = FALSE;
    quiet_dispatches = dispatches;
    quiet_seen = TRUE;
  }
  if (!armed || current != expected_current) {
    return;
  }
  armed = FALSE;
  if (CONTEXT_TEST_MODE == ISR_EXT || CONTEXT_TEST_MODE == ISR_EXD) {
    __asm__ volatile("csrw mie, zero" ::: "memory");
    EI(0);
    terminate_invalid();
  }
  require(isr_probes_run_handler_calls());
  notified = tk_sig_sem(gate, 1);
  if (child_done) {
    fail("child ran before ISR return");
  }
  observed = TRUE;
}

static void ret_int_hlng_handler(UINT intno) {
  (void)intno;
  out_b(UART_IER, 0);
  isr_probes_capture();
  tk_ret_int();
  fail("tk_ret_int returned from high-level handler");
}

static void child(void *arg) {
  (void)arg;
  child_result = tk_wai_sem(gate, 1, TMO_FEVR);
  child_in_isr = tkmc_in_isr();
  child_done = TRUE;
  test_checkpoint();
}

static void isr_context_compatible_calls_work_in_real_isr_then_dispatch(void) {
  require(isr_probes_make_objects());
  gate = tk_cre_sem(&(T_CSEM){.maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, gate);
  test_spawn(child, CHILD_PRIORITY, NULL);
  require(isr_probes_prepare(CHILD_PRIORITY));
  expected_current = current;
  UINT before = dispatches;
  armed = TRUE;
  UW started = test_mtime();
  while (!observed &&
         (UW)(test_mtime() - started) < SPIN_MS * TEST_MTIME_PER_MS) {
  }
  ER deleted = tk_del_sem(gate);
  test_join_expect(1);
  TEST_ASSERT_TRUE(observed);
  TEST_ASSERT_FALSE(tkmc_in_isr());
  TEST_ASSERT_EQUAL(E_OK, notified);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  // Before isr_probes_assert_effects(), whose start of a task dispatches too.
  TEST_ASSERT_GREATER_THAN(before, dispatches);
  isr_probes_assert_effects();
  TEST_ASSERT_TRUE(child_done);
  TEST_ASSERT_FALSE(child_in_isr);
  TEST_ASSERT_EQUAL(E_OK, child_result);

  // A dispatch clears its own ISR state too. Observe a timer return without
  // one in between, so that clear cannot hide a missing timer-exit clear.
  quiet_armed = TRUE;
  BOOL quiet_return = FALSE;
  started = test_mtime();
  while (!quiet_return &&
         (UW)(test_mtime() - started) < SPIN_MS * TEST_MTIME_PER_MS) {
    if (quiet_seen) {
      UINT saved;
      DI(saved);
      quiet_return = dispatches == quiet_dispatches;
      BOOL active = tkmc_in_isr();
      quiet_seen = FALSE;
      quiet_armed = !quiet_return;
      EI(saved);
      if (quiet_return) {
        TEST_ASSERT_FALSE(active);
      }
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(quiet_return,
                           "no timer return without dispatch observed");

  require(isr_probes_delete_objects());
}

#if CONTEXT_TEST_MODE == LIVE_ISR
static const test_case_t cases[] = {
    CASE(isr_context_compatible_calls_work_in_real_isr_then_dispatch),
};
TEST_SUITE_MAIN("task-context", cases, 4000)
#else
void usermain(int argument) {
  (void)argument;
  if (CONTEXT_TEST_MODE == NO_CURRENT_WAIT) {
    if (!observed || tkmc_in_isr()) {
      fail("prelaunch probe or ISR exit missing");
    }
    require(isr_probes_delete_objects());
    putstring("NO CURRENT WAIT OK\n");
    test_exit(0);
  }
  if (CONTEXT_TEST_MODE == NO_CURRENT_EXT ||
      CONTEXT_TEST_MODE == NO_CURRENT_EXD) {
    fail("prelaunch termination skipped");
  }
  if (CONTEXT_TEST_MODE == RET_TASK || CONTEXT_TEST_MODE == RET_TASK_DI) {
    if (CONTEXT_TEST_MODE == RET_TASK_DI) {
      UINT ignored;
      DI(ignored);
    }
    isr_probes_capture();
    tk_ret_int();
    fail("tk_ret_int returned from task context");
  }
#if CONTEXT_TEST_MODE == RET_ASM_TASK_DI
  {
    static _Alignas(16) UW stack[128 * TEST_STACK_SCALE];
    ID id = tk_cre_tsk(&(T_CTSK){.tskatr = TA_ASM | TA_USERBUF,
                                 .task = (FP)asm_task_di_ret_entry,
                                 .itskpri = ASM_TASK_PRIORITY,
                                 .stksz = sizeof(stack),
                                 .bufptr = stack});
    if (id <= 0 || tk_sta_tsk(id, 0) != E_OK) {
      fail("could not start DI ASM task");
    }
    (void)tk_slp_tsk(TMO_FEVR);
    fail("DI ASM task return did not stop");
  }
#endif
  if (CONTEXT_TEST_MODE == RET_HLNG) {
    CONST T_DINT dint = {.intatr = TA_HLNG, .inthdr = ret_int_hlng_handler};
    if (tk_def_int(UART_IRQ, &dint) != E_OK) {
      fail("could not define UART context handler");
    }
    EnableInt(UART_IRQ, PLIC_MAX_PRIORITY);
    out_b(UART_IER, IER_THRE);
    UW start = test_mtime();
    while ((UW)(test_mtime() - start) < SPIN_MS * TEST_MTIME_PER_MS) {
    }
    fail("UART context handler did not run");
  }
  if (CONTEXT_TEST_MODE == RET_SOFTWARE) {
    isr_probes_capture();
    out_w(TKM_BOARD_MSIP_ADDRESS, TKM_BOARD_MSIP_SET);
    fail("software interrupt did not run");
  }
  if (CONTEXT_TEST_MODE == DI_EXT || CONTEXT_TEST_MODE == DI_EXD) {
    UINT ignored;
    DI(ignored);
    terminate_invalid();
  }
  expected_current = current;
  armed = TRUE;
  UW started = test_mtime();
  while ((UW)(test_mtime() - started) < SPIN_MS * TEST_MTIME_PER_MS) {
  }
  fail("ISR termination did not stop");
}
#endif
