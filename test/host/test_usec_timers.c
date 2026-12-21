/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_cre_cyc_u(), tk_ref_cyc_u(), tk_sta_alm_u() and tk_ref_alm_u(): the
// cyclic and alarm handlers with times in microseconds. They are the same
// handlers as the millisecond calls make, with the same timing: a handler is
// first due one tick edge after the call plus its phase or time, and is called
// at the first tick at or after each due time, once for each. The kernel
// counts in ticks of 10 ms, so a time that is not a multiple of 10 ms gives a
// call at the tick that follows it. A cycle may be shorter than a tick, down
// to 1000 us, as the millisecond calls allow 1 ms.
//
// tick() runs the timer interrupt as the trap does: in an ISR, with interrupts
// off. The tests create every handler at tick 0, where the next edge is 10000
// us away.

#include <limits.h>
#include <stdint.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { MAX_CALLS = 64, TICK_US = 10000, MIN_CYCLE_US = 1000 };

static UINT s_call_ticks[MAX_CALLS];
static UINT s_call_count;
static UINT s_tick;

static void recorder(void *exinf) {
  (void)exinf;
  TEST_ASSERT_LESS_THAN_UINT(MAX_CALLS, s_call_count);
  s_call_ticks[s_call_count++] = s_tick;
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

static T_CCYC_U packet(ATR cycatr, RELTIM_U cyctim_u, RELTIM_U cycphs_u) {
  return (T_CCYC_U){.exinf = (void *)0x1234,
                    .cycatr = cycatr,
                    .cychdr = (FP)recorder,
                    .cyctim_u = cyctim_u,
                    .cycphs_u = cycphs_u};
}

static ID create(ATR cycatr, RELTIM_U cyctim_u, RELTIM_U cycphs_u) {
  const T_CCYC_U pk = packet(cycatr, cyctim_u, cycphs_u);
  const ID cycid = tk_cre_cyc_u(&pk);
  TEST_ASSERT_GREATER_THAN(0, cycid);
  return cycid;
}

static void expect_calls(const UINT *ticks, UINT count, const char *where) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(count, s_call_count, where);
  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE(ticks[i], s_call_ticks[i], where);
  }
}

// The ticks at which a handler started at tick 0 is called, for a cycle and a
// phase, while ticks pass. TA_STA with a phase of 0 calls it in tk_cre_cyc_u().
static void test_cyclic_handler_is_called_at_ticks_after_its_due_times(void) {
  static const struct {
    const char *name;
    RELTIM_U cyctim_u, cycphs_u;
    UINT ticks;       // How many ticks to run.
    UINT expected[4]; // The ticks of the calls.
    UINT count;
  } rows[] = {
      // Due at 35000 (phase 25000 after the first edge), 65000, 95000.
      {"phase and cycle between ticks", 30000, 25000, 10, {4, 7, 10}, 3},
      // Due at 10000 + 20000 = 30000, 50000: exactly on a tick.
      {"phase and cycle on ticks", 20000, 20000, 6, {3, 5}, 2},
      // Due at 10001: not at tick 1 (10000), at tick 2.
      {"one us past an edge", 100000, 1, 3, {2}, 1},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    reset_calls();
    create(TA_HLNG | TA_STA | TA_PHS, rows[i].cyctim_u, rows[i].cycphs_u);
    tick(rows[i].ticks);
    expect_calls(rows[i].expected, rows[i].count, rows[i].name);
  }
}

static void
test_tk_cre_cyc_u_calls_a_started_handler_without_phase_at_once(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  reset_calls();
  create(TA_HLNG | TA_STA, 20000, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_call_count);
  tick(4);
  // Then due at 10000 + 20000 = 30000 and 50000.
  TEST_ASSERT_EQUAL_UINT(2, s_call_count);
  TEST_ASSERT_EQUAL_UINT(3, s_call_ticks[1]);
}

static void
test_cyclic_handler_with_cycle_shorter_than_tick_is_called_per_due_time(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  reset_calls();
  const ID cycid = create(TA_HLNG, 1500, 0);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(cycid)); // First due at 10000 + 1500.
  tick(1);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
  tick(1); // Due at 11500, 13000, ... 19000.
  TEST_ASSERT_EQUAL_UINT(6, s_call_count);
  tick(1); // And 20500, ... 29500.
  TEST_ASSERT_EQUAL_UINT(13, s_call_count);
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR cycatr;
  RELTIM_U cyctim_u;
  RELTIM_U cycphs_u;
  BOOL in_isr;
  BOOL null_handler;
  ER expected;
} create_refusal_t;

