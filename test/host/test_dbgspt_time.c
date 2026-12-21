/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The debugger's clock calls: td_get_utc(), td_get_tim() and td_get_otm() read
// the clocks of tk_get_utc(), tk_get_tim() and tk_get_otm(), and the three _u
// calls read them in microseconds, each with the ns since the last tick edge.
// Unlike the tk_ calls they work from an ISR and before the first task.
//
// After boot the machine time is 0 and the next tick edge is HOST_TICK, which
// is 100000 counts of 100 ns. A tick adds 10 ms.

#include <stdint.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { TICK_MS = 10, NS_PER_COUNT = 100 };

// 1985-01-01 00:00:00 in ms since 1970-01-01.
#define TRON_EPOCH_MS ((INT64_C(473385600000)))

#define OFS_SENTINEL 0xaaaaaaaau
static const SYSTIM s_sentinel = {.hi = 0x55555555, .lo = 0xaaaaaaaau};
static const SYSTIM_U s_sentinel_u = INT64_C(0x5555555555555555);

typedef enum { UTC, TIM, OTM } clock_t_;

// One clock call of each of the six, and its twin in the tk_ calls.
typedef struct {
  const char *name;
  clock_t_ clock;
  BOOL in_us;
  ER (*td_ms)(SYSTIM *, UW *);
  ER (*td_us)(SYSTIM_U *, UW *);
} call_t;

static const call_t calls[] = {
    {"td_get_utc", UTC, FALSE, td_get_utc, NULL},
    {"td_get_tim", TIM, FALSE, td_get_tim, NULL},
    {"td_get_otm", OTM, FALSE, td_get_otm, NULL},
    {"td_get_utc_u", UTC, TRUE, NULL, td_get_utc_u},
    {"td_get_tim_u", TIM, TRUE, NULL, td_get_tim_u},
    {"td_get_otm_u", OTM, TRUE, NULL, td_get_otm_u},
};

static void run_a_task(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static D ms_of(SYSTIM tim) { return (D)tim.hi * INT64_C(0x100000000) + tim.lo; }

// What a clock reads after `ticks` ticks, in ms: the UTC clock and the
// operating time start at 0, and the TRON time is 1985 behind the UTC clock.
static D expected_ms(clock_t_ clock, UD ticks) {
  const D ms = (D)ticks * TICK_MS;
  return clock == TIM ? ms - TRON_EPOCH_MS : ms;
}

// The call gives the time and the offset together. `ofs_ns` is the machine
// time since the last tick edge.
static void check(UNITY_LINE_TYPE line, const call_t *call, UD ticks,
                  UW ofs_ns) {
  UW ofs = OFS_SENTINEL;
  D got;
  host_log_count = 0;
  if (call->in_us) {
    SYSTIM_U tim_u = s_sentinel_u;
    UNITY_TEST_ASSERT_EQUAL_INT(E_OK, call->td_us(&tim_u, &ofs), line,
                                call->name);
    got = tim_u;
    UNITY_TEST_ASSERT_EQUAL_HEX64(expected_ms(call->clock, ticks) * 1000, got,
                                  line, call->name);
  } else {
    SYSTIM tim = s_sentinel;
    UNITY_TEST_ASSERT_EQUAL_INT(E_OK, call->td_ms(&tim, &ofs), line,
                                call->name);
    got = ms_of(tim);
    UNITY_TEST_ASSERT_EQUAL_HEX64(expected_ms(call->clock, ticks), got, line,
                                  call->name);
  }
  UNITY_TEST_ASSERT_EQUAL_UINT32(ofs_ns, ofs, line, call->name);
}
#define EXPECT(call, ticks, ofs_ns) check(__LINE__, (call), (ticks), (ofs_ns))

// Each call reads its clock as the tk_ call does, and the ns since the last
// tick edge: from boot, between the edges, and when an edge has passed and its
// timer interrupt has not run (the tick counts).
static void
test_each_call_reads_its_clock_and_the_ns_since_the_tick_edge(void) {
  static const struct {
    UD mtime;
    UD ticks;
    UW ofs;
  } rows[] = {
      {0, 0, 0},
      {1, 0, NS_PER_COUNT},
      {HOST_TICK - 1, 0, (HOST_TICK - 1) * NS_PER_COUNT},
      {HOST_TICK, 1, 0},
      {HOST_TICK + 500, 1, 500 * NS_PER_COUNT},
      {7 * HOST_TICK + 3, 7, 3 * NS_PER_COUNT},
  };
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
      host_reset();
      run_a_task();
      host_mtime = rows[i].mtime;
      EXPECT(&calls[c], rows[i].ticks, rows[i].ofs);
    }
  }
}

