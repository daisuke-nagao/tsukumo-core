/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// External interrupts through Xh3irq, the interrupt controller of the Raspberry
// Pi Pico 2 W. It runs on the board, where the result goes to UART0, and on
// QEMU virt with a model of the controller (xh3irq_qemu.c), which shows how the
// kernel enters and leaves a handler but not that the hardware is as the model.
// A run without the summary line of Unity at the end has failed: an interrupt
// that comes back forever stops every task.
//
// The alarm is IRQ 0 and keeps its request up until the cause is cleared, as a
// device does. IRQs 49 to 51 are spare ones that MEIFA raises; reading MEINEXT
// takes such a request back, so they cannot show that a source is switched off
// to stop it from coming again.
//
// Whether a handler runs is judged after a wait with a limit, because a request
// takes a few cycles to reach the hart.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "spin_with_registers.h"
#include "xh3irq_board.h"

enum { ALARM_IRQ = 0, SPARE_IRQ = 51, BEYOND = 52 };
// Other spare IRQs, in the enable and the priority window of SPARE_IRQ.
enum { THIRD_IRQ = 49, NEIGHBOUR_IRQ = 50 };
enum { LOWEST_LEVEL = 1, MIDDLE_LEVEL = 5, HIGHEST_LEVEL = 15 };
// An alarm must be set before its time comes, or it waits until the counter of
// 32 bits comes round again, 71 minutes later.
enum { ALARM_US = 500, ALARM_MISSED_US = 3 * ALARM_US };
// How long a handler that must not run is waited for.
enum { SETTLE_US = 50 };
enum { TICK_MS = 10, WAIT_MS = 100 };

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

#ifdef XH3IRQ_ON_QEMU
static BOOL is_forced(UINT irq) {
  UW window;
  __asm__ volatile("csrrs %0, 0xbe2, %1"
                   : "=r"(window)
                   : "r"(irq / 16)
                   : "memory");
  return (window >> (16 + irq % 16)) & 1;
}
#endif

static UINT priority_of(UINT irq) {
  UW window;
  __asm__ volatile("csrrs %0, 0xbe3, %1"
                   : "=r"(window)
                   : "r"(irq / 4)
                   : "memory");
  return (window >> (16 + 4 * (irq % 4))) & 0xf;
}

static void force(UINT irq) {
  __asm__ volatile("csrs 0xbe2, %0" ::"r"((1u << (16 + irq % 16)) | irq / 16)
                   : "memory");
}

static void force_spare(void) { force(SPARE_IRQ); }