static const create_refusal_t s_refusals[] = {
    {"NULL packet", TRUE, TA_HLNG, 5000, 0, TRUE, FALSE, E_PAR},
    {"TA_DSNAME", FALSE, TA_HLNG | TA_DSNAME, 0, 0, TRUE, FALSE, E_RSATR},
    {"a cycle of 0", FALSE, TA_HLNG, 0, 0, TRUE, FALSE, E_PAR},
    {"a cycle below 1000 us", FALSE, TA_HLNG, MIN_CYCLE_US - 1, 0, TRUE, FALSE,
     E_PAR},
    {"a cycle above INT64_MAX", FALSE, TA_HLNG, (RELTIM_U)INT64_MAX + 1, 0,
     TRUE, FALSE, E_PAR},
    {"a phase above INT64_MAX", FALSE, TA_HLNG, 5000, (RELTIM_U)INT64_MAX + 1,
     TRUE, FALSE, E_PAR},
    {"NULL handler", FALSE, TA_HLNG, 5000, 0, TRUE, TRUE, E_PAR},
    {"ISR", FALSE, TA_HLNG, 5000, 0, TRUE, FALSE, E_CTX},
    {"full table", FALSE, TA_HLNG, 5000, 0, FALSE, FALSE, E_LIMIT},
};

static void test_tk_cre_cyc_u_refuses_in_the_order_of_tk_cre_cyc(void) {
  for (UINT i = 0; i < HOST_COUNT(s_refusals); ++i) {
    const create_refusal_t *row = &s_refusals[i];
    host_reset();
    reset_calls();
    for (UINT n = 0; n < CFN_MAX_CYCID; ++n) {
      create(TA_HLNG, 10000, 10000);
    }
    host_context_t context = {0};
    if (row->in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CCYC_U pk = packet(row->cycatr, row->cyctim_u, row->cycphs_u);
    if (row->null_handler) {
      pk.cychdr = NULL;
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL_MESSAGE(row->expected,
                              tk_cre_cyc_u(row->packet_is_null ? NULL : &pk),
                              row->name);
    if (row->in_isr) {
      host_leave(context);
    }
    host_assert_unchanged(&before, row->name);
  }
}

static void test_tk_cre_cyc_u_takes_a_cycle_of_1000_us_and_the_largest(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_GREATER_THAN(0, tk_cre_cyc_u(&(T_CCYC_U){.cycatr = TA_HLNG,
                                                       .cychdr = (FP)recorder,
                                                       .cyctim_u = 1000}));
  TEST_ASSERT_GREATER_THAN(0, tk_cre_cyc_u(&(T_CCYC_U){.cycatr = TA_HLNG,
                                                       .cychdr = (FP)recorder,
                                                       .cyctim_u = INT64_MAX,
                                                       .cycphs_u = INT64_MAX}));
}

static void test_tk_ref_cyc_u_reads_time_left_in_microseconds(void) {
  static const struct {
    const char *name;
    ATR cycatr;
    RELTIM_U cyctim_u, cycphs_u;
    RELTIM_U lfttim_u;
    UINT cycstat;
  } rows[] = {
      {"stopped, phase 2500", TA_HLNG | TA_PHS, 4000, 2500, 2500, TCYC_STP},
      {"started, phase 2500", TA_HLNG | TA_STA | TA_PHS, 4000, 2500, 2500,
       TCYC_STA},
      // Called inside tk_cre_cyc_u(), the next one is cyctim after the edge.
      {"started, no phase", TA_HLNG | TA_STA, 4000, 0, 4000, TCYC_STA},
      {"a phase of 2^50 us", TA_HLNG | TA_PHS, 4000, INT64_C(1) << 50,
       INT64_C(1) << 50, TCYC_STP},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    reset_calls();
    const ID cycid = create(rows[i].cycatr, rows[i].cyctim_u, rows[i].cycphs_u);
    T_RCYC_U ref = {.exinf = NULL, .lfttim_u = 0x5555, .cycstat = 0x77};
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_cyc_u(cycid, &ref), rows[i].name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE((void *)0x1234, ref.exinf, rows[i].name);
    TEST_ASSERT_EQUAL_UINT64_MESSAGE(rows[i].lfttim_u, ref.lfttim_u,
                                     rows[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(rows[i].cycstat, ref.cycstat, rows[i].name);
  }
}

// The ms call reads the same time in ms, rounded up, and as UINT_MAX if that
// does not fit.
static void test_tk_ref_cyc_reads_time_left_of_a_us_handler_in_ms(void) {
  static const struct {
    RELTIM_U cycphs_u;
    RELTIM lfttim;
  } rows[] = {
      {0, 0},
      {1, 1},
      {1000, 1},
      {1001, 2},
      {2500, 3},
      {4294967295ull * 1000, 4294967295u},
      {4294967295ull * 1000 + 1, 4294967295u},
      {INT64_C(1) << 50, 4294967295u},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    const ID cycid = create(TA_HLNG | TA_PHS, 4000, rows[i].cycphs_u);
    T_RCYC ref = {.exinf = NULL, .lfttim = 0x5555, .cycstat = 0x77};
    TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc(cycid, &ref));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(rows[i].lfttim, ref.lfttim, "lfttim");
  }
}

static void test_tk_ref_cyc_u_refuses_in_the_order_of_tk_ref_cyc(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID cycid = create(TA_HLNG, 4000, 0);
  T_RCYC_U ref = {.exinf = (void *)1, .lfttim_u = 2, .cycstat = 3};
  TEST_ASSERT_EQUAL(E_ID, tk_ref_cyc_u(0, NULL));
  TEST_ASSERT_EQUAL(E_ID, tk_ref_cyc_u(CFN_MAX_CYCID + 1, &ref));
  TEST_ASSERT_EQUAL(E_PAR, tk_ref_cyc_u(cycid + 1, NULL));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_cyc_u(cycid + 1, &ref));
  TEST_ASSERT_EQUAL_UINT64(2, ref.lfttim_u);
}

// Alarm handlers.

static ID create_alarm(void) {
  const ID almid = tk_cre_alm(&(T_CALM){
      .exinf = (void *)0x1234, .almatr = TA_HLNG, .almhdr = (FP)recorder});
  TEST_ASSERT_GREATER_THAN(0, almid);
  return almid;
}

static void
test_tk_sta_alm_u_calls_the_handler_at_the_tick_after_its_time(void) {
  static const struct {
    RELTIM_U almtim_u;
    UINT call_tick;
  } rows[] = {
      {1, 2},                // Due at 10001.
      {9999, 2},             // 19999.
      {10000, 2},            // 20000: on the tick.
      {10001, 3},            // 20001.
      {25000, 4},            // 35000.
      {INT64_C(1) << 40, 0}, // Not within the 5 ticks.
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    reset_calls();
    const ID almid = create_alarm();
    TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, rows[i].almtim_u));
    TEST_ASSERT_EQUAL_UINT(0, s_call_count);
    tick(5);
    if (rows[i].call_tick == 0) {
      TEST_ASSERT_EQUAL_UINT(0, s_call_count);
    } else {
      TEST_ASSERT_EQUAL_UINT(1, s_call_count);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(rows[i].call_tick, s_call_ticks[0],
                                     "the tick of the call");
    }
  }
}