// The three clocks are not one: a time set with tk_set_utc() moves the UTC and
// the TRON times and leaves the operating time.
static void
test_a_time_set_moves_the_utc_and_tron_clocks_not_the_operating_time(void) {
  host_reset();
  run_a_task();
  const SYSTIM set = {.hi = 0x12, .lo = 0x3456789au};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc(&set));
  host_tick(3);
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    const call_t *call = &calls[c];
    UW ofs = 0;
    D got;
    D want = ms_of(set) + 3 * TICK_MS;
    if (call->in_us) {
      SYSTIM_U tim_u = 0;
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, call->td_us(&tim_u, &ofs),
                                    call->name);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tim_u % 1000, call->name);
      got = tim_u / 1000;
    } else {
      SYSTIM tim = {0, 0};
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, call->td_ms(&tim, &ofs), call->name);
      got = ms_of(tim);
    }
    if (call->clock == TIM) {
      want -= TRON_EPOCH_MS;
    } else if (call->clock == OTM) {
      want = 3 * TICK_MS;
    }
    TEST_ASSERT_EQUAL_HEX64_MESSAGE(want, got, call->name);
  }
}

// A debugger reads the clock from a task, from an ISR, with interrupts
// disabled and before any task runs: the same time, and the interrupt state
// and the context as it found them.
static void test_a_clock_is_read_in_every_context(void) {
  typedef struct {
    const char *name;
    BOOL task;
    BOOL in_isr;
    BOOL off;
  } where_t;
  static const where_t wheres[] = {
      {"a task", TRUE, FALSE, FALSE},
      {"a task, interrupts off", TRUE, FALSE, TRUE},
      {"an ISR", TRUE, TRUE, FALSE},
      {"an ISR, interrupts off", TRUE, TRUE, TRUE},
      {"before the first task", FALSE, FALSE, FALSE},
      {"before the first task, interrupts off", FALSE, FALSE, TRUE},
  };
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    for (UINT w = 0; w < HOST_COUNT(wheres); ++w) {
      host_reset();
      if (wheres[w].task) {
        run_a_task();
      }
      host_mtime = 2 * HOST_TICK + 40;
      const host_context_t entered =
          host_enter(wheres[w].in_isr, wheres[w].off);
      check(__LINE__, &calls[c], 2, 40 * NS_PER_COUNT);
      const BOOL enabled = host_interrupts_enabled();
      const BOOL in_isr = tkmc_in_isr();
      host_leave(entered);
      TEST_ASSERT_EQUAL_MESSAGE(!wheres[w].off, enabled, wheres[w].name);
      TEST_ASSERT_EQUAL_MESSAGE(wheres[w].in_isr, in_isr, wheres[w].name);
    }
  }
}

// A NULL tim is E_PAR and writes nothing; a NULL ofs is left out and the time
// is still written.
static void test_a_null_time_is_refused_and_a_null_offset_is_left_out(void) {
  host_reset();
  run_a_task();
  host_tick(2);
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    const call_t *call = &calls[c];
    UW ofs = OFS_SENTINEL;
    SYSTIM tim = s_sentinel;
    SYSTIM_U tim_u = s_sentinel_u;
    if (call->in_us) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, call->td_us(NULL, &ofs), call->name);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, call->td_us(&tim_u, NULL),
                                    call->name);
      TEST_ASSERT_EQUAL_HEX64_MESSAGE(expected_ms(call->clock, 2) * 1000, tim_u,
                                      call->name);
    } else {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, call->td_ms(NULL, &ofs), call->name);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, call->td_ms(&tim, NULL), call->name);
      TEST_ASSERT_EQUAL_HEX64_MESSAGE(expected_ms(call->clock, 2), ms_of(tim),
                                      call->name);
    }
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(OFS_SENTINEL, ofs, call->name);
  }
}

// A read does not use up a tick whose timer interrupt has not run: the
// interrupt still counts it, once, and sets the compare value for the next
// edge, which it would not if the read had done it.
static void test_a_read_leaves_a_pending_tick_to_the_timer_interrupt(void) {
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    host_reset();
    run_a_task();
    host_mtime = HOST_TICK + 250;
    EXPECT(&calls[c], 1, 250 * NS_PER_COUNT);
    EXPECT(&calls[c], 1, 250 * NS_PER_COUNT);
    host_log_count = 0;
    tkmc_timer_handler();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, host_write_count(HOST_MTIMECMP_LOW),
                                   calls[c].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(
        2 * HOST_TICK, host_last_write(HOST_MTIMECMP_LOW), calls[c].name);
    EXPECT(&calls[c], 1, 250 * NS_PER_COUNT);
    host_check_kernel_state();
  }
}