static void take_back(UINT irq) {
  __asm__ volatile("csrc 0xbe2, %0" ::"r"((1u << (16 + irq % 16)) | irq / 16)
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
  s_called_at = alarm_time();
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

// The ways out of a handler: the return of a TA_HLNG handler, and the two of a
// TA_ASM handler, tk_ret_int() and TKMC_RET_INT_ASM.
typedef enum { RETURN, TK_RET_INT, DIRECT_RETURN, WAY_COUNT } way_t;
static const char *const s_way_names[] = {"return", "tk_ret_int",
                                          "direct return"};

// The TA_ASM handler of every source (xh3irq_entries.S).
extern void xh3irq_asm_entry(void);
extern UINT xh3irq_asm_callback(UINT intno, void *frame);

static struct {
  void (*handler)(UINT);
  way_t way;
} s_asm_handlers[BEYOND];

UINT xh3irq_asm_callback(UINT intno, void *frame) {
  (void)frame;
  s_asm_handlers[intno].handler(intno);
  UINT intsts;
  DI(intsts); // A TA_ASM handler leaves with interrupts off.
  (void)intsts;
  return s_asm_handlers[intno].way == DIRECT_RETURN;
}

static void define_way(UINT intno, void (*handler)(UINT), way_t way) {
  if (way == RETURN) {
    define(intno, handler);
    return;
  }
  s_asm_handlers[intno].handler = handler;
  s_asm_handlers[intno].way = way;
  TEST_ASSERT_EQUAL(
      E_OK, tk_def_int(intno, &(T_DINT){.intatr = TA_ASM,
                                        .inthdr = (FP)xh3irq_asm_entry}));
}

// Takes back what the case before left, also when it failed half way.
static void begin(void) {
  static const UINT irqs[] = {ALARM_IRQ, THIRD_IRQ, NEIGHBOUR_IRQ, SPARE_IRQ};
  for (UINT i = 0; i < sizeof(irqs) / sizeof(irqs[0]); ++i) {
    DisableInt(irqs[i]);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_def_int(irqs[i], NULL), "tk_def_int");
    take_back(irqs[i]);
  }
  TEST_ASSERT_EQUAL(E_OK, td_hok_int(NULL));
  SetCtrlIntLevel(INTLEVEL_EI);
  stop_alarm();
  clear_alarm();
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

#ifdef XH3IRQ_ON_QEMU
// Runs first, without begin(), to see what the start of the kernel left. The
// model starts with every source enabled, forced and at the highest priority. A
// reset of the board clears all that, so there the case would show nothing.
static void the_kernel_starts_with_every_source_off(void) {
  enum { CONTEXT_AFTER_START = 0x18000 };
  for (UINT irq = 0; irq < BEYOND; ++irq) {
    TEST_ASSERT_FALSE_MESSAGE(is_enabled(irq), "enabled");
    TEST_ASSERT_FALSE_MESSAGE(is_forced(irq), "forced");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, priority_of(irq), "priority");
  }
  UW context;
  __asm__ volatile("csrr %0, 0xbe5" : "=r"(context)::"memory");
  TEST_ASSERT_EQUAL_HEX32(CONTEXT_AFTER_START, context);
}
#endif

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

static volatile BOOL s_pending_at_entry;
static volatile BOOL s_pending_without_cause;

static void checking_handler(UINT intno) {
  s_pending_at_entry = CheckInt(intno);
  clearing_handler(intno);
  spin_us(SETTLE_US);
  s_pending_without_cause = CheckInt(intno);
}

static void check_int_shows_the_alarm_until_its_cause_is_gone(void) {
  begin();
  s_pending_at_entry = FALSE;
  s_pending_without_cause = TRUE;
  spin_us(SETTLE_US);
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(ALARM_IRQ), "before the alarm");
  set_alarm(ALARM_US);
  spin_us(ALARM_MISSED_US);
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(ALARM_IRQ), "while disabled");
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(SPARE_IRQ), "another source");

  define(ALARM_IRQ, checking_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  expect_calls(1);
  TEST_ASSERT_TRUE_MESSAGE(s_pending_at_entry, "in the handler");
  TEST_ASSERT_FALSE_MESSAGE(s_pending_without_cause, "after clear_alarm()");
}

// Reading MEINEXT takes a request of MEIFA back before the handler starts.
static void check_int_shows_a_forced_request_until_its_handler_starts(void) {
  begin();
  s_pending_at_entry = TRUE;
  force_spare();
  spin_us(SETTLE_US);
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(SPARE_IRQ), "while disabled");
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(NEIGHBOUR_IRQ), "the neighbour");
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(ALARM_IRQ), "IRQ 0");
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(BEYOND), "number 52");

  define(SPARE_IRQ, checking_handler);
  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  expect_calls(1);
  TEST_ASSERT_FALSE_MESSAGE(s_pending_at_entry, "in the handler");
}

static volatile BOOL s_alarm_kept;
static volatile BOOL s_spare_kept;

// IRQ 51 asks again in each handler. That of IRQ 0 clears its own source, so
// IRQ 51 is served next. That of IRQ 51 takes the new request back.
static void clear_int_handler(UINT intno) {
  force_spare();
  ClearInt(intno);
  spin_us(SETTLE_US);
  if (intno == ALARM_IRQ) {
    s_alarm_kept = CheckInt(ALARM_IRQ);
  } else {
    s_spare_kept = CheckInt(SPARE_IRQ);
  }
  clearing_handler(intno);
}

