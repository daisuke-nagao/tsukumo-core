/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The interrupt management on Xh3irq, the interrupt controller of Hazard3
// (kernel/intctl.c with kernel/intctl_xh3irq.h). An interrupt number is the IRQ
// number, so number 0 exists and a trap that finds no source needs a value of
// its own. The model of the controller follows the datasheet; no test here
// shows that the hardware does.

#include <limits.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "intctl.h"
#include "xh3irq_model.h"

// TIMER0_IRQ_0, the first and the last of the spare IRQs, which only software
// raises, and the number after the last one.
enum { FIRST = 0, FIRST_SPARE = 46, LAST = 51, BEYOND = 52 };
enum { LOWEST_LEVEL = 1, HIGHEST_LEVEL = 15 };
// What MEICONTEXT holds after the start of the kernel: NOIRQ set as after a
// reset, and the level that lets every source in.
enum { CONTEXT_AFTER_START = 0x18000 };

static void define(UINT intno, void (*handler)(UINT)) {
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(intno, &(T_DINT){.intatr = TA_HLNG,
                                                      .inthdr = (FP)handler}));
}

// Takes the external interrupt as often as the hart would: again after each
// return while the controller still asks for it. A source that is neither
// silenced nor switched off would keep it there forever, so the count is
// limited.
static UINT take_interrupts(void) {
  enum { MANY = 10 };
  UINT traps = 0;
  while (host_controller_raises() && traps < MANY) {
    host_external_interrupt();
    ++traps;
  }
  return traps;
}

// A restart of the kernel at _start finds the controller as the run before left
// it, so the initialization puts back everything that a reset does. MEIE comes
// last: before it, a source that is still enabled would be taken without a
// handler table.
static void test_init_intctl_resets_every_array_and_then_sets_meie(void) {
  for (UINT irq = FIRST; irq <= LAST; ++irq) {
    host_xh3irq_set_enabled(irq, TRUE);
    host_xh3irq_set_forced(irq, TRUE);
    host_xh3irq_set_priority(irq, HIGHEST_LEVEL);
  }
  host_xh3irq_set_context(0x12345678);
  host_xh3irq_set_meie(FALSE);
  tkmc_init_intctl();
  for (UINT irq = FIRST; irq <= LAST; ++irq) {
    TEST_ASSERT_FALSE_MESSAGE(host_xh3irq_is_enabled(irq), "still enabled");
    TEST_ASSERT_FALSE_MESSAGE(host_xh3irq_is_forced(irq), "still forced");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_xh3irq_priority(irq), "priority");
  }
  TEST_ASSERT_EQUAL_HEX32(CONTEXT_AFTER_START, host_xh3irq_context());
  TEST_ASSERT_TRUE(host_xh3irq_meie());
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_xh3irq_accesses_since_meie(),
                                 "the controller was touched after MEIE");
}

// 15 and 16 are the two sides of a window of the enable and force arrays, 3 and
// 4 those of a window of the priority array.
static const UINT s_numbers[] = {FIRST, 3, 4, 15, 16, FIRST_SPARE, LAST};

static void
test_a_handler_runs_once_with_the_irq_number_as_its_interrupt_number(void) {
  for (UINT i = 0; i < HOST_COUNT(s_numbers); ++i) {
    const UINT irq = s_numbers[i];
    host_reset();
    host_handler_intno = BEYOND;
    TEST_ASSERT_EQUAL(E_OK, tk_def_int(irq, &host_counting_hlng));
    EnableInt(irq, LOWEST_LEVEL);
    host_xh3irq_set_forced(irq, TRUE);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, take_interrupts(), "traps");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, host_handler_calls, "handler calls");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(irq, host_handler_intno, "number");
    TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_is_enabled(irq),
                             "a handled source was switched off");
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), "interrupts");
  }
}

// EnableInt() changes one source: four of them share a word of priorities and
// 16 a word of enable bits.
static void test_enable_int_sets_priority_and_enable_of_one_source_only(void) {
  enum { OTHER_PRIORITY = 6 };
  for (UINT i = 0; i < HOST_COUNT(s_numbers); ++i) {
    for (INT level = LOWEST_LEVEL; level <= HIGHEST_LEVEL; ++level) {
      const UINT irq = s_numbers[i];
      host_reset();
      for (UINT other = FIRST; other <= LAST; ++other) {
        host_xh3irq_set_priority(other, OTHER_PRIORITY);
      }
      EnableInt(irq, level);
      for (UINT other = FIRST; other <= LAST; ++other) {
        TEST_ASSERT_EQUAL_UINT_MESSAGE(other == irq ? (UINT)level
                                                    : OTHER_PRIORITY,
                                       host_xh3irq_priority(other), "priority");
        TEST_ASSERT_EQUAL_MESSAGE(other == irq, host_xh3irq_is_enabled(other),
                                  "enable bit");
      }
      TEST_ASSERT_TRUE(host_interrupts_enabled());
    }
  }
}

static void test_disable_int_switches_one_source_off_only(void) {
  for (UINT i = 0; i < HOST_COUNT(s_numbers); ++i) {
    const UINT irq = s_numbers[i];
    host_reset();
    for (UINT other = FIRST; other <= LAST; ++other) {
      host_xh3irq_set_enabled(other, TRUE);
      host_xh3irq_set_priority(other, 5);
    }
    DisableInt(irq);
    for (UINT other = FIRST; other <= LAST; ++other) {
      TEST_ASSERT_EQUAL_MESSAGE(other != irq, host_xh3irq_is_enabled(other),
                                "enable bit");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(5, host_xh3irq_priority(other),
                                     "priority");
    }
    TEST_ASSERT_TRUE(host_interrupts_enabled());
  }
}

