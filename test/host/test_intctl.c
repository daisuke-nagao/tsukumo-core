/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Interrupt handlers and the interrupt controller: tk_def_int(), the external
// interrupt entry with its default handler, EnableInt() and DisableInt(), and
// the PLIC threshold while a handler runs. The claims the QEMU machine cannot
// be made to give (a claim that finds nothing, a source above the table) are
// only tested here.

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "intctl.h"

enum { QUIET_SOURCE = 12 };

// start.S leaves mie.MEIE off, so that a system without this module accepts no
// external interrupt; boot turns it on here, once.
static void test_init_intctl_enables_the_external_interrupt_once(void) {
  TEST_ASSERT_EQUAL_UINT(1, host_external_interrupt_enable_count());
}

// A source above the table has no handler, so the default handler runs for it:
// it is switched off, and no other source is. Its word of enable bits is the
// one of its own number, not the first.
static void
test_default_handler_switches_off_source_beyond_table_and_completes_it(void) {
  TEST_ASSERT_EQUAL(E_OK,
                    tk_def_int(HOST_SOME_SOURCE,
                               &(T_DINT){.intatr = TA_HLNG,
                                         .inthdr = (FP)host_counting_handler}));
  for (UINT src = CFN_MAX_INTNO; src < PLIC_SOURCE_COUNT; ++src) {
    for (UINT other = 1; other < PLIC_SOURCE_COUNT; ++other) {
      host_plic_set_enabled(other, TRUE);
    }
    host_plic_set_priority(src, 1);
    host_log_count = 0; // One claim leaves a few entries; the log is small.
    host_plic_raise(src);
    host_external_interrupt();
    for (UINT other = 1; other < PLIC_SOURCE_COUNT; ++other) {
      TEST_ASSERT_EQUAL_MESSAGE(other != src, host_plic_is_enabled(other),
                                "only the claimed source is switched off");
    }
    TEST_ASSERT_EQUAL_UINT(src, host_last_write(host_plic_claim_port()));
  }
  TEST_ASSERT_EQUAL_UINT(0, host_handler_calls);
}

// The first and the last number of the table are served like any other, and
// with their own number.
static void
test_tk_def_int_serves_first_and_last_interrupt_number_with_own_number(void) {
  static const UINT edges[] = {1, CFN_MAX_INTNO - 1};
  for (UINT i = 0; i < 2; ++i) {
    host_handler_calls = 0;
    host_handler_intno = 0;
    TEST_ASSERT_EQUAL(E_OK, tk_def_int(edges[i], &host_counting_hlng));
    EnableInt(edges[i], 1);
    host_plic_raise(edges[i]);
    host_external_interrupt();
    TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
    TEST_ASSERT_EQUAL_UINT(edges[i], host_handler_intno);
  }
}

