/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// External interrupts through Xh3irq on the Raspberry Pi Pico 2 W. It runs on
// the board only: no QEMU has Xh3irq, and the emulator Bramble differs from the
// datasheet in it (docs/developer/notes/pico2w-bringup.md). The result goes to
// UART0. A run without the summary line of Unity at the end has failed: an
// interrupt that comes back forever stops every task.
//
// Two sources raise the interrupts. Alarm 0 of TIMER0 is IRQ 0 and keeps its
// request up until the cause is cleared, as a device does. IRQ 51 is a spare
// one that MEIFA raises; reading MEINEXT takes that request back, so IRQ 51
// cannot show that a source is switched off to stop it from coming again.
//
// Whether a handler runs is judged after a wait with a limit, because a request
// takes a few cycles to reach the hart.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "board.h"
#include "panic.h"
#include "putstring.h"
#include "runner.h"

enum { ALARM_IRQ = 0, SPARE_IRQ = 51, BEYOND = 52 };
enum { LOWEST_LEVEL = 1, MIDDLE_LEVEL = 5, HIGHEST_LEVEL = 15 };
// An alarm must be set before its time comes, or it waits until the counter of
// 32 bits comes round again, 71 minutes later.
enum { ALARM_US = 500, ALARM_MISSED_US = 3 * ALARM_US };
// How long a handler that must not run is waited for.
enum { SETTLE_US = 50 };
enum { TICK_MS = 10, WAIT_MS = 100 };

#define REG(address) (*(volatile UW *)(address))
#define RESETS_RESET REG(0x40020000u)
#define RESETS_RESET_DONE REG(0x40020008u)
#define RESETS_TIMER0 (1u << 23)
#define TICKS_TIMER0_CTRL REG(0x40108018u)
#define TICKS_TIMER0_CYCLES REG(0x4010801cu)
#define TIMER0_BASE 0x400b0000u
#define TIMER0_ALARM0 REG(TIMER0_BASE + 0x10)
#define TIMER0_ARMED REG(TIMER0_BASE + 0x20)
#define TIMER0_TIMERAWL REG(TIMER0_BASE + 0x28)
#define TIMER0_INTR REG(TIMER0_BASE + 0x3c)
#define TIMER0_INTE REG(TIMER0_BASE + 0x40)
#define TIMER0_INTS REG(TIMER0_BASE + 0x48)
#define ALARM0_BIT 1u

// TIMER0 out of reset, counting microseconds of the 12 MHz clk_ref, with the
// interrupt of alarm 0 on. The generator must be stopped while CYCLES changes.
static void timer0_init(void) {
  RESETS_RESET |= RESETS_TIMER0;
  RESETS_RESET &= ~RESETS_TIMER0;
  while (!(RESETS_RESET_DONE & RESETS_TIMER0)) {
  }
  TICKS_TIMER0_CTRL = 0;
  TICKS_TIMER0_CYCLES = 12;
  TICKS_TIMER0_CTRL = 1;
  TIMER0_INTE = ALARM0_BIT;
}

// Sets the alarm and returns the time it is due.
static UW set_alarm(UW delay_us) {
  UINT intsts;
  DI(intsts);
  const UW due = TIMER0_TIMERAWL + delay_us;
  TIMER0_ALARM0 = due;
  EI(intsts);
  return due;
}

// The register is read back, so that the request is down when this returns: a
// handler that returned earlier could be entered again for the same alarm.
static void clear_alarm(void) {
  TIMER0_INTR = ALARM0_BIT;
  (void)TIMER0_INTR;
}

static BOOL alarm_is_pending(void) { return (TIMER0_INTS & ALARM0_BIT) != 0; }

// The array CSRs of Xh3irq show the window that the low bits of the operand
// select in their high 16 bits: 16 enable or force bits, or 4 priorities.
static BOOL is_enabled(UINT irq) {
  UW window;
  __asm__ volatile("csrrs %0, 0xbe0, %1"
                   : "=r"(window)
                   : "r"(irq / 16)
                   : "memory");
  return (window >> (16 + irq % 16)) & 1;
}