// IRQ 0 and IRQ 51 ask at the same time. ClearInt() takes back the request that
// software made and not that of the alarm, whose cause is still there.
static void clear_int_takes_back_a_forced_request_only(void) {
  begin();
  s_alarm_kept = FALSE;
  s_spare_kept = TRUE;
  define(ALARM_IRQ, clear_int_handler);
  define(SPARE_IRQ, clear_int_handler);
  set_alarm(ALARM_US);
  force_spare();
  spin_us(ALARM_MISSED_US);
  ClearInt(ALARM_IRQ);
  ClearInt(NEIGHBOUR_IRQ);
  ClearInt(BEYOND);
  spin_us(SETTLE_US);
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(ALARM_IRQ), "the alarm was cleared");
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(SPARE_IRQ), "the wrong source");
  ClearInt(SPARE_IRQ);
  spin_us(SETTLE_US);
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(SPARE_IRQ), "IRQ 51 was not cleared");
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(ALARM_IRQ), "cleared with IRQ 51");

  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  expect_calls(0);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  expect_calls(2);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(SPARE_IRQ, s_intno, "IRQ 51 is second");
  TEST_ASSERT_TRUE_MESSAGE(s_alarm_kept, "the alarm in its handler");
  TEST_ASSERT_FALSE_MESSAGE(s_spare_kept, "IRQ 51 in its handler");
  set_alarm(ALARM_US);
  expect_calls(4);
}

// A driver written for a PLIC ends its handler with EndOfInt(). Here the alarm
// comes back as after a handler that does not, and the request that IRQ 51 made
// in the meantime is served once.
static const struct {
  UINT calls;
  UINT intno;
} s_ends[] = {
    {0, ALARM_IRQ}, {1, ALARM_IRQ}, {2, ALARM_IRQ}, {1, SPARE_IRQ}, {1, BEYOND},
};
static volatile UINT s_end;
static volatile UINT s_alarm_calls;

static void ending_handler(UINT intno) {
  ++s_alarm_calls;
  note_call(intno);
  force_spare();
  for (UINT i = 0; i < s_ends[s_end].calls; ++i) {
    EndOfInt(s_ends[s_end].intno);
  }
  spin_us(SETTLE_US);
  s_pending_at_entry = CheckInt(ALARM_IRQ);
  clear_alarm();
}

static void end_of_int_makes_no_difference_to_a_handler(void) {
  for (s_end = 0; s_end < sizeof(s_ends) / sizeof(s_ends[0]); ++s_end) {
    begin();
    s_alarm_calls = 0;
    define(ALARM_IRQ, ending_handler);
    define(SPARE_IRQ, note_call);
    EnableInt(ALARM_IRQ, HIGHEST_LEVEL);
    EnableInt(SPARE_IRQ, LOWEST_LEVEL);
    for (UINT round = 1; round <= 2; ++round) {
      s_pending_at_entry = FALSE;
      set_alarm(ALARM_US);
      expect_calls(2 * round);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(round, s_alarm_calls, "alarms");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(SPARE_IRQ, s_intno, "IRQ 51 is second");
      TEST_ASSERT_TRUE_MESSAGE(s_pending_at_entry, "EndOfInt() cleared it");
      TEST_ASSERT_TRUE_MESSAGE(is_enabled(ALARM_IRQ), "IRQ 0");
      TEST_ASSERT_TRUE_MESSAGE(is_enabled(SPARE_IRQ), "IRQ 51");
    }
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

// arg is the number of handlers that have ended by then.
static void woken_task(void *arg) {
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(WAIT_MS));
  TEST_ASSERT_EQUAL_UINT((UINT)arg, s_calls);
  TEST_ASSERT_EQUAL_UINT(s_progress_at_interrupt, s_progress);
  test_checkpoint();
}

static void the_woken_task_runs_before_the_interrupted_one(void) {
  begin();
  s_progress = 0;
  s_task = test_spawn(woken_task, WOKEN_PRIORITY, (void *)1);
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
  const UW late = alarm_time() - due;
  TEST_ASSERT_EQUAL(E_OK, ercd);
  TEST_ASSERT_LESS_THAN_UINT32(LATE_US * (TEST_MTIME_PER_MS / 1000), late);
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

// A handler that turns interrupts on is interrupted by a source of a higher
// level only. It runs on past a tick, which waits for the end of the handler.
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

static void start_interruptible_handler(INT alarm_level, INT spare_level) {
  begin();
  s_interrupts_were_on = FALSE;
  s_spare_calls_in_handler = BEYOND;
  define(ALARM_IRQ, interruptible_handler);
  define(SPARE_IRQ, note_call);
  EnableInt(ALARM_IRQ, alarm_level);
  EnableInt(SPARE_IRQ, spare_level);
  set_alarm(ALARM_US);
  expect_calls(2);
  TEST_ASSERT_TRUE_MESSAGE(s_interrupts_were_on, "EI() in the handler");
}

// The last request shows that the hart is back at no priority: IRQ 51 has the
// lowest level then.
static void a_higher_level_nests_in_a_handler(void) {
  start_interruptible_handler(MIDDLE_LEVEL, HIGHEST_LEVEL);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_spare_calls_in_handler, "nested");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(ALARM_IRQ, s_intno, "IRQ 0 ends second");

  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  TEST_ASSERT_EQUAL_UINT(LOWEST_LEVEL, priority_of(SPARE_IRQ));
  force_spare();
  expect_calls(3);
}

static void the_same_and_a_lower_level_wait_for_the_handler(void) {
  for (INT spare_level = MIDDLE_LEVEL - 1; spare_level <= MIDDLE_LEVEL;
       ++spare_level) {
    start_interruptible_handler(MIDDLE_LEVEL, spare_level);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_spare_calls_in_handler, "nested");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(SPARE_IRQ, s_intno, "IRQ 51 comes second");
  }
}