static void test_enable_int_and_disable_int_ignore_a_bad_number_or_level(void) {
  host_xh3irq_forget_accesses();
  EnableInt(BEYOND, LOWEST_LEVEL);
  EnableInt(HOST_NO_INTERRUPT, LOWEST_LEVEL);
  EnableInt(FIRST, 0);
  EnableInt(FIRST, HIGHEST_LEVEL + 1);
  EnableInt(FIRST, -1);
  DisableInt(BEYOND);
  DisableInt(HOST_NO_INTERRUPT);
  TEST_ASSERT_EQUAL_UINT(0, host_xh3irq_accesses());
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

static void check_only_one_source_is_pending(UINT irq, const char *what) {
  for (UINT other = FIRST; other <= LAST; ++other) {
    TEST_ASSERT_EQUAL_MESSAGE(other == irq, CheckInt(other), what);
  }
}

// CheckInt() is a question: it takes no request away, whether the source is
// enabled or not, so the handler still runs once after it.
static void test_check_int_reports_a_request_and_keeps_it(void) {
  for (UINT i = 0; i < HOST_COUNT(s_numbers); ++i) {
    const UINT irq = s_numbers[i];
    for (UINT forced = 0; forced < 2; ++forced) {
      const char *what = forced ? "MEIFA" : "device";
      host_reset();
      check_only_one_source_is_pending(BEYOND, what);
      if (forced) {
        host_xh3irq_set_forced(irq, TRUE);
      } else {
        host_xh3irq_set_line(irq, TRUE);
      }
      check_only_one_source_is_pending(irq, what);
      define(irq, host_counting_handler);
      EnableInt(irq, LOWEST_LEVEL);
      check_only_one_source_is_pending(irq, what);
      host_external_interrupt();
      TEST_ASSERT_EQUAL_UINT_MESSAGE(1, host_handler_calls, what);
      TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), what);
    }
  }
}

static BOOL s_pending_at_entry;
static BOOL s_pending_without_cause;

static void checking_handler(UINT intno) {
  ++host_handler_calls;
  s_pending_at_entry = CheckInt(intno);
  host_xh3irq_set_line(intno, FALSE);
  s_pending_without_cause = CheckInt(intno);
}

// Xh3irq has no claim: a device asks until its cause is gone. The request of
// MEIFA is gone when the handler starts.
static void
test_check_int_in_a_handler_tells_whether_the_source_still_asks(void) {
  for (UINT forced = 0; forced < 2; ++forced) {
    const char *what = forced ? "MEIFA" : "device";
    host_reset();
    s_pending_at_entry = forced;
    s_pending_without_cause = TRUE;
    define(LAST, checking_handler);
    EnableInt(LAST, LOWEST_LEVEL);
    host_xh3irq_set_forced(LAST, forced);
    host_xh3irq_set_line(LAST, !forced);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, take_interrupts(), what);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, host_handler_calls, what);
    TEST_ASSERT_EQUAL_MESSAGE(!forced, s_pending_at_entry, what);
    TEST_ASSERT_FALSE_MESSAGE(s_pending_without_cause, what);
  }
}

static void test_check_int_is_false_for_a_bad_number(void) {
  host_xh3irq_forget_accesses();
  TEST_ASSERT_FALSE(CheckInt(BEYOND));
  TEST_ASSERT_FALSE(CheckInt(HOST_NO_INTERRUPT));
  TEST_ASSERT_EQUAL_UINT(0, host_xh3irq_accesses());
}

static void test_clear_int_takes_back_the_forced_request_of_one_source(void) {
  enum { PRIORITY = 5 };
  for (UINT i = 0; i < HOST_COUNT(s_numbers); ++i) {
    const UINT irq = s_numbers[i];
    host_reset();
    for (UINT other = FIRST; other <= LAST; ++other) {
      host_xh3irq_set_forced(other, TRUE);
      host_xh3irq_set_enabled(other, TRUE);
      host_xh3irq_set_priority(other, PRIORITY);
    }
    ClearInt(irq);
    for (UINT other = FIRST; other <= LAST; ++other) {
      TEST_ASSERT_EQUAL_MESSAGE(other != irq, CheckInt(other), "pending");
      TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_is_enabled(other), "enable bit");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(PRIORITY, host_xh3irq_priority(other),
                                     "priority");
    }
    TEST_ASSERT_TRUE(host_interrupts_enabled());
  }
}

// The request of a device is a level: only the device takes it back.
static void test_clear_int_leaves_the_request_of_a_device(void) {
  define(FIRST, host_counting_handler);
  host_xh3irq_set_line(FIRST, TRUE);
  ClearInt(FIRST);
  TEST_ASSERT_TRUE_MESSAGE(CheckInt(FIRST), "the cause is still there");
  EnableInt(FIRST, LOWEST_LEVEL);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);

  host_xh3irq_set_line(FIRST, FALSE);
  ClearInt(FIRST);
  TEST_ASSERT_FALSE_MESSAGE(CheckInt(FIRST), "the cause is gone");
  TEST_ASSERT_EQUAL_UINT(0, take_interrupts());
}

// A higher level is served first.
static UINT s_order[4];
static UINT s_order_count;

static void noting_handler(UINT intno) {
  if (s_order_count < HOST_COUNT(s_order)) {
    s_order[s_order_count] = intno;
  }
  ++s_order_count;
}

static void check_order(const UINT *expected, UINT count, const char *what) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(count, s_order_count, what);
  TEST_ASSERT_EQUAL_UINT_ARRAY_MESSAGE(expected, s_order, count, what);
}

// The handler takes back a second request of its own source and leaves that of
// another one.
static void clearing_itself_handler(UINT intno) {
  const UW context = host_xh3irq_context();
  host_xh3irq_set_forced(FIRST, TRUE);
  host_xh3irq_set_forced(LAST, TRUE);
  UINT intsts;
  DI(intsts);
  ClearInt(intno);
  TEST_ASSERT_FALSE_MESSAGE(host_interrupts_enabled(), "MIE in a handler");
  EI(intsts);
  TEST_ASSERT_EQUAL_HEX32(context, host_xh3irq_context());
  TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_meie(), "MEIE in a handler");
  noting_handler(intno);
}

