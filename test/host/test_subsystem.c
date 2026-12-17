/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Subsystem management: tk_def_ssy(), tk_ref_ssy() and tk_evt_ssy().

#include <limits.h>
#include <stddef.h>
#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "subsystem.h"

// Three handlers to tell apart by address. They are never called by
// tk_def_ssy().
static void extended_svc_handler(void) {}
static void break_function(void) {}
static void event_function(void) {}

static T_DSSY full_packet(PRI ssypri) {
  return (T_DSSY){.ssyatr = 0,
                  .ssypri = ssypri,
                  .svchdr = (FP)extended_svc_handler,
                  .breakfn = (FP)break_function,
                  .eventfn = (FP)event_function};
}

// A running task to call from.
static void start_a_task(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static void
test_tk_def_ssy_keeps_priority_and_handlers_of_that_subsystem_only(void) {
  for (ID ssid = 1; ssid <= CFN_MAX_SSYID; ++ssid) {
    host_reset();
    start_a_task();
    const T_DSSY packet = full_packet(1 + ssid % CFN_MAX_SSYPRI);
    char label[32];
    snprintf(label, sizeof(label), "subsystem %d", (int)ssid);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_ssy(ssid, &packet), label);

    for (ID other = 1; other <= CFN_MAX_SSYID; ++other) {
      const SSYCB *ssycb = &tkmc_ssycbs[other - 1];
      if (other == ssid) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(packet.ssypri, ssycb->ssypri, label);
        TEST_ASSERT_TRUE_MESSAGE(ssycb->svchdr == packet.svchdr, label);
        TEST_ASSERT_TRUE_MESSAGE(ssycb->breakfn == packet.breakfn, label);
        TEST_ASSERT_TRUE_MESSAGE(ssycb->eventfn == packet.eventfn, label);
      } else {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, ssycb->ssypri, label);
      }
    }
    host_check_kernel_state();
  }
}

// The specification lets the event function and the break function be NULL.
// The kernel also takes a NULL extended SVC handler: it has no way to call one.
static void test_tk_def_ssy_accepts_null_handlers(void) {
  start_a_task();
  T_DSSY packet = {.ssyatr = 0, .ssypri = 2};

  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));

  TEST_ASSERT_EQUAL_INT(2, tkmc_ssycbs[9].ssypri);
  TEST_ASSERT_NULL(tkmc_ssycbs[9].svchdr);
  TEST_ASSERT_NULL(tkmc_ssycbs[9].breakfn);
  TEST_ASSERT_NULL(tkmc_ssycbs[9].eventfn);
  host_check_kernel_state();
}

// The priorities 1 to CFN_MAX_SSYPRI are all valid, and nothing else is.
static void test_tk_def_ssy_accepts_every_priority_from_1_to_the_maximum(void) {
  for (PRI ssypri = 1; ssypri <= CFN_MAX_SSYPRI; ++ssypri) {
    host_reset();
    start_a_task();
    const T_DSSY packet = full_packet(ssypri);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_ssy(10, &packet), "priority");

    TEST_ASSERT_EQUAL_INT_MESSAGE(ssypri, tkmc_ssycbs[9].ssypri, "priority");
  }
}

// The four contexts of a call: a task, a task inside DI(), an ISR, and an ISR
// that has turned interrupts on again.
static BOOL context_interrupts_off(UINT context) { return (context & 1) != 0; }
static BOOL context_in_isr(UINT context) { return (context & 2) != 0; }
enum { CONTEXT_COUNT = 4 };

static ER define_in_context(ID ssid, const T_DSSY *packet, UINT context) {
  const host_context_t entered =
      host_enter(context_in_isr(context), context_interrupts_off(context));
  const ER ercd = tk_def_ssy(ssid, packet);
  const BOOL enabled = host_interrupts_enabled();
  const BOOL still_in_isr = tkmc_in_isr();
  host_leave(entered);
  TEST_ASSERT_EQUAL(!context_interrupts_off(context), enabled);
  TEST_ASSERT_EQUAL(context_in_isr(context), still_in_isr);
  return ercd;
}