static volatile UINT s_first;

static void first_noting_handler(UINT intno) {
  if (s_calls == 0) {
    s_first = intno;
  }
  note_call(intno);
}

// Both orders of the levels, because the lower number goes first among equals.
static void the_higher_of_two_waiting_levels_is_served_first(void) {
  enum { LOW = 3, HIGH = 9 };
  for (UINT i = 0; i < 2; ++i) {
    const UINT higher = i == 0 ? SPARE_IRQ : NEIGHBOUR_IRQ;
    const UINT lower = i == 0 ? NEIGHBOUR_IRQ : SPARE_IRQ;
    begin();
    define(higher, first_noting_handler);
    define(lower, first_noting_handler);
    UINT intsts;
    DI(intsts);
    EnableInt(higher, HIGH);
    EnableInt(lower, LOW);
    force(lower);
    force(higher);
    spin_us(SETTLE_US);
    EI(intsts);
    expect_calls(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(higher, s_first, "first");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(lower, s_intno, "second");
  }
}

// IRQs 49, 50 and 51 nest. The innermost handler wakes the task, and a handler
// notes its call at its end, so that IRQ 49 is the last to note one.
static void nesting_handler(UINT intno) {
  if (intno == THIRD_IRQ) {
    s_progress_at_interrupt = s_progress;
  }
  EI(0);
  if (intno == SPARE_IRQ) {
    tk_wup_tsk(s_task);
  } else {
    force(intno + 1);
  }
  spin_us(SETTLE_US);
  note_call(intno);
}

static void check_three_levels_nest_and_the_switch_waits(way_t way) {
  begin();
  s_progress = 0;
  s_task = test_spawn(woken_task, WOKEN_PRIORITY, (void *)3);
  for (UINT i = 0; i < 3; ++i) {
    static const INT levels[] = {3, 7, 12};
    define_way(THIRD_IRQ + i, nesting_handler, way);
    EnableInt(THIRD_IRQ + i, levels[i]);
  }
  force(THIRD_IRQ);
  const UW start = test_mtime();
  while ((UW)(test_mtime() - start) < 2 * TEST_MTIME_PER_MS) {
    ++s_progress;
  }
  TEST_ASSERT_EQUAL_UINT(3, s_calls);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(THIRD_IRQ, s_intno, "the last to end");
}

static void three_levels_nest_and_the_switch_waits_for_the_outermost(void) {
  check_three_levels_nest_and_the_switch_waits(RETURN);
  test_join_expect(1);
}

// After a direct return the switch is the software interrupt that waits, which
// comes before the interrupted task goes on.
static void a_switch_waits_for_the_outermost_asm_exit(void) {
  check_three_levels_nest_and_the_switch_waits(TK_RET_INT);
  test_join_expect(1);
  check_three_levels_nest_and_the_switch_waits(DIRECT_RETURN);
  test_join_expect(2);
}

static volatile UW s_context_in_handler;

static UW read_context(void) {
  UW context;
  __asm__ volatile("csrr %0, 0xbe5" : "=r"(context));
  return context;
}

static void context_handler(UINT intno) {
  s_context_in_handler = read_context();
  clearing_handler(intno);
}

static void check_the_priority_is_up_in_the_handler_only(UINT irq) {
  enum { PREEMPT = 0x1f << 16, MRETEIRQ = 1 };
  expect_calls(1);
  TEST_ASSERT_EQUAL_UINT(irq, s_intno);
  TEST_ASSERT_EQUAL_HEX32((MIDDLE_LEVEL + 1) << 16 | MRETEIRQ,
                          s_context_in_handler & (PREEMPT | MRETEIRQ));
  TEST_ASSERT_EQUAL_HEX32(INTLEVEL_EI << 16,
                          read_context() & (PREEMPT | MRETEIRQ));
}

// The request of IRQ 51 is up before the trap, and that of the alarm comes up
// with it.
static void
the_hart_raises_the_priority_in_a_handler_and_lowers_it_after(void) {
  begin();
  define(SPARE_IRQ, context_handler);
  EnableInt(SPARE_IRQ, MIDDLE_LEVEL);
  force_spare();
  check_the_priority_is_up_in_the_handler_only(SPARE_IRQ);

  begin();
  define(ALARM_IRQ, context_handler);
  EnableInt(ALARM_IRQ, MIDDLE_LEVEL);
  set_alarm(ALARM_US);
  check_the_priority_is_up_in_the_handler_only(ALARM_IRQ);
}

static volatile UW s_flag;

static void flagging_handler(UINT intno) {
  clearing_handler(intno);
  s_flag = 1;
}

// Asks for IRQ 51 from the alarm, so that it interrupts the task in the spin.
static void forcing_handler(UINT intno) {
  (void)intno;
  clear_alarm();
  force_spare();
}

static void the_ways_out_of_a_handler_put_everything_back(void) {
  static const UINT irqs[] = {ALARM_IRQ, SPARE_IRQ};
  static volatile UB s_nothing_to_arm;
  for (UINT i = 0; i < sizeof(irqs) / sizeof(irqs[0]); ++i) {
    for (way_t way = RETURN; way < WAY_COUNT; ++way) {
      begin();
      s_flag = 0;
      define(ALARM_IRQ, forcing_handler);
      EnableInt(ALARM_IRQ, LOWEST_LEVEL);
      define_way(irqs[i], flagging_handler, way);
      EnableInt(irqs[i], MIDDLE_LEVEL);
      const UW mie = test_read_mie();
      const UW context = read_context();
      set_alarm(ALARM_US);
      const UW changed = test_spin_with_registers(
          &s_flag, test_mtime() + WAIT_MS * TEST_MTIME_PER_MS,
          &s_nothing_to_arm, 0);
      const UW mie_after = test_read_mie();
      const UW context_after = read_context();
      const BOOL interrupts_on = test_irq_enabled();
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(0, changed, s_way_names[way]);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(mie, mie_after, s_way_names[way]);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(context, context_after, s_way_names[way]);
      TEST_ASSERT_TRUE_MESSAGE(interrupts_on, s_way_names[way]);
      expect_calls(1);
      TEST_ASSERT_EQUAL_UINT(irqs[i], s_intno);
    }
  }
}

static volatile INT s_outer_level;
static volatile INT s_outer_level_after;
static volatile INT s_inner_level;

static void inner_level_handler(UINT intno) {
  s_inner_level = GetCtrlIntLevel();
  note_call(intno);
}

static void outer_level_handler(UINT intno) {
  EI(0);
  s_outer_level = GetCtrlIntLevel();
  force_spare();
  spin_us(SETTLE_US);
  s_outer_level_after = GetCtrlIntLevel();
  note_call(intno);
}

static void asm_handlers_nest_and_every_level_comes_back(void) {
  enum { OUTER = 3, INNER = 7 };
  for (way_t outer = RETURN; outer < WAY_COUNT; ++outer) {
    for (way_t inner = RETURN; inner < WAY_COUNT; ++inner) {
      begin();
      s_outer_level = s_outer_level_after = s_inner_level = 0;
      define_way(THIRD_IRQ, outer_level_handler, outer);
      define_way(SPARE_IRQ, inner_level_handler, inner);
      EnableInt(THIRD_IRQ, OUTER);
      EnableInt(SPARE_IRQ, INNER);
      const UW context = read_context();
      force(THIRD_IRQ);
      expect_calls(2);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(THIRD_IRQ, s_intno, "the last to end");
      TEST_ASSERT_EQUAL_INT_MESSAGE(OUTER + 1, s_outer_level, "outer");
      TEST_ASSERT_EQUAL_INT_MESSAGE(INNER + 1, s_inner_level, "inner");
      TEST_ASSERT_EQUAL_INT_MESSAGE(OUTER + 1, s_outer_level_after,
                                    s_way_names[inner]);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(context, read_context(),
                                      s_way_names[outer]);
    }
  }
}

// The mask level: a source gets in when its level is at least the mask level.
static void a_source_below_the_level_waits_until_the_level_is_lowered(void) {
  begin();
  define(SPARE_IRQ, note_call);
  EnableInt(SPARE_IRQ, MIDDLE_LEVEL);
  SetCtrlIntLevel(MIDDLE_LEVEL + 1);
  force_spare();
  expect_calls(0);
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(SPARE_IRQ), "the request is lost");
  SetCtrlIntLevel(MIDDLE_LEVEL);
  expect_calls(1);
}

