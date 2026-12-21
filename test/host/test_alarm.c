/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_cre_alm(), tk_del_alm(), tk_sta_alm() and tk_stp_alm(), and the calls of
// alarm handlers from the timer interrupt. An alarm handler is created stopped;
// the lowest free ID is used, and a deleted ID is used again. A handler started
// at operating time t with a time of almtim is due at t + almtim + one tick
// (the call is made some time before the next tick edge), and is called once,
// at the first tick at or after that time, which stops it. With a time of 0 it
// is called inside tk_sta_alm(), in the task-independent portion.
//
// tick() runs the timer interrupt as the trap does: in an ISR, with interrupts
// off. The tests create every handler at tick 0.

#include <limits.h>
#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { MAX_CALLS = 64 };

typedef struct {
  UINT tick;
  void *exinf;
  BOOL in_isr;
  BOOL interrupts_on;
} call_t;

static call_t s_calls[MAX_CALLS];
static UINT s_call_count;
static UINT s_tick;

static void recorder(void *exinf) {
  TEST_ASSERT_LESS_THAN_UINT(MAX_CALLS, s_call_count);
  s_calls[s_call_count++] =
      (call_t){.tick = s_tick,
               .exinf = exinf,
               .in_isr = tkmc_in_isr(),
               .interrupts_on = host_interrupts_enabled()};
}

static void reset_calls(void) {
  s_call_count = 0;
  s_tick = 0;
}

static void tick(UINT ticks) {
  for (UINT i = 0; i < ticks; ++i) {
    ++s_tick;
    host_log_count = 0;
    const host_context_t context = host_enter(TRUE, TRUE);
    host_tick(1);
    host_leave(context);
  }
}

// Handle the ticks that have passed on the timer but not been handled, in one
// late interrupt.
static void handle_pending_ticks(UINT ticks) {
  s_tick += ticks;
  host_log_count = 0;
  const host_context_t context = host_enter(TRUE, TRUE);
  tkmc_timer_handler();
  host_leave(context);
}

static T_CALM packet(ATR almatr) {
  return (T_CALM){
      .exinf = (void *)0x1234, .almatr = almatr, .almhdr = (FP)recorder};
}

static ID create(ATR almatr) {
  const T_CALM pk = packet(almatr);
  const ID almid = tk_cre_alm(&pk);
  TEST_ASSERT_GREATER_THAN(0, almid);
  return almid;
}

static void exhaust_alarm_handlers(void) {
  for (UINT i = 0; i < CFN_MAX_ALMID; ++i) {
    create(TA_HLNG);
  }
}

static void expect_calls(const UINT *ticks, UINT count, const char *where) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(count, s_call_count, where);
  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE(ticks[i], s_calls[i].tick, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE((void *)0x1234, s_calls[i].exinf, where);
    TEST_ASSERT_TRUE_MESSAGE(s_calls[i].in_isr, where);
    TEST_ASSERT_FALSE_MESSAGE(s_calls[i].interrupts_on, where);
  }
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR almatr;
  BOOL null_handler;
  BOOL in_isr;
  ER expected;
} create_refusal_t;

// Each row also has the later failure conditions present: a full table, and
// where relevant an ISR. The first failing check must decide the result.
static const create_refusal_t s_precedence[] = {
    {"NULL packet", TRUE, TA_DSNAME, TRUE, TRUE, E_PAR},
    {"TA_DSNAME", FALSE, TA_HLNG | TA_DSNAME, TRUE, TRUE, E_RSATR},
    {"unknown attribute", FALSE, TA_HLNG | 0x8, TRUE, TRUE, E_RSATR},
    {"TA_STA of a cyclic handler", FALSE, TA_HLNG | TA_STA, TRUE, TRUE,
     E_RSATR},
    {"TA_PHS of a cyclic handler", FALSE, TA_HLNG | TA_PHS, TRUE, TRUE,
     E_RSATR},
    {"NULL handler", FALSE, TA_HLNG, TRUE, TRUE, E_PAR},
    {"ISR", FALSE, TA_HLNG, FALSE, TRUE, E_CTX},
    {"full table", FALSE, TA_HLNG, FALSE, FALSE, E_LIMIT},
};

