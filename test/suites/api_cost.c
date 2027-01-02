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

// The variable-size memory pool.

// The most pairs of blocks that a case of the pool takes. The first block of a
// pair is given back and the second stays out, so the free areas do not join.
enum { POOL_PAIRS = 64 };
static ID s_pool;
static void *s_first[POOL_PAIRS]; // The first block of each pair
static void *s_blk;               // What the measured call returned

// With each method: `param` free areas of 48 bytes or more, each followed by a
// block that is out, and a large free area at the end.
static _Alignas(16) UB s_pool_call_buffer[16384];
static void *s_kept[POOL_PAIRS];
static T_RMPL s_rmpl;
static void prepare_pool_call(void) {
  s_ercd = E_SYS;
  s_pool = tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF | TA_TFIFO,
                                .mplsz = sizeof(s_pool_call_buffer),
                                .bufptr = s_pool_call_buffer});
  TEST_ASSERT_GREATER_THAN(0, s_pool);
  for (UINT i = 0; i < s_param; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(s_pool, 40, &s_first[i], TMO_POL));
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(s_pool, 8, &s_kept[i], TMO_POL));
  }
  for (UINT i = 0; i < s_param; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(s_pool, s_first[i]));
  }
}
static void call_pool_get_small(void) {
  s_ercd = tk_get_mpl(s_pool, 24, &s_blk, TMO_POL);
}
static void call_pool_get_large(void) {
  s_ercd = tk_get_mpl(s_pool, 1000, &s_blk, TMO_POL);
}
static void call_pool_release(void) {
  s_ercd = tk_rel_mpl(s_pool, s_kept[s_param / 2]);
}
// The longest way of a walk from the start of the pool to the block
static void call_pool_release_last(void) {
  s_ercd = tk_rel_mpl(s_pool, s_kept[s_param - 1]);
}
static void call_pool_refer(void) { s_ercd = tk_ref_mpl(s_pool, &s_rmpl); }
static void finish_pool_call(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(s_pool));
}
static const cost_row_t s_pool_call_rows[] = {
    {"pool-get-small-4", prepare_pool_call, call_pool_get_small,
     finish_pool_call, 4},
    {"pool-get-small-64", prepare_pool_call, call_pool_get_small,
     finish_pool_call, 64},
    {"pool-get-large-4", prepare_pool_call, call_pool_get_large,
     finish_pool_call, 4},
    {"pool-get-large-64", prepare_pool_call, call_pool_get_large,
     finish_pool_call, 64},
    {"pool-rel-4", prepare_pool_call, call_pool_release, finish_pool_call, 4},
    {"pool-rel-64", prepare_pool_call, call_pool_release, finish_pool_call, 64},
    {"pool-rel-last-4", prepare_pool_call, call_pool_release_last,
     finish_pool_call, 4},
    {"pool-rel-last-64", prepare_pool_call, call_pool_release_last,
     finish_pool_call, 64},
    {"pool-ref-4", prepare_pool_call, call_pool_refer, finish_pool_call, 4},
    {"pool-ref-64", prepare_pool_call, call_pool_refer, finish_pool_call, 64},
};
static void pool_calls_of_every_method_stay_within_budget(void) {
  MEASURE(s_pool_call_rows);
}

// The same pool calls with the places that best fit gives to the blocks.
#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT

// A pool of 128 areas: 64 pairs of 64 bytes. The pair whose number is param has
// a first area of 32 bytes, the exact size for a block of 24; the others have
// one of 48. A param of 64 names no pair.
enum { NO_PAIR = POOL_PAIRS, POOL_WAITER_PRIORITY = TEST_CASE_PRIORITY + 1 };

static _Alignas(16) UB s_pool_buffer[4096];
static void *s_waiter_blk; // What the waiting child got
static ER s_waiter_ercd;