static void test_tk_sta_alm_u_with_0_calls_the_handler_at_once(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  reset_calls();
  const ID almid = create_alarm();
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, 0));
  TEST_ASSERT_EQUAL_UINT(1, s_call_count);
  tick(3);
  TEST_ASSERT_EQUAL_UINT(1, s_call_count);
}

// A time that no tick count reaches never calls the handler, and the call does
// not wrap it into the past.
static void
test_tk_sta_alm_u_with_the_largest_time_never_calls_the_handler(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  reset_calls();
  const ID almid = create_alarm();
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, UINT64_MAX));
  tick(20);
  TEST_ASSERT_EQUAL_UINT(0, s_call_count);
  T_RALM_U ref;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm_u(almid, &ref));
  TEST_ASSERT_EQUAL_UINT(TALM_STA, ref.almstat);
}

static void test_tk_sta_alm_u_refuses_in_the_order_of_tk_sta_alm(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  reset_calls();
  const ID almid = create_alarm();
  TEST_ASSERT_EQUAL(E_ID, tk_sta_alm_u(0, 5000));
  TEST_ASSERT_EQUAL(E_ID, tk_sta_alm_u(CFN_MAX_ALMID + 1, 5000));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_sta_alm_u(almid + 1, 5000));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_sta_alm_u(almid + 1, 0));
}

static void test_tk_ref_alm_u_reads_time_left_in_microseconds(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID almid = create_alarm();
  T_RALM_U ref = {.exinf = NULL, .lfttim_u = 0x5555, .almstat = 0x77};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm_u(almid, &ref));
  TEST_ASSERT_EQUAL_PTR((void *)0x1234, ref.exinf);
  TEST_ASSERT_EQUAL_UINT64(0, ref.lfttim_u); // Stopped.
  TEST_ASSERT_EQUAL_UINT(TALM_STP, ref.almstat);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, 2500));
  ref = (T_RALM_U){.lfttim_u = 0x5555, .almstat = 0x77};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm_u(almid, &ref));
  TEST_ASSERT_EQUAL_UINT64(2500, ref.lfttim_u);
  TEST_ASSERT_EQUAL_UINT(TALM_STA, ref.almstat);

  tick(1); // Due at 12500, before the next edge at 20000.
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm_u(almid, &ref));
  TEST_ASSERT_EQUAL_UINT64(0, ref.lfttim_u);
}