// The checks run in the order of the specification's error list: the ID, the
// packet (attribute, then priority), the context, and last whether the
// subsystem exists. A refusal changes nothing.
static void
test_tk_def_ssy_checks_id_attribute_priority_context_and_existence_in_order(
    void) {
  enum { TASK = 0, TASK_DI = 1, ISR = 2, ISR_EI = 3 };
  static const struct {
    const char *name;
    ID ssid;
    ATR ssyatr;
    PRI ssypri;
    BOOL defined; // The subsystem 10 is defined before the call.
    UINT context;
    ER expected;
  } ROWS[] = {
      {"ID 0", 0, 0, 1, FALSE, TASK, E_ID},
      {"ID below 0", -1, 0, 1, FALSE, TASK, E_ID},
      {"ID above the maximum", CFN_MAX_SSYID + 1, 0, 1, FALSE, TASK, E_ID},
      {"the largest ID", INT_MAX, 0, 1, FALSE, TASK, E_ID},
      {"ID 0 before a bad attribute", 0, 1, 0, FALSE, ISR, E_ID},
      {"a system attribute", 10, 1, 1, FALSE, TASK, E_RSATR},
      {"an implementation attribute", 10, 0x100, 1, FALSE, TASK, E_RSATR},
      {"every attribute bit", 10, (ATR)-1, 1, FALSE, TASK, E_RSATR},
      {"a bad attribute before a bad priority", 10, 1, 0, FALSE, TASK, E_RSATR},
      {"a bad attribute before the context", 10, 1, 1, FALSE, ISR, E_RSATR},
      {"priority 0", 10, 0, 0, FALSE, TASK, E_PAR},
      {"priority below 0", 10, 0, -1, FALSE, TASK, E_PAR},
      {"priority above the maximum", 10, 0, CFN_MAX_SSYPRI + 1, FALSE, TASK,
       E_PAR},
      {"a bad priority before the context", 10, 0, 0, FALSE, ISR, E_PAR},
      {"an ISR", 10, 0, 1, FALSE, ISR, E_CTX},
      {"an ISR with interrupts on", 10, 0, 1, FALSE, ISR_EI, E_CTX},
      {"the context before the existence", 10, 0, 1, TRUE, ISR, E_CTX},
      {"a subsystem that is defined", 10, 0, 1, TRUE, TASK, E_OBJ},
      {"a subsystem that is defined, in DI", 10, 0, 1, TRUE, TASK_DI, E_OBJ},
  };
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    host_reset();
    start_a_task();
    if (ROWS[i].defined) {
      const T_DSSY first = full_packet(9);
      TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &first));
    }
    const T_DSSY packet = {.ssyatr = ROWS[i].ssyatr,
                           .ssypri = ROWS[i].ssypri,
                           .svchdr = (FP)extended_svc_handler,
                           .breakfn = (FP)break_function,
                           .eventfn = (FP)event_function};
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        ROWS[i].expected,
        define_in_context(ROWS[i].ssid, &packet, ROWS[i].context),
        ROWS[i].name);

    host_assert_unchanged(&before, ROWS[i].name);
    host_check_kernel_state();
  }
}

// Calls with a valid packet are fine in a task with interrupts off.
static void test_tk_def_ssy_defines_in_a_task_with_interrupts_off(void) {
  start_a_task();
  const T_DSSY packet = full_packet(3);

  TEST_ASSERT_EQUAL_INT(E_OK, define_in_context(10, &packet, 1));

  TEST_ASSERT_EQUAL_INT(3, tkmc_ssycbs[9].ssypri);
}

// Before the first task there is no task part to call from.
static void test_tk_def_ssy_refuses_before_the_first_task(void) {
  const T_DSSY packet = full_packet(3);
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_ssy(10, &packet));

  host_assert_unchanged(&before, "before the first task");
}

// What the caller's packet holds before tk_ref_ssy() writes into it: a value
// that is no priority, so that a call that does not write is seen.
enum { UNWRITTEN = -12345 };