static void test_tk_cre_alm_checks_arguments_before_isr_and_limit(void) {
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const create_refusal_t *row = &s_precedence[i];
    host_reset();
    exhaust_alarm_handlers();

    host_context_t context = {0};
    if (row->in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CALM pk = packet(row->almatr);
    if (row->null_handler) {
      pk.almhdr = NULL;
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ID result = tk_cre_alm(row->packet_is_null ? NULL : &pk);
    TEST_ASSERT_EQUAL_MESSAGE(row->expected, result, row->name);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), row->name);
    host_assert_unchanged(&before, row->name);
    if (row->in_isr) {
      host_leave(context);
    }
  }
}

static void test_tk_cre_alm_reuses_deleted_slot_and_refuses_when_full(void) {
  static const ATR accepted[] = {TA_ASM, TA_HLNG};
  for (UINT i = 0; i < CFN_MAX_ALMID; ++i) {
    const T_CALM pk = packet(accepted[i % HOST_COUNT(accepted)]);
    TEST_ASSERT_EQUAL((ID)(i + 1), tk_cre_alm(&pk));
  }
  const T_CALM full = packet(TA_HLNG);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_alm(&full));

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(2));
  TEST_ASSERT_EQUAL(2, tk_cre_alm(&full));
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_alm(&full));
}

static void test_tk_del_alm_checks_id_then_context_then_existence(void) {
  static const ID invalid[] = {0, -1, CFN_MAX_ALMID + 1};
  for (UINT i = 0; i < HOST_COUNT(invalid); ++i) {
    host_context_t context = host_enter(TRUE, FALSE);
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL(E_ID, tk_del_alm(invalid[i]));
    host_assert_unchanged(&before, "an invalid ID in an ISR");
    host_leave(context);
    TEST_ASSERT_EQUAL(E_ID, tk_del_alm(invalid[i]));
  }

  host_context_t context = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_alm(1));
  host_leave(context);
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_alm(1));

  const ID almid = create(TA_HLNG);
  context = host_enter(TRUE, FALSE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_alm(almid));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "an existing ID in an ISR");
  host_leave(context);

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_alm(almid));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

typedef struct {
  RELTIM almtim;
  UINT ticks;
  UINT expected_tick;
} schedule_t;

// The expected tick follows from the rule in the file comment: the first tick
// at or after almtim + 10 ms. Each row runs on past it, so that a second call
// would show.
static const schedule_t s_schedules[] = {
    {1, 5, 2},    // Due at 11 ms.
    {10, 5, 2},   // Due at 20 ms.
    {11, 5, 3},   // Due at 21 ms.
    {29, 6, 4},   // Due at 39 ms.
    {30, 6, 4},   // Due at 40 ms.
    {95, 14, 11}, // Due at 105 ms.
};

static void
test_alarm_handler_is_called_once_at_first_tick_after_its_time(void) {
  for (UINT i = 0; i < HOST_COUNT(s_schedules); ++i) {
    const schedule_t *row = &s_schedules[i];
    host_reset();
    reset_calls();
    char where[32];
    snprintf(where, sizeof(where), "almtim %u", (unsigned)row->almtim);
    const ID almid = create(TA_HLNG);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sta_alm(almid, row->almtim), where);
    tick(row->ticks);
    const UINT expected[] = {row->expected_tick};
    expect_calls(expected, HOST_COUNT(expected), where);
  }
}

static void test_alarm_handler_that_is_not_started_is_never_called(void) {
  reset_calls();
  create(TA_HLNG);
  create(TA_ASM);
  tick(20);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
}

// A time of 0 calls the handler inside tk_sta_alm(), as the timer would: in the
// task-independent portion with interrupts off. It is stopped afterwards.
static void test_tk_sta_alm_with_zero_time_calls_handler_at_once_as_isr(void) {
  reset_calls();
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID almid = create(TA_HLNG);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 0));
  TEST_ASSERT_FALSE(tkmc_in_isr());
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  static const UINT first[] = {0};
  expect_calls(first, HOST_COUNT(first), "inside tk_sta_alm()");

  tick(5);
  expect_calls(first, HOST_COUNT(first), "after the immediate call");
}

typedef struct {
  const char *name;
  RELTIM first;  // tk_sta_alm() at tick 0
  RELTIM second; // tk_sta_alm() after the interrupt of tick 1
  UINT expected_tick;
} restart_t;

