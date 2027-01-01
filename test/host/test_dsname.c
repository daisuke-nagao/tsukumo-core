/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The DS object names with TKM_USE_DSNAME set to 1. test_dbgspt_name.c has the
// calls of a kernel without names, which is the default.

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

// The order of the fields is the specification's. A designated initializer
// compiles with any other.
_Static_assert(offsetof(T_CTSK, stksz) < offsetof(T_CTSK, dsname) &&
                   offsetof(T_CTSK, dsname) < offsetof(T_CTSK, bufptr),
               "dsname is not between stksz and bufptr");

enum { SENTINEL = 0xa5 };

// What td_ref_dsname() writes, 9 bytes, and one byte that it must not touch.
typedef struct {
  UB text[9];
  UB after;
} name_area_t;

static const UB s_eight[8] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};

void setUp(void) { host_reset(); }
void tearDown(void) {}

static void entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

// No task of these tests runs, so they can share the stack.
static UB s_stack[1024] __attribute__((aligned(16)));

// name has 8 bytes, or fewer with a '\0' at the end.
static ID create_task(ATR attribute, const UB *name) {
  T_CTSK packet = {.tskatr = TA_HLNG | TA_USERBUF | attribute,
                   .task = (FP)entry,
                   .itskpri = HOST_HIGH_PRIORITY,
                   .stksz = sizeof s_stack,
                   .bufptr = s_stack};
  for (UINT i = 0; i < sizeof packet.dsname; ++i) {
    packet.dsname[i] = name[i];
    if (name[i] == '\0') {
      // A name ends here. The kernel must not copy what comes after.
      memset(&packet.dsname[i + 1], SENTINEL, sizeof packet.dsname - i - 1);
      break;
    }
  }
  const ID id = tk_cre_tsk(&packet);
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static void check_name(UINT type, ID id, const UB *expected) {
  name_area_t area;
  memset(&area, SENTINEL, sizeof area);
  TEST_ASSERT_EQUAL_INT(E_OK, td_ref_dsname(type, id, area.text));
  UB padded[sizeof area.text] = {0};
  for (UINT i = 0; i < 8 && expected[i] != '\0'; ++i) {
    padded[i] = expected[i];
  }
  TEST_ASSERT_EQUAL_HEX8_ARRAY(padded, area.text, sizeof padded);
  TEST_ASSERT_EQUAL_HEX8(SENTINEL, area.after);
}

// Both calls give error, and change neither the area of the caller nor the
// kernel.
static void check_refused(ER error, UINT type, ID id) {
  char where[64];
  snprintf(where, sizeof where, "type %u, ID %d", (unsigned)type, (int)id);
  host_snapshot_t before;
  host_take_snapshot(&before);
  name_area_t area;
  memset(&area, SENTINEL, sizeof area);
  TEST_ASSERT_EQUAL_INT_MESSAGE(error, td_ref_dsname(type, id, area.text),
                                where);
  TEST_ASSERT_EACH_EQUAL_HEX8_MESSAGE(SENTINEL, &area, sizeof area, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(error, td_set_dsname(type, id, s_eight), where);
  host_assert_unchanged(&before, where);
}

static void check_refused_without_name(ER error, UINT type, ID id) {
  TEST_ASSERT_EQUAL_INT(error, td_ref_dsname(type, id, NULL));
  TEST_ASSERT_EQUAL_INT(error, td_set_dsname(type, id, NULL));
}

static void test_td_ref_dsname_reads_the_name_a_task_was_created_with(void) {
  check_name(TN_TSK, create_task(TA_DSNAME, (const UB *)"abc"),
             (const UB *)"abc");
}

static void test_td_ref_dsname_ends_a_name_of_eight_characters(void) {
  check_name(TN_TSK, create_task(TA_DSNAME, s_eight), s_eight);
}

static void test_td_set_dsname_replaces_the_whole_name(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, (const UB *)"xy"));
  check_name(TN_TSK, id, (const UB *)"xy");
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, s_eight));
  check_name(TN_TSK, id, s_eight);
}

// The AddressSanitizer stops the program if the kernel reads on.
static void test_td_set_dsname_stops_reading_at_the_end_of_the_name(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  static const UB two_bytes[2] = {'x', '\0'};
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, two_bytes));
  check_name(TN_TSK, id, two_bytes);
}

static void test_an_empty_name_is_a_name(void) {
  check_name(TN_TSK, create_task(TA_DSNAME, (const UB *)""), (const UB *)"");
}