static void test_clear_int_in_a_handler_keeps_the_other_requests(void) {
  static const UINT expected[] = {FIRST, LAST};
  s_order_count = 0;
  define(FIRST, clearing_itself_handler);
  define(LAST, noting_handler);
  EnableInt(FIRST, LOWEST_LEVEL);
  EnableInt(LAST, LOWEST_LEVEL);
  host_xh3irq_set_forced(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(2, take_interrupts());
  check_order(expected, HOST_COUNT(expected), "handlers");
  TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_meie(), "MEIE after the handlers");
}

static void test_clear_int_ignores_a_bad_number(void) {
  host_xh3irq_forget_accesses();
  ClearInt(BEYOND);
  ClearInt(HOST_NO_INTERRUPT);
  TEST_ASSERT_EQUAL_UINT(0, host_xh3irq_accesses());
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

static void test_the_source_of_the_higher_level_is_served_first(void) {
  s_order_count = 0;
  define(FIRST, noting_handler);
  define(LAST, noting_handler);
  EnableInt(FIRST, LOWEST_LEVEL);
  EnableInt(LAST, HIGHEST_LEVEL);
  host_xh3irq_set_forced(FIRST, TRUE);
  host_xh3irq_set_forced(LAST, TRUE);
  TEST_ASSERT_EQUAL_UINT(2, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(2, s_order_count);
  TEST_ASSERT_EQUAL_UINT(LAST, s_order[0]);
  TEST_ASSERT_EQUAL_UINT(FIRST, s_order[1]);
}

// EndOfInt() has nothing to tell Xh3irq. Whatever a handler calls it with, the
// kernel goes on as after a handler that does not call it: the request that
// comes again during the handler is served once more, and so is that of the
// other source.
static const struct {
  UINT calls;
  UINT intno;
  const char *what;
} s_ends[] = {
    {0, FIRST, "not called"}, {1, FIRST, "its own number"},
    {2, FIRST, "twice"},      {1, LAST, "another number"},
    {1, BEYOND, "number 52"}, {1, HOST_NO_INTERRUPT, "no interrupt"},
};
static UINT s_end;

static void ending_handler(UINT intno) {
  if (s_order_count == 0) {
    host_xh3irq_set_forced(FIRST, TRUE);
    host_xh3irq_set_forced(LAST, TRUE);
  }
  noting_handler(intno);
  const UW context = host_xh3irq_context();
  const tkmc_interrupt_context *const active = tkmc_active_interrupt_context;
  UINT intsts;
  DI(intsts);
  for (UINT i = 0; i < s_ends[s_end].calls; ++i) {
    EndOfInt(s_ends[s_end].intno);
  }
  TEST_ASSERT_FALSE_MESSAGE(host_interrupts_enabled(), "MIE in a handler");
  EI(intsts);
  TEST_ASSERT_EQUAL_PTR(active, tkmc_active_interrupt_context);
  TEST_ASSERT_EQUAL_HEX32(context, host_xh3irq_context());
  TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_meie(), "MEIE in a handler");
}

static void test_end_of_int_changes_nothing_for_any_number(void) {
  static const UINT expected[] = {FIRST, FIRST, LAST};
  for (s_end = 0; s_end < HOST_COUNT(s_ends); ++s_end) {
    const char *what = s_ends[s_end].what;
    host_reset();
    s_order_count = 0;
    define(FIRST, ending_handler);
    define(LAST, ending_handler);
    EnableInt(FIRST, HIGHEST_LEVEL);
    EnableInt(LAST, LOWEST_LEVEL);
    host_xh3irq_set_forced(FIRST, TRUE);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, take_interrupts(), what);
    check_order(expected, HOST_COUNT(expected), what);
    TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_meie(), what);
    TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_is_enabled(FIRST), what);
    TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_is_enabled(LAST), what);
    TEST_ASSERT_NULL_MESSAGE(tkmc_active_interrupt_context, what);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), what);
  }
}

static void test_end_of_int_leaves_a_request_that_waits(void) {
  define(FIRST, host_counting_handler);
  host_xh3irq_set_forced(FIRST, TRUE);
  EndOfInt(FIRST);
  TEST_ASSERT_TRUE(CheckInt(FIRST));
  EnableInt(FIRST, LOWEST_LEVEL);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
}

static void test_tk_def_int_refuses_what_xh3irq_cannot_serve(void) {
  static const struct {
    UINT intno;
    ATR intatr;
    FP inthdr;
    ER expected;
    const char *what;
  } cases[] = {
      {BEYOND, TA_HLNG, (FP)host_counting_handler, E_PAR, "number 52"},
      {HOST_NO_INTERRUPT, TA_HLNG, (FP)host_counting_handler, E_PAR,
       "the value for no interrupt"},
      {FIRST, 2, (FP)host_counting_handler, E_RSATR, "unknown attribute"},
      {FIRST, TA_HLNG, NULL, E_PAR, "no handler"},
  };
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(FIRST, &host_counting_hlng));
  EnableInt(FIRST, LOWEST_LEVEL);
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < HOST_COUNT(cases); ++i) {
    const T_DINT definition = {.intatr = cases[i].intatr,
                               .inthdr = cases[i].inthdr};
    TEST_ASSERT_EQUAL_MESSAGE(cases[i].expected,
                              tk_def_int(cases[i].intno, &definition),
                              cases[i].what);
    host_assert_unchanged(&before, cases[i].what);
    // The handler that was defined before the refused call still runs.
    host_handler_calls = 0;
    host_xh3irq_set_forced(FIRST, TRUE);
    take_interrupts();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, host_handler_calls, cases[i].what);
  }
  TEST_ASSERT_EQUAL(E_PAR, tk_def_int(BEYOND, NULL));
}

// What the trap entry does up to the jump to the handler: the hart raises its
// priority, and the context record goes onto the interrupt stack.
static host_context_t take_interrupt_of_irq_0(tkmc_interrupt_context *context,
                                              UW *frame, ATR intatr) {
  enum { LEVEL = 3 };
  const T_DINT definition = {.intatr = intatr,
                             .inthdr = (FP)host_counting_handler};
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(FIRST, &definition));
  EnableInt(FIRST, LEVEL);
  host_xh3irq_set_forced(FIRST, TRUE);
  host_controller_enter();
  const host_context_t entered = host_enter(TRUE, TRUE);
  tkmc_prepare_external_interrupt(context, frame);
  return entered;
}