// The second start is made at 10 ms, so a time of second is due at 20 ms plus
// second.
static const restart_t s_restarts[] = {
    {"a sooner time", 100, 30, 5}, // Due at 50 ms, not at 110 ms.
    {"a later time", 20, 50, 7},   // Due at 70 ms, not at 30 ms.
    {"a time of 0", 50, 0, 1},     // Called at 10 ms, not at 60 ms.
};

static void test_tk_sta_alm_replaces_the_time_of_a_started_alarm(void) {
  for (UINT i = 0; i < HOST_COUNT(s_restarts); ++i) {
    const restart_t *row = &s_restarts[i];
    host_reset();
    reset_calls();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    const ID almid = create(TA_HLNG);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sta_alm(almid, row->first), row->name);
    tick(1);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sta_alm(almid, row->second), row->name);
    tick(11);
    const UINT expected[] = {row->expected_tick};
    expect_calls(expected, HOST_COUNT(expected), row->name);
  }
}

// A second stop changes nothing, and a stopped alarm can be started again.
static void test_tk_stp_alm_cancels_a_started_alarm(void) {
  reset_calls();
  const ID almid = create(TA_HLNG);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(almid));     // Never started.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 30)); // Due at 40 ms.
  tick(1);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(almid));
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(almid));
  host_assert_unchanged(&before, "a second stop");
  tick(6);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10)); // At 70 ms: due at 90 ms.
  tick(3);
  static const UINT expected[] = {9};
  expect_calls(expected, HOST_COUNT(expected), "started again after a stop");
}

typedef ER (*alm_call_fn)(ID);

static ER start_in_10_ms(ID almid) { return tk_sta_alm(almid, 10); }

static void test_tk_sta_alm_and_tk_stp_alm_refuse_bad_or_missing_id(void) {
  static const alm_call_fn calls[] = {start_in_10_ms, tk_stp_alm};
  static const ID invalid[] = {0, -1, CFN_MAX_ALMID + 1};
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    for (UINT isr = 0; isr < 2; ++isr) {
      host_reset();
      const ID deleted = create(TA_HLNG);
      TEST_ASSERT_EQUAL(E_OK, tk_del_alm(deleted));
      const host_context_t context = host_enter(isr != 0, FALSE);
      host_snapshot_t before;
      host_take_snapshot(&before);
      for (UINT i = 0; i < HOST_COUNT(invalid); ++i) {
        TEST_ASSERT_EQUAL_MESSAGE(E_ID, calls[c](invalid[i]), "invalid ID");
      }
      TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, calls[c](deleted), "deleted ID");
      TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, calls[c](CFN_MAX_ALMID),
                                "never created");
      TEST_ASSERT_TRUE(host_interrupts_enabled());
      host_assert_unchanged(&before, "a refused start or stop");
      host_leave(context);
    }
  }
}

// An ISR may start an alarm handler, and a handler may start itself again.
static void restart_until_third_call(void *exinf) {
  recorder(exinf);
  if (s_call_count < 3) {
    TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 20));
  }
}

static void test_tk_sta_alm_works_in_isr_and_in_own_handler(void) {
  reset_calls();
  T_CALM pk = packet(TA_HLNG);
  pk.almhdr = (FP)restart_until_third_call;
  TEST_ASSERT_EQUAL(1, tk_cre_alm(&pk));
  tick(1);
  const host_context_t context = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 20)); // At 10 ms: due at 40 ms.
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_leave(context);
  tick(11); // Each restart, made at the call, is due 30 ms later.
  static const UINT expected[] = {4, 7, 10};
  expect_calls(expected, HOST_COUNT(expected), "restarted by itself");
}

// A handler starts another alarm handler with a time of 0: that handler is
// called inside the call, nested in the first, and the first is still in the
// task-independent portion with interrupts off when the call returns.
static void start_second_alarm_now(void *exinf) {
  recorder(exinf);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(2, 0));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(2, s_call_count, "not called in the call");
  TEST_ASSERT_TRUE(tkmc_in_isr());
  TEST_ASSERT_FALSE(host_interrupts_enabled());
}

