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
#include "task_exception.h"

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

// Four event functions to tell apart. Each records its call, then does what
// s_action[tag] says, and returns s_returns[tag].
enum { TAG_A, TAG_B, TAG_C, TAG_D, TAG_COUNT };

typedef struct {
  INT tag;
  INT evttyp;
  INT info;
  BOOL interrupts_enabled; // As the function saw it.
} event_call_t;

enum { MAX_CALLS = 16 };
static event_call_t s_calls[MAX_CALLS];
static UINT s_call_count;
static ER s_returns[TAG_COUNT];
static void (*s_action[TAG_COUNT])(void);

static ER record_call(INT tag, INT evttyp, INT info) {
  TEST_ASSERT_LESS_THAN_UINT(MAX_CALLS, s_call_count);
  s_calls[s_call_count++] =
      (event_call_t){tag, evttyp, info, host_interrupts_enabled()};
  if (s_action[tag] != NULL) {
    s_action[tag]();
  }
  return s_returns[tag];
}

static ER event_a(INT evttyp, INT info) {
  return record_call(TAG_A, evttyp, info);
}
static ER event_b(INT evttyp, INT info) {
  return record_call(TAG_B, evttyp, info);
}
static ER event_c(INT evttyp, INT info) {
  return record_call(TAG_C, evttyp, info);
}
static ER event_d(INT evttyp, INT info) {
  return record_call(TAG_D, evttyp, info);
}

static const FP EVENT_FUNCTIONS[TAG_COUNT] = {(FP)event_a, (FP)event_b,
                                              (FP)event_c, (FP)event_d};

// The subsystem ID that each tag is defined as.
static ID subsystem_of(INT tag) { return 10 + tag; }

// A fresh kernel with a running task, no calls recorded, and every event
// function returning E_OK.
static void start_recording(void) {
  host_reset();
  start_a_task();
  s_call_count = 0;
  for (INT tag = 0; tag < TAG_COUNT; ++tag) {
    s_returns[tag] = E_OK;
    s_action[tag] = NULL;
  }
}

static void define_event_subsystem(INT tag, PRI ssypri) {
  T_DSSY packet = full_packet(ssypri);
  packet.eventfn = EVENT_FUNCTIONS[tag];
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(subsystem_of(tag), &packet));
}

static ER event_in_context(ID ssid, INT evttyp, INT info, UINT context) {
  const host_context_t entered =
      host_enter(context_in_isr(context), context_interrupts_off(context));
  const ER ercd = tk_evt_ssy(ssid, evttyp, info);
  const BOOL enabled = host_interrupts_enabled();
  const BOOL still_in_isr = tkmc_in_isr();
  host_leave(entered);
  TEST_ASSERT_EQUAL(!context_interrupts_off(context), enabled);
  TEST_ASSERT_EQUAL(context_in_isr(context), still_in_isr);
  return ercd;
}

static void test_tk_evt_ssy_calls_event_function_of_that_subsystem_only(void) {
  start_recording();
  define_event_subsystem(TAG_A, 3);
  define_event_subsystem(TAG_B, 4);
  define_event_subsystem(TAG_C, 5);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_B), 4, -77));

  TEST_ASSERT_EQUAL_UINT(1, s_call_count);
  TEST_ASSERT_EQUAL_INT(TAG_B, s_calls[0].tag);
  TEST_ASSERT_EQUAL_INT(4, s_calls[0].evttyp);
  TEST_ASSERT_EQUAL_INT(-77, s_calls[0].info);
  host_check_kernel_state();
}

// The event function is the caller's own code, outside the kernel's critical
// section: it runs with interrupts on when the caller's were on, and the call
// returns with them as they were.
static void
test_tk_evt_ssy_runs_event_function_in_the_state_of_the_caller(void) {
  enum { TASK = 0, TASK_DI = 1 };
  for (UINT context = TASK; context <= TASK_DI; ++context) {
    start_recording();
    define_event_subsystem(TAG_A, 3);

    TEST_ASSERT_EQUAL_INT(E_OK,
                          event_in_context(subsystem_of(TAG_A), 1, 0, context));

    TEST_ASSERT_EQUAL_UINT(1, s_call_count);
    TEST_ASSERT_EQUAL_INT(context == TASK, s_calls[0].interrupts_enabled);
  }
}