static void fill_pool(void) {
  s_ercd = E_SYS;
  s_blk = NULL;
  s_pool = tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF | TA_TFIFO,
                                .mplsz = sizeof(s_pool_buffer),
                                .bufptr = s_pool_buffer});
  TEST_ASSERT_GREATER_THAN(0, s_pool);
  for (UINT i = 0; i < POOL_PAIRS; ++i) {
    void *second;
    TEST_ASSERT_EQUAL(
        E_OK, tk_get_mpl(s_pool, i == s_param ? 24 : 40, &s_first[i], TMO_POL));
    TEST_ASSERT_EQUAL(
        E_OK, tk_get_mpl(s_pool, i == s_param ? 24 : 8, &second, TMO_POL));
  }
}
static void prepare_pool_with_free_areas(void) {
  fill_pool();
  for (UINT i = 0; i < POOL_PAIRS; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(s_pool, s_first[i]));
  }
}

static void call_get_24(void) {
  s_ercd = tk_get_mpl(s_pool, 24, &s_blk, TMO_POL);
}
static void call_get_48(void) {
  s_ercd = tk_get_mpl(s_pool, 48, &s_blk, TMO_POL);
}
static void call_release_first(void) {
  s_ercd = tk_rel_mpl(s_pool, s_first[0]);
}

static void finish_block(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  TEST_ASSERT_EQUAL_PTR(s_first[s_param == NO_PAIR ? 0 : s_param], s_blk);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(s_pool));
}
static void finish_no_block(void) {
  TEST_ASSERT_EQUAL(E_TMOUT, s_ercd);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(s_pool));
}

static const cost_row_t s_pool_rows[] = {
    {"mpl-exact-first", prepare_pool_with_free_areas, call_get_24, finish_block,
     0},
    {"mpl-exact-middle", prepare_pool_with_free_areas, call_get_24,
     finish_block, 32},
    {"mpl-exact-last", prepare_pool_with_free_areas, call_get_24, finish_block,
     63},
    {"mpl-no-exact", prepare_pool_with_free_areas, call_get_24, finish_block,
     NO_PAIR},
    {"mpl-full", prepare_pool_with_free_areas, call_get_48, finish_no_block,
     NO_PAIR},
};
static void variable_pool_with_many_areas_stays_within_budget(void) {
  MEASURE(s_pool_rows);
}

static void wait_for_a_block(void *arg) {
  (void)arg;
  s_waiter_ercd = tk_get_mpl(s_pool, 24, &s_waiter_blk, TMO_FEVR);
  test_checkpoint();
}
static void prepare_full_pool_with_waiter(void) {
  fill_pool();
  s_waiter_ercd = E_SYS;
  s_waiter_blk = NULL;
  const ID waiter = test_spawn(wait_for_a_block, POOL_WAITER_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(waiter) == TTS_WAI, 1000));
}
static void finish_served_waiter(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  test_join();
  TEST_ASSERT_EQUAL(E_OK, s_waiter_ercd);
  TEST_ASSERT_EQUAL_PTR(s_first[0], s_waiter_blk);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(s_pool));
}
static const cost_row_t s_pool_waiter_rows[] = {
    {"mpl-serve-first", prepare_full_pool_with_waiter, call_release_first,
     finish_served_waiter, 0},
};
static void releasing_a_block_serves_a_waiter_within_budget(void) {
  MEASURE(s_pool_waiter_rows);
  test_join_expect(COST_RUNS);
}
#endif

// The devices.

// One start of a request and one wait for it, on drivers with the four
// combinations of TDA_DEV_D and TDA_TMO_U. param is the index of the condition.
static TMO_U s_driver_limit; // The limit that the driver function got