static void test_a_ta_asm_handler_of_irq_0_is_entered_and_finished(void) {
  _Alignas(16) UW frame[32] = {0};
  tkmc_interrupt_context context;
  const UW before = host_xh3irq_context();
  const host_context_t entered =
      take_interrupt_of_irq_0(&context, frame, TA_ASM);
  TEST_ASSERT_EQUAL_UINT(FIRST, context.intno);
  TEST_ASSERT_EQUAL_UINT(TKMC_INTERRUPT_KIND_ASM, context.kind);
  TEST_ASSERT_EQUAL_PTR(host_counting_handler, context.handler);
  TEST_ASSERT_EQUAL_PTR(frame, context.frame);
  TEST_ASSERT_EQUAL_PTR(&context, context.entry_sp);
  TEST_ASSERT_NOT_EQUAL_UINT(before, host_xh3irq_context());
  TEST_ASSERT_EQUAL_UINT(0, host_handler_calls);

  tkmc_finish_external_interrupt(&context);
  host_controller_leave();
  TEST_ASSERT_EQUAL_HEX32(before, host_xh3irq_context());
  TEST_ASSERT_NULL(tkmc_active_interrupt_context);
  host_leave(entered);
}

static void assert_ret_int_stops(void *entry_sp, const char *what) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  tkmc_interrupt_context *const active = tkmc_active_interrupt_context;
  const tkmc_interrupt_context record =
      active != NULL ? *active : (tkmc_interrupt_context){0};
  const UW context = host_xh3irq_context();
  host_fatal_t fatal;
  HOST_CATCH_FATAL_CONTEXT(fatal, tkmc_ret_int_from_sp(entry_sp));
  TEST_ASSERT_TRUE_MESSAGE(fatal.stopped, what);
  TEST_ASSERT_EQUAL_MESSAGE(TKMC_CONTEXT_RET_INT, fatal.api, what);
  TEST_ASSERT_TRUE_MESSAGE(fatal.interrupts_off, what);
  host_assert_unchanged(&before, what);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(active, tkmc_active_interrupt_context, what);
  if (active != NULL) {
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&record, active, sizeof(record), what);
  }
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(context, host_xh3irq_context(), what);
  host_check_kernel_queues();
}

// The return itself is assembly, so the suite xh3irq shows it on QEMU.
static void test_tk_ret_int_stops_in_a_bad_context(void) {
  _Alignas(16) UW frame[32] = {0};
  tkmc_interrupt_context context;
  UINT saved;
  host_two_tasks_and_objects();
  DI(saved);
  assert_ret_int_stops(NULL, "outside an interrupt");
  EI(saved);

  const struct {
    const char *what;
    ATR intatr;
    unsigned char *entry_sp;
    UINT depth;
    BOOL interrupts_on;
    BOOL no_task;
  } cases[] = {
      {"a TA_HLNG handler", TA_HLNG, (unsigned char *)&context, 1, FALSE,
       FALSE},
      {"another stack pointer", TA_ASM,
       (unsigned char *)&context + sizeof(void *), 1, FALSE, FALSE},
      {"another depth", TA_ASM, (unsigned char *)&context, 2, FALSE, FALSE},
      {"interrupts on", TA_ASM, (unsigned char *)&context, 1, TRUE, FALSE},
      {"no current task", TA_ASM, (unsigned char *)&context, 1, FALSE, TRUE},
  };
  for (UINT i = 0; i < HOST_COUNT(cases); ++i) {
    host_reset();
    host_two_tasks_and_objects();
    const host_context_t entered =
        take_interrupt_of_irq_0(&context, frame, cases[i].intatr);
    TCB *const task = current;
    tkmc_isr_depth = cases[i].depth;
    if (cases[i].interrupts_on) {
      EI(0);
    }
    if (cases[i].no_task) {
      current = NULL;
    }
    assert_ret_int_stops(cases[i].entry_sp, cases[i].what);
    current = task;
    tkmc_isr_depth = 1;
    DI(saved);
    tkmc_finish_external_interrupt(&context);
    host_controller_leave();
    host_leave(entered);
  }
}

// A device keeps its line up until its cause is gone, so a source without a
// handler would trap forever. The kernel switches it off, and no other source.
static void check_only_the_source_without_a_handler_is_switched_off(UINT irq) {
  for (UINT other = FIRST; other <= LAST; ++other) {
    host_xh3irq_set_enabled(other, TRUE);
    host_xh3irq_set_priority(other, LOWEST_LEVEL);
  }
  host_xh3irq_set_line(irq, TRUE);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, take_interrupts(), "traps");
  for (UINT other = FIRST; other <= LAST; ++other) {
    TEST_ASSERT_EQUAL_MESSAGE(other != irq, host_xh3irq_is_enabled(other),
                              "enable bit");
  }
  TEST_ASSERT_TRUE(host_xh3irq_meie());
  TEST_ASSERT_EQUAL_UINT(0, host_handler_calls);
}

static void test_a_source_without_a_handler_is_switched_off(void) {
  for (UINT i = 0; i < HOST_COUNT(s_numbers); ++i) {
    host_reset();
    check_only_the_source_without_a_handler_is_switched_off(s_numbers[i]);
  }
}

static void
test_a_source_whose_handler_was_removed_is_switched_off_until_redefined(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(FIRST, &host_counting_hlng));
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(FIRST, NULL));
  check_only_the_source_without_a_handler_is_switched_off(FIRST);

  define(FIRST, host_counting_handler);
  TEST_ASSERT_EQUAL_UINT(0, take_interrupts());
  EnableInt(FIRST, LOWEST_LEVEL);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, host_handler_calls,
                                 "the pending source was lost");
}