// The enable bits of 32 sources share a word: switching one on or off keeps the
// others, in its own word and in the next.
static void
test_enable_int_and_disable_int_keep_other_sources_in_shared_word(void) {
  host_plic_set_enabled(11, TRUE);
  host_plic_set_enabled(33, TRUE);
  EnableInt(10, 1);
  TEST_ASSERT_TRUE(host_plic_is_enabled(10));
  TEST_ASSERT_TRUE(host_plic_is_enabled(11));
  TEST_ASSERT_TRUE(host_plic_is_enabled(33));
  DisableInt(10);
  TEST_ASSERT_FALSE(host_plic_is_enabled(10));
  TEST_ASSERT_TRUE(host_plic_is_enabled(11));
  TEST_ASSERT_TRUE(host_plic_is_enabled(33));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

// A driver written to the service profile: it calls the controller functions
// only when the profile says they are there, and gives EnableInt() a level only
// when the profile says it takes one. The kernel exports EnableInt(intno,
// level) and sets the PLIC priority from the level, so the profile must say
// both, or such a driver loses the call or fails to compile.
#if !TK_SUPPORT_INTCTRL
#error "TK_SUPPORT_INTCTRL must say EnableInt() and DisableInt() exist"
#endif

static void enable_as_the_profile_says(UINT intno, INT level) {
#if TK_HAS_ENAINTLEVEL
  EnableInt(intno, level);
#else
  (void)level;
  EnableInt(intno);
#endif
}

static void test_enable_int_sets_source_at_its_level_for_profile_driver(void) {
  enum { LEVEL = 3 };
  enable_as_the_profile_says(HOST_SOME_SOURCE, LEVEL);
  TEST_ASSERT_TRUE(host_plic_is_enabled(HOST_SOME_SOURCE));
  TEST_ASSERT_EQUAL_UINT32(LEVEL,
                           in_w(host_plic_priority_port(HOST_SOME_SOURCE)));
}

// A number outside the table, and a level that is no priority, are ignored
// before any register is read or written (the fake fails on a wild address).
static void
test_enable_int_ignores_bad_number_or_level_without_register_access(void) {
  host_plic_set_enabled(CFN_MAX_INTNO, TRUE);
  host_log_count = 0;
  EnableInt(0, 1);
  EnableInt(CFN_MAX_INTNO, 1);
  EnableInt(0xffffffffu, 1);
  EnableInt(HOST_SOME_SOURCE, 0);
  EnableInt(HOST_SOME_SOURCE, PLIC_MAX_PRIORITY + 1);
  EnableInt(HOST_SOME_SOURCE, -1);
  DisableInt(0);
  DisableInt(CFN_MAX_INTNO);
  DisableInt(0xffffffffu);
  TEST_ASSERT_EQUAL_UINT(0, host_log_count);
  TEST_ASSERT_TRUE(host_plic_is_enabled(CFN_MAX_INTNO));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

// A call that is refused changes nothing, and the handler defined before it is
// still the one that runs.
static void test_tk_def_int_refused_definition_keeps_old_handler(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(HOST_SOME_SOURCE, &host_counting_hlng));
  T_DINT no_handler = {.intatr = TA_HLNG, .inthdr = NULL};
  T_DINT unknown_attribute = {.intatr = 2, .inthdr = (FP)host_counting_handler};
  TEST_ASSERT_EQUAL(E_PAR, tk_def_int(0, NULL));
  TEST_ASSERT_EQUAL(E_PAR, tk_def_int(CFN_MAX_INTNO, NULL));
  TEST_ASSERT_EQUAL(E_PAR, tk_def_int(0xffffffffu, NULL));
  TEST_ASSERT_EQUAL(E_PAR, tk_def_int(HOST_SOME_SOURCE, &no_handler));
  TEST_ASSERT_EQUAL(E_RSATR, tk_def_int(HOST_SOME_SOURCE, &unknown_attribute));
  EnableInt(HOST_SOME_SOURCE, 1);
  host_plic_raise(HOST_SOME_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  TEST_ASSERT_EQUAL_UINT(HOST_SOME_SOURCE, host_handler_intno);
}

// The ISR state alone refuses the call, with interrupts on: on the target a
// handler runs with them off, and the state is what a later handler that turns
// them on would be judged by.
static void test_tk_def_int_refuses_call_in_isr_state(void) {
  // Depth 2 is a trap taken inside a trap: still the ISR state.
  for (UINT depth = 1; depth <= 2; ++depth) {
    tkmc_isr_depth = depth;
    TEST_ASSERT_EQUAL(E_CTX, tk_def_int(HOST_SOME_SOURCE, &host_counting_hlng));
  }
  tkmc_isr_depth = 0;
  EnableInt(HOST_SOME_SOURCE, 1);
  host_plic_raise(HOST_SOME_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_handler_calls,
                                 "a refused call defined a handler");
}

static void disabling_handler(UINT intno) {
  host_handler_calls += 1;
  DisableInt(intno);
}

// A handler may switch its own source off, as a driver does until the deferred
// work is done, and the source is still completed: the PLIC ignores the
// completion of a source that is not enabled, which would leave it claimed.
static void test_disable_int_in_handler_still_completes_source(void) {
  TEST_ASSERT_EQUAL(
      E_OK,
      tk_def_int(HOST_SOME_SOURCE, &(T_DINT){.intatr = TA_HLNG,
                                             .inthdr = (FP)disabling_handler}));
  EnableInt(HOST_SOME_SOURCE, 1);
  host_plic_raise(HOST_SOME_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  TEST_ASSERT_FALSE_MESSAGE(host_plic_is_enabled(HOST_SOME_SOURCE),
                            "the handler's DisableInt() was undone");
  TEST_ASSERT_EQUAL_UINT(0, host_plic_ignored_completions());
  TEST_ASSERT_EQUAL_UINT(HOST_SOME_SOURCE,
                         host_last_write(host_plic_claim_port()));
}

// A source that the default handler switches off is completed while it is
// still enabled, for the same reason.
static void
test_default_handler_completes_source_before_switching_it_off(void) {
  EnableInt(HOST_SOME_SOURCE, 1);
  host_plic_raise(HOST_SOME_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_FALSE(host_plic_is_enabled(HOST_SOME_SOURCE));
  TEST_ASSERT_EQUAL_UINT(0, host_plic_ignored_completions());
  TEST_ASSERT_EQUAL_UINT(HOST_SOME_SOURCE,
                         host_last_write(host_plic_claim_port()));
}

// The calls that save and restore the interrupt flag put it back as they found
// it: with interrupts off, they stay off.
static void test_interrupt_calls_leave_interrupts_off_when_found_off(void) {
  UINT intsts;
  DI(intsts);
  EnableInt(HOST_SOME_SOURCE, 1);
  DisableInt(HOST_SOME_SOURCE);
  EnableInt(0, 1);
  TEST_ASSERT_EQUAL(E_CTX, tk_def_int(HOST_SOME_SOURCE, &host_counting_hlng));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  EI(intsts);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

// The threshold is what keeps a source of the same or a lower priority out of a
// handler that has interrupts on: the PLIC raises only a source whose priority
// is above it. It is the priority of the source being served while the handler
// runs, and what it was before afterwards.
static UW s_threshold_seen;
static UW s_threshold_seen_after_nested;
static UW s_inner_threshold_seen;

static void threshold_probe(UINT intno) {
  (void)intno;
  host_handler_calls += 1;
  s_threshold_seen = host_plic_threshold();
}

static void defines(UINT intno, void (*handler)(UINT)) {
  TEST_ASSERT_EQUAL(E_OK, tk_def_int(intno, &(T_DINT){.intatr = TA_HLNG,
                                                      .inthdr = (FP)handler}));
}

static void test_handler_runs_with_threshold_at_priority_of_its_source(void) {
  defines(HOST_OUTER_SOURCE, threshold_probe);
  EnableInt(HOST_OUTER_SOURCE, 3);
  host_plic_raise(HOST_OUTER_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(1, host_handler_calls);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(3, s_threshold_seen,
                                 "the threshold in the handler");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_plic_threshold(),
                                 "the threshold after the handler");
}

static void nesting_handler(UINT intno) {
  (void)intno;
  s_threshold_seen = host_plic_threshold();
  host_plic_raise(HOST_INNER_SOURCE);
  host_external_interrupt(); // The trap of a higher priority source.
  s_threshold_seen_after_nested = host_plic_threshold();
}

static void inner_handler(UINT intno) {
  (void)intno;
  s_inner_threshold_seen = host_plic_threshold();
}

static void test_nested_trap_raises_threshold_and_restores_outer_one(void) {
  defines(HOST_OUTER_SOURCE, nesting_handler);
  defines(HOST_INNER_SOURCE, inner_handler);
  EnableInt(HOST_OUTER_SOURCE, 2);
  EnableInt(HOST_INNER_SOURCE, 5);
  host_plic_raise(HOST_OUTER_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(2, s_threshold_seen);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(5, s_inner_threshold_seen,
                                 "the threshold in the nested handler");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      2, s_threshold_seen_after_nested,
      "the nested trap did not give back the outer threshold");
  TEST_ASSERT_EQUAL_UINT(0, host_plic_threshold());
}

// A source with no handler is switched off and completed, which is short, so
// the threshold is left alone.
static void
test_default_handler_leaves_threshold_alone_for_source_without_handler(void) {
  EnableInt(QUIET_SOURCE, 6);
  host_plic_raise(QUIET_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_FALSE(host_plic_is_enabled(QUIET_SOURCE));
  TEST_ASSERT_EQUAL_UINT(0, host_plic_threshold_highest());
}

static void enabling_handler(UINT intno) {
  (void)intno;
  EnableInt(QUIET_SOURCE, 1);
  s_threshold_seen = host_plic_threshold();
}

// EnableInt() writes the threshold so that the PLIC looks for a source again
// (see kernel/intctl_plic.h). It writes the value the threshold has: a 0 would
// let every source into the handler that called it.
static void test_enable_int_keeps_threshold_it_finds(void) {
  defines(HOST_OUTER_SOURCE, enabling_handler);
  EnableInt(HOST_OUTER_SOURCE, 4);
  host_plic_raise(HOST_OUTER_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(4, s_threshold_seen,
                                 "EnableInt() changed the threshold");

  host_plic_set_threshold(3);
  EnableInt(QUIET_SOURCE, 2);
  TEST_ASSERT_EQUAL_UINT(3, host_plic_threshold());
}

// The mask level of the controller is the lowest priority that gets through,
// on the scale of EnableInt()'s level; the PLIC threshold is one below it, as
// the PLIC lets through only a priority above the threshold.
static void test_ctrl_int_level_is_ei_after_boot(void) {
  host_plic_set_threshold(PLIC_MAX_PRIORITY);
  tkmc_init_intctl();
  TEST_ASSERT_EQUAL_INT(INTLEVEL_EI, GetCtrlIntLevel());
  TEST_ASSERT_EQUAL_UINT(0, host_plic_threshold());
}

static void
test_set_ctrl_int_level_puts_the_threshold_one_below_the_level(void) {
  for (INT level = INTLEVEL_EI; level <= INTLEVEL_DI; ++level) {
    SetCtrlIntLevel(level);
    TEST_ASSERT_EQUAL_UINT((UW)level - 1, host_plic_threshold());
    TEST_ASSERT_EQUAL_INT(level, GetCtrlIntLevel());
  }
}

static void test_a_level_out_of_range_is_cut_to_ei_or_di(void) {
  static const INT below[] = {0, -1, -INTLEVEL_DI, INT_MIN};
  static const INT above[] = {INTLEVEL_DI + 1, 100, INT_MAX};
  for (UINT i = 0; i < sizeof below / sizeof below[0]; ++i) {
    SetCtrlIntLevel(INTLEVEL_DI);
    SetCtrlIntLevel(below[i]);
    TEST_ASSERT_EQUAL_INT(INTLEVEL_EI, GetCtrlIntLevel());
  }
  for (UINT i = 0; i < sizeof above / sizeof above[0]; ++i) {
    SetCtrlIntLevel(INTLEVEL_EI);
    SetCtrlIntLevel(above[i]);
    TEST_ASSERT_EQUAL_INT(INTLEVEL_DI, GetCtrlIntLevel());
    TEST_ASSERT_EQUAL_UINT(PLIC_MAX_PRIORITY, host_plic_threshold());
  }
}

// INTLEVEL_EI lets every source through and INTLEVEL_DI none, whatever the
// priorities are.
static void
test_a_source_gets_through_when_its_priority_is_at_least_the_level(void) {
  for (INT level = INTLEVEL_EI; level <= INTLEVEL_DI; ++level) {
    for (INT priority = 1; priority <= PLIC_MAX_PRIORITY; ++priority) {
      host_reset();
      TEST_ASSERT_EQUAL(E_OK,
                        tk_def_int(HOST_SOME_SOURCE, &host_counting_hlng));
      EnableInt(HOST_SOME_SOURCE, priority);
      SetCtrlIntLevel(level);
      host_plic_raise(HOST_SOME_SOURCE);
      host_external_interrupt();
      TEST_ASSERT_EQUAL_UINT_MESSAGE(priority >= level ? 1 : 0,
                                     host_handler_calls,
                                     "a source passed or not, wrongly");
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

// The kernel puts back the threshold that it found when a handler returns, so
// a level that a handler sets lasts until the handler returns.
static void level_setting_handler(UINT intno) {
  (void)intno;
  SetCtrlIntLevel(INTLEVEL_DI);
  s_threshold_seen = host_plic_threshold();
}

static void test_a_level_set_in_a_handler_lasts_until_it_returns(void) {
  defines(HOST_OUTER_SOURCE, level_setting_handler);
  EnableInt(HOST_OUTER_SOURCE, 2);
  SetCtrlIntLevel(2);
  host_plic_raise(HOST_OUTER_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(PLIC_MAX_PRIORITY, s_threshold_seen);
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, GetCtrlIntLevel(),
                                "the level that was found is not back");
}

// A handler may raise the level, not lower it below the priority of its own
// source: only a source of a higher priority nests in it, so the nesting stays
// within the number of priorities that the interrupt stack is sized for.
static UW s_threshold_after_lowering;
static INT s_level_seen;
static UW s_inner_threshold_after_lowering;

static void lowering_handler(UINT intno) {
  (void)intno;
  SetCtrlIntLevel(INTLEVEL_EI);
  s_threshold_after_lowering = host_plic_threshold();
  s_level_seen = GetCtrlIntLevel();
}

static void test_a_handler_cannot_lower_the_level_below_its_own_priority(void) {
  defines(HOST_OUTER_SOURCE, lowering_handler);
  EnableInt(HOST_OUTER_SOURCE, 3);
  host_plic_raise(HOST_OUTER_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(3, s_threshold_after_lowering);
  TEST_ASSERT_EQUAL_INT(4, s_level_seen);
  TEST_ASSERT_EQUAL_INT_MESSAGE(INTLEVEL_EI, GetCtrlIntLevel(),
                                "the level that was found is not back");
}

static void inner_lowering_handler(UINT intno) {
  (void)intno;
  SetCtrlIntLevel(INTLEVEL_EI);
  s_inner_threshold_after_lowering = host_plic_threshold();
}

static void outer_lowering_handler(UINT intno) {
  (void)intno;
  host_plic_raise(HOST_INNER_SOURCE);
  host_external_interrupt();
}

static void
test_a_nested_handler_cannot_lower_the_level_below_its_priority(void) {
  defines(HOST_OUTER_SOURCE, outer_lowering_handler);
  defines(HOST_INNER_SOURCE, inner_lowering_handler);
  EnableInt(HOST_OUTER_SOURCE, 2);
  EnableInt(HOST_INNER_SOURCE, 5);
  host_plic_raise(HOST_OUTER_SOURCE);
  host_external_interrupt();
  TEST_ASSERT_EQUAL_UINT(5, s_inner_threshold_after_lowering);
}

// A claim can return a source below a level that SetCtrlIntLevel() raised after
// the trap began. The handler then runs with the level that was in force.
static void
test_a_claim_below_the_level_does_not_lower_the_threshold_for_the_handler(
    void) {
  _Alignas(16) UW frame[32] = {0};
  tkmc_interrupt_context context;
  UINT saved;
  defines(HOST_OUTER_SOURCE, threshold_probe);
  EnableInt(HOST_OUTER_SOURCE, 3);
  SetCtrlIntLevel(INTLEVEL_DI);
  host_plic_raise(HOST_OUTER_SOURCE);
  DI(saved);
  tkmc_isr_depth = 1;
  tkmc_prepare_external_interrupt(&context, frame);
  TEST_ASSERT_EQUAL_UINT(HOST_OUTER_SOURCE, context.intno);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(PLIC_MAX_PRIORITY, host_plic_threshold(),
                                 "the entry lowered the threshold");
  tkmc_finish_external_interrupt(&context);
  TEST_ASSERT_EQUAL_UINT(PLIC_MAX_PRIORITY, host_plic_threshold());
  tkmc_isr_depth = 0;
  EI(saved);
}

void run_intctl_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(
      test_default_handler_switches_off_source_beyond_table_and_completes_it);
  RUN_TEST(
      test_tk_def_int_serves_first_and_last_interrupt_number_with_own_number);
  RUN_TEST(test_enable_int_and_disable_int_keep_other_sources_in_shared_word);
  RUN_TEST(test_enable_int_sets_source_at_its_level_for_profile_driver);
  RUN_TEST(test_enable_int_ignores_bad_number_or_level_without_register_access);
  RUN_TEST(test_tk_def_int_refused_definition_keeps_old_handler);
  RUN_TEST(test_init_intctl_enables_the_external_interrupt_once);
  RUN_TEST(test_tk_def_int_refuses_call_in_isr_state);
  RUN_TEST(test_disable_int_in_handler_still_completes_source);
  RUN_TEST(test_default_handler_completes_source_before_switching_it_off);
  RUN_TEST(test_interrupt_calls_leave_interrupts_off_when_found_off);
  RUN_TEST(test_handler_runs_with_threshold_at_priority_of_its_source);
  RUN_TEST(test_nested_trap_raises_threshold_and_restores_outer_one);
  RUN_TEST(
      test_default_handler_leaves_threshold_alone_for_source_without_handler);
  RUN_TEST(test_enable_int_keeps_threshold_it_finds);
  RUN_TEST(test_ctrl_int_level_is_ei_after_boot);
  RUN_TEST(test_set_ctrl_int_level_puts_the_threshold_one_below_the_level);
  RUN_TEST(test_a_level_out_of_range_is_cut_to_ei_or_di);
  RUN_TEST(test_a_source_gets_through_when_its_priority_is_at_least_the_level);
  RUN_TEST(test_ctrl_int_level_calls_leave_the_interrupt_flag_alone);
  RUN_TEST(test_a_level_set_in_a_handler_lasts_until_it_returns);
  RUN_TEST(test_a_handler_cannot_lower_the_level_below_its_own_priority);
  RUN_TEST(test_a_nested_handler_cannot_lower_the_level_below_its_priority);
  RUN_TEST(
      test_a_claim_below_the_level_does_not_lower_the_threshold_for_the_handler);
}