// What the event function returns is the result of the call, an error or not.
static void test_tk_evt_ssy_returns_what_the_event_function_returns(void) {
  static const ER RETURNS[] = {E_OK, E_NOMEM, E_LIMIT, E_SYS, 5};
  for (UINT i = 0; i < HOST_COUNT(RETURNS); ++i) {
    start_recording();
    define_event_subsystem(TAG_A, 3);
    s_returns[TAG_A] = RETURNS[i];

    TEST_ASSERT_EQUAL_INT(RETURNS[i], tk_evt_ssy(subsystem_of(TAG_A), 2, 0));
  }
}

// An event is not an error when the subsystem has no function for it.
static void test_tk_evt_ssy_succeeds_without_event_function(void) {
  start_recording();
  T_DSSY packet = full_packet(3);
  packet.eventfn = NULL;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(10, 1, 0));

  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
}

// A function may change the table that the call is reading.
static void remove_own_subsystem(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(subsystem_of(TAG_A), NULL));
}

static void test_tk_evt_ssy_lets_event_function_remove_its_own_subsystem(void) {
  start_recording();
  define_event_subsystem(TAG_A, 3);
  s_action[TAG_A] = remove_own_subsystem;

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_A), 1, 0));

  TEST_ASSERT_EQUAL_UINT(1, s_call_count);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_evt_ssy(subsystem_of(TAG_A), 1, 0));
  host_check_kernel_state();
}

// The ID, then the context, then whether the subsystem is defined. The
// context is refused for an ISR, for the code before the first task and while
// dispatch is disabled; interrupts off do not matter. A refusal calls nothing
// and changes nothing.
static void test_tk_evt_ssy_checks_id_context_and_existence_in_order(void) {
  enum { TASK = 0, TASK_DI = 1, ISR = 2, ISR_EI = 3 };
  enum { NO_TASK = 4, DISPATCH_OFF = 5 };
  static const struct {
    const char *name;
    ID ssid;
    UINT context;
    ER expected;
  } ROWS[] = {
      {"ID below 0", -1, TASK, E_ID},
      {"ID above the maximum", CFN_MAX_SSYID + 1, TASK, E_ID},
      {"the ID before the context", -1, ISR, E_ID},
      {"an ISR", 10, ISR, E_CTX},
      {"an ISR with interrupts on", 10, ISR_EI, E_CTX},
      {"dispatch disabled", 10, DISPATCH_OFF, E_CTX},
      {"before the first task", 10, NO_TASK, E_CTX},
      {"the context before the existence", 11, ISR, E_CTX},
      {"the context before the existence, dispatch disabled", 11, DISPATCH_OFF,
       E_CTX},
      {"a subsystem that is not defined", 11, TASK, E_NOEXS},
      {"a subsystem that is not defined, in DI", 11, TASK_DI, E_NOEXS},
      {"the highest ID, not defined", CFN_MAX_SSYID, TASK, E_NOEXS},
  };
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    start_recording();
    define_event_subsystem(TAG_A, 3); // ID 10
    if (ROWS[i].context == NO_TASK) {
      current = NULL; // The state of the code before the first task.
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    ER ercd;
    if (ROWS[i].context == DISPATCH_OFF) {
      TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
      host_take_snapshot(&before);
      ercd = tk_evt_ssy(ROWS[i].ssid, 1, 0);
    } else {
      ercd = event_in_context(ROWS[i].ssid, 1, 0, ROWS[i].context);
    }

    TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].expected, ercd, ROWS[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_call_count, ROWS[i].name);
    host_assert_unchanged(&before, ROWS[i].name);
  }
}

// Four subsystems, with the priorities in an order that differs from the order
// of their IDs, all with an event function. Subsystem 10 + tag.
static const PRI PRIORITIES[TAG_COUNT] = {7, 2, 11, 5};

static void define_all_event_subsystems(void) {
  for (INT tag = 0; tag < TAG_COUNT; ++tag) {
    define_event_subsystem(tag, PRIORITIES[tag]);
  }
}