// The source can be gone when the trap reads the controller. IRQ 0 has a
// handler here: a number that stands for "none" must not reach it.
static void test_a_trap_that_finds_no_source_changes_nothing(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(FIRST, &host_counting_hlng));
  EnableInt(FIRST, LOWEST_LEVEL);
  _Alignas(16) UW frame[32] = {0};
  tkmc_interrupt_context context;
  enum { CONTEXT_IN_A_TRAP = 0x02048001 };
  host_xh3irq_set_context(CONTEXT_IN_A_TRAP);
  tkmc_isr_depth = 1;
  tkmc_prepare_external_interrupt(&context, frame);
  TEST_ASSERT_EQUAL_HEX32(HOST_NO_INTERRUPT, context.intno);
  TEST_ASSERT_NULL(tkmc_active_interrupt_context);
  tkmc_finish_external_interrupt(&context);
  tkmc_isr_depth = 0;
  TEST_ASSERT_EQUAL_HEX32(CONTEXT_IN_A_TRAP, host_xh3irq_context());
  TEST_ASSERT_EQUAL_UINT(0, host_handler_calls);
  TEST_ASSERT_TRUE(host_xh3irq_is_enabled(FIRST));
  TEST_ASSERT_TRUE(host_xh3irq_meie());
}

// The driver pattern of a line that stays up: the handler switches its source
// off, and a task removes the cause and enables the source again.
static void disabling_handler(UINT intno) {
  ++host_handler_calls;
  DisableInt(intno);
}

static void test_a_source_switched_off_in_its_handler_comes_back_later(void) {
  define(FIRST, disabling_handler);
  EnableInt(FIRST, LOWEST_LEVEL);
  host_xh3irq_set_line(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);

  host_xh3irq_set_line(FIRST, FALSE);
  EnableInt(FIRST, LOWEST_LEVEL);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, take_interrupts(), "no cause is left");

  host_xh3irq_set_line(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(2, host_handler_calls);
}

// PREEMPT of MEICONTEXT: the lowest level that gets in.
static UINT preempt(void) { return (host_xh3irq_context() >> 16) & 0x1f; }

// The sources whose handlers nest, each with a higher level than the one before
// it. A handler turns interrupts on and asks for the next source.
static const UINT *s_chain;
static UINT s_chain_length;
static UINT s_depth;
static UINT s_deepest;

static void chained_handler(UINT intno) {
  const UINT depth = ++s_depth;
  const UINT above = host_xh3irq_priority(intno) + 1;
  TEST_ASSERT_LESS_OR_EQUAL_UINT(s_chain_length, depth);
  TEST_ASSERT_EQUAL_UINT(s_chain[depth - 1], intno);
  s_deepest = depth;
  EI(0);
  TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_meie(), "MEIE in a handler");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(above, preempt(), "in a handler");
  if (depth < s_chain_length) {
    host_xh3irq_set_forced(s_chain[depth], TRUE);
    host_external_interrupt();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(above, preempt(), "after the nested one");
  }
  s_depth = depth - 1;
}

static void check_chain(const UINT *irqs, const INT *levels, UINT length) {
  s_chain = irqs;
  s_chain_length = length;
  s_depth = s_deepest = 0;
  for (UINT i = 0; i < length; ++i) {
    define(irqs[i], chained_handler);
    EnableInt(irqs[i], levels[i]);
  }
  host_xh3irq_set_forced(irqs[0], TRUE);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, take_interrupts(), "traps of a task");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(length, s_deepest, "depth");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(INTLEVEL_EI, preempt(), "after the handlers");
  TEST_ASSERT_TRUE_MESSAGE(host_xh3irq_meie(), "MEIE after the handlers");
}

static void test_a_source_of_a_higher_level_nests_in_a_handler(void) {
  static const UINT irqs[] = {FIRST, LAST};
  static const INT levels[] = {3, 7};
  check_chain(irqs, levels, HOST_COUNT(irqs));
}

static void test_15_levels_nest_and_every_level_comes_back(void) {
  UINT irqs[HIGHEST_LEVEL];
  INT levels[HIGHEST_LEVEL];
  for (UINT i = 0; i < HIGHEST_LEVEL; ++i) {
    irqs[i] = FIRST + i;
    levels[i] = (INT)(LOWEST_LEVEL + i);
  }
  check_chain(irqs, levels, HIGHEST_LEVEL);
}

static void interruptible_handler(UINT intno) {
  (void)intno;
  EI(0);
  host_xh3irq_set_forced(LAST, TRUE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_handler_calls, "nested");
}

static void test_the_same_and_a_lower_level_wait_for_the_handler(void) {
  static const struct {
    INT running;
    INT waiting;
  } levels[] = {{3, 3}, {3, 2}, {HIGHEST_LEVEL, HIGHEST_LEVEL}};
  for (UINT i = 0; i < HOST_COUNT(levels); ++i) {
    host_reset();
    define(FIRST, interruptible_handler);
    define(LAST, host_counting_handler);
    EnableInt(FIRST, levels[i].running);
    EnableInt(LAST, levels[i].waiting);
    host_xh3irq_set_forced(FIRST, TRUE);
    TEST_ASSERT_EQUAL_UINT(2, take_interrupts());
    TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  }
}

// The hart sets the priority at the trap, for the source that it saw then. The
// kernel reads the source later, and serves a higher one that came in between.
static void test_a_source_that_comes_after_the_entry_sets_the_priority(void) {
  enum { LOW = 2, HIGH = 9 };
  define(FIRST, host_counting_handler);
  define(LAST, host_counting_handler);
  EnableInt(FIRST, LOW);
  EnableInt(LAST, HIGH);
  host_xh3irq_set_forced(FIRST, TRUE);
  host_controller_enter();
  host_xh3irq_set_forced(LAST, TRUE);

  _Alignas(16) UW frame[32] = {0};
  tkmc_interrupt_context context;
  tkmc_isr_depth = 1;
  tkmc_prepare_external_interrupt(&context, frame);
  TEST_ASSERT_EQUAL_UINT(LAST, context.intno);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(HIGH + 1, preempt(), "in the handler");
  SetCtrlIntLevel(INTLEVEL_EI);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(HIGH + 1, preempt(), "the lowest level");
  tkmc_finish_external_interrupt(&context);
  tkmc_isr_depth = 0;
  host_controller_leave();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(INTLEVEL_EI, preempt(), "after the handler");

  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  TEST_ASSERT_EQUAL_UINT(FIRST, host_handler_intno);
}