static ER exec_ms(T_DEVREQ *req, TMO tmout, void *exinf) {
  (void)req;
  (void)exinf;
  s_driver_limit = tmout;
  return E_OK;
}
static ER exec_us(T_DEVREQ *req, TMO_U tmout_u, void *exinf) {
  (void)req;
  (void)exinf;
  s_driver_limit = tmout_u;
  return E_OK;
}
static ER exec_ms_d(T_DEVREQ_D *req, TMO tmout, void *exinf) {
  (void)req;
  (void)exinf;
  s_driver_limit = tmout;
  return E_OK;
}
static ER exec_us_d(T_DEVREQ_D *req, TMO_U tmout_u, void *exinf) {
  (void)req;
  (void)exinf;
  s_driver_limit = tmout_u;
  return E_OK;
}
static INT wait_ms(T_DEVREQ *req, INT nreq, TMO tmout, void *exinf) {
  (void)nreq;
  (void)exinf;
  s_driver_limit = tmout;
  req->asize = 1;
  req->error = E_OK;
  return 0;
}
static INT wait_us(T_DEVREQ *req, INT nreq, TMO_U tmout_u, void *exinf) {
  (void)nreq;
  (void)exinf;
  s_driver_limit = tmout_u;
  req->asize = 1;
  req->error = E_OK;
  return 0;
}
static INT wait_ms_d(T_DEVREQ_D *req, INT nreq, TMO tmout, void *exinf) {
  (void)nreq;
  (void)exinf;
  s_driver_limit = tmout;
  req->asize = 1;
  req->error = E_OK;
  return 0;
}
static INT wait_us_d(T_DEVREQ_D *req, INT nreq, TMO_U tmout_u, void *exinf) {
  (void)nreq;
  (void)exinf;
  s_driver_limit = tmout_u;
  req->asize = 1;
  req->error = E_OK;
  return 0;
}

typedef struct {
  ATR drvatr;
  FP execfn;
  FP waitfn;
  TMO_U limit;    // What the call gets
  TMO_U expected; // What the driver must get
} device_condition_t;

enum { DEV_US, DEV_US_D, DEV_US_FEVR, DEV_MS, DEV_MS_D };
static const device_condition_t s_device_conditions[] = {
    [DEV_US] = {TDA_TMO_U, (FP)exec_us, (FP)wait_us, 1500000, 1500000},
    [DEV_US_D] = {TDA_DEV_D | TDA_TMO_U, (FP)exec_us_d, (FP)wait_us_d, 1500000,
                  1500000},
    [DEV_US_FEVR] = {TDA_TMO_U, (FP)exec_us, (FP)wait_us, TMO_FEVR, TMO_FEVR},
    [DEV_MS] = {0, (FP)exec_ms, (FP)wait_ms, 1500000, 1500},
    [DEV_MS_D] = {TDA_DEV_D, (FP)exec_ms_d, (FP)wait_ms_d, 1500000, 1500},
};

static ID s_dd;
static ID s_req;  // The request that tk_rea_dev_du() started
static ID s_done; // What tk_wai_dev_u() returned
static UB s_device_buffer[4];
static SZ s_asize;
static ER s_ioer;

static void prepare_device(void) {
  const device_condition_t *c = &s_device_conditions[s_param];
  T_DDEV ddev = {.drvatr = c->drvatr,
                 .blksz = 1,
                 .execfn = c->execfn,
                 .waitfn = c->waitfn};
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"cost", &ddev, NULL));
  s_dd = tk_opn_dev((UB *)"cost", TD_READ);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  s_req = E_SYS;
  s_done = E_SYS;
  s_driver_limit = 0x5a5a;
}
static void call_start_read(void) {
  s_req = tk_rea_dev_du(s_dd, 0, s_device_buffer, 1,
                        s_device_conditions[s_param].limit);
}
static void call_wait_read(void) {
  s_done = tk_wai_dev_u(s_dd, s_req, &s_asize, &s_ioer,
                        s_device_conditions[s_param].limit);
}
static void prepare_device_request(void) {
  prepare_device();
  call_start_read();
  TEST_ASSERT_GREATER_THAN(0, s_req);
  s_driver_limit = 0x5a5a;
}

static void close_device(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"cost", NULL, NULL));
}
static void finish_start_read(void) {
  TEST_ASSERT_GREATER_THAN(0, s_req);
  TEST_ASSERT_TRUE(s_driver_limit == s_device_conditions[s_param].expected);
  TEST_ASSERT_EQUAL(s_req,
                    tk_wai_dev_u(s_dd, s_req, &s_asize, &s_ioer, TMO_FEVR));
  close_device();
}
static void finish_wait_read(void) {
  TEST_ASSERT_EQUAL(s_req, s_done);
  TEST_ASSERT_TRUE(s_driver_limit == s_device_conditions[s_param].expected);
  close_device();
}