// A NULL packet removes the definition. The subsystem can be defined again,
// with other values, and the others are not touched.
static void
test_tk_def_ssy_with_null_packet_removes_only_that_definition(void) {
  start_a_task();
  const T_DSSY first = full_packet(3);
  const T_DSSY neighbour = full_packet(4);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &first));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(11, &neighbour));

  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, NULL));

  T_RSSY referred = {.ssypri = UNWRITTEN};
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ref_ssy(10, &referred));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_ssy(11, &referred));
  TEST_ASSERT_EQUAL_INT(4, referred.ssypri);
  TEST_ASSERT_TRUE(tkmc_ssycbs[11 - 1].eventfn == neighbour.eventfn);
  host_check_kernel_state(); // The removed entry holds nothing.

  const T_DSSY second = {.ssyatr = 0, .ssypri = 9, .eventfn = NULL};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &second));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_ssy(10, &referred));
  TEST_ASSERT_EQUAL_INT(9, referred.ssypri);
  TEST_ASSERT_NULL(tkmc_ssycbs[10 - 1].eventfn);
}

// The ID, then the context, then whether the subsystem is defined. A refusal
// changes nothing.
static void
test_tk_def_ssy_with_null_packet_checks_id_context_and_existence_in_order(
    void) {
  enum { TASK = 0, TASK_DI = 1, ISR = 2 };
  static const struct {
    const char *name;
    ID ssid;
    UINT context;
    ER expected;
  } ROWS[] = {
      {"ID 0", 0, TASK, E_ID},
      {"ID above the maximum", CFN_MAX_SSYID + 1, TASK, E_ID},
      {"the ID before the context", 0, ISR, E_ID},
      {"an ISR", 10, ISR, E_CTX},
      {"the context before the existence", 11, ISR, E_CTX},
      {"a subsystem that is not defined", 11, TASK, E_NOEXS},
      {"a subsystem that is not defined, in DI", 11, TASK_DI, E_NOEXS},
  };
  start_a_task();
  const T_DSSY packet = full_packet(3);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        ROWS[i].expected,
        define_in_context(ROWS[i].ssid, NULL, ROWS[i].context), ROWS[i].name);

    host_assert_unchanged(&before, ROWS[i].name);
  }
}

static void
test_tk_def_ssy_with_null_packet_removes_in_a_task_with_interrupts_off(void) {
  start_a_task();
  const T_DSSY packet = full_packet(3);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));

  TEST_ASSERT_EQUAL_INT(E_OK, define_in_context(10, NULL, 1));

  T_RSSY referred = {.ssypri = UNWRITTEN};
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ref_ssy(10, &referred));
}

static ER refer_in_context(ID ssid, T_RSSY *packet, UINT context) {
  const host_context_t entered =
      host_enter(context_in_isr(context), context_interrupts_off(context));
  const ER ercd = tk_ref_ssy(ssid, packet);
  const BOOL enabled = host_interrupts_enabled();
  const BOOL still_in_isr = tkmc_in_isr();
  host_leave(entered);
  TEST_ASSERT_EQUAL(!context_interrupts_off(context), enabled);
  TEST_ASSERT_EQUAL(context_in_isr(context), still_in_isr);
  return ercd;
}

static void test_tk_ref_ssy_returns_priority_of_each_defined_subsystem(void) {
  start_a_task();
  for (ID ssid = 1; ssid <= CFN_MAX_SSYID; ++ssid) {
    const T_DSSY packet = full_packet(1 + (ssid * 5) % CFN_MAX_SSYPRI);
    TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(ssid, &packet));
  }

  for (ID ssid = 1; ssid <= CFN_MAX_SSYID; ++ssid) {
    T_RSSY referred = {.ssypri = UNWRITTEN};
    char label[32];
    snprintf(label, sizeof(label), "subsystem %d", (int)ssid);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ref_ssy(ssid, &referred), label);

    TEST_ASSERT_EQUAL_INT_MESSAGE(1 + (ssid * 5) % CFN_MAX_SSYPRI,
                                  referred.ssypri, label);
  }
  host_check_kernel_state();
}