static UINT priority_of(UINT irq) {
  UW window;
  __asm__ volatile("csrrs %0, 0xbe3, %1"
                   : "=r"(window)
                   : "r"(irq / 4)
                   : "memory");
  return (window >> (16 + 4 * (irq % 4))) & 0xf;
}

static void force_spare(void) {
  __asm__ volatile(
      "csrs 0xbe2, %0" ::"r"((1u << (16 + SPARE_IRQ % 16)) | SPARE_IRQ / 16)
      : "memory");
}

static void take_spare_back(void) {
  __asm__ volatile(
      "csrc 0xbe2, %0" ::"r"((1u << (16 + SPARE_IRQ % 16)) | SPARE_IRQ / 16)
      : "memory");
}

static void spin_us(UW us) {
  const UW start = test_mtime();
  while ((UW)(test_mtime() - start) <= us * (TEST_MTIME_PER_MS / 1000)) {
  }
}

// What the handlers note.
static volatile UINT s_calls;
static volatile UINT s_intno;
static volatile BOOL s_was_pending;
static volatile UW s_called_at;
static ID s_task;

static void note_call(UINT intno) {
  s_called_at = TIMER0_TIMERAWL;
  s_was_pending = alarm_is_pending();
  s_intno = intno;
  ++s_calls;
}

static void clearing_handler(UINT intno) {
  note_call(intno);
  clear_alarm();
}

static void waking_handler(UINT intno) {
  clearing_handler(intno);
  tk_wup_tsk(s_task);
}

static void define(UINT intno, void (*handler)(UINT)) {
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(intno, &(T_DINT){.intatr = TA_HLNG,
                                                      .inthdr = (FP)handler}));
}

// Takes back what the case before left, also when it failed half way.
static void begin(void) {
  static const UINT irqs[] = {ALARM_IRQ, SPARE_IRQ};
  for (UINT i = 0; i < sizeof(irqs) / sizeof(irqs[0]); ++i) {
    DisableInt(irqs[i]);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_def_int(irqs[i], NULL), "tk_def_int");
  }
  TEST_ASSERT_EQUAL(E_OK, td_hok_int(NULL));
  TIMER0_ARMED = ALARM0_BIT;
  clear_alarm();
  take_spare_back();
  s_calls = 0;
  s_intno = BEYOND;
  s_was_pending = FALSE;
}

static void expect_calls(UINT calls) {
  const UW start = test_mtime();
  while (s_calls < calls &&
         (UW)(test_mtime() - start) < WAIT_MS * TEST_MTIME_PER_MS) {
  }
  spin_us(SETTLE_US);
  TEST_ASSERT_EQUAL_UINT(calls, s_calls);
}