static const cost_row_t s_device_timeout_rows[] = {
    {"dev-rea-us", prepare_device, call_start_read, finish_start_read, DEV_US},
    {"dev-rea-us-d", prepare_device, call_start_read, finish_start_read,
     DEV_US_D},
    {"dev-rea-us-fevr", prepare_device, call_start_read, finish_start_read,
     DEV_US_FEVR},
    {"dev-rea-ms", prepare_device, call_start_read, finish_start_read, DEV_MS},
    {"dev-rea-ms-d", prepare_device, call_start_read, finish_start_read,
     DEV_MS_D},
    {"dev-wai-us", prepare_device_request, call_wait_read, finish_wait_read,
     DEV_US},
    {"dev-wai-us-d", prepare_device_request, call_wait_read, finish_wait_read,
     DEV_US_D},
    {"dev-wai-us-fevr", prepare_device_request, call_wait_read,
     finish_wait_read, DEV_US_FEVR},
    {"dev-wai-ms", prepare_device_request, call_wait_read, finish_wait_read,
     DEV_MS},
    {"dev-wai-ms-d", prepare_device_request, call_wait_read, finish_wait_read,
     DEV_MS_D},
};
static void device_calls_convert_the_limit_within_budget(void) {
  MEASURE(s_device_timeout_rows);
}

// The mutexes.

// One tk_loc_mtx() or tk_unl_mtx() while the task holds other mutexes. param is
// the index of the condition.
enum {
  MUTEX_CEILING = TEST_CASE_PRIORITY - 1,
  MUTEX_WAITER_PRIORITY = TEST_CASE_PRIORITY + 1,
  MOST_OTHERS = 3
};

typedef struct {
  ATR target;   // The mutex that is measured
  BOOL unlocks; // The call unlocks the target, or else locks it
  BOOL waited;  // A child waits for the target
  UINT others;  // How many other mutexes the task holds
  ATR other[MOST_OTHERS];
} mutex_condition_t;

enum {
  LOCK_0,
  UNLOCK_0,
  LOCK_3,
  UNLOCK_3,
  HANDOVER_3,
  LOCK_MIXED,
  LOCK_INHERIT,
  UNLOCK_INHERIT,
  HANDOVER_INHERIT,
  LOCK_CEILING,
  UNLOCK_CEILING
};

static const mutex_condition_t s_mutex_conditions[] = {
    [LOCK_0] = {.target = TA_TFIFO},
    [UNLOCK_0] = {.target = TA_TFIFO, .unlocks = TRUE},
    [LOCK_3] = {.target = TA_TFIFO, .others = 3},
    [UNLOCK_3] = {.target = TA_TFIFO, .unlocks = TRUE, .others = 3},
    [HANDOVER_3] = {.target = TA_TFIFO,
                    .unlocks = TRUE,
                    .waited = TRUE,
                    .others = 3},
    [LOCK_MIXED] = {.target = TA_TFIFO,
                    .others = 3,
                    .other = {TA_INHERIT, TA_CEILING, TA_TFIFO}},
    [LOCK_INHERIT] = {.target = TA_INHERIT, .others = 3},
    [UNLOCK_INHERIT] = {.target = TA_INHERIT, .unlocks = TRUE, .others = 3},
    [HANDOVER_INHERIT] = {.target = TA_INHERIT,
                          .unlocks = TRUE,
                          .waited = TRUE,
                          .others = 3},
    [LOCK_CEILING] = {.target = TA_CEILING, .others = 3},
    [UNLOCK_CEILING] = {.target = TA_CEILING, .unlocks = TRUE, .others = 3},
};

static ID s_target;             // The mutex that is measured
static ID s_waiter;             // The child that waits for it
static ID s_other[MOST_OTHERS]; // The other mutexes that the task holds

static ID create_mutex(ATR mtxatr) {
  const ID mtxid =
      tk_cre_mtx(&(T_CMTX){.mtxatr = mtxatr, .ceilpri = MUTEX_CEILING});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  return mtxid;
}

static void wait_for_the_target(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_target, TMO_FEVR));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_target));
  test_checkpoint();
}