// A task, with or without interrupts off, may refer; an ISR may not.
static void
test_tk_ref_ssy_works_in_a_task_with_or_without_interrupts_off_not_in_an_isr(
    void) {
  enum { TASK = 0, TASK_DI = 1, ISR = 2, ISR_EI = 3 };
  start_a_task();
  const T_DSSY packet = full_packet(7);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));
  static const struct {
    const char *name;
    UINT context;
    ER expected;
  } ROWS[] = {{"a task", TASK, E_OK},
              {"a task with interrupts off", TASK_DI, E_OK},
              {"an ISR", ISR, E_CTX},
              {"an ISR with interrupts on", ISR_EI, E_CTX}};
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    T_RSSY referred = {.ssypri = UNWRITTEN};
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        ROWS[i].expected, refer_in_context(10, &referred, ROWS[i].context),
        ROWS[i].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].expected == E_OK ? 7 : UNWRITTEN,
                                  referred.ssypri, ROWS[i].name);
    host_assert_unchanged(&before, ROWS[i].name);
  }
}

// The ID, then the packet, then the context, then whether the subsystem is
// defined. A refusal writes nothing and changes nothing.
static void
test_tk_ref_ssy_checks_id_packet_context_and_existence_in_order(void) {
  enum { TASK = 0, ISR = 2 };
  static const struct {
    const char *name;
    ID ssid;
    BOOL null_packet;
    UINT context;
    ER expected;
  } ROWS[] = {
      {"ID 0", 0, FALSE, TASK, E_ID},
      {"ID below 0", -1, FALSE, TASK, E_ID},
      {"ID above the maximum", CFN_MAX_SSYID + 1, FALSE, TASK, E_ID},
      {"the ID before the packet", 0, TRUE, TASK, E_ID},
      {"the ID before the context", 0, FALSE, ISR, E_ID},
      {"a NULL packet", 10, TRUE, TASK, E_PAR},
      {"a NULL packet before the context", 10, TRUE, ISR, E_PAR},
      {"a NULL packet before the existence", 11, TRUE, TASK, E_PAR},
      {"an ISR", 10, FALSE, ISR, E_CTX},
      {"the context before the existence", 11, FALSE, ISR, E_CTX},
      {"a subsystem that is not defined", 11, FALSE, TASK, E_NOEXS},
  };
  start_a_task();
  const T_DSSY packet = full_packet(7);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    T_RSSY referred = {.ssypri = UNWRITTEN};
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        ROWS[i].expected,
        refer_in_context(ROWS[i].ssid, ROWS[i].null_packet ? NULL : &referred,
                         ROWS[i].context),
        ROWS[i].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(UNWRITTEN, referred.ssypri, ROWS[i].name);
    host_assert_unchanged(&before, ROWS[i].name);
  }
}

// Before the first task there is no task part to call from.
static void test_tk_ref_ssy_refuses_before_the_first_task(void) {
  T_RSSY referred = {.ssypri = UNWRITTEN};

  TEST_ASSERT_EQUAL_INT(E_CTX, tk_ref_ssy(10, &referred));

  TEST_ASSERT_EQUAL_INT(UNWRITTEN, referred.ssypri);
}

void run_subsystem_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_def_ssy_keeps_priority_and_handlers_of_that_subsystem_only);
  RUN_TEST(test_tk_def_ssy_accepts_null_handlers);
  RUN_TEST(test_tk_def_ssy_accepts_every_priority_from_1_to_the_maximum);
  RUN_TEST(
      test_tk_def_ssy_checks_id_attribute_priority_context_and_existence_in_order);
  RUN_TEST(test_tk_def_ssy_defines_in_a_task_with_interrupts_off);
  RUN_TEST(test_tk_def_ssy_refuses_before_the_first_task);
  RUN_TEST(test_tk_def_ssy_with_null_packet_removes_only_that_definition);
  RUN_TEST(
      test_tk_def_ssy_with_null_packet_checks_id_context_and_existence_in_order);
  RUN_TEST(
      test_tk_def_ssy_with_null_packet_removes_in_a_task_with_interrupts_off);
  RUN_TEST(test_tk_ref_ssy_returns_priority_of_each_defined_subsystem);
  RUN_TEST(
      test_tk_ref_ssy_works_in_a_task_with_or_without_interrupts_off_not_in_an_isr);
  RUN_TEST(test_tk_ref_ssy_checks_id_packet_context_and_existence_in_order);
  RUN_TEST(test_tk_ref_ssy_refuses_before_the_first_task);
}