// The mask level of the controller is the lowest priority that gets through, on
// the scale of the level of EnableInt(). PREEMPT of MEICONTEXT has that
// meaning.
static void test_ctrl_int_level_is_ei_after_boot(void) {
  host_xh3irq_set_context(0x00108000);
  tkmc_init_intctl();
  TEST_ASSERT_EQUAL_INT(INTLEVEL_EI, GetCtrlIntLevel());
  TEST_ASSERT_EQUAL_HEX32(CONTEXT_AFTER_START, host_xh3irq_context());
}

static void test_set_ctrl_int_level_is_the_preemption_priority(void) {
  const UW other_fields = 0xa5009320;
  for (INT level = INTLEVEL_EI; level <= INTLEVEL_DI; ++level) {
    host_xh3irq_set_context(other_fields);
    SetCtrlIntLevel(level);
    TEST_ASSERT_EQUAL_HEX32(other_fields | (UW)level << 16,
                            host_xh3irq_context());
    TEST_ASSERT_EQUAL_INT(level, GetCtrlIntLevel());
  }
}

static void test_a_level_out_of_range_is_cut_to_ei_or_di(void) {
  static const INT below[] = {0, -1, INT_MIN};
  static const INT above[] = {INTLEVEL_DI + 1, 100, INT_MAX};
  for (UINT i = 0; i < HOST_COUNT(below); ++i) {
    SetCtrlIntLevel(INTLEVEL_DI);
    SetCtrlIntLevel(below[i]);
    TEST_ASSERT_EQUAL_INT(INTLEVEL_EI, GetCtrlIntLevel());
  }
  for (UINT i = 0; i < HOST_COUNT(above); ++i) {
    SetCtrlIntLevel(INTLEVEL_EI);
    SetCtrlIntLevel(above[i]);
    TEST_ASSERT_EQUAL_INT(INTLEVEL_DI, GetCtrlIntLevel());
  }
}

static void
test_a_source_gets_through_when_its_priority_is_at_least_the_level(void) {
  for (INT level = INTLEVEL_EI; level <= INTLEVEL_DI; ++level) {
    for (INT priority = LOWEST_LEVEL; priority <= HIGHEST_LEVEL; ++priority) {
      host_reset();
      define(FIRST, host_counting_handler);
      EnableInt(FIRST, priority);
      SetCtrlIntLevel(level);
      host_xh3irq_set_forced(FIRST, TRUE);
      take_interrupts();
      TEST_ASSERT_EQUAL_UINT_MESSAGE(priority >= level ? 1 : 0,
                                     host_handler_calls,
                                     "a source passed or not, wrongly");
      TEST_ASSERT_EQUAL_INT_MESSAGE(level, GetCtrlIntLevel(), "afterwards");
    }
  }
}