static void prepare_mutex(void) {
  const mutex_condition_t *c = &s_mutex_conditions[s_param];
  s_ercd = E_SYS;
  s_target = create_mutex(c->target);
  if (c->unlocks) {
    TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_target, TMO_POL));
  }
  for (UINT i = 0; i < c->others; ++i) {
    s_other[i] = create_mutex(c->other[i]);
    TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_other[i], TMO_POL));
  }
  if (c->waited) {
    s_waiter = test_spawn(wait_for_the_target, MUTEX_WAITER_PRIORITY, NULL);
    TEST_ASSERT_TRUE(
        TEST_WAIT_UNTIL(test_task_state(s_waiter) == TTS_WAI, 1000));
  }
}

static void call_lock(void) { s_ercd = tk_loc_mtx(s_target, TMO_POL); }
static void call_unlock(void) { s_ercd = tk_unl_mtx(s_target); }

static void finish_mutex(void) {
  const mutex_condition_t *c = &s_mutex_conditions[s_param];
  TEST_ASSERT_EQUAL(E_OK, s_ercd);

  T_RMTX mutex;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(s_target, &mutex));
  TEST_ASSERT_EQUAL(!c->unlocks ? tk_get_tid()
                    : c->waited ? s_waiter
                                : 0,
                    mutex.htsk);

  BOOL ceiling = !c->unlocks && c->target == TA_CEILING;
  for (UINT i = 0; i < c->others; ++i) {
    ceiling = ceiling || c->other[i] == TA_CEILING;
  }
  T_RTSK task;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &task));
  TEST_ASSERT_EQUAL(ceiling ? MUTEX_CEILING : TEST_CASE_PRIORITY, task.tskpri);
  TEST_ASSERT_EQUAL(TEST_CASE_PRIORITY, task.tskbpri);

  if (!c->unlocks) {
    TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_target));
  }
  for (UINT i = 0; i < c->others; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(s_other[i]));
  }
  test_join();
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_target));
  for (UINT i = 0; i < c->others; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_other[i]));
  }
}

static const cost_row_t s_mutex_rows[] = {
    {"mtx-lock-0", prepare_mutex, call_lock, finish_mutex, LOCK_0},
    {"mtx-unlock-0", prepare_mutex, call_unlock, finish_mutex, UNLOCK_0},
    {"mtx-lock-3", prepare_mutex, call_lock, finish_mutex, LOCK_3},
    {"mtx-unlock-3", prepare_mutex, call_unlock, finish_mutex, UNLOCK_3},
    {"mtx-lock-mixed", prepare_mutex, call_lock, finish_mutex, LOCK_MIXED},
    {"mtx-lock-inherit", prepare_mutex, call_lock, finish_mutex, LOCK_INHERIT},
    {"mtx-unlock-inherit", prepare_mutex, call_unlock, finish_mutex,
     UNLOCK_INHERIT},
    {"mtx-lock-ceiling", prepare_mutex, call_lock, finish_mutex, LOCK_CEILING},
    {"mtx-unlock-ceiling", prepare_mutex, call_unlock, finish_mutex,
     UNLOCK_CEILING},
};
static void mutex_calls_stay_within_budget(void) { MEASURE(s_mutex_rows); }

// A child for each run: one row to a case, as a case can start 32 children.
static const cost_row_t s_mutex_handover_rows[] = {
    {"mtx-handover-3", prepare_mutex, call_unlock, finish_mutex, HANDOVER_3},
};
static void mutex_handover_stays_within_budget(void) {
  MEASURE(s_mutex_handover_rows);
  test_join_expect(COST_RUNS);
}
static const cost_row_t s_mutex_inherit_handover_rows[] = {
    {"mtx-handover-inherit", prepare_mutex, call_unlock, finish_mutex,
     HANDOVER_INHERIT},
};
static void inheriting_mutex_handover_stays_within_budget(void) {
  MEASURE(s_mutex_inherit_handover_rows);
  test_join_expect(COST_RUNS);
}

// The timer queue.