static void test_tk_sta_alm_with_zero_time_in_handler_nests_the_call(void) {
  reset_calls();
  T_CALM pk = packet(TA_HLNG);
  pk.almhdr = (FP)start_second_alarm_now;
  TEST_ASSERT_EQUAL(1, tk_cre_alm(&pk));
  TEST_ASSERT_EQUAL(2, create(TA_HLNG));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 20)); // Due at 30 ms.
  tick(5);
  static const UINT expected[] = {3, 3};
  expect_calls(expected, HOST_COUNT(expected),
               "the second handler runs inside the first");
}

// A handler stops an alarm handler that is due at the same tick, later in the
// table: it is not called.
static void stop_second_alarm(void *exinf) {
  recorder(exinf);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(2));
}

static void test_alarm_handler_may_stop_one_that_is_due_at_the_same_tick(void) {
  reset_calls();
  T_CALM pk = packet(TA_HLNG);
  pk.almhdr = (FP)stop_second_alarm;
  TEST_ASSERT_EQUAL(1, tk_cre_alm(&pk));
  TEST_ASSERT_EQUAL(2, create(TA_HLNG));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 20)); // Both due at 30 ms.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(2, 20));
  tick(5);
  static const UINT expected[] = {3};
  expect_calls(expected, HOST_COUNT(expected),
               "stopped by the handler of ID 1");
}

static void
test_tk_del_alm_cancels_a_started_alarm_and_a_recreated_one_is_stopped(void) {
  reset_calls();
  const ID almid = create(TA_HLNG);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 20)); // Due at 30 ms.
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  tick(5); // Past the time it was due.
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
  TEST_ASSERT_EQUAL(almid, create(TA_HLNG));
  tick(6);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
}

// The packet starts with values that no alarm handler has, so that a field the
// kernel does not write fails the check.
static T_RALM refer(ID almid) {
  T_RALM ralm = {.exinf = NULL, .lfttim = 0xdeadbeefu, .almstat = 0x55};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ralm));
  TEST_ASSERT_EQUAL_PTR((void *)0x1234, ralm.exinf);
  return ralm;
}

typedef struct {
  UINT ticks;         // handled by the timer before the reference
  UINT pending_ticks; // passed on the timer but not handled yet
  RELTIM lfttim;
} time_left_t;

// A handler started at tick 0 with a time of 30 ms is due at 40 ms. The time
// left is counted to that time from the next tick edge, a pending tick
// included, and is 0 once that edge is at or after it: the next interrupt calls
// the handler, which stays started until then. A stopped handler has 0 left.
static const time_left_t s_time_left[] = {
    {0, 0, 30}, {1, 0, 20}, {2, 0, 10}, {3, 0, 0},
    {1, 1, 10}, {2, 1, 0},  {2, 2, 0},
};

static void test_tk_ref_alm_reports_time_left_until_the_call(void) {
  for (UINT started = 0; started < 2; ++started) {
    for (UINT i = 0; i < HOST_COUNT(s_time_left); ++i) {
      const time_left_t *row = &s_time_left[i];
      host_reset();
      reset_calls();
      const ID almid = create(TA_HLNG);
      if (started != 0) {
        TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 30));
      }
      tick(row->ticks);
      host_mtime += (UD)row->pending_ticks * HOST_TICK;
      char where[48];
      snprintf(where, sizeof(where), "started %u, step %u", (unsigned)started,
               (unsigned)i);
      const T_RALM ralm = refer(almid);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(started != 0 ? row->lfttim : 0,
                                     ralm.lfttim, where);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(started != 0 ? TALM_STA : TALM_STP,
                                     ralm.almstat, where);
    }
  }
}

static void test_tk_ref_alm_follows_start_restart_stop_and_call(void) {
  reset_calls();
  const ID almid = create(TA_HLNG);
  T_RALM ralm = refer(almid);
  TEST_ASSERT_EQUAL_UINT(TALM_STP, ralm.almstat);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 30));
  ralm = refer(almid);
  TEST_ASSERT_EQUAL_UINT(TALM_STA, ralm.almstat);
  TEST_ASSERT_EQUAL_UINT(30, ralm.lfttim);

  tick(1);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 50)); // At 10 ms: due at 70 ms.
  ralm = refer(almid);
  TEST_ASSERT_EQUAL_UINT(50, ralm.lfttim);

  tick(1);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(almid));
  ralm = refer(almid);
  TEST_ASSERT_EQUAL_UINT(TALM_STP, ralm.almstat);
  TEST_ASSERT_EQUAL_UINT(0, ralm.lfttim);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10)); // At 20 ms: due at 40 ms.
  tick(4);
  static const UINT called[] = {4};
  expect_calls(called, HOST_COUNT(called), "started again after a stop");
  ralm = refer(almid);
  TEST_ASSERT_EQUAL_UINT(TALM_STP, ralm.almstat);
  TEST_ASSERT_EQUAL_UINT(0, ralm.lfttim);
}