// An odd event type calls the subsystem with the highest priority first, an
// even one the lowest first. Priority 1 is the highest.
static void
test_tk_evt_ssy_with_id_0_calls_every_function_in_priority_order(void) {
  static const INT HIGH_FIRST[TAG_COUNT] = {TAG_B, TAG_D, TAG_A, TAG_C};
  static const INT LOW_FIRST[TAG_COUNT] = {TAG_C, TAG_A, TAG_D, TAG_B};
  static const INT EVENTS[] = {1, 3, 5, 99, -1, -99, 2, 4, 6, 0, 100, -2};
  for (UINT i = 0; i < HOST_COUNT(EVENTS); ++i) {
    start_recording();
    define_all_event_subsystems();
    const INT *expected = (EVENTS[i] & 1) != 0 ? HIGH_FIRST : LOW_FIRST;
    char label[32];
    snprintf(label, sizeof(label), "event type %d", (int)EVENTS[i]);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_evt_ssy(0, EVENTS[i], 1234), label);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(TAG_COUNT, s_call_count, label);
    for (UINT call = 0; call < TAG_COUNT; ++call) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(expected[call], s_calls[call].tag, label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(EVENTS[i], s_calls[call].evttyp, label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(1234, s_calls[call].info, label);
    }
    host_check_kernel_state();
  }
}

// Only the subsystems that are defined and have a function are called, and
// none at all is no error.
static void test_tk_evt_ssy_with_id_0_skips_subsystems_without_function(void) {
  start_recording();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, 1, 0));
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);

  define_event_subsystem(TAG_A, 3);
  T_DSSY without = full_packet(1);
  without.eventfn = NULL;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(CFN_MAX_SSYID, &without));
  define_event_subsystem(TAG_C, 9);
  define_event_subsystem(TAG_D, 4);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(subsystem_of(TAG_D), NULL));

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, 1, 0));

  TEST_ASSERT_EQUAL_UINT(2, s_call_count);
  TEST_ASSERT_EQUAL_INT(TAG_A, s_calls[0].tag);
  TEST_ASSERT_EQUAL_INT(TAG_C, s_calls[1].tag);
}

// An error from one function does not stop the others. The result is the error
// of the first function that returned one in the order of the calls: the
// specification leaves open which error comes back.
static void
test_tk_evt_ssy_with_id_0_calls_all_functions_and_returns_an_error(void) {
  start_recording();
  define_all_event_subsystems();
  s_returns[TAG_D] = E_LIMIT;

  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_evt_ssy(0, 1, 0));
  TEST_ASSERT_EQUAL_UINT(TAG_COUNT, s_call_count);

  start_recording();
  define_all_event_subsystems();
  s_returns[TAG_B] = E_NOMEM; // The first to be called for an odd type.
  s_returns[TAG_C] = E_SYS;   // The last.

  TEST_ASSERT_EQUAL_INT(E_NOMEM, tk_evt_ssy(0, 1, 0));
  TEST_ASSERT_EQUAL_UINT(TAG_COUNT, s_call_count);
}

// A function that removes a subsystem that has not been called yet keeps it
// from being called: the call reads the table again for each subsystem.
static void remove_subsystem_c(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(subsystem_of(TAG_C), NULL));
}

static void
test_tk_evt_ssy_with_id_0_does_not_call_subsystem_removed_by_earlier_function(
    void) {
  start_recording();
  define_all_event_subsystems();
  s_action[TAG_B] = remove_subsystem_c; // B is the first for an odd type.

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, 1, 0));

  TEST_ASSERT_EQUAL_UINT(3, s_call_count);
  TEST_ASSERT_EQUAL_INT(TAG_B, s_calls[0].tag);
  TEST_ASSERT_EQUAL_INT(TAG_D, s_calls[1].tag);
  TEST_ASSERT_EQUAL_INT(TAG_A, s_calls[2].tag);
  host_check_kernel_state();
}

