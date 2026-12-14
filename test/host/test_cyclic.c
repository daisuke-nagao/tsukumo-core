/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_cre_cyc(), tk_del_cyc(), tk_sta_cyc(), tk_stp_cyc() and tk_ref_cyc(), and
// the calls of cyclic handlers from the timer interrupt. A handler created at
// operating time t with phase cycphs is first due at t + cycphs + one tick (the
// call is made some time before the next tick edge), and then every cyctim ms
// after the time it was due; it is called at the first tick at or after that
// time, once for each such time, also when several are due at one tick. With
// TA_STA and a phase of 0 the first call is made inside tk_cre_cyc(), in the
// task-independent portion. A stopped handler is not called, but its cycle
// goes on: tk_sta_cyc() with TA_PHS calls it again at the first time of that
// cycle after the start; without TA_PHS it starts a new cycle, first due
// cyctim ms after the next tick edge.
//
// tick() runs the timer interrupt as the trap does: in an ISR, with interrupts
// off. The tests create every handler at tick 0.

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

static T_CCYC packet(ATR cycatr, RELTIM cyctim, RELTIM cycphs) {
  return (T_CCYC){.exinf = (void *)0x1234,
                  .cycatr = cycatr,
                  .cychdr = (FP)recorder,
                  .cyctim = cyctim,
                  .cycphs = cycphs};
}

static ID create(ATR cycatr, RELTIM cyctim, RELTIM cycphs) {
  const T_CCYC pk = packet(cycatr, cyctim, cycphs);
  const ID cycid = tk_cre_cyc(&pk);
  TEST_ASSERT_GREATER_THAN(0, cycid);
  return cycid;
}

static void exhaust_cyclic_handlers(void) {
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    create(TA_HLNG, 10, 10);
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
  ATR cycatr;
  BOOL null_handler;
  RELTIM cyctim;
  BOOL in_isr;
  ER expected;
} create_refusal_t;

// Each row also has the later failure conditions present: a full table, and
// where relevant an ISR. The first failing check must decide the result.
static const create_refusal_t s_precedence[] = {
    {"NULL packet", TRUE, TA_DSNAME, TRUE, 0, TRUE, E_PAR},
    {"TA_DSNAME", FALSE, TA_HLNG | TA_DSNAME, TRUE, 0, TRUE, E_RSATR},
    {"unknown attribute", FALSE, TA_HLNG | 0x8, TRUE, 0, TRUE, E_RSATR},
    {"NULL handler", FALSE, TA_HLNG | TA_STA, TRUE, 10, TRUE, E_PAR},
    {"zero cycle", FALSE, TA_HLNG | TA_STA, FALSE, 0, TRUE, E_PAR},
    {"ISR", FALSE, TA_HLNG | TA_STA, FALSE, 10, TRUE, E_CTX},
    {"full table", FALSE, TA_HLNG | TA_STA, FALSE, 10, FALSE, E_LIMIT},
};

static void test_tk_cre_cyc_checks_arguments_before_isr_and_limit(void) {
  reset_calls();
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const create_refusal_t *row = &s_precedence[i];
    host_reset();
    reset_calls();
    exhaust_cyclic_handlers();

    host_context_t context = {0};
    if (row->in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CCYC pk = packet(row->cycatr, row->cyctim, 0);
    if (row->null_handler) {
      pk.cychdr = NULL;
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ID result = tk_cre_cyc(row->packet_is_null ? NULL : &pk);
    TEST_ASSERT_EQUAL_MESSAGE(row->expected, result, row->name);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), row->name);
    host_assert_unchanged(&before, row->name);
    if (row->in_isr) {
      host_leave(context);
    }
    tick(3);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_call_count, row->name);
  }
}

static void test_tk_cre_cyc_reuses_deleted_slot_and_refuses_when_full(void) {
  reset_calls();
  static const ATR accepted[] = {TA_ASM, TA_HLNG, TA_HLNG | TA_PHS,
                                 TA_HLNG | TA_STA | TA_PHS};
  _Static_assert(sizeof(accepted) / sizeof(accepted[0]) == CFN_MAX_CYCID,
                 "one accepted attribute per slot");
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    const T_CCYC pk = packet(accepted[i], 50, 20);
    TEST_ASSERT_EQUAL((ID)(i + 1), tk_cre_cyc(&pk));
  }
  const T_CCYC full = packet(TA_HLNG, 10, 10);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_cyc(&full));

  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(2));
  TEST_ASSERT_EQUAL(2, tk_cre_cyc(&full));
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_cyc(&full));
}