// A handler is stopped before it is called, so one that refers to itself sees
// itself stopped.
static T_RALM s_seen;

static void refer_to_itself(void *exinf) {
  recorder(exinf);
  s_seen = refer(1);
}

static void test_tk_ref_alm_works_in_isr_and_in_own_handler(void) {
  reset_calls();
  T_CALM pk = packet(TA_HLNG);
  pk.almhdr = (FP)refer_to_itself;
  TEST_ASSERT_EQUAL(1, tk_cre_alm(&pk));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 20)); // Due at 30 ms.
  tick(3);
  static const UINT expected[] = {3};
  expect_calls(expected, HOST_COUNT(expected), "referring to itself");
  TEST_ASSERT_EQUAL_UINT(TALM_STP, s_seen.almstat);
  TEST_ASSERT_EQUAL_UINT(0, s_seen.lfttim);

  const ID other = create(TA_HLNG);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(other, 100)); // At 30 ms: due at 140 ms.
  const host_context_t context = host_enter(TRUE, FALSE);
  const T_RALM ralm = refer(other);
  TEST_ASSERT_EQUAL_UINT(TALM_STA, ralm.almstat);
  TEST_ASSERT_EQUAL_UINT(100, ralm.lfttim);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_leave(context);
}

static void test_tk_ref_alm_checks_id_then_packet_then_existence(void) {
  static const ID invalid[] = {0, -1, CFN_MAX_ALMID + 1};
  for (UINT isr = 0; isr < 2; ++isr) {
    host_reset();
    const ID existing = create(TA_HLNG);
    const ID deleted = create(TA_HLNG);
    TEST_ASSERT_EQUAL(E_OK, tk_del_alm(deleted));
    const host_context_t context = host_enter(isr != 0, FALSE);
    host_snapshot_t before;
    host_take_snapshot(&before);
    const T_RALM untouched = {
        .exinf = (void *)0x5678, .lfttim = 77, .almstat = 0x55};
    T_RALM ralm = untouched;
    for (UINT i = 0; i < HOST_COUNT(invalid); ++i) {
      TEST_ASSERT_EQUAL_MESSAGE(E_ID, tk_ref_alm(invalid[i], NULL),
                                "invalid ID, NULL packet");
      TEST_ASSERT_EQUAL_MESSAGE(E_ID, tk_ref_alm(invalid[i], &ralm),
                                "invalid ID");
    }
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_ref_alm(deleted, NULL),
                              "deleted ID, NULL packet");
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_ref_alm(existing, NULL),
                              "existing ID, NULL packet");
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_ref_alm(deleted, &ralm),
                              "deleted ID");
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_ref_alm(CFN_MAX_ALMID, &ralm),
                              "never created");
    TEST_ASSERT_EQUAL_MEMORY(&untouched, &ralm, sizeof(ralm));
    TEST_ASSERT_TRUE(host_interrupts_enabled());
    host_assert_unchanged(&before, "a refused reference");
    host_leave(context);
  }
}

// Each slot is scanned at every tick: a deleted slot or a stopped alarm before
// the started ones does not hide them, and handlers due at one tick are called
// in the order of their IDs.
typedef struct {
  UINT tick;
  void *exinf;
} slot_call_t;

static slot_call_t s_slot_calls[MAX_CALLS];
static UINT s_slot_call_count;

static void slot_recorder(void *exinf) {
  TEST_ASSERT_LESS_THAN_UINT(MAX_CALLS, s_slot_call_count);
  s_slot_calls[s_slot_call_count++] = (slot_call_t){s_tick, exinf};
}

