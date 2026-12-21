/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_get_cfn() and tk_get_cfs(): the system configuration information, a table
// of names with a numeric array or a string each. The kernel defines the
// standard names that apply to it: the product name, the number of each kind of
// object, the number of subsystem priorities and the tick. A name that is not
// defined, or that has the other kind of data, is E_NOEXS. The calls read
// constant data and work in every context.

#include <limits.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

// CONST is empty in the preset that checks the declarations without it, so the
// name is passed as a plain UB pointer.
static UB *name(char *text) { return (UB *)text; }

static INT number(char *text) {
  W value = -1;
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, tk_get_cfn(name(text), &value, 1), text);
  return value;
}

static void test_the_number_of_each_object_is_the_configured_maximum(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_TSKID, number("TMaxTskId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_SEMID, number("TMaxSemId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_FLGID, number("TMaxFlgId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_MBXID, number("TMaxMbxId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_MTXID, number("TMaxMtxId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_MBFID, number("TMaxMbfId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_MPFID, number("TMaxMpfId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_MPLID, number("TMaxMplId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_CYCID, number("TMaxCycId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_ALMID, number("TMaxAlmId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_SSYID, number("TMaxSsyId"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_SSYPRI, number("TMaxSsyPri"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_REGDEV, number("TMaxRegDev"));
}

static void test_the_timer_period_is_the_tick_in_milliseconds(void) {
  TEST_ASSERT_EQUAL_INT(10, number("TTimPeriod"));
}

static void test_the_system_name_is_a_string(void) {
  UB text[32];
  for (UINT i = 0; i < sizeof text; ++i) {
    text[i] = 'x';
  }
  const INT length = tk_get_cfs(name("TSysName"), text, sizeof text);
  TEST_ASSERT_EQUAL_INT(12, length);
  TEST_ASSERT_EQUAL_STRING("tsukumo-core", (const char *)text);
}

// The names that the kernel has no counterpart for are not defined: a default
// stack size (a task brings its own stack), a protection level (there is none)
// and the parts of the device management that are not provided (the open
// devices and the requests, the event notification message buffer).
static void test_a_standard_name_without_a_counterpart_is_not_defined(void) {
  static char *const names[] = {"TSysStkSz", "TSVCLimit", "TMaxOpnDev",
                                "TMaxReqDev", "TDEvtMbfSz"};
  W value = 0;
  UB text[4];
  for (UINT i = 0; i < sizeof names / sizeof names[0]; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_NOEXS, tk_get_cfn(name(names[i]), &value, 1), names[i]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_NOEXS, tk_get_cfs(name(names[i]), text, sizeof text), names[i]);
  }
}

static void test_a_name_that_is_not_defined_is_e_noexs(void) {
  static char *const names[] = {"",         "Nothing",    "tmaxtskid",
                                "TMaxTskI", "TMaxTskIdd", "TMaxTskId "};
  W value = 77;
  for (UINT i = 0; i < sizeof names / sizeof names[0]; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_NOEXS, tk_get_cfn(name(names[i]), &value, 1), names[i]);
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(77, value, "a refused call wrote the array");
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfn(NULL, &value, 1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfs(NULL, (UB *)&value, 1));
  // The two lookups share their rule for a name that is nearly a name.
  UB text[16];
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfs(name("TSysNam"), text, 16));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfs(name("TSysNameX"), text, 16));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfs(name("tsysname"), text, 16));
}

// The specification leaves the call with the other kind of data undefined; the
// kernel answers that no information of the kind exists.
static void test_a_name_of_the_other_kind_of_data_is_e_noexs(void) {
  W value = 77;
  UB text[32];
  for (UINT i = 0; i < sizeof text; ++i) {
    text[i] = 'x';
  }
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfn(name("TSysName"), &value, 1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfs(name("TMaxTskId"), text, 32));
  TEST_ASSERT_EQUAL_INT_MESSAGE(77, value, "a refused call wrote the array");
  for (UINT i = 0; i < sizeof text; ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE('x', text[i], "a refused call wrote");
  }
}

// The count is returned even when the array is shorter; a max of 0 only
// counts, and the array is not written.
static void test_the_count_is_returned_when_the_array_is_too_short(void) {
  W values[2] = {-1, -1};
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxTskId"), values, 0));
  TEST_ASSERT_EQUAL_INT(-1, values[0]);
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxTskId"), values, 2));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_TSKID, values[0]);
  TEST_ASSERT_EQUAL_INT_MESSAGE(-1, values[1], "wrote past the count");
}

// A negative max or a NULL array stores nothing, as a max of 0 does: the
// specification defines neither.
static void test_a_negative_max_or_a_null_array_stores_nothing(void) {
  W value = -1;
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxTskId"), &value, -1));
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxTskId"), &value, INT_MIN));
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxTskId"), NULL, 1));
  TEST_ASSERT_EQUAL_INT(-1, value);
  UB text[16];
  for (UINT i = 0; i < sizeof text; ++i) {
    text[i] = 'x';
  }
  TEST_ASSERT_EQUAL_INT(12, tk_get_cfs(name("TSysName"), text, -1));
  TEST_ASSERT_EQUAL_INT(12, tk_get_cfs(name("TSysName"), NULL, 4));
  for (UINT i = 0; i < sizeof text; ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE('x', text[i],
                                   "a call that stores nothing wrote");
  }
}

// The string is copied up to max characters. A '\0' follows it when it is
// shorter than max; at max characters or more there is none, and the return
// value is still the length of the whole string.
static void
test_a_string_is_cut_at_max_and_ends_with_nul_only_if_it_fits(void) {
  static const char full[] = "tsukumo-core";
  UB text[16];
  for (INT max = 0; max <= 14; ++max) {
    for (UINT i = 0; i < sizeof text; ++i) {
      text[i] = 'x';
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(12, tk_get_cfs(name("TSysName"), text, max),
                                  "the length of the whole string");
    for (INT i = 0; i < max && i < 12; ++i) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE((UB)full[i], text[i],
                                     "a copied character");
    }
    if (max > 12) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(0, text[12], "the terminating NUL");
    }
    const INT written = max > 13 ? 13 : max;
    for (UINT i = (UINT)written; i < sizeof text; ++i) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE('x', text[i], "wrote past what was asked");
    }
  }
}