static void irq_0_runs_its_handler_once_with_number_0(void) {
  begin();
  define(ALARM_IRQ, clearing_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  set_alarm(ALARM_US);
  expect_calls(1);
  TEST_ASSERT_EQUAL_UINT(ALARM_IRQ, s_intno);
  TEST_ASSERT_TRUE_MESSAGE(s_was_pending, "the alarm was not pending");
}

static void irq_51_runs_its_handler_once_with_number_51(void) {
  begin();
  define(SPARE_IRQ, note_call);
  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  force_spare();
  expect_calls(1);
  TEST_ASSERT_EQUAL_UINT(SPARE_IRQ, s_intno);
}

static void a_disabled_source_waits_and_fires_again_after_enable_int(void) {
  begin();
  define(ALARM_IRQ, clearing_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  DisableInt(ALARM_IRQ);
  set_alarm(ALARM_US);
  spin_us(ALARM_MISSED_US);
  TEST_ASSERT_TRUE_MESSAGE(alarm_is_pending(), "the alarm did not fire");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_calls, "called while disabled");

  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  expect_calls(1);
  set_alarm(ALARM_US);
  expect_calls(2);
}

// The driver pattern for a request that a task has to clear: the handler
// switches the source off and wakes the task, which clears the cause and
// enables the source again. Every round is checked by itself: in a total, one
// call too many would hide one that was lost.
static void deferring_handler(UINT intno) {
  note_call(intno);
  DisableInt(intno);
  tk_wup_tsk(s_task);
}

static void a_task_serves_1000_requests_that_its_handler_defers(void) {
  enum { ROUNDS = 1000 };
  begin();
  s_task = tk_get_tid();
  define(ALARM_IRQ, deferring_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  for (UINT round = 1; round <= ROUNDS; ++round) {
    const UW due = set_alarm(ALARM_US);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_slp_tsk(WAIT_MS), "not woken");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(round, s_calls, "calls at the wakeup");
    TEST_ASSERT_TRUE_MESSAGE(s_was_pending, "called without a request");
    TEST_ASSERT_TRUE_MESSAGE((W)(s_called_at - due) >= 0, "called too early");
    clear_alarm();
    EnableInt(ALARM_IRQ, LOWEST_LEVEL);
    spin_us(SETTLE_US);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(round, s_calls, "calls after EnableInt()");
    TEST_ASSERT_EQUAL_MESSAGE(0, tk_can_wup(TSK_SELF), "a wakeup is left");
  }
}

enum { WOKEN_PRIORITY = 3 };
_Static_assert(WOKEN_PRIORITY < TEST_CASE_PRIORITY,
               "the woken task must outrank the interrupted one");

static volatile UW s_progress;
static volatile UW s_progress_at_interrupt;

static void progress_noting_handler(UINT intno) {
  s_progress_at_interrupt = s_progress;
  waking_handler(intno);
}

static void woken_task(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(WAIT_MS));
  TEST_ASSERT_EQUAL_UINT(s_progress_at_interrupt, s_progress);
  test_checkpoint();
}