static void test_tk_del_cyc_checks_id_then_context_then_existence(void) {
  reset_calls();
  static const ID invalid[] = {0, -1, CFN_MAX_CYCID + 1};
  for (UINT i = 0; i < HOST_COUNT(invalid); ++i) {
    host_context_t context = host_enter(TRUE, FALSE);
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL(E_ID, tk_del_cyc(invalid[i]));
    host_assert_unchanged(&before, "an invalid ID in an ISR");
    host_leave(context);
    TEST_ASSERT_EQUAL(E_ID, tk_del_cyc(invalid[i]));
  }

  host_context_t context = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_cyc(1));
  host_leave(context);
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_cyc(1));

  const ID cycid = create(TA_HLNG | TA_STA, 10, 10);
  context = host_enter(TRUE, FALSE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_cyc(cycid));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "an existing ID in an ISR");
  host_leave(context);

  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_cyc(cycid));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
}

// The expected ticks follow from the rule in the file comment: the first call
// at the first tick at or after cycphs + 10 ms, then each at or after the time
// the one before was due plus cyctim. 15 ms alternates one and two ticks; a
// cycle shorter than a tick calls the handler once for each time due, twice
// at some ticks.
typedef struct {
  RELTIM cycphs;
  RELTIM cyctim;
  UINT ticks;
  UINT expected[16];
  UINT count;
} schedule_t;

static const schedule_t s_schedules[] = {
    {30, 50, 20, {4, 9, 14, 19}, 4},
    {35, 15, 15, {5, 6, 8, 9, 11, 12, 14, 15}, 8},
    {5, 7, 10, {2, 3, 3, 4, 5, 5, 6, 7, 8, 8, 9, 10, 10}, 13},
    {100, 30, 20, {11, 14, 17, 20}, 4},
    {40, 10, 9, {5, 6, 7, 8, 9}, 5},
};

static void
test_cyclic_handler_runs_at_phase_then_every_cycle_without_drift(void) {
  reset_calls();
  for (UINT i = 0; i < HOST_COUNT(s_schedules); ++i) {
    const schedule_t *row = &s_schedules[i];
    host_reset();
    reset_calls();
    create(TA_HLNG | TA_STA, row->cyctim, row->cycphs);
    tick(row->ticks);
    char where[48];
    snprintf(where, sizeof(where), "phase %u, cycle %u", (unsigned)row->cycphs,
             (unsigned)row->cyctim);
    expect_calls(row->expected, row->count, where);
  }
}

static void test_cyclic_handler_without_ta_sta_is_never_called(void) {
  reset_calls();
  create(TA_HLNG, 10, 0);
  create(TA_HLNG | TA_PHS, 20, 30);
  tick(20);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
}

// A phase of 0 with TA_STA calls the handler inside tk_cre_cyc(), as the
// timer would: in the task-independent portion with interrupts off. Its next
// call is due a cycle after the tick edge that follows the creation.
static void test_tk_cre_cyc_calls_zero_phase_handler_at_once_as_isr(void) {
  reset_calls();
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  create(TA_HLNG | TA_STA, 30, 0);
  TEST_ASSERT_FALSE(tkmc_in_isr());
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  static const UINT first[] = {0};
  expect_calls(first, 1, "inside tk_cre_cyc()");

  tick(10);
  static const UINT all[] = {0, 4, 7, 10};
  expect_calls(all, HOST_COUNT(all), "after the immediate call");
}

// An interrupt that comes late calls a due handler once for each time that
// was due, the last of them the time of the late tick itself, and the cycles
// after it keep their phase.
static void
test_cyclic_handler_late_interrupt_calls_each_missed_cycle_and_keeps_phase(
    void) {
  reset_calls();
  create(TA_HLNG | TA_STA, 20, 10);
  tick(2); // Due at 20 ms: called at tick 2, next due at 40 ms.
  host_mtime += 6 * HOST_TICK;
  s_tick += 6;
  host_log_count = 0;
  const host_context_t context = host_enter(TRUE, TRUE);
  tkmc_timer_handler(); // At tick 8: 40, 60 and 80 ms are due.
  host_leave(context);
  tick(3); // 100 ms is due at tick 10.
  static const UINT expected[] = {2, 8, 8, 8, 10};
  expect_calls(expected, HOST_COUNT(expected), "late interrupt");
}

