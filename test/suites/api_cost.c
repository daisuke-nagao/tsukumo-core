/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// How many instructions one call of a kernel API takes, so that a change of the
// kernel can be compared with the kernel before it. Each row calls one API
// COST_RUNS times under the same conditions and prints
//
//   api-cost: <label>: avg <n> max <n> di-max <n>
//
// The average is rounded down. di-max is the longest single section of the call
// from DI() to EI(), or "-" without TSUKUMO_TEST_MEASURE_DI. The probe adds
// instructions, so take avg and max from a build without it.
//
// Each row also holds its largest count to BUDGET_INSTRUCTIONS and checks what
// the call returned, so that a row cannot measure another path than the one it
// names.
//
// To add a row:
// - prepare and finish are not measured and may call an API that waits.
// - measure_rows() waits for a tick edge after prepare, just before call. A row
//   does not do it itself.
// - call may switch to a child of a higher priority and come back. The counts
//   are then those of the whole round trip.
// - Rows that measure one function under several conditions tell them apart by
//   param, which prepare, call and finish read from s_param.
// - A case can test_spawn() at most 32 children, ended ones included
//   (LEDGER_SIZE in runner.c), and a row runs 16 times. So prepare may spawn
//   one child only when its case has no other row that does. Otherwise spawn
//   the children at the start of the case, and let prepare and finish change
//   only their state.
// - The rows of each feature have a table and a case of their own.
// - When the time runs out, extend the limit of TEST_SUITE_MAIN and, as for
//   mbf-cost, the TIMEOUT of the test.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "cost.h"
#ifdef TEST_MEASURE_DI
#include "di_probe.h"
#endif
#include "runner.h"

enum {
  COST_RUNS = 16,
  NS_PER_TICK = 10000000,
};

typedef struct {
  const char *label;     // Lower-case letters, digits and hyphens.
  void (*prepare)(void); // May be NULL.
  void (*call)(void);    // Calls the API once and keeps what it returned.
  void (*finish)(void);  // Checks that. May be NULL.
  UINT param;            // The condition, 0 when there is only one.
} cost_row_t;

static UINT s_param;      // param of the row that runs.
static ER s_ercd;         // What the call returned.
static SYSTIM s_time;     // The time it wrote, in ms.
static SYSTIM_U s_time_u; // The time it wrote, in us.
static UW s_ofs;          // The offset it wrote, in ns.

static void measure_rows(const cost_row_t *rows, UINT count) {
  for (UINT r = 0; r < count; ++r) {
    const cost_row_t *row = &rows[r];
    UW total = 0;
    UW most = 0;
#ifdef TEST_MEASURE_DI
    UW di = 0;
#endif
    for (UINT n = 0; n < COST_RUNS; ++n) {
      s_param = row->param;
      if (row->prepare) {
        row->prepare();
      }
      // On a tick edge, so that no timer interrupt falls into the call.
      TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
#ifdef TEST_MEASURE_DI
      test_di_longest = 0;
#endif
      UW before = test_instret();
      row->call();
      UW used = test_instret() - before;
#ifdef TEST_MEASURE_DI
      if (test_di_longest > di) {
        di = test_di_longest;
      }
      TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(used, test_di_longest, row->label);
#endif
      if (row->finish) {
        row->finish();
      }
      total += used;
      if (used > most) {
        most = used;
      }
    }
    UnityPrint("api-cost: ");
    UnityPrint(row->label);
    UnityPrint(": avg ");
    UnityPrintNumberUnsigned(total / COST_RUNS);
    UnityPrint(" max ");
    UnityPrintNumberUnsigned(most);
    UnityPrint(" di-max ");
#ifdef TEST_MEASURE_DI
    UnityPrintNumberUnsigned(di);
#else
    UnityPrint("-");
#endif
    UNITY_PRINT_EOL();
    TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, most, row->label);
    TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(BUDGET_INSTRUCTIONS, most,
                                           row->label);
  }
}

#define MEASURE(rows) measure_rows((rows), sizeof(rows) / sizeof((rows)[0]))

// What the measurement itself adds to every other row.

static void call_nothing(void) {}

static const cost_row_t s_baseline_rows[] = {
    {"nothing", NULL, call_nothing, NULL, 0},
};

static void nothing_costs_a_few_instructions(void) { MEASURE(s_baseline_rows); }

// The probe itself: it must count a section, and nothing outside one.

#ifdef TEST_MEASURE_DI
static volatile UW s_sum;