static void the_woken_task_runs_before_the_interrupted_one(void) {
  begin();
  s_progress = 0;
  s_task = test_spawn(woken_task, WOKEN_PRIORITY, NULL);
  define(ALARM_IRQ, progress_noting_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  set_alarm(ALARM_US);
  const UW start = test_mtime();
  while ((UW)(test_mtime() - start) < 2 * TEST_MTIME_PER_MS) {
    ++s_progress;
  }
  TEST_ASSERT_EQUAL_UINT(1, s_calls);
  TEST_ASSERT_GREATER_THAN_UINT(s_progress_at_interrupt, s_progress);
  test_join_expect(1);
}

// All tasks wait here. The alarm comes 2 ms after a tick, so a task that only
// the next tick gets going is 8 ms late.
static void an_interrupt_ends_the_idle_wait_at_once(void) {
  enum { AFTER_TICK_US = 2000, LATE_US = 1000 };
  begin();
  s_task = tk_get_tid();
  define(ALARM_IRQ, waking_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  tk_dly_tsk(1); // Returns right after a tick.
  const UW due = set_alarm(AFTER_TICK_US);
  const ER ercd = tk_slp_tsk(WAIT_MS);
  const UW late = TIMER0_TIMERAWL - due;
  TEST_ASSERT_EQUAL(E_OK, ercd);
  TEST_ASSERT_LESS_THAN_UINT32(LATE_US, late);
}

// IRQ 0 has no handler and its request stays up. The kernel switches it off, so
// tasks and IRQ 51 go on, and the request is served once a handler is there.
static void check_the_alarm_is_switched_off_until_it_is_defined(void) {
  define(SPARE_IRQ, note_call);
  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  TEST_ASSERT_TRUE(is_enabled(ALARM_IRQ));
  set_alarm(ALARM_US);
  spin_us(ALARM_MISSED_US);
  TEST_ASSERT_TRUE_MESSAGE(alarm_is_pending(), "the alarm did not fire");
  TEST_ASSERT_FALSE_MESSAGE(is_enabled(ALARM_IRQ), "IRQ 0 is still enabled");
  TEST_ASSERT_EQUAL_UINT(0, s_calls);

  force_spare();
  expect_calls(1);
  TEST_ASSERT_EQUAL_UINT(SPARE_IRQ, s_intno);
  TEST_ASSERT_FALSE_MESSAGE(is_enabled(ALARM_IRQ), "IRQ 0 is enabled again");

  define(ALARM_IRQ, clearing_handler);
  expect_calls(1);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  expect_calls(2);
  TEST_ASSERT_EQUAL_UINT(ALARM_IRQ, s_intno);
}

static void a_source_without_a_handler_is_switched_off(void) {
  begin();
  check_the_alarm_is_switched_off_until_it_is_defined();
}

static void a_source_whose_handler_was_removed_is_switched_off(void) {
  begin();
  define(ALARM_IRQ, clearing_handler);
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(ALARM_IRQ, NULL));
  check_the_alarm_is_switched_off_until_it_is_defined();
}

// A handler that turns interrupts on is not interrupted by a source of a higher
// level. It runs on past a tick, because a trap of another kind inside the
// handler would keep the hart at the priority of the handler afterwards
// (MRETEIRQ of MEICONTEXT), and IRQ 51 would not come at a lower level.
static volatile BOOL s_interrupts_were_on;
static volatile UINT s_spare_calls_in_handler;

static void interruptible_handler(UINT intno) {
  EI(0);
  s_interrupts_were_on = test_irq_enabled();
  const UINT before = s_calls;
  force_spare();
  spin_us((TICK_MS + 1) * 1000);
  s_spare_calls_in_handler = s_calls - before;
  clearing_handler(intno);
}

static void a_handler_with_interrupts_on_is_not_nested(void) {
  begin();
  s_interrupts_were_on = FALSE;
  s_spare_calls_in_handler = BEYOND;
  define(ALARM_IRQ, interruptible_handler);
  define(SPARE_IRQ, note_call);
  EnableInt(ALARM_IRQ, MIDDLE_LEVEL);
  EnableInt(SPARE_IRQ, HIGHEST_LEVEL);
  set_alarm(ALARM_US);
  expect_calls(2);
  TEST_ASSERT_TRUE_MESSAGE(s_interrupts_were_on, "EI() in the handler");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_spare_calls_in_handler, "nested");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(SPARE_IRQ, s_intno, "IRQ 51 comes second");

  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  force_spare();
  expect_calls(3);
}

enum { ENTER = 100, HANDLER = 200, LEAVE = 300 };
static volatile UINT s_steps[4];
static volatile UINT s_step_count;

static void step(UINT what) {
  if (s_step_count < sizeof(s_steps) / sizeof(s_steps[0])) {
    s_steps[s_step_count] = what;
  }
  ++s_step_count;
}
static void hook_enter(UINT intno) { step(ENTER + intno); }
static void hook_leave(UINT intno) { step(LEAVE + intno); }
static void hooked_handler(UINT intno) {
  step(HANDLER + intno);
  clearing_handler(intno);
}

static void the_interrupt_hook_runs_around_the_handler_of_irq_0(void) {
  begin();
  s_step_count = 0;
  define(ALARM_IRQ, hooked_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  TEST_ASSERT_EQUAL(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                .leave = (FP)hook_leave}));
  set_alarm(ALARM_US);
  expect_calls(1);
  TEST_ASSERT_EQUAL_UINT(3, s_step_count);
  TEST_ASSERT_EQUAL_UINT(ENTER, s_steps[0]);
  TEST_ASSERT_EQUAL_UINT(HANDLER, s_steps[1]);
  TEST_ASSERT_EQUAL_UINT(LEAVE, s_steps[2]);

  TEST_ASSERT_EQUAL(E_OK, td_hok_int(NULL));
  set_alarm(ALARM_US);
  expect_calls(2);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(4, s_step_count, "after the clear");
  TEST_ASSERT_EQUAL_UINT(HANDLER, s_steps[3]);
}

