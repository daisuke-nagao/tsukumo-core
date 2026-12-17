/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The wait calls with a time limit in microseconds (tk_slp_tsk_u() and the
// others that end in _u) wait as the millisecond calls do: the kernel counts in
// 10 ms ticks, so a limit is the microseconds rounded up to ticks, plus one
// tick as tk_slp_tsk() adds it. A limit the millisecond call cannot take (more
// than INT_MAX ms, or UINT_MAX ms for tk_dly_tsk_u()) is cut to the largest it
// takes. TMO_POL and TMO_FEVR keep their meaning, and a TMO_U below TMO_FEVR is
// E_PAR.
//
// Every call here blocks at once, with nothing to end the wait. The tick count
// is read from the task as soon as it waits; how a count turns into a time-out
// is in test_timeout_ticks.c.

#include <limits.h>
#include <stdint.h>
#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { MESSAGE_BYTES = 1 };

static host_objects_t s_obj;
static UINT s_flgptn;
static T_MSG *s_message;
static UB s_bytes[MESSAGE_BYTES];
static ID s_mbfid;
static ID s_mtxid;
static ID s_mpfid;
static ID s_mplid;
static void *s_block;
// The one block of the pool, the least tk_cre_mpf() takes: it holds the link of
// the free list.
_Alignas(16) static UB s_mpf_pool[sizeof(void *)];
// The one block of the variable-size pool: a header and a block of the smallest
// size.
_Alignas(16) static UB s_mpl_pool[2 * TKMC_MPL_UNIT];

static ER call_slp_tsk(TMO_U t) { return tk_slp_tsk_u(t); }
static ER call_wai_sem(TMO_U t) { return tk_wai_sem_u(s_obj.semid, 1, t); }
static ER call_wai_flg(TMO_U t) {
  return tk_wai_flg_u(s_obj.flgid, 0x1, TWF_ORW, &s_flgptn, t);
}
static ER call_rcv_mbx(TMO_U t) {
  return tk_rcv_mbx_u(s_obj.mbxid, &s_message, t);
}
static ER call_snd_mbf(TMO_U t) {
  return tk_snd_mbf_u(s_mbfid, s_bytes, MESSAGE_BYTES, t);
}
static ER call_rcv_mbf(TMO_U t) { return tk_rcv_mbf_u(s_mbfid, s_bytes, t); }
static ER call_loc_mtx(TMO_U t) { return tk_loc_mtx_u(s_mtxid, t); }
static ER call_get_mpf(TMO_U t) { return tk_get_mpf_u(s_mpfid, &s_block, t); }
static ER call_get_mpl(TMO_U t) {
  return tk_get_mpl_u(s_mplid, TKMC_MPL_UNIT, &s_block, t);
}
static ER call_wai_tev(TMO_U t) { return tk_wai_tev_u(0x1, t); }

// A message buffer of size 0: a sender waits for a receiver and the other way
// round.
static void make_message_buffer(void) {
  s_mbfid = tk_cre_mbf(&(T_CMBF){
      .mbfatr = TA_TFIFO | TA_USERBUF, .bufsz = 0, .maxmsz = MESSAGE_BYTES});
  TEST_ASSERT_GREATER_THAN(0, s_mbfid);
}

// A mutex that a task of lower priority holds, taken before the caller runs.
static void make_locked_mutex(ID waiter) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, s_mtxid);
  const ID holder = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  host_set_current(waiter);
}

static void make_empty_fixed_pool(void) {
  s_mpfid = tk_cre_mpf(&(T_CMPF){.mpfatr = TA_TFIFO | TA_USERBUF,
                                 .mpfcnt = 1,
                                 .blfsz = sizeof(s_mpf_pool),
                                 .bufptr = s_mpf_pool});
  TEST_ASSERT_GREATER_THAN(0, s_mpfid);
  void *taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(s_mpfid, &taken, TMO_POL));
}

static void make_empty_variable_pool(void) {
  s_mplid = tk_cre_mpl(&(T_CMPL){.mplatr = TA_TFIFO | TA_USERBUF,
                                 .mplsz = sizeof(s_mpl_pool),
                                 .bufptr = s_mpl_pool});
  TEST_ASSERT_GREATER_THAN(0, s_mplid);
  void *taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(s_mplid, TKMC_MPL_UNIT, &taken, TMO_POL));
}

typedef struct {
  const char *name;
  ER (*call)(TMO_U tmout_u);
  // Makes what the call needs to block, with waiter running.
  void (*prepare)(ID waiter);
} wait_api_t;

static void prepare_nothing(ID waiter) { (void)waiter; }
static void prepare_message_buffer(ID waiter) {
  (void)waiter;
  make_message_buffer();
}
static void prepare_mutex(ID waiter) { make_locked_mutex(waiter); }
static void prepare_fixed_pool(ID waiter) {
  (void)waiter;
  make_empty_fixed_pool();
}
static void prepare_variable_pool(ID waiter) {
  (void)waiter;
  make_empty_variable_pool();
}

static const wait_api_t s_apis[] = {
    {"tk_slp_tsk_u", call_slp_tsk, prepare_nothing},
    {"tk_wai_sem_u", call_wai_sem, prepare_nothing},
    {"tk_wai_flg_u", call_wai_flg, prepare_nothing},
    {"tk_rcv_mbx_u", call_rcv_mbx, prepare_nothing},
    {"tk_snd_mbf_u", call_snd_mbf, prepare_message_buffer},
    {"tk_rcv_mbf_u", call_rcv_mbf, prepare_message_buffer},
    {"tk_loc_mtx_u", call_loc_mtx, prepare_mutex},
    {"tk_get_mpf_u", call_get_mpf, prepare_fixed_pool},
    {"tk_get_mpl_u", call_get_mpl, prepare_variable_pool},
    {"tk_wai_tev_u", call_wai_tev, prepare_nothing},
};