// The context rules of one subsystem hold for all of them.
static void
test_tk_evt_ssy_with_id_0_refuses_the_same_contexts_as_one_id(void) {
  enum { TASK = 0, TASK_DI = 1, ISR = 2, ISR_EI = 3 };
  static const struct {
    const char *name;
    UINT context;
    BOOL dispatch_off;
    BOOL no_task;
    ER expected;
  } ROWS[] = {
      {"a task", TASK, FALSE, FALSE, E_OK},
      {"a task with interrupts off", TASK_DI, FALSE, FALSE, E_OK},
      {"an ISR", ISR, FALSE, FALSE, E_CTX},
      {"an ISR with interrupts on", ISR_EI, FALSE, FALSE, E_CTX},
      {"dispatch disabled", TASK, TRUE, FALSE, E_CTX},
      {"before the first task", TASK, FALSE, TRUE, E_CTX},
  };
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    start_recording();
    define_all_event_subsystems();
    if (ROWS[i].dispatch_off) {
      TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
    }
    if (ROWS[i].no_task) {
      current = NULL;
    }

    TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].expected,
                                  event_in_context(0, 1, 0, ROWS[i].context),
                                  ROWS[i].name);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(ROWS[i].expected == E_OK ? TAG_COUNT : 0,
                                   s_call_count, ROWS[i].name);
    for (UINT call = 0; call < s_call_count; ++call) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].context == TASK,
                                    s_calls[call].interrupts_enabled,
                                    ROWS[i].name);
    }
  }
}

// While an event function runs, the task is in a quasi-task part, which
// tk_ref_sys() reports as TSS_QTSK in place of TSS_TSK. It is a state of the
// task: an ISR that interrupts the function reports TSS_INDP alone.
enum { NOT_RUN = -1 };
static INT s_sysstat[TAG_COUNT];
static INT s_sysstat_isr;
static INT s_sysstat_after_inner;

static UINT sysstat_now(void) {
  T_RSYS packet = {.sysstat = 0xdeadbeef};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_sys(&packet));
  return packet.sysstat;
}

static void capture_sysstat_a(void) { s_sysstat[TAG_A] = sysstat_now(); }
static void capture_sysstat_b(void) { s_sysstat[TAG_B] = sysstat_now(); }

static void capture_sysstat_a_and_in_an_isr(void) {
  s_sysstat[TAG_A] = sysstat_now();
  const host_context_t entered = host_enter(TRUE, FALSE);
  s_sysstat_isr = sysstat_now();
  host_leave(entered);
}

static void start_capturing(void) {
  start_recording();
  for (INT tag = 0; tag < TAG_COUNT; ++tag) {
    s_sysstat[tag] = NOT_RUN;
  }
  s_sysstat_isr = NOT_RUN;
  s_sysstat_after_inner = NOT_RUN;
}

static void
test_tk_ref_sys_reports_quasi_task_part_while_event_function_runs(void) {
  enum { TASK = 0, TASK_DI = 1 };
  for (UINT context = TASK; context <= TASK_DI; ++context) {
    start_capturing();
    define_event_subsystem(TAG_A, 3);
    s_action[TAG_A] = capture_sysstat_a_and_in_an_isr;
    const UINT dint = context == TASK_DI ? TSS_DINT : 0;

    TEST_ASSERT_EQUAL_INT(E_OK,
                          event_in_context(subsystem_of(TAG_A), 1, 0, context));

    TEST_ASSERT_EQUAL_INT(TSS_QTSK | dint, s_sysstat[TAG_A]);
    TEST_ASSERT_EQUAL_INT(TSS_INDP, s_sysstat_isr);
    const host_context_t entered = host_enter(FALSE, context == TASK_DI);
    TEST_ASSERT_EQUAL_UINT(TSS_TSK | dint, sysstat_now());
    host_leave(entered);
  }
}

static void
test_tk_ref_sys_reports_quasi_task_part_in_every_function_of_id_0(void) {
  start_capturing();
  define_all_event_subsystems();
  s_action[TAG_A] = capture_sysstat_a;
  s_action[TAG_B] = capture_sysstat_b;

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, 1, 0));

  TEST_ASSERT_EQUAL_INT(TSS_QTSK, s_sysstat[TAG_A]);
  TEST_ASSERT_EQUAL_INT(TSS_QTSK, s_sysstat[TAG_B]);
  TEST_ASSERT_EQUAL_UINT(TSS_TSK, sysstat_now());
}