enum {
  BACKGROUND = 28,
  MEASURED = BACKGROUND, // The child whose wait is measured
  TIMED_CHILDREN = BACKGROUND + 1
};
static ID s_timed[TIMED_CHILDREN];
static UINT s_background; // Children that wait besides the measured one
static volatile BOOL s_timed_quit;

// Each wake-up starts one timed wait.
static void timed_child(void *arg) {
  const UINT place = (UINT)(UW)arg;
  while (tk_slp_tsk(TMO_FEVR) == E_OK && !s_timed_quit) {
    tk_dly_tsk(place == MEASURED ? s_param : 10000 + 10 * place);
  }
}

static void prepare_no_waits(void) {
  s_ercd = E_SYS;
  s_background = 0;
}
static void prepare_28_waits(void) {
  s_ercd = E_SYS;
  for (s_background = 0; s_background < BACKGROUND; ++s_background) {
    TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_timed[s_background]));
  }
}
static void prepare_29_waits(void) {
  prepare_28_waits();
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_timed[MEASURED]));
}

static void call_begin_wait(void) { s_ercd = tk_wup_tsk(s_timed[MEASURED]); }
static void call_release(void) { s_ercd = tk_rel_wai(s_timed[MEASURED]); }

static void expect_wait(UINT place, UW factor) {
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(s_timed[place], &state));
  TEST_ASSERT_EQUAL_HEX32(factor, state.tskwait);
}
static void release_timed(UINT place) {
  expect_wait(place, TTW_DLY);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(s_timed[place]));
  expect_wait(place, TTW_SLP);
}
static void release_background(void) {
  for (UINT i = 0; i < s_background; ++i) {
    release_timed(i);
  }
}
static void finish_begun(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  release_timed(MEASURED);
  release_background();
}
static void finish_released(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  expect_wait(MEASURED, TTW_SLP);
  release_background();
}

static const cost_row_t s_timer_queue_rows[] = {
    {"timer-wait-empty", prepare_no_waits, call_begin_wait, finish_begun, 5000},
    {"timer-wait-longest-of-29", prepare_28_waits, call_begin_wait,
     finish_begun, 20000},
    {"timer-wait-shortest-of-29", prepare_28_waits, call_begin_wait,
     finish_begun, 5000},
    {"timer-wait-release-middle-of-29", prepare_29_waits, call_release,
     finish_released, 10140},
};

static void timer_queue_calls_stay_within_budget(void) {
  s_timed_quit = FALSE;
  for (UINT i = 0; i < TIMED_CHILDREN; ++i) {
    s_timed[i] = test_spawn(timed_child, TEST_CASE_PRIORITY - 1, (void *)(UW)i);
  }
  MEASURE(s_timer_queue_rows);
  s_timed_quit = TRUE;
  for (UINT i = 0; i < TIMED_CHILDREN; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_timed[i]));
  }
}

// The requests of a device.

enum { REQUESTS = 16 };
_Static_assert(REQUESTS <= CFN_MAX_REQDEV, "the rows start 16 requests");
static ID s_ids[CFN_MAX_REQDEV], s_ended[CFN_MAX_REQDEV];

static ER device_exec(T_DEVREQ *req, TMO tmout, void *exinf) {
  (void)req;
  (void)tmout;
  (void)exinf;
  return E_OK;
}
static INT device_wait(T_DEVREQ *req, INT nreq, TMO tmout, void *exinf) {
  (void)nreq;
  (void)tmout;
  (void)exinf;
  req->asize = req->size;
  req->error = E_OK;
  return 0; // The first request of the list has ended.
}

static void call_read_once(void) {
  s_ercd = tk_srea_dev(s_dd, 0, s_device_buffer, 1, &s_asize);
}
static void finish_read(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
  TEST_ASSERT_EQUAL_INT(1, s_asize);
}