// A fresh kernel with the running task in a state where the call blocks.
static ID prepare(UINT api) {
  host_reset();
  const ID waiter = host_make_task(HOST_HIGH_PRIORITY);
  s_obj = host_make_objects();
  host_set_current(waiter);
  s_apis[api].prepare(waiter);
  return waiter;
}

// The ticks that tk_*_tsk(ms) waits for INT_MAX ms: the most a TMO takes.
#define MAX_MS_TICKS (((UD)INT_MAX + 9) / 10 + 1)
#define MAX_RELTIM_TICKS (((UD)UINT_MAX + 9) / 10 + 1)

static const struct {
  TMO_U us;
  UINT ticks;
} s_limits[] = {
    {1, 2},
    {999, 2},
    {1000, 2},
    {1001, 2},
    {9999, 2},
    {10000, 2},
    {10001, 3},
    {20000, 3},
    {20001, 4},
    {1234567, 125},
    // The largest limit that is INT_MAX ms, and one µs more.
    {(TMO_U)INT_MAX * 1000, (UINT)MAX_MS_TICKS},
    {(TMO_U)INT_MAX * 1000 + 1, (UINT)MAX_MS_TICKS},
    {INT64_MAX, (UINT)MAX_MS_TICKS},
};

static void test_wait_calls_round_microsecond_limit_up_to_ticks_plus_one(void) {
  for (UINT api = 0; api < HOST_COUNT(s_apis); ++api) {
    for (UINT i = 0; i < HOST_COUNT(s_limits); ++i) {
      char label[64];
      snprintf(label, sizeof(label), "%s(%lld)", s_apis[api].name,
               (long long)s_limits[i].us);
      const ID waiter = prepare(api);
      HOST_EXPECT_WAIT(s_apis[api].call(s_limits[i].us));
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, tkmc_tcbs[waiter - 1].tskstat,
                                     label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(s_limits[i].ticks,
                                     tkmc_tcbs[waiter - 1].delay_ticks, label);
      host_check_kernel_state();
    }
  }
}

static void test_wait_calls_wait_for_ever_with_tmo_fevr(void) {
  for (UINT api = 0; api < HOST_COUNT(s_apis); ++api) {
    const ID waiter = prepare(api);
    HOST_EXPECT_WAIT(s_apis[api].call(TMO_FEVR));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, tkmc_tcbs[waiter - 1].tskstat,
                                   s_apis[api].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, tkmc_tcbs[waiter - 1].delay_ticks,
                                   s_apis[api].name);
    host_check_kernel_state();
  }
}

static void test_wait_calls_time_out_at_once_with_tmo_pol(void) {
  for (UINT api = 0; api < HOST_COUNT(s_apis); ++api) {
    const ID waiter = prepare(api);
    TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, s_apis[api].call(TMO_POL),
                              s_apis[api].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RUN, tkmc_tcbs[waiter - 1].tskstat,
                                   s_apis[api].name);
    host_check_kernel_state();
  }
}

static void test_wait_calls_refuse_limit_below_tmo_fevr_with_e_par(void) {
  static const TMO_U below[] = {TMO_FEVR - 1, -1000000, INT64_MIN};
  for (UINT api = 0; api < HOST_COUNT(s_apis); ++api) {
    for (UINT i = 0; i < HOST_COUNT(below); ++i) {
      prepare(api);
      host_snapshot_t before;
      host_take_snapshot(&before);
      TEST_ASSERT_EQUAL_MESSAGE(E_PAR, s_apis[api].call(below[i]),
                                s_apis[api].name);
      host_assert_unchanged(&before, s_apis[api].name);
    }
  }
}

// A delay is a RELTIM_U, which takes any 64-bit value: tk_dly_tsk_u() cuts one
// above UINT_MAX ms to UINT_MAX ms, the most tk_dly_tsk() takes.
static const struct {
  RELTIM_U us;
  UINT ticks;
} s_delays[] = {
    {1, 2},
    {10000, 2},
    {10001, 3},
    {(RELTIM_U)UINT_MAX * 1000, (UINT)MAX_RELTIM_TICKS},
    {(RELTIM_U)UINT_MAX * 1000 + 1, (UINT)MAX_RELTIM_TICKS},
    {UINT64_MAX, (UINT)MAX_RELTIM_TICKS},
};

static void test_tk_dly_tsk_u_rounds_delay_up_to_ticks_plus_one(void) {
  for (UINT i = 0; i < HOST_COUNT(s_delays); ++i) {
    host_reset();
    const ID waiter = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(waiter);
    HOST_EXPECT_WAIT(tk_dly_tsk_u(s_delays[i].us));
    TEST_ASSERT_EQUAL_UINT_MESSAGE(
        s_delays[i].ticks, tkmc_tcbs[waiter - 1].delay_ticks, "tk_dly_tsk_u()");
    host_check_kernel_state();
  }
}

static void test_tk_dly_tsk_u_returns_at_once_for_delay_of_zero(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk_u(0));
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, host_tcb(1)->tskstat);
  host_check_kernel_state();
}

void run_usec_wait_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_wait_calls_round_microsecond_limit_up_to_ticks_plus_one);
  RUN_TEST(test_wait_calls_wait_for_ever_with_tmo_fevr);
  RUN_TEST(test_wait_calls_time_out_at_once_with_tmo_pol);
  RUN_TEST(test_wait_calls_refuse_limit_below_tmo_fevr_with_e_par);
  RUN_TEST(test_tk_dly_tsk_u_rounds_delay_up_to_ticks_plus_one);
  RUN_TEST(test_tk_dly_tsk_u_returns_at_once_for_delay_of_zero);
}