static void
test_tk_del_cyc_ends_calls_and_recreated_handler_starts_fresh(void) {
  reset_calls();
  const ID cycid = create(TA_HLNG | TA_STA, 10, 10);
  tick(3);
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  tick(5);
  static const UINT before[] = {2, 3};
  expect_calls(before, HOST_COUNT(before), "deleted");

  // Created at tick 8, due at 80 + 30 + 10 ms.
  TEST_ASSERT_EQUAL(cycid, create(TA_HLNG | TA_STA, 50, 30));
  tick(10);
  static const UINT after[] = {2, 3, 12, 17};
  expect_calls(after, HOST_COUNT(after), "recreated");
}

typedef ER (*cyc_call_fn)(ID);

typedef struct {
  const char *name;
  ATR cycatr;
  UINT start_tick; // tk_sta_cyc() after the interrupt of this tick
  UINT ticks;
  UINT expected[16];
  UINT count;
} start_t;

// Every row is a 10 ms phase and a 30 ms cycle created at tick 0: due at 20,
// 50, 80, 110 and 140 ms counted from creation.
static const start_t s_starts[] = {
    {"stopped, no TA_PHS: cycle from the start",
     TA_HLNG,
     3,
     14,
     {7, 10, 13},
     3},
    {"started, no TA_PHS: cycle restarts",
     TA_HLNG | TA_STA,
     6,
     14,
     {2, 5, 10, 13},
     4},
    {"stopped, TA_PHS: phase kept", TA_HLNG | TA_PHS, 6, 14, {8, 11, 14}, 3},
    {"started, TA_PHS: nothing changes",
     TA_HLNG | TA_STA | TA_PHS,
     6,
     14,
     {2, 5, 8, 11, 14},
     5},
};

static void test_tk_sta_cyc_starts_new_cycle_or_keeps_phase_with_ta_phs(void) {
  for (UINT i = 0; i < HOST_COUNT(s_starts); ++i) {
    const start_t *row = &s_starts[i];
    host_reset();
    reset_calls();
    const ID cycid = create(row->cycatr, 30, 10);
    tick(row->start_tick);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sta_cyc(cycid), row->name);
    tick(row->ticks - row->start_tick);
    expect_calls(row->expected, row->count, row->name);
  }
}

// A stopped handler is not called; its cycle goes on, and TA_PHS starts it
// again on that cycle. A second stop changes nothing.
static void test_tk_stp_cyc_stops_calls_and_keeps_cycle_for_ta_phs(void) {
  reset_calls();
  const ID cycid = create(TA_HLNG | TA_STA | TA_PHS, 30, 10);
  tick(3);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_cyc(cycid));
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_cyc(cycid));
  host_assert_unchanged(&before, "a second stop");
  tick(6);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(cycid)); // At 90 ms: next due 110 ms.
  tick(5);
  static const UINT expected[] = {2, 11, 14};
  expect_calls(expected, HOST_COUNT(expected), "stopped at tick 3");
}

static void test_tk_sta_cyc_and_tk_stp_cyc_refuse_bad_or_missing_id(void) {
  static const cyc_call_fn calls[] = {tk_sta_cyc, tk_stp_cyc};
  static const ID invalid[] = {0, -1, CFN_MAX_CYCID + 1};
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    for (UINT isr = 0; isr < 2; ++isr) {
      host_reset();
      const ID deleted = create(TA_HLNG, 30, 10);
      TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(deleted));
      const host_context_t context = host_enter(isr != 0, FALSE);
      host_snapshot_t before;
      host_take_snapshot(&before);
      for (UINT i = 0; i < HOST_COUNT(invalid); ++i) {
        TEST_ASSERT_EQUAL_MESSAGE(E_ID, calls[c](invalid[i]), "invalid ID");
      }
      TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, calls[c](deleted), "deleted ID");
      TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, calls[c](CFN_MAX_CYCID),
                                "never created");
      TEST_ASSERT_TRUE(host_interrupts_enabled());
      host_assert_unchanged(&before, "a refused start or stop");
      host_leave(context);
    }
  }
}

// A handler may stop itself, and an ISR may start a handler.
static void stop_on_second_call(void *exinf) {
  recorder(exinf);
  if (s_call_count == 2) {
    TEST_ASSERT_EQUAL(E_OK, tk_stp_cyc(1));
  }
}