static void add_1000_times(void) {
  for (UINT i = 0; i < 1000; ++i) {
    s_sum = s_sum + 1;
  }
}
static void call_add_with_interrupts_off(void) {
  UINT intsts;
  DI(intsts);
  add_1000_times();
  EI(intsts);
}
static void finish_section_seen(void) {
  TEST_ASSERT_GREATER_OR_EQUAL_UINT(1000, test_di_longest);
}
static void finish_no_section(void) {
  TEST_ASSERT_EQUAL_UINT(0, test_di_longest);
}

static const cost_row_t s_probe_rows[] = {
    {"probe-di-on", NULL, call_add_with_interrupts_off, finish_section_seen, 0},
    {"probe-di-off", NULL, add_1000_times, finish_no_section, 0},
};

static void di_probe_counts_only_while_interrupts_are_off(void) {
  MEASURE(s_probe_rows);
}
#endif

// The clock and the micro waits.

static UD s_last_ms;
static SYSTIM_U s_last_us;

// Values that finish tells from a result when the API writes nothing.
static void prepare_clock(void) {
  s_ercd = E_SYS;
  s_ofs = 0xaaaaaaaa;
}

// The tick that measure_rows() waits for makes each time later than the last.
static void finish_ms(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  const UD now = ((UD)(UW)s_time.hi << 32) | s_time.lo;
  TEST_ASSERT_TRUE(now > s_last_ms);
  s_last_ms = now;
}

static void finish_us(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  TEST_ASSERT_TRUE(s_time_u > s_last_us);
  s_last_us = s_time_u;
}

static void finish_ms_with_ofs(void) {
  finish_ms();
  TEST_ASSERT_LESS_THAN_UINT(NS_PER_TICK, s_ofs);
}

static void finish_us_with_ofs(void) {
  finish_us();
  TEST_ASSERT_LESS_THAN_UINT(NS_PER_TICK, s_ofs);
}

static void call_tk_get_otm(void) { s_ercd = tk_get_otm(&s_time); }
static void call_tk_get_otm_u(void) { s_ercd = tk_get_otm_u(&s_time_u, NULL); }
static void call_tk_get_otm_u_ofs(void) {
  s_ercd = tk_get_otm_u(&s_time_u, &s_ofs);
}
static void call_td_get_otm(void) { s_ercd = td_get_otm(&s_time, NULL); }
static void call_td_get_otm_ofs(void) { s_ercd = td_get_otm(&s_time, &s_ofs); }
static void call_td_get_otm_u(void) { s_ercd = td_get_otm_u(&s_time_u, NULL); }
static void call_td_get_otm_u_ofs(void) {
  s_ercd = td_get_otm_u(&s_time_u, &s_ofs);
}
static void call_wait_usec_0(void) { WaitUsec(0); }
static void call_wait_usec_1(void) { WaitUsec(1); }
static void call_wait_nsec_0(void) { WaitNsec(0); }
static void call_wait_nsec_100(void) { WaitNsec(100); }

static const cost_row_t s_clock_rows[] = {
    {"tk-get-otm", prepare_clock, call_tk_get_otm, finish_ms, 0},
    {"tk-get-otm-u", prepare_clock, call_tk_get_otm_u, finish_us, 0},
    {"tk-get-otm-u-ofs", prepare_clock, call_tk_get_otm_u_ofs,
     finish_us_with_ofs, 0},
    {"td-get-otm", prepare_clock, call_td_get_otm, finish_ms, 0},
    {"td-get-otm-ofs", prepare_clock, call_td_get_otm_ofs, finish_ms_with_ofs,
     0},
    {"td-get-otm-u", prepare_clock, call_td_get_otm_u, finish_us, 0},
    {"td-get-otm-u-ofs", prepare_clock, call_td_get_otm_u_ofs,
     finish_us_with_ofs, 0},
    // A wait of 0 does not read the timer, so these two are the conversion.
    {"wait-usec-0", NULL, call_wait_usec_0, NULL, 0},
    {"wait-nsec-0", NULL, call_wait_nsec_0, NULL, 0},
    {"wait-usec-1", NULL, call_wait_usec_1, NULL, 0},
    {"wait-nsec-100", NULL, call_wait_nsec_100, NULL, 0},
};

static void clock_calls_and_micro_waits_stay_within_budget(void) {
  MEASURE(s_clock_rows);
}

static const test_case_t s_cases[] = {
    CASE(nothing_costs_a_few_instructions),
#ifdef TEST_MEASURE_DI
    CASE(di_probe_counts_only_while_interrupts_are_off),
#endif
    CASE(clock_calls_and_micro_waits_stay_within_budget),
};

TEST_SUITE_MAIN("api-cost", s_cases, 20000)