static ID create_with(void *exinf) {
  T_CALM pk = packet(TA_HLNG);
  pk.almhdr = (FP)slot_recorder;
  pk.exinf = exinf;
  const ID almid = tk_cre_alm(&pk);
  TEST_ASSERT_GREATER_THAN(0, almid);
  return almid;
}

static void test_alarm_handlers_in_every_slot_are_called_on_own_times(void) {
  reset_calls();
  s_slot_call_count = 0;
  const ID deleted = create_with((void *)1);
  create_with((void *)2); // Stopped.
  const ID third = create_with((void *)3);
  const ID fourth = create_with((void *)4);
  const ID fifth = create_with((void *)5);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(deleted, 10));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(deleted));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(third, 20));  // Due at 30 ms.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(fourth, 20)); // Due at 30 ms.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(fifth, 10));  // Due at 20 ms.
  tick(5);
  static const slot_call_t expected[] = {
      {2, (void *)5}, {3, (void *)3}, {3, (void *)4}};
  TEST_ASSERT_EQUAL_UINT(HOST_COUNT(expected), s_slot_call_count);
  for (UINT i = 0; i < HOST_COUNT(expected); ++i) {
    TEST_ASSERT_EQUAL_UINT(expected[i].tick, s_slot_calls[i].tick);
    TEST_ASSERT_EQUAL_PTR(expected[i].exinf, s_slot_calls[i].exinf);
  }
}

// An interrupt that comes late calls a due handler once.
static void test_alarm_handler_late_interrupt_calls_the_handler_once(void) {
  reset_calls();
  const ID almid = create(TA_HLNG);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 20)); // Due at 30 ms.
  tick(1);
  host_mtime += 6 * HOST_TICK;
  handle_pending_ticks(6); // At tick 7.
  tick(3);
  static const UINT expected[] = {7};
  expect_calls(expected, HOST_COUNT(expected), "late interrupt");
}

// tk_sta_alm() counts from the operating time with the ticks that are pending,
// as tk_get_otm() does, so the handler is not called before its time has
// passed.
static void test_tk_sta_alm_counts_ticks_that_are_pending(void) {
  reset_calls();
  const ID almid = create(TA_HLNG);
  host_mtime += 2 * HOST_TICK;
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 30)); // At 20 ms: due at 60 ms.
  handle_pending_ticks(2);
  tick(4);
  static const UINT expected[] = {6};
  expect_calls(expected, HOST_COUNT(expected), "started with ticks pending");
}

// The time is kept in more than 32 bits: the longest time, a time that is due
// after the low word of the operating time wraps (the last tick before 2^32 ms
// is at 4294967290 ms), and a start made after the low word wrapped.
static void test_tk_sta_alm_keeps_times_that_pass_32_bits(void) {
  reset_calls();
  const ID almid = create(TA_HLNG);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, UINT_MAX));
  tick(5);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);

  host_reset();
  reset_calls();
  const UINT last_tick = 429496729u;
  create(TA_HLNG);
  host_mtime += (UD)last_tick * HOST_TICK;
  handle_pending_ticks(last_tick);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 25)); // Due at 4294967325 ms.
  tick(3);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
  tick(1);
  const UINT expected[] = {last_tick + 4};
  expect_calls(expected, HOST_COUNT(expected), "millisecond low word wrap");

  host_reset();
  reset_calls();
  create(TA_HLNG);
  host_mtime += (UD)(last_tick + 2) * HOST_TICK;
  handle_pending_ticks(last_tick + 2);
  // Started at 4294967310 ms, after the low word wrapped: due at 4294967345 ms.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 25));
  tick(3);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
  tick(1);
  const UINT expected_after_wrap[] = {last_tick + 6};
  expect_calls(expected_after_wrap, HOST_COUNT(expected_after_wrap),
               "a start after the millisecond low word wrapped");
}

// The waits that end at a tick end before the alarm handlers due at it run: a
// wakeup from the handler finds the sleeper timed out, and is counted.
static ID s_sleeper;
static ER s_wakeup;

static void wake_sleeper(void *exinf) {
  recorder(exinf);
  s_wakeup = tk_wup_tsk(s_sleeper);
}