static void test_tk_sta_cyc_and_tk_stp_cyc_work_in_isr(void) {
  reset_calls();
  T_CCYC pk = packet(TA_HLNG | TA_STA, 30, 10);
  pk.cychdr = (FP)stop_on_second_call;
  TEST_ASSERT_EQUAL(1, tk_cre_cyc(&pk));
  tick(15);
  const host_context_t context = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(1)); // At 150 ms: due at 190 ms.
  host_leave(context);
  tick(5);
  static const UINT expected[] = {2, 5, 19};
  expect_calls(expected, HOST_COUNT(expected), "stopped by itself");
}

static T_RCYC refer(ID cycid) {
  T_RCYC rcyc = {0};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc(cycid, &rcyc));
  TEST_ASSERT_EQUAL_PTR((void *)0x1234, rcyc.exinf);
  return rcyc;
}

typedef struct {
  UINT ticks;         // handled by the timer before the reference
  UINT pending_ticks; // passed on the timer but not handled yet
  RELTIM lfttim[2];   // stopped, started
} time_left_t;

// A 10 ms phase and a 30 ms cycle created at tick 0, due at 20, 50 and 80 ms.
// The time left is counted to the next due time from the next tick edge, a
// pending tick included, and is 0 once that edge is at or after it. A due
// time that a pending tick has passed is not called for a stopped handler,
// so its next due time is the one after; a started one is called for it.
static const time_left_t s_time_left[] = {
    {0, 0, {10, 10}}, {1, 0, {0, 0}},   {1, 0, {20, 20}}, {2, 0, {0, 0}},
    {1, 0, {20, 20}}, {0, 1, {10, 10}}, {0, 2, {20, 0}},
};

static void test_tk_ref_cyc_reports_time_left_to_next_due_time(void) {
  static const ATR attributes[] = {TA_HLNG, TA_HLNG | TA_STA};
  static const UINT expected_cycstat[] = {TCYC_STP, TCYC_STA};
  for (UINT a = 0; a < HOST_COUNT(attributes); ++a) {
    host_reset();
    reset_calls();
    const ID cycid = create(attributes[a], 30, 10);
    for (UINT i = 0; i < HOST_COUNT(s_time_left); ++i) {
      const time_left_t *row = &s_time_left[i];
      tick(row->ticks);
      host_mtime += (UD)row->pending_ticks * HOST_TICK;
      char where[48];
      snprintf(where, sizeof(where), "attribute %u, step %u",
               (unsigned)attributes[a], (unsigned)i);
      const T_RCYC rcyc = refer(cycid);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(row->lfttim[a], rcyc.lfttim, where);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(expected_cycstat[a], rcyc.cycstat, where);
    }
  }
}

static void test_tk_ref_cyc_follows_start_and_stop(void) {
  reset_calls();
  const ID cycid = create(TA_HLNG, 30, 10);
  tick(2);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(cycid)); // At 20 ms: due at 60 ms.
  T_RCYC rcyc = refer(cycid);
  TEST_ASSERT_EQUAL_UINT(TCYC_STA, rcyc.cycstat);
  TEST_ASSERT_EQUAL_UINT(30, rcyc.lfttim);

  tick(1);
  TEST_ASSERT_EQUAL(E_OK, tk_stp_cyc(cycid));
  rcyc = refer(cycid);
  TEST_ASSERT_EQUAL_UINT(TCYC_STP, rcyc.cycstat);
  TEST_ASSERT_EQUAL_UINT(20, rcyc.lfttim);
}

// A handler that refers to itself sees the cycle after the call it is in.
static T_RCYC s_seen[MAX_CALLS];

static void refer_to_itself(void *exinf) {
  recorder(exinf);
  s_seen[s_call_count - 1] = refer(1);
}

static void test_tk_ref_cyc_works_in_isr_and_in_own_handler(void) {
  reset_calls();
  T_CCYC pk = packet(TA_HLNG | TA_STA, 30, 0);
  pk.cychdr = (FP)refer_to_itself;
  TEST_ASSERT_EQUAL(1, tk_cre_cyc(&pk)); // Called at once; next due 40 ms.
  tick(4);                               // Called at 40 ms; next due 70 ms.
  static const UINT expected[] = {0, 4};
  expect_calls(expected, HOST_COUNT(expected), "referring to itself");
  TEST_ASSERT_EQUAL_UINT(30, s_seen[0].lfttim);
  TEST_ASSERT_EQUAL_UINT(20, s_seen[1].lfttim);
  TEST_ASSERT_EQUAL_UINT(TCYC_STA, s_seen[1].cycstat);

  const host_context_t context = host_enter(TRUE, FALSE);
  const T_RCYC rcyc = refer(1);
  TEST_ASSERT_EQUAL_UINT(20, rcyc.lfttim);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_leave(context);
}

