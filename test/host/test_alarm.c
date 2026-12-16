/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_cre_alm() and tk_del_alm(). An alarm handler is created stopped; the
// lowest free ID is used, and a deleted ID is used again.

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static void handler(void *exinf) { (void)exinf; }

static T_CALM packet(ATR almatr) {
  return (T_CALM){
      .exinf = (void *)0x1234, .almatr = almatr, .almhdr = (FP)handler};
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

void run_alarm_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_alm_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_alm_reuses_deleted_slot_and_refuses_when_full);
  RUN_TEST(test_tk_del_alm_checks_id_then_context_then_existence);
}