static void test_alarm_handler_runs_after_waits_that_end_at_same_tick(void) {
  reset_calls();
  T_CALM pk = packet(TA_HLNG);
  pk.almhdr = (FP)wake_sleeper;
  const ID almid = tk_cre_alm(&pk);
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 20)); // Due at 30 ms.
  s_sleeper = host_sleep_for(3);                  // Times out at tick 3.
  host_run_idle_task();
  s_wakeup = E_SYS;
  host_tcb(s_sleeper)->wupcause = E_SYS;
  tick(3);
  static const UINT expected[] = {3};
  expect_calls(expected, HOST_COUNT(expected), "wakeup at the time-out");
  TEST_ASSERT_EQUAL(E_OK, s_wakeup);
  TEST_ASSERT_EQUAL(E_TMOUT, host_tcb(s_sleeper)->wupcause);
  TEST_ASSERT_EQUAL_UINT(1, host_tcb(s_sleeper)->wupcnt);
  host_check_kernel_state();
}

// At one tick the cyclic handlers are called before the alarm handlers,
// whatever their IDs.
static void
test_alarm_handler_runs_after_cyclic_handlers_due_at_same_tick(void) {
  reset_calls();
  s_slot_call_count = 0;
  TEST_ASSERT_EQUAL(1, create_with((void *)1));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(1, 20)); // Due at 30 ms.
  const T_CCYC cyc = {.exinf = (void *)2,
                      .cycatr = TA_HLNG | TA_STA,
                      .cychdr = (FP)slot_recorder,
                      .cyctim = 1000,
                      .cycphs = 20}; // First due at 30 ms.
  TEST_ASSERT_GREATER_THAN(0, tk_cre_cyc(&cyc));
  tick(3);
  static const slot_call_t expected[] = {{3, (void *)2}, {3, (void *)1}};
  TEST_ASSERT_EQUAL_UINT(HOST_COUNT(expected), s_slot_call_count);
  for (UINT i = 0; i < HOST_COUNT(expected); ++i) {
    TEST_ASSERT_EQUAL_UINT(expected[i].tick, s_slot_calls[i].tick);
    TEST_ASSERT_EQUAL_PTR(expected[i].exinf, s_slot_calls[i].exinf);
  }
}

void run_alarm_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_alm_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_alm_reuses_deleted_slot_and_refuses_when_full);
  RUN_TEST(test_tk_del_alm_checks_id_then_context_then_existence);
  RUN_TEST(test_alarm_handler_is_called_once_at_first_tick_after_its_time);
  RUN_TEST(test_alarm_handler_that_is_not_started_is_never_called);
  RUN_TEST(test_tk_sta_alm_with_zero_time_calls_handler_at_once_as_isr);
  RUN_TEST(test_tk_sta_alm_replaces_the_time_of_a_started_alarm);
  RUN_TEST(test_tk_stp_alm_cancels_a_started_alarm);
  RUN_TEST(test_tk_sta_alm_and_tk_stp_alm_refuse_bad_or_missing_id);
  RUN_TEST(test_tk_sta_alm_works_in_isr_and_in_own_handler);
  RUN_TEST(test_tk_sta_alm_with_zero_time_in_handler_nests_the_call);
  RUN_TEST(test_alarm_handler_may_stop_one_that_is_due_at_the_same_tick);
  RUN_TEST(
      test_tk_del_alm_cancels_a_started_alarm_and_a_recreated_one_is_stopped);
  RUN_TEST(test_tk_ref_alm_reports_time_left_until_the_call);
  RUN_TEST(test_tk_ref_alm_follows_start_restart_stop_and_call);
  RUN_TEST(test_tk_ref_alm_works_in_isr_and_in_own_handler);
  RUN_TEST(test_tk_ref_alm_checks_id_then_packet_then_existence);
  RUN_TEST(test_alarm_handlers_in_every_slot_are_called_on_own_times);
  RUN_TEST(test_alarm_handler_late_interrupt_calls_the_handler_once);
  RUN_TEST(test_tk_sta_alm_counts_ticks_that_are_pending);
  RUN_TEST(test_tk_sta_alm_keeps_times_that_pass_32_bits);
  RUN_TEST(test_alarm_handler_runs_after_waits_that_end_at_same_tick);
  RUN_TEST(test_alarm_handler_runs_after_cyclic_handlers_due_at_same_tick);
}