// The quasi-task part nests: it ends with the outermost call.
static void call_event_b_and_capture_after_it(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_B), 1, 0));
  s_sysstat_after_inner = sysstat_now();
}

static void
test_tk_ref_sys_keeps_quasi_task_part_until_outermost_call_returns(void) {
  start_capturing();
  define_event_subsystem(TAG_A, 3);
  define_event_subsystem(TAG_B, 4);
  s_action[TAG_A] = call_event_b_and_capture_after_it;
  s_action[TAG_B] = capture_sysstat_b;

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_A), 1, 0));

  TEST_ASSERT_EQUAL_INT(TSS_QTSK, s_sysstat[TAG_B]);
  TEST_ASSERT_EQUAL_INT(TSS_QTSK, s_sysstat_after_inner);
  TEST_ASSERT_EQUAL_UINT(TSS_TSK, sysstat_now());
  TEST_ASSERT_EQUAL_UINT(0, host_tcb(1)->qtskcnt);
}

// A call that is refused does not enter the quasi-task part.
static void test_tk_evt_ssy_leaves_task_part_when_it_refuses(void) {
  start_capturing();
  define_event_subsystem(TAG_A, 3);

  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_evt_ssy(subsystem_of(TAG_B), 1, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_evt_ssy(-1, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_evt_ssy(subsystem_of(TAG_A), 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_dsp());

  TEST_ASSERT_EQUAL_UINT(0, host_tcb(1)->qtskcnt);
  TEST_ASSERT_EQUAL_UINT(TSS_TSK, sysstat_now());
}

// A task that is made dormant while in an event function (another task ends it,
// or it ends itself) starts again in the task part.
static void
test_task_that_becomes_dormant_in_event_function_restarts_in_task_part(void) {
  host_reset();
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID victim = host_make_task(HOST_LOW_PRIORITY);
  host_tcb(victim)->qtskcnt = 2;

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(victim));
  TEST_ASSERT_EQUAL_UINT(0, host_tcb(victim)->qtskcnt);

  // A task that is made starts in the task part, whatever its slot held.
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(victim));
  for (UINT slot = 0; slot < CFN_MAX_TSKID; ++slot) {
    if (tkmc_tcbs[slot].tskstat == TTS_NOEXS) {
      tkmc_tcbs[slot].qtskcnt = 3;
    }
  }
  const ID again = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL_UINT(0, host_tcb(again)->qtskcnt);
}

// A task exception raised while the task is in an event function waits for the
// function to return: the handler is a task-part routine, and the task is in
// the quasi-task part. The dispatcher asks tkmc_resume_frame() whether a
// handler starts. tk_ras_tex() on the caller asks for no dispatch trap while
// the function runs, and the return of the outermost tk_evt_ssy() asks for the
// trap that starts the handler.
enum { EXCEPTION_STACK_BYTES = 1024 };
static _Alignas(16) unsigned char s_exception_stack[EXCEPTION_STACK_BYTES];
static ID s_raised_code;
static UINT s_requests_before;
static UINT s_requests_after_raise;
static UINT s_requests_after_inner;
static BOOL s_started_in_function;
static UINT s_pending_in_function;

static void tex_handler(INT texcd) { (void)texcd; }

// Whether the dispatcher would start a handler for the running task now.
static BOOL handler_would_start(void) {
  unsigned char *frame =
      s_exception_stack + sizeof(s_exception_stack) - sizeof(StashedRegisters);
  return tkmc_resume_frame(host_tcb(1), frame) != frame;
}

static UINT pending_codes(void) {
  T_RTEX rtex = {0xdeadbeef, 0xdeadbeef};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_tex(TSK_SELF, &rtex));
  return rtex.pendtex;
}

// A fresh kernel with a running task that has a handler and every code enabled.
static void start_with_exception_handler(void) {
  host_reset();
  host_use_ring(TA_RNG1);
  start_a_task();
  s_requests_before = 0xdeadbeef;
  s_requests_after_raise = 0xdeadbeef;
  s_requests_after_inner = 0xdeadbeef;
  s_started_in_function = TRUE; // A function that did not run leaves it so.
  s_pending_in_function = 0xdeadbeef;
  s_call_count = 0;
  for (INT tag = 0; tag < TAG_COUNT; ++tag) {
    s_returns[tag] = E_OK;
    s_action[tag] = NULL;
  }
  static const T_DTEX HANDLER = {.texatr = TA_HLNG, .texhdr = (FP)tex_handler};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(TSK_SELF, &HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(TSK_SELF, 0xffffffff));
}