static void the_level_di_holds_back_every_source_until_ei(void) {
  begin();
  define(SPARE_IRQ, note_call);
  EnableInt(SPARE_IRQ, HIGHEST_LEVEL);
  SetCtrlIntLevel(INTLEVEL_DI);
  force_spare();
  expect_calls(0);
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(SPARE_IRQ), "the request is lost");
  SetCtrlIntLevel(INTLEVEL_EI);
  expect_calls(1);
}

static void the_level_ei_lets_the_lowest_priority_through(void) {
  begin();
  define(SPARE_IRQ, note_call);
  EnableInt(SPARE_IRQ, LOWEST_LEVEL);
  SetCtrlIntLevel(INTLEVEL_EI);
  force_spare();
  expect_calls(1);
}

static volatile INT s_level_in_handler;
static volatile INT s_level_after_lowering;

static void level_setting_handler(UINT intno) {
  s_level_in_handler = GetCtrlIntLevel();
  SetCtrlIntLevel(INTLEVEL_EI);
  s_level_after_lowering = GetCtrlIntLevel();
  SetCtrlIntLevel(INTLEVEL_DI);
  note_call(intno);
}

static void a_handler_sees_its_priority_and_leaves_the_level_it_found(void) {
  begin();
  define(SPARE_IRQ, level_setting_handler);
  EnableInt(SPARE_IRQ, MIDDLE_LEVEL);
  SetCtrlIntLevel(MIDDLE_LEVEL - 1);
  force_spare();
  expect_calls(1);
  TEST_ASSERT_EQUAL_INT(MIDDLE_LEVEL + 1, s_level_in_handler);
  TEST_ASSERT_EQUAL_INT(MIDDLE_LEVEL + 1, s_level_after_lowering);
  TEST_ASSERT_EQUAL_INT(MIDDLE_LEVEL - 1, GetCtrlIntLevel());
}