static void test_tk_ref_cyc_checks_id_then_packet_then_existence(void) {
  static const ID invalid[] = {0, -1, CFN_MAX_CYCID + 1};
  for (UINT isr = 0; isr < 2; ++isr) {
    host_reset();
    const ID existing = create(TA_HLNG | TA_STA, 30, 10);
    const ID deleted = create(TA_HLNG, 30, 10);
    TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(deleted));
    const host_context_t context = host_enter(isr != 0, FALSE);
    host_snapshot_t before;
    host_take_snapshot(&before);
    const T_RCYC untouched = {
        .exinf = (void *)0x5678, .lfttim = 77, .cycstat = 0x55};
    T_RCYC rcyc = untouched;
    for (UINT i = 0; i < HOST_COUNT(invalid); ++i) {
      TEST_ASSERT_EQUAL_MESSAGE(E_ID, tk_ref_cyc(invalid[i], NULL),
                                "invalid ID, NULL packet");
      TEST_ASSERT_EQUAL_MESSAGE(E_ID, tk_ref_cyc(invalid[i], &rcyc),
                                "invalid ID");
    }
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_ref_cyc(deleted, NULL),
                              "deleted ID, NULL packet");
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_ref_cyc(existing, NULL),
                              "existing ID, NULL packet");
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_ref_cyc(deleted, &rcyc),
                              "deleted ID");
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_ref_cyc(CFN_MAX_CYCID, &rcyc),
                              "never created");
    TEST_ASSERT_EQUAL_MEMORY(&untouched, &rcyc, sizeof(rcyc));
    TEST_ASSERT_TRUE(host_interrupts_enabled());
    host_assert_unchanged(&before, "a refused reference");
    host_leave(context);
  }
}

// Each slot is scanned at every tick: a deleted slot or a stopped handler
// before the started ones does not hide them, and handlers due at one tick are
// called in the order of their IDs.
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

static ID create_with(ATR cycatr, RELTIM cyctim, RELTIM cycphs, void *exinf) {
  T_CCYC pk = packet(cycatr, cyctim, cycphs);
  pk.cychdr = (FP)slot_recorder;
  pk.exinf = exinf;
  const ID cycid = tk_cre_cyc(&pk);
  TEST_ASSERT_GREATER_THAN(0, cycid);
  return cycid;
}

static void test_cyclic_handlers_in_every_slot_are_called_on_own_cycles(void) {
  reset_calls();
  s_slot_call_count = 0;
  const ID deleted = create_with(TA_HLNG | TA_STA, 10, 10, (void *)1);
  create_with(TA_HLNG, 10, 10, (void *)2);
  create_with(TA_HLNG | TA_STA, 30, 20, (void *)3); // Due at 30, 60, 90 ms.
  create_with(TA_HLNG | TA_STA, 20, 10, (void *)4); // Due at 20, 40, 60, 80 ms.
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(deleted));
  tick(9);
  static const slot_call_t expected[] = {
      {2, (void *)4}, {3, (void *)3}, {4, (void *)4}, {6, (void *)3},
      {6, (void *)4}, {8, (void *)4}, {9, (void *)3},
  };
  TEST_ASSERT_EQUAL_UINT(HOST_COUNT(expected), s_slot_call_count);
  for (UINT i = 0; i < HOST_COUNT(expected); ++i) {
    TEST_ASSERT_EQUAL_UINT(expected[i].tick, s_slot_calls[i].tick);
    TEST_ASSERT_EQUAL_PTR(expected[i].exinf, s_slot_calls[i].exinf);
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

// The last tick before 2^32 ms is at 4294967290 ms. A 15 ms cycle
// puts the next deadline at 4294967305 ms, between the next two ticks.
static void test_cyclic_handler_keeps_phase_across_the_ms_low_word_wrap(void) {
  reset_calls();
  const UINT last_tick = 429496729u;
  const ID id = create(TA_HLNG | TA_STA, 15, 4294967280u);
  host_mtime += (UD)last_tick * HOST_TICK;
  handle_pending_ticks(last_tick);
  TEST_ASSERT_EQUAL_UINT(5, refer(id).lfttim);
  tick(3);
  const UINT expected[] = {last_tick, last_tick + 2, last_tick + 3};
  expect_calls(expected, HOST_COUNT(expected), "millisecond low word wrap");
}

// tk_cre_cyc() and tk_sta_cyc() count from the operating time with the ticks
// that are pending, as tk_get_otm() does, so the handler is not called before
// its phase or cycle has passed.
static void test_cyclic_times_count_pending_ticks_on_create_and_start(void) {
  reset_calls();
  host_mtime += 2 * HOST_TICK;
  const ID created = create(TA_HLNG | TA_STA, 1000, 50); // Due at 80 ms.
  TEST_ASSERT_EQUAL_UINT(50, refer(created).lfttim);
  handle_pending_ticks(2);
  tick(6);
  static const UINT after_create[] = {8};
  expect_calls(after_create, HOST_COUNT(after_create), "created");
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(created));

  host_reset();
  reset_calls();
  const ID started = create(TA_HLNG, 30, 10);
  host_mtime += 2 * HOST_TICK;
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(started)); // Due at 60 ms.
  TEST_ASSERT_EQUAL_UINT(30, refer(started).lfttim);
  handle_pending_ticks(2);
  tick(4);
  static const UINT after_start[] = {6};
  expect_calls(after_start, HOST_COUNT(after_start), "started");
}