static void raise_on_self_and_probe(void) {
  s_requests_before = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(TSK_SELF, s_raised_code));
  s_requests_after_raise = host_write_count(HOST_MSIP);
  s_pending_in_function = pending_codes();
  s_started_in_function = handler_would_start();
}

static void
test_task_exception_raised_in_event_function_starts_after_it_returns(void) {
  static const INT CODES[] = {0, 2, 31};
  for (UINT i = 0; i < HOST_COUNT(CODES); ++i) {
    start_with_exception_handler();
    define_event_subsystem(TAG_A, 3);
    s_action[TAG_A] = raise_on_self_and_probe;
    s_raised_code = CODES[i];
    char label[32];
    snprintf(label, sizeof(label), "code %d", (int)CODES[i]);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_evt_ssy(subsystem_of(TAG_A), 1, 0),
                                  label);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(s_requests_before, s_requests_after_raise,
                                   label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1U << CODES[i], s_pending_in_function,
                                   label);
    TEST_ASSERT_FALSE_MESSAGE(s_started_in_function, label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(s_requests_before + 1,
                                   host_write_count(HOST_MSIP), label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1U << CODES[i], pending_codes(), label);
    TEST_ASSERT_TRUE_MESSAGE(handler_would_start(), label);
  }
}

static void
test_task_exception_raised_in_event_function_of_id_0_starts_after_all_return(
    void) {
  start_with_exception_handler();
  define_all_event_subsystems();
  s_action[TAG_D] = raise_on_self_and_probe;
  s_raised_code = 5;
  const UINT before = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, 1, 0));

  TEST_ASSERT_FALSE(s_started_in_function);
  TEST_ASSERT_EQUAL_UINT(before, s_requests_after_raise);
  TEST_ASSERT_EQUAL_UINT(before + 1, host_write_count(HOST_MSIP));
  TEST_ASSERT_TRUE(handler_would_start());
}

static void raise_then_call_event_b(void) {
  s_requests_before = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(TSK_SELF, 3));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_B), 1, 0));
  s_requests_after_inner = host_write_count(HOST_MSIP);
  s_started_in_function = handler_would_start();
}

static void
test_task_exception_raised_in_event_function_waits_for_outermost_call(void) {
  start_with_exception_handler();
  define_event_subsystem(TAG_A, 3);
  define_event_subsystem(TAG_B, 4);
  s_action[TAG_A] = raise_then_call_event_b;

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_A), 1, 0));

  TEST_ASSERT_EQUAL_UINT(s_requests_before, s_requests_after_inner);
  TEST_ASSERT_FALSE(s_started_in_function);
  TEST_ASSERT_EQUAL_UINT(s_requests_before + 1, host_write_count(HOST_MSIP));
  TEST_ASSERT_TRUE(handler_would_start());
}

// The return asks for the trap only for a code that is waiting: a call that
// raised nothing leaves the dispatcher alone, as it did before.
static void
test_tk_evt_ssy_asks_for_no_dispatch_when_no_exception_is_pending(void) {
  start_with_exception_handler();
  define_all_event_subsystems();
  const UINT before = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(subsystem_of(TAG_A), 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, 1, 0));

  TEST_ASSERT_EQUAL_UINT(before, host_write_count(HOST_MSIP));
}

// The specification marks only the task-independent portion (and, for
// tk_evt_ssy(), dispatch disabled) as not allowed, so the other two calls work
// with dispatch disabled.
static void test_tk_def_ssy_and_tk_ref_ssy_work_with_dispatch_disabled(void) {
  start_a_task();
  const T_DSSY packet = full_packet(3);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());

  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, &packet));
  T_RSSY referred = {.ssypri = UNWRITTEN};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_ssy(10, &referred));
  TEST_ASSERT_EQUAL_INT(3, referred.ssypri);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(10, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ref_ssy(10, &referred));

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_dsp());
}