static void bad_numbers_attributes_and_levels_are_refused(void) {
  begin();
  TEST_ASSERT_EQUAL(
      E_PAR, tk_def_int(BEYOND,
                        &(T_DINT){.intatr = TA_HLNG, .inthdr = (FP)note_call}));
  TEST_ASSERT_EQUAL(E_RSATR,
                    tk_def_int(ALARM_IRQ, &(T_DINT){.intatr = TA_ASM,
                                                    .inthdr = (FP)note_call}));
  define(ALARM_IRQ, clearing_handler);
  const UINT priority = priority_of(ALARM_IRQ);
  EnableInt(ALARM_IRQ, 0);
  EnableInt(ALARM_IRQ, HIGHEST_LEVEL + 1);
  TEST_ASSERT_FALSE(is_enabled(ALARM_IRQ));
  TEST_ASSERT_EQUAL_UINT(priority, priority_of(ALARM_IRQ));
  set_alarm(ALARM_US);
  spin_us(ALARM_MISSED_US);
  TEST_ASSERT_TRUE_MESSAGE(alarm_is_pending(), "the alarm did not fire");
  TEST_ASSERT_EQUAL_UINT(0, s_calls);
}

static const test_case_t cases[] = {
    CASE(irq_0_runs_its_handler_once_with_number_0),
    CASE(irq_51_runs_its_handler_once_with_number_51),
    CASE(a_disabled_source_waits_and_fires_again_after_enable_int),
    CASE(a_task_serves_1000_requests_that_its_handler_defers),
    CASE(the_woken_task_runs_before_the_interrupted_one),
    CASE(an_interrupt_ends_the_idle_wait_at_once),
    CASE(a_source_without_a_handler_is_switched_off),
    CASE(a_source_whose_handler_was_removed_is_switched_off),
    CASE(a_handler_with_interrupts_on_is_not_nested),
    CASE(the_interrupt_hook_runs_around_the_handler_of_irq_0),
    CASE(bad_numbers_attributes_and_levels_are_refused),
};

// A fatal error can be reported before usermain() has set the board up.
static BOOL s_board_is_ready;

static void prepare_board(void) {
  if (!s_board_is_ready) {
    board_init();
    s_board_is_ready = TRUE;
  }
}

void test_board_putc(INT c) {
  prepare_board();
  if (c == '\n') {
    board_putc('\r');
  }
  board_putc((char)c);
}

// The summary line that Unity has printed is the result.
__attribute__((__noreturn__)) void test_board_exit(UW failures) {
  (void)failures;
  __asm__ volatile("csrci mstatus, 8");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

__attribute__((__noreturn__)) void tkmc_startup_panic(tkmc_startup_stage stage,
                                                      ER error) {
  putstring(":FAIL: startup failed stage=");
  puthex((UW)stage);
  putstring(" error=");
  puthex((UW)error);
  putstring("\n");
  test_exit(1);
}

__attribute__((__noreturn__)) void tkmc_context_panic(tkmc_context_api api) {
  putstring(":FAIL: call from an invalid context api=");
  puthex((UW)api);
  putstring("\n");
  test_exit(1);
}

// Not TEST_SUITE_MAIN(): mtime stands still until board_init(), and the runner
// measures its limits on it.
void usermain(INT stacd) {
  enum { LIMIT_MS = 10000 };
  (void)stacd;
  prepare_board();
  timer0_init();
  test_start_runner("xh3irq", cases, sizeof(cases) / sizeof(cases[0]),
                    LIMIT_MS);
}