// The level has nothing to do with the interrupt flag of the CPU, which DI()
// and EI() own.
static void test_ctrl_int_level_calls_leave_the_interrupt_flag_alone(void) {
  UINT intsts;
  DI(intsts);
  SetCtrlIntLevel(INTLEVEL_DI);
  TEST_ASSERT_EQUAL_INT(INTLEVEL_DI, GetCtrlIntLevel());
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  EI(intsts);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  SetCtrlIntLevel(INTLEVEL_EI);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

static INT s_level_seen;

static void masking_handler(UINT intno) {
  (void)intno;
  SetCtrlIntLevel(INTLEVEL_DI);
  s_level_seen = GetCtrlIntLevel();
}

static void test_a_level_set_in_a_handler_lasts_until_it_returns(void) {
  enum { LEVEL = 2 };
  s_level_seen = 0;
  define(FIRST, masking_handler);
  EnableInt(FIRST, LEVEL);
  SetCtrlIntLevel(LEVEL);
  host_xh3irq_set_forced(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_INT(INTLEVEL_DI, s_level_seen);
  TEST_ASSERT_EQUAL_INT(LEVEL, GetCtrlIntLevel());
}

// Xh3irq has no claim: the source of a handler asks until its cause is gone. A
// level at or below its priority would run the handler inside itself. A second
// call ends the request at once, so that a wrong kernel does not nest without
// an end.
static void lowering_handler(UINT intno) {
  if (++host_handler_calls == 1) {
    EI(0);
    SetCtrlIntLevel(INTLEVEL_EI);
    s_level_seen = GetCtrlIntLevel();
    host_external_interrupt();
  }
  host_xh3irq_set_line(intno, FALSE);
}

static void test_a_handler_cannot_lower_the_level_below_its_own_priority(void) {
  enum { LEVEL = 3 };
  define(FIRST, lowering_handler);
  EnableInt(FIRST, LEVEL);
  host_xh3irq_set_line(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  TEST_ASSERT_EQUAL_INT(LEVEL + 1, s_level_seen);
  TEST_ASSERT_EQUAL_INT(INTLEVEL_EI, GetCtrlIntLevel());
}

static void demoted_lowering_handler(UINT intno) {
  enum { LOWER = 2 };
  EnableInt(intno, LOWER);
  SetCtrlIntLevel(INTLEVEL_EI);
  s_level_seen = GetCtrlIntLevel();
}

// Otherwise a handler could let in sources that its own entry holds back, and
// the handlers could nest deeper than there are levels.
static void test_a_handler_that_lowers_its_priority_keeps_its_level(void) {
  enum { LEVEL = 9 };
  define(FIRST, demoted_lowering_handler);
  EnableInt(FIRST, LEVEL);
  host_xh3irq_set_forced(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_INT(LEVEL + 1, s_level_seen);
}

static INT s_outer_level_seen;

static void outer_lowering_handler(UINT intno) {
  (void)intno;
  EI(0);
  host_xh3irq_set_line(LAST, TRUE);
  host_external_interrupt();
  SetCtrlIntLevel(INTLEVEL_EI);
  s_outer_level_seen = GetCtrlIntLevel();
}

static void
test_a_nested_handler_cannot_lower_the_level_below_its_priority(void) {
  enum { OUTER = 2, INNER = 5 };
  define(FIRST, outer_lowering_handler);
  define(LAST, lowering_handler);
  EnableInt(FIRST, OUTER);
  EnableInt(LAST, INNER);
  host_xh3irq_set_forced(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  TEST_ASSERT_EQUAL_INT(INNER + 1, s_level_seen);
  TEST_ASSERT_EQUAL_INT(OUTER + 1, s_outer_level_seen);
}

static UINT s_steps[4];
static UINT s_step_count;
enum { ENTER = 100, HANDLER = 200, LEAVE = 300 };

static void step(UINT what) {
  if (s_step_count < HOST_COUNT(s_steps)) {
    s_steps[s_step_count] = what;
  }
  ++s_step_count;
}
static void hook_enter(UINT intno) { step(ENTER + intno); }
static void hooked_handler(UINT intno) { step(HANDLER + intno); }
static void hook_leave(UINT intno) { step(LEAVE + intno); }

static void test_the_interrupt_hook_runs_around_the_handler_of_irq_0(void) {
  s_step_count = 0;
  define(FIRST, hooked_handler);
  EnableInt(FIRST, LOWEST_LEVEL);
  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(&(TD_HINT){.enter = (FP)hook_enter,
                                                    .leave = (FP)hook_leave}));
  host_xh3irq_set_forced(FIRST, TRUE);
  take_interrupts();
  TEST_ASSERT_EQUAL_UINT(3, s_step_count);
  TEST_ASSERT_EQUAL_UINT(ENTER, s_steps[0]);
  TEST_ASSERT_EQUAL_UINT(HANDLER, s_steps[1]);
  TEST_ASSERT_EQUAL_UINT(LEAVE, s_steps[2]);

  TEST_ASSERT_EQUAL_INT(E_OK, td_hok_int(NULL));
  host_xh3irq_set_forced(FIRST, TRUE);
  take_interrupts();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(4, s_step_count, "after the clear");
  TEST_ASSERT_EQUAL_UINT(HANDLER, s_steps[3]);
}

// The model against section 3.8.6.1 of the datasheet, without the kernel. The
// values of MEICONTEXT are written out: PPPREEMPT in bits 31 to 28, PPREEMPT in
// 27 to 24, PREEMPT in 20 to 16, NOIRQ in 15, IRQ in 12 to 4, MRETEIRQ in 0.
enum { MEINEXT_UPDATE = 1, LAST_LEVEL = 7 };

static void request(UINT irq, UINT priority) {
  host_xh3irq_set_priority(irq, priority);
  host_xh3irq_set_enabled(irq, TRUE);
  host_xh3irq_set_line(irq, TRUE);
}

static void test_the_model_pushes_the_priorities_when_the_hart_enters(void) {
  host_xh3irq_set_context(0x32048000);
  request(LAST, LAST_LEVEL);
  xh3irq_enter_external();
  TEST_ASSERT_EQUAL_HEX32(0x24088001, host_xh3irq_context());
}

// A request can go away between the trap and the entry. The datasheet does not
// give PREEMPT for it: the model takes the value that lets nothing in.
static void
test_the_model_masks_all_when_the_hart_enters_without_a_source(void) {
  host_xh3irq_set_context(0x32048000);
  xh3irq_enter_external();
  TEST_ASSERT_EQUAL_HEX32(0x24108001, host_xh3irq_context());
}

static void test_the_model_pops_the_priorities_at_mret(void) {
  host_xh3irq_set_context(0x24088001);
  xh3irq_mret();
  TEST_ASSERT_EQUAL_HEX32(0x02048000, host_xh3irq_context());
}

static void
test_the_model_keeps_the_priorities_at_an_mret_without_mreteirq(void) {
  host_xh3irq_set_context(0x24088000);
  xh3irq_mret();
  TEST_ASSERT_EQUAL_HEX32(0x24088000, host_xh3irq_context());
}

static void test_another_trap_takes_the_return_of_the_priorities_away(void) {
  host_xh3irq_set_context(0x24088001);
  xh3irq_enter_other();
  TEST_ASSERT_EQUAL_HEX32(0x24088000, host_xh3irq_context());
  xh3irq_mret();
  TEST_ASSERT_EQUAL_HEX32(0x24088000, host_xh3irq_context());
}

static void test_a_read_of_meinext_with_update_moves_the_priority(void) {
  request(LAST, LAST_LEVEL);
  UW old = 0;
  TEST_ASSERT_TRUE(
      xh3irq_access(XH3IRQ_MEINEXT, CSR_SET, MEINEXT_UPDATE, &old));
  TEST_ASSERT_EQUAL_HEX32(LAST << 2, old);
  TEST_ASSERT_EQUAL_HEX32(0x00080330, host_xh3irq_context());
}

static void test_a_read_of_meinext_with_update_and_no_source_masks_all(void) {
  UW old = 0;
  TEST_ASSERT_TRUE(
      xh3irq_access(XH3IRQ_MEINEXT, CSR_SET, MEINEXT_UPDATE, &old));
  TEST_ASSERT_BITS_HIGH(0x80000000u, old);
  TEST_ASSERT_EQUAL_HEX32(0x00108000, host_xh3irq_context());
}

static void test_the_model_refuses_other_writes_to_meinext(void) {
  static const struct {
    csr_op_t op;
    UW operand;
  } writes[] = {{CSR_WRITE, 1}, {CSR_SET, 2}, {CSR_CLEAR, 1}, {CSR_CLEAR, 0}};
  request(LAST, LAST_LEVEL);
  for (UINT i = 0; i < HOST_COUNT(writes); ++i) {
    UW old;
    TEST_ASSERT_FALSE(
        xh3irq_access(XH3IRQ_MEINEXT, writes[i].op, writes[i].operand, &old));
    TEST_ASSERT_EQUAL_HEX32(CONTEXT_AFTER_START, host_xh3irq_context());
  }
}

static void test_the_model_admits_an_enabled_source_from_the_priority_on(void) {
  host_xh3irq_set_context(0x00048000);
  host_xh3irq_set_enabled(LAST, TRUE);
  host_xh3irq_set_priority(LAST, 3);
  TEST_ASSERT_FALSE(xh3irq_admits(LAST));
  host_xh3irq_set_priority(LAST, 4);
  TEST_ASSERT_TRUE(xh3irq_admits(LAST));
  host_xh3irq_set_priority(LAST, 5);
  TEST_ASSERT_TRUE(xh3irq_admits(LAST));
  host_xh3irq_set_enabled(LAST, FALSE);
  TEST_ASSERT_FALSE(xh3irq_admits(LAST));
}

// PREEMPT has 5 bits, so that it can be above the highest priority.
static void test_the_model_lets_nothing_in_at_a_priority_of_16(void) {
  host_xh3irq_set_context(0x00108000);
  request(LAST, HIGHEST_LEVEL);
  TEST_ASSERT_FALSE(xh3irq_admits(LAST));
  TEST_ASSERT_FALSE(xh3irq_raises());
  host_xh3irq_set_context(0x000f8000);
  TEST_ASSERT_TRUE(xh3irq_admits(LAST));
  TEST_ASSERT_TRUE(xh3irq_raises());
}

static UINT s_preempt_in_handler;
static void noting_preempt_handler(UINT intno) {
  (void)intno;
  s_preempt_in_handler = preempt();
}

static void test_the_priority_is_back_after_a_handler(void) {
  enum { LEVEL = 3 };
  s_preempt_in_handler = 0;
  define(FIRST, noting_preempt_handler);
  EnableInt(FIRST, LEVEL);
  host_xh3irq_set_forced(FIRST, TRUE);
  TEST_ASSERT_EQUAL_UINT(1, take_interrupts());
  TEST_ASSERT_EQUAL_UINT(LEVEL + 1, s_preempt_in_handler);
  TEST_ASSERT_EQUAL_UINT(INTLEVEL_EI, preempt());
}

void run_xh3irq_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_the_priority_is_back_after_a_handler);
  RUN_TEST(test_the_model_pushes_the_priorities_when_the_hart_enters);
  RUN_TEST(test_the_model_masks_all_when_the_hart_enters_without_a_source);
  RUN_TEST(test_the_model_pops_the_priorities_at_mret);
  RUN_TEST(test_the_model_keeps_the_priorities_at_an_mret_without_mreteirq);
  RUN_TEST(test_another_trap_takes_the_return_of_the_priorities_away);
  RUN_TEST(test_a_read_of_meinext_with_update_moves_the_priority);
  RUN_TEST(test_a_read_of_meinext_with_update_and_no_source_masks_all);
  RUN_TEST(test_the_model_refuses_other_writes_to_meinext);
  RUN_TEST(test_the_model_admits_an_enabled_source_from_the_priority_on);
  RUN_TEST(test_the_model_lets_nothing_in_at_a_priority_of_16);
  RUN_TEST(test_init_intctl_resets_every_array_and_then_sets_meie);
  RUN_TEST(
      test_a_handler_runs_once_with_the_irq_number_as_its_interrupt_number);
  RUN_TEST(test_enable_int_sets_priority_and_enable_of_one_source_only);
  RUN_TEST(test_disable_int_switches_one_source_off_only);
  RUN_TEST(test_enable_int_and_disable_int_ignore_a_bad_number_or_level);
  RUN_TEST(test_check_int_reports_a_request_and_keeps_it);
  RUN_TEST(test_check_int_in_a_handler_tells_whether_the_source_still_asks);
  RUN_TEST(test_check_int_is_false_for_a_bad_number);
  RUN_TEST(test_clear_int_takes_back_the_forced_request_of_one_source);
  RUN_TEST(test_clear_int_leaves_the_request_of_a_device);
  RUN_TEST(test_clear_int_in_a_handler_keeps_the_other_requests);
  RUN_TEST(test_clear_int_ignores_a_bad_number);
  RUN_TEST(test_the_source_of_the_higher_level_is_served_first);
  RUN_TEST(test_end_of_int_changes_nothing_for_any_number);
  RUN_TEST(test_end_of_int_leaves_a_request_that_waits);
  RUN_TEST(test_tk_def_int_refuses_what_xh3irq_cannot_serve);
  RUN_TEST(test_a_ta_asm_handler_of_irq_0_is_entered_and_finished);
  RUN_TEST(test_tk_ret_int_stops_in_a_bad_context);
  RUN_TEST(test_a_source_without_a_handler_is_switched_off);
  RUN_TEST(
      test_a_source_whose_handler_was_removed_is_switched_off_until_redefined);
  RUN_TEST(test_a_trap_that_finds_no_source_changes_nothing);
  RUN_TEST(test_a_source_switched_off_in_its_handler_comes_back_later);
  RUN_TEST(test_a_source_of_a_higher_level_nests_in_a_handler);
  RUN_TEST(test_the_same_and_a_lower_level_wait_for_the_handler);
  RUN_TEST(test_15_levels_nest_and_every_level_comes_back);
  RUN_TEST(test_a_source_that_comes_after_the_entry_sets_the_priority);
  RUN_TEST(test_ctrl_int_level_is_ei_after_boot);
  RUN_TEST(test_set_ctrl_int_level_is_the_preemption_priority);
  RUN_TEST(test_a_level_out_of_range_is_cut_to_ei_or_di);
  RUN_TEST(test_a_source_gets_through_when_its_priority_is_at_least_the_level);
  RUN_TEST(test_ctrl_int_level_calls_leave_the_interrupt_flag_alone);
  RUN_TEST(test_a_level_set_in_a_handler_lasts_until_it_returns);
  RUN_TEST(test_a_handler_cannot_lower_the_level_below_its_own_priority);
  RUN_TEST(test_a_handler_that_lowers_its_priority_keeps_its_level);
  RUN_TEST(test_a_nested_handler_cannot_lower_the_level_below_its_priority);
  RUN_TEST(test_the_interrupt_hook_runs_around_the_handler_of_irq_0);
}