static void
test_tk_ref_alm_reads_time_left_of_a_us_alarm_in_ms_rounded_up(void) {
  static const struct {
    RELTIM_U almtim_u;
    RELTIM lfttim;
  } rows[] = {
      {1, 1}, {1000, 1}, {1001, 2}, {2500, 3}, {INT64_C(1) << 50, UINT_MAX}};
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    const ID almid = create_alarm();
    TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, rows[i].almtim_u));
    T_RALM ref = {.lfttim = 0x5555};
    TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ref));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(rows[i].lfttim, ref.lfttim, "lfttim");
  }
}

static void test_tk_ref_alm_u_refuses_in_the_order_of_tk_ref_alm(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID almid = create_alarm();
  T_RALM_U ref = {.exinf = (void *)1, .lfttim_u = 2, .almstat = 3};
  TEST_ASSERT_EQUAL(E_ID, tk_ref_alm_u(0, NULL));
  TEST_ASSERT_EQUAL(E_ID, tk_ref_alm_u(CFN_MAX_ALMID + 1, &ref));
  TEST_ASSERT_EQUAL(E_PAR, tk_ref_alm_u(almid + 1, NULL));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_alm_u(almid + 1, &ref));
  TEST_ASSERT_EQUAL_UINT64(2, ref.lfttim_u);
}

// The specification allows these three in the task-independent portion.
static void test_tk_sta_alm_u_and_the_ref_calls_work_in_an_isr(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  reset_calls();
  const ID almid = create_alarm();
  const ID cycid = create(TA_HLNG | TA_PHS, 4000, 2500);
  const host_context_t context = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm_u(almid, 2500));
  T_RALM_U alm = {.lfttim_u = 0x5555, .almstat = 0x77};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm_u(almid, &alm));
  T_RCYC_U cyc = {.lfttim_u = 0x5555, .cycstat = 0x77};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc_u(cycid, &cyc));
  host_leave(context);
  TEST_ASSERT_EQUAL_UINT64(2500, alm.lfttim_u);
  TEST_ASSERT_EQUAL_UINT(TALM_STA, alm.almstat);
  TEST_ASSERT_EQUAL_UINT64(2500, cyc.lfttim_u);
  TEST_ASSERT_EQUAL_UINT(TCYC_STP, cyc.cycstat);
  tick(2);
  TEST_ASSERT_EQUAL_UINT(1, s_call_count); // The alarm, due at 12500.
}

void run_usec_timers_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_cyclic_handler_is_called_at_ticks_after_its_due_times);
  RUN_TEST(test_tk_cre_cyc_u_calls_a_started_handler_without_phase_at_once);
  RUN_TEST(
      test_cyclic_handler_with_cycle_shorter_than_tick_is_called_per_due_time);
  RUN_TEST(test_tk_cre_cyc_u_refuses_in_the_order_of_tk_cre_cyc);
  RUN_TEST(test_tk_cre_cyc_u_takes_a_cycle_of_1000_us_and_the_largest);
  RUN_TEST(test_tk_ref_cyc_u_reads_time_left_in_microseconds);
  RUN_TEST(test_tk_ref_cyc_reads_time_left_of_a_us_handler_in_ms);
  RUN_TEST(test_tk_ref_cyc_u_refuses_in_the_order_of_tk_ref_cyc);
  RUN_TEST(test_tk_sta_alm_u_calls_the_handler_at_the_tick_after_its_time);
  RUN_TEST(test_tk_sta_alm_u_with_0_calls_the_handler_at_once);
  RUN_TEST(test_tk_sta_alm_u_with_the_largest_time_never_calls_the_handler);
  RUN_TEST(test_tk_sta_alm_u_refuses_in_the_order_of_tk_sta_alm);
  RUN_TEST(test_tk_ref_alm_u_reads_time_left_in_microseconds);
  RUN_TEST(test_tk_ref_alm_reads_time_left_of_a_us_alarm_in_ms_rounded_up);
  RUN_TEST(test_tk_ref_alm_u_refuses_in_the_order_of_tk_ref_alm);
  RUN_TEST(test_tk_sta_alm_u_and_the_ref_calls_work_in_an_isr);
}