static void call_start_all(void) {
  for (UINT i = 0; i < REQUESTS; ++i) {
    s_ids[i] = tk_rea_dev(s_dd, 0, s_device_buffer, 1, TMO_FEVR);
  }
}
static void call_end_all(void) {
  for (UINT i = 0; i < REQUESTS; ++i) {
    const UINT k = s_param != 0 ? REQUESTS - 1 - i : i;
    s_ended[k] = tk_wai_dev(s_dd, s_ids[k], &s_asize, &s_ioer, TMO_FEVR);
  }
}
// The IDs count from 1 only if no request of the run before is left.
static void expect_all_started(void) {
  for (UINT i = 0; i < REQUESTS; ++i) {
    TEST_ASSERT_EQUAL_INT(i + 1, s_ids[i]);
  }
}
static void prepare_started(void) {
  call_start_all();
  expect_all_started();
}
static void finish_ended(void) {
  for (UINT i = 0; i < REQUESTS; ++i) {
    TEST_ASSERT_EQUAL_INT(s_ids[i], s_ended[i]);
  }
}
static void finish_started(void) {
  expect_all_started();
  call_end_all();
  finish_ended();
}

// The two calls with the longest search: the start that takes the last free
// slot and the end of the request that started last.
static void start_first(UINT count) {
  for (UINT i = 0; i < count; ++i) {
    s_ids[i] = tk_rea_dev(s_dd, 0, s_device_buffer, 1, TMO_FEVR);
    TEST_ASSERT_EQUAL_INT(i + 1, s_ids[i]);
  }
}
static void end_first(UINT count) {
  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_INT(
        s_ids[i], tk_wai_dev(s_dd, s_ids[i], &s_asize, &s_ioer, TMO_FEVR));
  }
}
static void prepare_all_but_one(void) { start_first(CFN_MAX_REQDEV - 1); }
static void prepare_all(void) { start_first(CFN_MAX_REQDEV); }
static void call_start_last(void) {
  s_ids[CFN_MAX_REQDEV - 1] = tk_rea_dev(s_dd, 0, s_device_buffer, 1, TMO_FEVR);
}
static void call_end_last(void) {
  s_ended[CFN_MAX_REQDEV - 1] =
      tk_wai_dev(s_dd, s_ids[CFN_MAX_REQDEV - 1], &s_asize, &s_ioer, TMO_FEVR);
}
static void finish_start_last(void) {
  TEST_ASSERT_EQUAL_INT(CFN_MAX_REQDEV, s_ids[CFN_MAX_REQDEV - 1]);
  end_first(CFN_MAX_REQDEV);
}
static void finish_end_last(void) {
  TEST_ASSERT_EQUAL_INT(CFN_MAX_REQDEV, s_ended[CFN_MAX_REQDEV - 1]);
  end_first(CFN_MAX_REQDEV - 1);
}

static const cost_row_t s_device_request_rows[] = {
    {"device-one-read", NULL, call_read_once, finish_read, 0},
    {"device-start-last-one", prepare_all_but_one, call_start_last,
     finish_start_last, 0},
    {"device-end-last-one", prepare_all, call_end_last, finish_end_last, 0},
    {"device-start-16", NULL, call_start_all, finish_started, 1},
    {"device-end-16-newest-first", prepare_started, call_end_all, finish_ended,
     1},
    {"device-end-16-oldest-first", prepare_started, call_end_all, finish_ended,
     0},
};

static void device_requests_stay_within_budget(void) {
  T_DDEV ddev = {.devatr = TDK_DISK_RAM,
                 .blksz = 512,
                 .execfn = (FP)device_exec,
                 .waitfn = (FP)device_wait};
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", &ddev, NULL));
  s_dd = tk_opn_dev((UB *)"qda", TD_READ);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
  MEASURE(s_device_request_rows);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((UB *)"qda", NULL, NULL));
}

// The choice of the task to run next, and the calls that fill and empty a ready
// queue. s_param is the priority of the measured task, the highest one that is
// ready. Two spinners share the priority below the lowest measured one, because
// tk_rot_rdq() chooses a task only when the queue that it rotates has a second
// one.

static ID s_sleeper, s_low;
static ER s_ercd2;
static volatile BOOL s_low_runs, s_ready_quit;

static void spinner(void *arg) {
  (void)arg;
  while (!s_ready_quit) {
  }
}
// Wakes, sleeps again and so gives the CPU back to the measured task.
static void sleeper(void *arg) {
  (void)arg;
  while (tk_slp_tsk(TMO_FEVR) == E_OK && !s_ready_quit) {
  }
}
// The only ready task of its priority while ready-suspend-resume is measured.
static void low_runner(void *arg) {
  (void)arg;
  while (tk_slp_tsk(TMO_FEVR) == E_OK && !s_ready_quit) {
    while (s_low_runs) {
    }
  }
}