// The alarm still asks while its handler tries to let it in. A second call ends
// the request at once, so that a wrong kernel does not nest without an end.
static volatile UINT s_entries;

static void opening_handler(UINT intno) {
  if (s_entries++ == 0) {
    SetCtrlIntLevel(INTLEVEL_EI);
    EI(0);
    spin_us(SETTLE_US);
  }
  clearing_handler(intno);
}

static void a_handler_is_not_called_again_when_it_lowers_the_level(void) {
  begin();
  s_entries = 0;
  define(ALARM_IRQ, opening_handler);
  EnableInt(ALARM_IRQ, MIDDLE_LEVEL);
  set_alarm(ALARM_US);
  expect_calls(1);
}

// The alarm comes due around the call, a few cycles later in each round. If the
// hart took the interrupt with the new level, the return would lose the level.
// Only the board can fail here: the model takes no interrupt at that moment.
static void
the_level_di_is_kept_when_an_interrupt_comes_at_the_same_time(void) {
  enum { ROUNDS = 64, LEAD_US = 4, LATER_US = 100 };
  begin();
  define(ALARM_IRQ, clearing_handler);
  EnableInt(ALARM_IRQ, MIDDLE_LEVEL);
  for (UINT round = 0; round < ROUNDS; ++round) {
    const UW start = set_alarm(ALARM_US) - LEAD_US * (TEST_MTIME_PER_MS / 1000);
    while ((W)(alarm_time() - start) < 0) {
    }
    for (volatile UINT i = 0; i < round; ++i) {
    }
    SetCtrlIntLevel(INTLEVEL_DI);
    const INT at_once = GetCtrlIntLevel();
    spin_us(LATER_US);
    const INT later = GetCtrlIntLevel();
    SetCtrlIntLevel(INTLEVEL_EI);
    TEST_ASSERT_EQUAL_INT(INTLEVEL_DI, at_once);
    TEST_ASSERT_EQUAL_INT(INTLEVEL_DI, later);
    expect_calls(round + 1);
  }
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
  enum { NO_ATTRIBUTE = 2 };
  TEST_ASSERT_EQUAL(E_RSATR,
                    tk_def_int(ALARM_IRQ, &(T_DINT){.intatr = NO_ATTRIBUTE,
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

// The sources share the array CSRs in windows, so an instruction that writes a
// window instead of setting or clearing bits would change the neighbours.
static void a_source_keeps_its_state_when_its_neighbour_changes(void) {
  begin();
  EnableInt(NEIGHBOUR_IRQ, MIDDLE_LEVEL);
  EnableInt(SPARE_IRQ, HIGHEST_LEVEL);
  TEST_ASSERT_TRUE_MESSAGE(is_enabled(NEIGHBOUR_IRQ), "after EnableInt()");
  TEST_ASSERT_EQUAL_UINT(MIDDLE_LEVEL, priority_of(NEIGHBOUR_IRQ));
  TEST_ASSERT_TRUE(is_enabled(SPARE_IRQ));
  TEST_ASSERT_EQUAL_UINT(HIGHEST_LEVEL, priority_of(SPARE_IRQ));

  DisableInt(SPARE_IRQ);
  TEST_ASSERT_FALSE(is_enabled(SPARE_IRQ));
  TEST_ASSERT_TRUE_MESSAGE(is_enabled(NEIGHBOUR_IRQ), "after DisableInt()");
  TEST_ASSERT_EQUAL_UINT(MIDDLE_LEVEL, priority_of(NEIGHBOUR_IRQ));
}

#ifdef XH3IRQ_ON_QEMU
// The request of a source can go away before the kernel asks which one it was.
// The trap then leaves everything as it was. No source of the RP2350 does that
// on demand, so only the model can show it.
static void a_trap_without_a_source_returns_and_changes_nothing(void) {
  begin();
  define(ALARM_IRQ, clearing_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  const UINT reads = reads_without_a_source();
  raise_without_a_source();
  spin_us(SETTLE_US);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(reads + 1, reads_without_a_source(), "traps");
  TEST_ASSERT_EQUAL_UINT(0, s_calls);
  TEST_ASSERT_TRUE(test_irq_enabled());

  set_alarm(ALARM_US);
  expect_calls(1);
}

static volatile UINT s_empty_traps;

static void outranking_handler(UINT intno) {
  const UINT before = reads_without_a_source();
  set_alarm(ALARM_US);
  EI(0);
  spin_us(ALARM_MISSED_US);
  s_empty_traps = reads_without_a_source() - before;
  note_call(intno);
}

static void a_due_alarm_of_a_lower_level_does_not_trap_in_a_handler(void) {
  begin();
  define(ALARM_IRQ, clearing_handler);
  define(SPARE_IRQ, outranking_handler);
  EnableInt(ALARM_IRQ, LOWEST_LEVEL);
  EnableInt(SPARE_IRQ, MIDDLE_LEVEL);
  force_spare();
  expect_calls(2);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_empty_traps, "traps without a source");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(ALARM_IRQ, s_intno, "the alarm comes second");
}

static void write_context(UW context) {
  __asm__ volatile("csrw 0xbe5, %0" : : "r"(context));
}

// Any other trap clears MRETEIRQ and leaves the three priorities alone, and so
// does its mret. They differ from each other here, so that a push or a pop of
// them shows.
static void the_timer_and_a_dispatch_leave_the_priorities_alone(void) {
  enum { PRIORITIES = 0x32048000, MRETEIRQ = 1 };
  begin();
  const UW at_rest = read_context();
  write_context(PRIORITIES | MRETEIRQ);
  spin_us((TICK_MS + 1) * 1000);
  const UW after_a_tick = read_context();
  write_context(PRIORITIES | MRETEIRQ);
  tk_dly_tsk(1);
  const UW after_a_dispatch = read_context();
  write_context(at_rest);
  TEST_ASSERT_EQUAL_HEX32(PRIORITIES, after_a_tick);
  TEST_ASSERT_EQUAL_HEX32(PRIORITIES, after_a_dispatch);
}
#endif

static const test_case_t cases[] = {
#ifdef XH3IRQ_ON_QEMU
    CASE(the_kernel_starts_with_every_source_off),
#endif
    CASE(irq_0_runs_its_handler_once_with_number_0),
    CASE(irq_51_runs_its_handler_once_with_number_51),
    CASE(a_disabled_source_waits_and_fires_again_after_enable_int),
    CASE(a_task_serves_1000_requests_that_its_handler_defers),
    CASE(check_int_shows_the_alarm_until_its_cause_is_gone),
    CASE(check_int_shows_a_forced_request_until_its_handler_starts),
    CASE(clear_int_takes_back_a_forced_request_only),
    CASE(end_of_int_makes_no_difference_to_a_handler),
    CASE(the_woken_task_runs_before_the_interrupted_one),
    CASE(an_interrupt_ends_the_idle_wait_at_once),
    CASE(a_source_without_a_handler_is_switched_off),
    CASE(a_source_whose_handler_was_removed_is_switched_off),
    CASE(a_higher_level_nests_in_a_handler),
    CASE(the_same_and_a_lower_level_wait_for_the_handler),
    CASE(the_higher_of_two_waiting_levels_is_served_first),
    CASE(three_levels_nest_and_the_switch_waits_for_the_outermost),
    CASE(the_hart_raises_the_priority_in_a_handler_and_lowers_it_after),
    CASE(the_ways_out_of_a_handler_put_everything_back),
    CASE(asm_handlers_nest_and_every_level_comes_back),
    CASE(a_switch_waits_for_the_outermost_asm_exit),
    CASE(a_source_below_the_level_waits_until_the_level_is_lowered),
    CASE(the_level_di_holds_back_every_source_until_ei),
    CASE(the_level_ei_lets_the_lowest_priority_through),
    CASE(a_handler_sees_its_priority_and_leaves_the_level_it_found),
    CASE(a_handler_is_not_called_again_when_it_lowers_the_level),
    CASE(the_level_di_is_kept_when_an_interrupt_comes_at_the_same_time),
    CASE(the_interrupt_hook_runs_around_the_handler_of_irq_0),
    CASE(bad_numbers_attributes_and_levels_are_refused),
    CASE(a_source_keeps_its_state_when_its_neighbour_changes),
#ifdef XH3IRQ_ON_QEMU
    CASE(a_trap_without_a_source_returns_and_changes_nothing),
    CASE(a_due_alarm_of_a_lower_level_does_not_trap_in_a_handler),
    CASE(the_timer_and_a_dispatch_leave_the_priorities_alone),
#endif
};

// Not TEST_SUITE_MAIN(): on the board mtime stands still until
// xh3irq_board_init(), and the runner measures its limits on it.
void usermain(INT stacd) {
  enum { LIMIT_MS = 10000 };
  (void)stacd;
  xh3irq_board_init();
  test_start_runner("xh3irq", cases, sizeof(cases) / sizeof(cases[0]),
                    LIMIT_MS);
}