// A start with TA_PHS keeps the cycle but not the times that passed while the
// handler was stopped, also those of ticks still pending: it is next called at
// the first time of the cycle after the start.
static void test_tk_sta_cyc_with_ta_phs_skips_times_passed_while_stopped(void) {
  reset_calls();
  const ID cycid = create(TA_HLNG | TA_PHS, 30, 10); // Due at 20, 50, 80 ms.
  host_mtime += 6 * HOST_TICK;
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(cycid)); // At 60 ms: next due 80 ms.
  handle_pending_ticks(6);
  tick(5);
  static const UINT expected[] = {8, 11};
  expect_calls(expected, HOST_COUNT(expected), "started late with TA_PHS");
}

// A handler that stops itself, or restarts itself without TA_PHS, while
// several of its times are due at one tick is not called again for the rest
// of them.
typedef struct {
  const char *name;
  cyc_call_fn call; // made on the first call
  UINT expected[4];
  UINT count;
} self_change_t;

static const self_change_t *s_self_change;

static void change_itself(void *exinf) {
  recorder(exinf);
  if (s_call_count == 1) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, s_self_change->call(1),
                              s_self_change->name);
  }
}

static const self_change_t s_self_changes[] = {
    {"stops itself", tk_stp_cyc, {6}, 1},
    {"restarts itself", tk_sta_cyc, {6, 9}, 2}, // Next due at 60 + 10 + 20 ms.
};

static void
test_cyclic_handler_changing_itself_ends_calls_due_at_same_tick(void) {
  for (UINT i = 0; i < HOST_COUNT(s_self_changes); ++i) {
    s_self_change = &s_self_changes[i];
    host_reset();
    reset_calls();
    T_CCYC pk = packet(TA_HLNG | TA_STA, 20, 10); // Due at 20, 40, 60 ms.
    pk.cychdr = (FP)change_itself;
    TEST_ASSERT_EQUAL_MESSAGE(1, tk_cre_cyc(&pk), s_self_change->name);
    host_mtime += 6 * HOST_TICK;
    handle_pending_ticks(6);
    tick(4);
    expect_calls(s_self_change->expected, s_self_change->count,
                 s_self_change->name);
  }
}

// A handler that starts a stopped TA_PHS handler at a time due for both does
// not get it called for that time, whichever ID comes first.
typedef struct {
  const char *name;
  ID starter;
} start_order_t;

static ID s_started;
static const char *s_order_name;
static char s_tags[3]; // exinf of ID n: &s_tags[n]

static void start_once(void *exinf) {
  slot_recorder(exinf);
  if (s_tick == 2) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sta_cyc(s_started), s_order_name);
  }
}

