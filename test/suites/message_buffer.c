/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of creating and deleting message buffers (tk_cre_mbf, tk_del_mbf)
// from a task. The PC unit tests check every refusal; these cases check that
// the calls work on the target. Calls from a real interrupt handler are
// checked by the task-context-isr suite.
//
// Every case deletes the buffers it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MBFID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { BUFFER_BYTES = 64, MAX_MESSAGE_BYTES = 16 };

static UB buffers[CFN_MAX_MBFID][BUFFER_BYTES];

static ID create_buffer(UINT slot) {
  return tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                              .bufsz = sizeof(buffers[slot]),
                              .maxmsz = MAX_MESSAGE_BYTES,
                              .bufptr = buffers[slot]});
}

// Deleting an ID makes it E_NOEXS, and creation still works after it. Which
// ID a creation reuses is checked by the slot case below.
static void message_buffer_deleted_id_reports_no_object(void) {
  ID mbfid = create_buffer(0);
  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mbf(mbfid));

  ID again = create_buffer(0);
  TEST_ASSERT_GREATER_THAN(E_OK, again);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(again));
}

// Every slot can be in use at once; one more is E_LIMIT, and a deleted slot's
// ID is the one the next creation gets.
static void message_buffer_slots_run_out_and_come_back_on_delete(void) {
  ID ids[CFN_MAX_MBFID];
  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    ids[i] = create_buffer(i);
    TEST_ASSERT_GREATER_THAN(E_OK, ids[i]);
    for (UINT j = 0; j < i; ++j) {
      TEST_ASSERT_NOT_EQUAL(ids[j], ids[i]);
    }
  }
  TEST_ASSERT_EQUAL(E_LIMIT, create_buffer(0));

  enum { FREED = CFN_MAX_MBFID / 2 };
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(ids[FREED]));
  TEST_ASSERT_EQUAL(ids[FREED], create_buffer(FREED));

  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(ids[i]));
  }
}

// Only an interrupt handler is refused: a task may create and delete with
// interrupts disabled, and the calls leave them disabled.
static void
message_buffer_task_with_interrupts_disabled_creates_and_deletes(void) {
  UINT intsts;
  DI(intsts);
  ID mbfid = create_buffer(0);
  BOOL off_after_create = !test_irq_enabled();
  ER deleted = mbfid > 0 ? tk_del_mbf(mbfid) : E_SYS;
  BOOL off_after_delete = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  TEST_ASSERT_TRUE(off_after_create);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_TRUE(off_after_delete);
}

static const test_case_t cases[] = {
    CASE(message_buffer_deleted_id_reports_no_object),
    CASE(message_buffer_slots_run_out_and_come_back_on_delete),
    CASE(message_buffer_task_with_interrupts_disabled_creates_and_deletes),
};
TEST_SUITE_MAIN("message-buffer", cases, 2000)