// Constant data: no context, state or interrupt flag matters.
static void test_both_calls_work_in_every_context(void) {
  W value = 0;
  UB text[16];
  TEST_ASSERT_EQUAL_INT(1,
                        tk_get_cfn(name("TMaxTskId"), &value, 1)); // No task.
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxSemId"), &value, 1));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_SEMID, value);
  TEST_ASSERT_EQUAL_INT(12, tk_get_cfs(name("TSysName"), text, sizeof text));
  host_leave(entered);
  UINT intsts;
  DI(intsts);
  TEST_ASSERT_EQUAL_INT(1, tk_get_cfn(name("TMaxFlgId"), &value, 1));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  EI(intsts);
}

void run_sysconf_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_the_number_of_each_object_is_the_configured_maximum);
  RUN_TEST(test_the_timer_period_is_the_tick_in_milliseconds);
  RUN_TEST(test_the_system_name_is_a_string);
  RUN_TEST(test_a_standard_name_without_a_counterpart_is_not_defined);
  RUN_TEST(test_a_name_that_is_not_defined_is_e_noexs);
  RUN_TEST(test_a_name_of_the_other_kind_of_data_is_e_noexs);
  RUN_TEST(test_the_count_is_returned_when_the_array_is_too_short);
  RUN_TEST(test_a_negative_max_or_a_null_array_stores_nothing);
  RUN_TEST(test_a_string_is_cut_at_max_and_ends_with_nul_only_if_it_fits);
  RUN_TEST(test_both_calls_work_in_every_context);
}