static void test_tk_sta_cyc_with_ta_phs_from_handler_skips_time_due_now(void) {
  static const start_order_t orders[] = {
      {"starter first", 1},
      {"starter last", 2},
  };
  for (UINT i = 0; i < HOST_COUNT(orders); ++i) {
    s_order_name = orders[i].name;
    host_reset();
    reset_calls();
    s_slot_call_count = 0;
    const ID starter = orders[i].starter;
    s_started = 3 - starter;
    for (ID id = 1; id <= 2; ++id) {
      T_CCYC pk = packet(id == starter ? TA_HLNG | TA_STA : TA_HLNG | TA_PHS,
                         30, 10); // Due at 20, 50, 80 ms.
      pk.cychdr = id == starter ? (FP)start_once : (FP)slot_recorder;
      pk.exinf = &s_tags[id];
      TEST_ASSERT_EQUAL_MESSAGE(id, tk_cre_cyc(&pk), orders[i].name);
    }
    tick(8);
    void *const a = &s_tags[starter];
    void *const b = &s_tags[s_started];
    const slot_call_t expected[] = {
        {2, a},
        {5, starter < s_started ? a : b},
        {5, starter < s_started ? b : a},
        {8, starter < s_started ? a : b},
        {8, starter < s_started ? b : a},
    };
    TEST_ASSERT_EQUAL_UINT_MESSAGE(HOST_COUNT(expected), s_slot_call_count,
                                   orders[i].name);
    for (UINT k = 0; k < HOST_COUNT(expected); ++k) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(expected[k].tick, s_slot_calls[k].tick,
                                     orders[i].name);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(expected[k].exinf, s_slot_calls[k].exinf,
                                    orders[i].name);
    }
  }
}

// The waits that end at a tick end before the handlers due at it run: a wakeup
// from the handler finds the sleeper timed out, and is counted.
static ID s_sleeper;
static ER s_wakeup;

static void wake_sleeper(void *exinf) {
  recorder(exinf);
  s_wakeup = tk_wup_tsk(s_sleeper);
}

static void test_cyclic_handler_runs_after_waits_that_end_at_same_tick(void) {
  reset_calls();
  T_CCYC pk = packet(TA_HLNG | TA_STA, 1000, 20); // Due at 30 ms.
  pk.cychdr = (FP)wake_sleeper;
  TEST_ASSERT_GREATER_THAN(0, tk_cre_cyc(&pk));
  s_sleeper = host_sleep_for(3); // Times out at tick 3.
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

void run_cyclic_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_cyc_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_cyc_reuses_deleted_slot_and_refuses_when_full);
  RUN_TEST(test_tk_del_cyc_checks_id_then_context_then_existence);
  RUN_TEST(test_cyclic_handler_runs_at_phase_then_every_cycle_without_drift);
  RUN_TEST(test_cyclic_handler_without_ta_sta_is_never_called);
  RUN_TEST(test_tk_cre_cyc_calls_zero_phase_handler_at_once_as_isr);
  RUN_TEST(
      test_cyclic_handler_late_interrupt_calls_each_missed_cycle_and_keeps_phase);
  RUN_TEST(test_tk_del_cyc_ends_calls_and_recreated_handler_starts_fresh);
  RUN_TEST(test_tk_sta_cyc_starts_new_cycle_or_keeps_phase_with_ta_phs);
  RUN_TEST(test_tk_stp_cyc_stops_calls_and_keeps_cycle_for_ta_phs);
  RUN_TEST(test_tk_sta_cyc_and_tk_stp_cyc_refuse_bad_or_missing_id);
  RUN_TEST(test_tk_sta_cyc_and_tk_stp_cyc_work_in_isr);
  RUN_TEST(test_tk_ref_cyc_reports_time_left_to_next_due_time);
  RUN_TEST(test_tk_ref_cyc_follows_start_and_stop);
  RUN_TEST(test_tk_ref_cyc_works_in_isr_and_in_own_handler);
  RUN_TEST(test_tk_ref_cyc_checks_id_then_packet_then_existence);
  RUN_TEST(test_cyclic_handlers_in_every_slot_are_called_on_own_cycles);
  RUN_TEST(test_cyclic_handler_keeps_phase_across_the_ms_low_word_wrap);
  RUN_TEST(test_cyclic_times_count_pending_ticks_on_create_and_start);
  RUN_TEST(test_cyclic_handler_runs_after_waits_that_end_at_same_tick);
  RUN_TEST(test_tk_sta_cyc_with_ta_phs_skips_times_passed_while_stopped);
  RUN_TEST(test_cyclic_handler_changing_itself_ends_calls_due_at_same_tick);
  RUN_TEST(test_tk_sta_cyc_with_ta_phs_from_handler_skips_time_due_now);
}