static void test_the_name_calls_refuse_an_unknown_type(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  static const UINT types[] = {0, TN_POR, TN_ALM + 1, UINT_MAX};
  for (UINT t = 0; t < HOST_COUNT(types); ++t) {
    check_refused(E_PAR, types[t], id);
    // The type is checked before the ID.
    check_refused(E_PAR, types[t], -1);
  }
}

static void test_the_name_calls_check_the_id_before_the_name(void) {
  static const ID ids[] = {-1, CFN_MAX_TSKID + 1, INT_MIN, INT_MAX};
  for (UINT i = 0; i < HOST_COUNT(ids); ++i) {
    check_refused(E_ID, TN_TSK, ids[i]);
    check_refused_without_name(E_ID, TN_TSK, ids[i]);
  }
}

static void test_the_name_calls_refuse_a_null_name_before_a_missing_task(void) {
  check_refused_without_name(E_PAR, TN_TSK, CFN_MAX_TSKID);
  const ID id = create_task(TA_DSNAME, s_eight);
  check_refused_without_name(E_PAR, TN_TSK, id);
  check_name(TN_TSK, id, s_eight);
}

static void test_the_name_calls_refuse_a_task_that_does_not_exist(void) {
  check_refused(E_NOEXS, TN_TSK, CFN_MAX_TSKID);
  const ID id = create_task(TA_DSNAME, s_eight);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
  check_refused(E_NOEXS, TN_TSK, id);
}

static void test_the_name_calls_refuse_a_task_without_a_name(void) {
  check_refused(E_OBJ, TN_TSK, create_task(0, s_eight));
}

static void test_a_reused_task_id_does_not_show_the_old_name(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
  // The kernel gives a free ID again after the others.
  while (create_task(0, (const UB *)"") != id) {
  }
  check_refused(E_OBJ, TN_TSK, id);
}

static void test_tsk_self_names_the_calling_task_only_from_a_task(void) {
  create_task(TA_DSNAME, (const UB *)"other");
  const ID self = create_task(TA_DSNAME, (const UB *)"self");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(self, 0));
  check_refused(E_ID, TN_TSK, TSK_SELF); // No task runs yet
  host_set_current(self);
  check_name(TN_TSK, TSK_SELF, (const UB *)"self");
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, TSK_SELF, s_eight));
  check_name(TN_TSK, self, s_eight);

  const host_context_t entered = host_enter(TRUE, TRUE);
  check_refused(E_ID, TN_TSK, TSK_SELF);
  host_leave(entered);
}

static void
test_the_name_calls_work_in_an_isr_and_with_interrupts_disabled(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  for (UINT c = 0; c < 4; ++c) {
    const UB name[] = {(UB)('0' + c), '\0'};
    const host_context_t entered = host_enter((c & 1U) != 0, (c & 2U) != 0);
    TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, name));
    check_name(TN_TSK, id, name);
    TEST_ASSERT_EQUAL((c & 2U) == 0, host_interrupts_enabled());
    host_leave(entered);
    host_check_kernel_state();
  }
}

static void test_the_other_kinds_are_not_supported_yet(void) {
  static const UINT types[] = {TN_SEM, TN_FLG, TN_MBX, TN_MBF, TN_MTX,
                               TN_MPL, TN_MPF, TN_CYC, TN_ALM};
  for (UINT t = 0; t < HOST_COUNT(types); ++t) {
    check_refused(E_NOSPT, types[t], 1);
  }
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  RUN_TEST(test_td_ref_dsname_reads_the_name_a_task_was_created_with);
  RUN_TEST(test_td_ref_dsname_ends_a_name_of_eight_characters);
  RUN_TEST(test_td_set_dsname_replaces_the_whole_name);
  RUN_TEST(test_td_set_dsname_stops_reading_at_the_end_of_the_name);
  RUN_TEST(test_an_empty_name_is_a_name);
  RUN_TEST(test_the_name_calls_refuse_an_unknown_type);
  RUN_TEST(test_the_name_calls_check_the_id_before_the_name);
  RUN_TEST(test_the_name_calls_refuse_a_null_name_before_a_missing_task);
  RUN_TEST(test_the_name_calls_refuse_a_task_that_does_not_exist);
  RUN_TEST(test_the_name_calls_refuse_a_task_without_a_name);
  RUN_TEST(test_a_reused_task_id_does_not_show_the_old_name);
  RUN_TEST(test_tsk_self_names_the_calling_task_only_from_a_task);
  RUN_TEST(test_the_name_calls_work_in_an_isr_and_with_interrupts_disabled);
  RUN_TEST(test_the_other_kinds_are_not_supported_yet);
  return UNITY_END();
}