// Subsystems with the same priority are called smaller ID first in both
// directions, however they were defined, and the first and the last ID, and the
// highest and the lowest priority number, are called like any other.
static void define_event_function_at(ID ssid, INT tag, PRI ssypri) {
  T_DSSY packet = full_packet(ssypri);
  packet.eventfn = EVENT_FUNCTIONS[tag];
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(ssid, &packet));
}

static void
test_tk_evt_ssy_with_id_0_calls_equal_priorities_smaller_id_first_at_both_ends_of_the_ranges(
    void) {
  // A: ID 1, priority 1. B: ID max, priority max. C and D share priority 5,
  // and C has the larger ID but is defined first.
  static const INT HIGH_FIRST[TAG_COUNT] = {TAG_A, TAG_D, TAG_C, TAG_B};
  static const INT LOW_FIRST[TAG_COUNT] = {TAG_B, TAG_D, TAG_C, TAG_A};
  for (INT evttyp = 1; evttyp <= 2; ++evttyp) {
    start_recording();
    define_event_function_at(7, TAG_C, 5);
    define_event_function_at(1, TAG_A, 1);
    define_event_function_at(CFN_MAX_SSYID, TAG_B, CFN_MAX_SSYPRI);
    define_event_function_at(4, TAG_D, 5);
    const INT *expected = evttyp == 1 ? HIGH_FIRST : LOW_FIRST;

    TEST_ASSERT_EQUAL_INT(E_OK, tk_evt_ssy(0, evttyp, 0));

    TEST_ASSERT_EQUAL_UINT(TAG_COUNT, s_call_count);
    for (UINT call = 0; call < TAG_COUNT; ++call) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(expected[call], s_calls[call].tag,
                                    evttyp == 1 ? "odd" : "even");
    }
  }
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
  RUN_TEST(test_tk_evt_ssy_calls_event_function_of_that_subsystem_only);
  RUN_TEST(test_tk_evt_ssy_runs_event_function_in_the_state_of_the_caller);
  RUN_TEST(test_tk_evt_ssy_returns_what_the_event_function_returns);
  RUN_TEST(test_tk_evt_ssy_succeeds_without_event_function);
  RUN_TEST(test_tk_evt_ssy_lets_event_function_remove_its_own_subsystem);
  RUN_TEST(test_tk_evt_ssy_checks_id_context_and_existence_in_order);
  RUN_TEST(test_tk_evt_ssy_with_id_0_calls_every_function_in_priority_order);
  RUN_TEST(test_tk_evt_ssy_with_id_0_skips_subsystems_without_function);
  RUN_TEST(test_tk_evt_ssy_with_id_0_calls_all_functions_and_returns_an_error);
  RUN_TEST(
      test_tk_evt_ssy_with_id_0_does_not_call_subsystem_removed_by_earlier_function);
  RUN_TEST(test_tk_evt_ssy_with_id_0_refuses_the_same_contexts_as_one_id);
  RUN_TEST(test_tk_ref_sys_reports_quasi_task_part_while_event_function_runs);
  RUN_TEST(test_tk_ref_sys_reports_quasi_task_part_in_every_function_of_id_0);
  RUN_TEST(test_tk_ref_sys_keeps_quasi_task_part_until_outermost_call_returns);
  RUN_TEST(test_tk_evt_ssy_leaves_task_part_when_it_refuses);
  RUN_TEST(
      test_task_that_becomes_dormant_in_event_function_restarts_in_task_part);
  RUN_TEST(test_tk_def_ssy_and_tk_ref_ssy_work_with_dispatch_disabled);
  RUN_TEST(
      test_tk_evt_ssy_with_id_0_calls_equal_priorities_smaller_id_first_at_both_ends_of_the_ranges);
  RUN_TEST(
      test_task_exception_raised_in_event_function_starts_after_it_returns);
  RUN_TEST(
      test_task_exception_raised_in_event_function_of_id_0_starts_after_all_return);
  RUN_TEST(
      test_task_exception_raised_in_event_function_waits_for_outermost_call);
  RUN_TEST(test_tk_evt_ssy_asks_for_no_dispatch_when_no_exception_is_pending);
}