static void prepare_choose(void) {
  s_ercd = E_SYS;
  s_ercd2 = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, (PRI)s_param));
}
static void prepare_wake(void) {
  prepare_choose();
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(s_sleeper, (PRI)s_param - 1));
}
static void prepare_suspend(void) {
  prepare_choose();
  s_low_runs = TRUE;
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_low));
}

static void call_rotate(void) { s_ercd = tk_rot_rdq(CFN_MAX_PRI - 1); }
static void call_wake(void) { s_ercd = tk_wup_tsk(s_sleeper); }
static void call_suspend_resume(void) {
  s_ercd = tk_sus_tsk(s_low);
  s_ercd2 = tk_rsm_tsk(s_low);
}

static void finish_choose(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, TPRI_INI));
  TEST_ASSERT_EQUAL(E_OK, s_ercd);
}
static void finish_wake(void) {
  TEST_ASSERT_EQUAL(TTS_WAI, test_task_state(s_sleeper));
  finish_choose();
}
static BOOL low_sleeps(void) {
  return TEST_WAIT_UNTIL(test_task_state(s_low) == TTS_WAI, 100);
}
static void finish_suspend(void) {
  TEST_ASSERT_EQUAL(E_OK, s_ercd2);
  TEST_ASSERT_EQUAL(TTS_RDY, test_task_state(s_low));
  s_low_runs = FALSE;
  TEST_ASSERT_TRUE(low_sleeps());
  finish_choose();
}

static const cost_row_t s_ready_queue_rows[] = {
    {"ready-choose-high", prepare_choose, call_rotate, finish_choose, 3},
    {"ready-choose-low", prepare_choose, call_rotate, finish_choose,
     CFN_MAX_PRI - 2},
    {"ready-wake-high", prepare_wake, call_wake, finish_wake, 3},
    {"ready-wake-middle", prepare_wake, call_wake, finish_wake,
     CFN_MAX_PRI / 2 + 1},
    {"ready-wake-low", prepare_wake, call_wake, finish_wake, CFN_MAX_PRI - 2},
    {"ready-suspend-resume", prepare_suspend, call_suspend_resume,
     finish_suspend, 3},
};

static void choosing_the_next_task_stays_within_budget(void) {
  s_ready_quit = FALSE;
  s_low_runs = FALSE;
  test_spawn(spinner, CFN_MAX_PRI - 1, NULL);
  test_spawn(spinner, CFN_MAX_PRI - 1, NULL);
  s_low = test_spawn(low_runner, CFN_MAX_PRI - 2, NULL);
  s_sleeper = test_spawn(sleeper, TEST_CASE_PRIORITY - 1, NULL);
  TEST_ASSERT_TRUE(low_sleeps());
  MEASURE(s_ready_queue_rows);
  s_ready_quit = TRUE;
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_sleeper));
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(s_low));
}

static const test_case_t s_cases[] = {
    CASE(nothing_costs_a_few_instructions),
#ifdef TEST_MEASURE_DI
    CASE(di_probe_counts_only_while_interrupts_are_off),
#endif
    CASE(clock_calls_and_micro_waits_stay_within_budget),
    CASE(pool_calls_of_every_method_stay_within_budget),
#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT
    CASE(variable_pool_with_many_areas_stays_within_budget),
    CASE(releasing_a_block_serves_a_waiter_within_budget),
#endif
    CASE(device_calls_convert_the_limit_within_budget),
    CASE(mutex_calls_stay_within_budget),
    CASE(mutex_handover_stays_within_budget),
    CASE(inheriting_mutex_handover_stays_within_budget),
    CASE(timer_queue_calls_stay_within_budget),
    CASE(device_requests_stay_within_budget),
    CASE(choosing_the_next_task_stays_within_budget),
};

TEST_SUITE_MAIN("api-cost", s_cases, 20000)
