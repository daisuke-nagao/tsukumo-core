/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of mutexes from a task: creating and deleting them (tk_cre_mtx,
// tk_del_mtx). The PC unit tests check every refusal and the queues; these
// cases check that the calls work on the target.
//
// Every case deletes the mutexes it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MTXID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

static ID create_mutex(ATR mtxatr, PRI ceilpri) {
  return tk_cre_mtx(&(T_CMTX){.mtxatr = mtxatr, .ceilpri = ceilpri});
}

// Deleting an ID makes it E_NOEXS, and creation still works after it.
static void mutex_deleted_id_reports_no_object(void) {
  ID mtxid = create_mutex(TA_TFIFO, 0);
  TEST_ASSERT_GREATER_THAN(E_OK, mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mtx(mtxid));

  ID again = create_mutex(TA_CEILING, 1);
  TEST_ASSERT_GREATER_THAN(E_OK, again);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(again));
}

// Every slot can be in use at once; one more is E_LIMIT, and a deleted slot's
// ID is the one the next creation gets.
static void mutex_slots_run_out_and_come_back_on_delete(void) {
  ID ids[CFN_MAX_MTXID];
  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    ids[i] = create_mutex(TA_INHERIT, 0);
    TEST_ASSERT_GREATER_THAN(E_OK, ids[i]);
    for (UINT j = 0; j < i; ++j) {
      TEST_ASSERT_NOT_EQUAL(ids[j], ids[i]);
    }
  }
  TEST_ASSERT_EQUAL(E_LIMIT, create_mutex(TA_TFIFO, 0));

  enum { FREED = CFN_MAX_MTXID / 2 };
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(ids[FREED]));
  TEST_ASSERT_EQUAL(ids[FREED], create_mutex(TA_TPRI, 0));

  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(ids[i]));
  }
}

// The attributes the kernel does not support are refused, and so is a ceiling
// outside the priorities.
static void mutex_refuses_unsupported_attributes_and_ceilings(void) {
  TEST_ASSERT_EQUAL(E_RSATR, create_mutex(TA_DSNAME, 0));
  TEST_ASSERT_EQUAL(E_RSATR, create_mutex(TA_NODISWAI, 0));
  TEST_ASSERT_EQUAL(E_PAR, create_mutex(TA_CEILING, 0));
  TEST_ASSERT_EQUAL(E_PAR, create_mutex(TA_CEILING, CFN_MAX_PRI + 1));
  TEST_ASSERT_EQUAL(E_PAR, tk_cre_mtx(NULL));
}

// Only an interrupt handler is refused: a task may create and delete with
// interrupts disabled, and the calls leave them disabled.
static void mutex_task_with_interrupts_disabled_creates_and_deletes(void) {
  UINT intsts;
  DI(intsts);
  ID mtxid = create_mutex(TA_TFIFO, 0);
  BOOL off_after_create = !test_irq_enabled();
  ER deleted = mtxid > 0 ? tk_del_mtx(mtxid) : E_SYS;
  BOOL off_after_delete = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_GREATER_THAN(E_OK, mtxid);
  TEST_ASSERT_TRUE(off_after_create);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_TRUE(off_after_delete);
}

static const test_case_t s_cases[] = {
    CASE(mutex_deleted_id_reports_no_object),
    CASE(mutex_slots_run_out_and_come_back_on_delete),
    CASE(mutex_refuses_unsupported_attributes_and_ceilings),
    CASE(mutex_task_with_interrupts_disabled_creates_and_deletes),
};

TEST_SUITE_MAIN("mutex", s_cases, 5000)
