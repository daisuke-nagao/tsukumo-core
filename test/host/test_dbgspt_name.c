/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The DS object name calls without object names (TKM_USE_DSNAME is 0, and the
// create calls refuse TA_DSNAME). test_dsname.c has the calls with them. Here
// td_ref_dsname() and td_set_dsname() answer E_NOSPT for every object, as the
// reference implementation does without object names, and change nothing.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { NAME_SIZE = 9, SENTINEL = 0x5a };

// Every type of the specification, the reserved one, and numbers that name no
// type; an object that exists, one that does not, and IDs out of range.
static const UINT types[] = {0,      TN_TSK, TN_SEM, TN_FLG,  TN_MBX,
                             TN_MBF, TN_POR, TN_MTX, TN_MPL,  TN_MPF,
                             TN_CYC, TN_ALM, 0x0c,   UINT_MAX};

static void
test_the_name_calls_are_not_supported_for_any_object_or_context(void) {
  host_reset();
  const ID task = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(task);
  const ID sem = tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, sem);
  const ID ids[] = {task, sem, CFN_MAX_TSKID, 0, -1, INT_MAX, INT_MIN};
  host_snapshot_t before;
  host_take_snapshot(&before);

  for (UINT c = 0; c < 4; ++c) {
    const host_context_t entered = host_enter((c & 1U) != 0, (c & 2U) != 0);
    for (UINT t = 0; t < HOST_COUNT(types); ++t) {
      for (UINT i = 0; i < HOST_COUNT(ids); ++i) {
        char where[80];
        snprintf(where, sizeof where, "context %u, type %u, ID %d", c,
                 (unsigned)types[t], (int)ids[i]);
        UB name[NAME_SIZE];
        memset(name, SENTINEL, sizeof name);
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            E_NOSPT, td_ref_dsname(types[t], ids[i], name), where);
        for (UINT b = 0; b < NAME_SIZE; ++b) {
          TEST_ASSERT_EQUAL_UINT8_MESSAGE(SENTINEL, name[b], where);
        }
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            E_NOSPT, td_set_dsname(types[t], ids[i], (CONST UB *)"abc_123"),
            where);
      }
    }
    // The reference implementation answers before it looks at the arguments.
    TEST_ASSERT_EQUAL_INT(E_NOSPT, td_ref_dsname(TN_TSK, task, NULL));
    TEST_ASSERT_EQUAL_INT(E_NOSPT, td_set_dsname(TN_TSK, task, NULL));
    host_leave(entered);
  }
  host_assert_unchanged(&before, "the DS name calls");
  host_check_kernel_state();
}

void run_dbgspt_name_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_the_name_calls_are_not_supported_for_any_object_or_context);
}
