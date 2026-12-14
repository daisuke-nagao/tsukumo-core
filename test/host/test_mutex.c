/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Mutexes: creation and deletion (the order of the checks, the attributes and
// ceilings that are accepted, the free-list lifecycle, the contexts in which
// the calls are permitted).

#include <limits.h>

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static int s_extended_info;

static T_CMTX packet(ATR mtxatr, PRI ceilpri) {
  return (T_CMTX){
      .exinf = &s_extended_info, .mtxatr = mtxatr, .ceilpri = ceilpri};
}

static ID create_mutex(ATR mtxatr, PRI ceilpri) {
  T_CMTX pk = packet(mtxatr, ceilpri);
  ID mtxid = tk_cre_mtx(&pk);
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  return mtxid;
}

static void exhaust_mutexes(void) {
  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    TEST_ASSERT_EQUAL(i + 1, create_mutex(TA_TFIFO, 0));
  }
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR mtxatr;
  PRI ceilpri;
  BOOL in_isr;
  ER expected;
} create_refusal_t;

// Each row also has the later failure conditions: an exhausted table, and
// where relevant an ISR. The first failing check must determine the result.
static const create_refusal_t s_precedence[] = {
    {"NULL packet", TRUE, TA_DSNAME, 0, TRUE, E_PAR},
    {"TA_DSNAME", FALSE, TA_DSNAME | TA_CEILING, 0, TRUE, E_RSATR},
    {"TA_NODISWAI", FALSE, TA_NODISWAI | TA_CEILING, 0, TRUE, E_RSATR},
    {"an attribute bit that is not defined", FALSE, 0x04, 0, TRUE, E_RSATR},
    {"a ceiling of 0", FALSE, TA_CEILING, 0, TRUE, E_PAR},
    {"a ceiling past the lowest priority", FALSE, TA_CEILING, CFN_MAX_PRI + 1,
     TRUE, E_PAR},
    {"ISR", FALSE, TA_TFIFO, 0, TRUE, E_CTX},
    {"ISR with a valid ceiling", FALSE, TA_CEILING, 1, TRUE, E_CTX},
    {"full table", FALSE, TA_TFIFO, 0, FALSE, E_LIMIT},
};

static void test_tk_cre_mtx_checks_arguments_before_isr_and_limit(void) {
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const char *where = s_precedence[i].name;
    host_reset();
    exhaust_mutexes();

    host_context_t context = {0};
    if (s_precedence[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CMTX pk = packet(s_precedence[i].mtxatr, s_precedence[i].ceilpri);
    host_snapshot_t before;
    host_take_snapshot(&before);

    ID result = tk_cre_mtx(s_precedence[i].packet_is_null ? NULL : &pk);
    TEST_ASSERT_EQUAL_MESSAGE(s_precedence[i].expected, result, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    if (s_precedence[i].in_isr) {
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

// The protocol is the two low bits: TA_TFIFO, TA_TPRI, TA_INHERIT or
// TA_CEILING. Only TA_CEILING reads the ceiling, so any value passes for the
// others.
static void
test_tk_cre_mtx_accepts_every_protocol_and_the_ceiling_bounds(void) {
  static const struct {
    const char *name;
    ATR mtxatr;
    PRI ceilpri;
  } accepted[] = {
      {"TA_TFIFO", TA_TFIFO, 0},
      {"TA_TPRI", TA_TPRI, CFN_MAX_PRI + 1},
      {"TA_INHERIT", TA_INHERIT, -1},
      {"TA_INHERIT, any ceiling", TA_INHERIT, INT_MIN},
      {"TA_CEILING at the highest priority", TA_CEILING, 1},
      {"TA_CEILING at the lowest priority", TA_CEILING, CFN_MAX_PRI},
  };
  for (UINT i = 0; i < HOST_COUNT(accepted); ++i) {
    const char *where = accepted[i].name;
    host_reset();
    T_CMTX pk = packet(accepted[i].mtxatr, accepted[i].ceilpri);
    ID mtxid = tk_cre_mtx(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mtxid, where);

    const MTXCB *mtxcb = &tkmc_mtxcbs[mtxid - 1];
    TEST_ASSERT_EQUAL_MESSAGE(mtxid, mtxcb->mtxid, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_extended_info, mtxcb->exinf, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(accepted[i].mtxatr, mtxcb->mtxatr, where);
    if ((accepted[i].mtxatr & TA_CEILING) == TA_CEILING) {
      TEST_ASSERT_EQUAL_MESSAGE(accepted[i].ceilpri, mtxcb->ceilpri, where);
    }
    TEST_ASSERT_FALSE_MESSAGE(
        host_in_queue(&tkmc_free_mtxcb, &mtxcb->free_link), where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mtx(mtxid), where);
    TEST_ASSERT_TRUE_MESSAGE(host_in_queue(&tkmc_free_mtxcb, &mtxcb->free_link),
                             where);
    host_check_kernel_state();
  }
}

static void test_tk_cre_mtx_reuses_deleted_slot_and_refuses_when_full(void) {
  exhaust_mutexes();
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mtxcb));

  T_CMTX full = packet(TA_TFIFO, 0);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mtx(&full));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a refused create at the mutex limit");

  enum { SLOT = CFN_MAX_MTXID / 2 };
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(SLOT));
  TEST_ASSERT_EQUAL(SLOT, create_mutex(TA_CEILING, CFN_MAX_PRI));
  TEST_ASSERT_EQUAL_HEX(TA_CEILING, tkmc_mtxcbs[SLOT - 1].mtxatr);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mtxcb));

  for (ID mtxid = 1; mtxid <= CFN_MAX_MTXID; ++mtxid) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  }
  host_check_kernel_state();
}

static void
test_tk_cre_and_del_mtx_allow_task_di_and_keep_interrupts_off(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  UINT intsts = 0;
  DI(intsts);

  ID mtxid = create_mutex(TA_TPRI, 0);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  host_check_kernel_state();
}

// An ID that is out of range is refused in every context before the context is
// looked at, and an ISR is refused before the mutex is looked for.
static void test_tk_del_mtx_checks_id_then_context_then_existence(void) {
  host_context_t context = host_enter(TRUE, FALSE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_ID, tk_del_mtx(0));
  TEST_ASSERT_EQUAL(E_ID, tk_del_mtx(CFN_MAX_MTXID + 1));
  host_assert_unchanged(&before, "an invalid ID in an ISR");

  TEST_ASSERT_EQUAL(E_CTX, tk_del_mtx(1));
  host_assert_unchanged(&before, "a missing ID in an ISR");
  host_leave(context);

  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mtx(1));
  host_assert_unchanged(&before, "a missing mutex");

  ID mtxid = create_mutex(TA_TFIFO, 0);
  context = host_enter(TRUE, FALSE);
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_mtx(mtxid));
  host_assert_unchanged(&before, "an existing mutex in an ISR");
  host_leave(context);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mtx(mtxid));
  host_check_kernel_state();
}

void run_mutex_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mtx_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_mtx_accepts_every_protocol_and_the_ceiling_bounds);
  RUN_TEST(test_tk_cre_mtx_reuses_deleted_slot_and_refuses_when_full);
  RUN_TEST(test_tk_cre_and_del_mtx_allow_task_di_and_keep_interrupts_off);
  RUN_TEST(test_tk_del_mtx_checks_id_then_context_then_existence);
}