// A time set in microseconds has a part of a millisecond that the ms time does
// not hold: ofs gives it with the time since the tick edge, so that tim plus
// ofs is the time of the us call. The operating time has no such part.
static void test_ofs_of_the_ms_calls_holds_the_part_of_a_ms_set_in_us(void) {
  host_reset();
  run_a_task();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_C(1000500)));
  host_mtime = 40;
  const UW edge_ns = 40 * NS_PER_COUNT;
  host_log_count = 0;

  SYSTIM tim;
  UW ofs = OFS_SENTINEL;
  TEST_ASSERT_EQUAL_INT(E_OK, td_get_utc(&tim, &ofs));
  TEST_ASSERT_EQUAL_HEX64(1000, ms_of(tim));
  TEST_ASSERT_EQUAL_UINT32(500000 + edge_ns, ofs);
  TEST_ASSERT_EQUAL_INT(E_OK, td_get_tim(&tim, &ofs));
  TEST_ASSERT_EQUAL_HEX64(1000 - TRON_EPOCH_MS, ms_of(tim));
  TEST_ASSERT_EQUAL_UINT32(500000 + edge_ns, ofs);
  TEST_ASSERT_EQUAL_INT(E_OK, td_get_otm(&tim, &ofs));
  TEST_ASSERT_EQUAL_HEX64(0, ms_of(tim));
  TEST_ASSERT_EQUAL_UINT32(edge_ns, ofs);

  SYSTIM_U tim_u;
  TEST_ASSERT_EQUAL_INT(E_OK, td_get_utc_u(&tim_u, &ofs));
  TEST_ASSERT_EQUAL_HEX64(1000500, tim_u);
  TEST_ASSERT_EQUAL_UINT32(edge_ns, ofs);
}

// What a call reads, as the time in whole units (ms for the ms calls, us for
// the _u calls) of the UTC scale plus the whole units of ofs, and the rest of
// ofs below one unit. A later reading must not be less than an earlier one.
typedef struct {
  UD units;
  UD rest;
} reading_t;

static reading_t read_combined(const call_t *call) {
  UW ofs = 0;
  host_log_count = 0;
  if (call->in_us) {
    SYSTIM_U tim_u = 0;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, call->td_us(&tim_u, &ofs), call->name);
    const UD utc = (UD)tim_u + (call->clock == TIM ? TRON_EPOCH_MS * 1000 : 0);
    return (reading_t){utc + ofs / 1000, ofs % 1000};
  }
  SYSTIM tim = {0, 0};
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, call->td_ms(&tim, &ofs), call->name);
  const UD utc = (UD)ms_of(tim) + (call->clock == TIM ? TRON_EPOCH_MS : 0);
  return (reading_t){utc + ofs / 1000000, ofs % 1000000};
}

// A clock stops at its largest time, 2^63 - 1 ms or us, and ofs is a live phase
// of the tick: the time plus ofs must stop with the time, not go back to the
// time alone when the clock reaches its end. The tk_ and td_ calls read one
// clock, so the time they return is the same, and only ofs differs.
static void
test_time_plus_ofs_never_goes_back_while_a_clock_reaches_its_end(void) {
  static const UD gaps[] = {25, 10, 5, 0};
  static const UD phases[] = {0, HOST_TICK / 2, HOST_TICK - 1};
  for (UINT c = 0; c < HOST_COUNT(calls); ++c) {
    const call_t *call = &calls[c];
    if (call->clock == OTM) {
      continue;
    }
    for (UINT g = 0; g < HOST_COUNT(gaps); ++g) {
      host_reset();
      run_a_task();
      if (call->in_us) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc_u(INT64_MAX - gaps[g] * 1000));
      } else {
        const SYSTIM set = {.hi = 0x7fffffff, .lo = 0xffffffffu - gaps[g]};
        TEST_ASSERT_EQUAL_INT(E_OK, tk_set_utc(&set));
      }
      reading_t last = {0, 0};
      for (UINT k = 0; k < 6; ++k) {
        host_mtime = (UD)k * HOST_TICK;
        host_log_count = 0;
        tkmc_timer_handler();
        for (UINT p = 0; p < HOST_COUNT(phases); ++p) {
          host_mtime = (UD)k * HOST_TICK + phases[p];
          const reading_t now = read_combined(call);
          TEST_ASSERT_TRUE_MESSAGE(
              now.units > last.units ||
                  (now.units == last.units && now.rest >= last.rest),
              call->name);
          last = now;
        }
      }
    }
  }
}

void run_dbgspt_time_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_each_call_reads_its_clock_and_the_ns_since_the_tick_edge);
  RUN_TEST(
      test_a_time_set_moves_the_utc_and_tron_clocks_not_the_operating_time);
  RUN_TEST(test_a_clock_is_read_in_every_context);
  RUN_TEST(test_a_null_time_is_refused_and_a_null_offset_is_left_out);
  RUN_TEST(test_a_read_leaves_a_pending_tick_to_the_timer_interrupt);
  RUN_TEST(test_ofs_of_the_ms_calls_holds_the_part_of_a_ms_set_in_us);
  RUN_TEST(test_time_plus_ofs_never_goes_back_while_a_clock_reaches_its_end);
}
