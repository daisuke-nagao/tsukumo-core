/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_get_cfn() and tk_get_cfs() on the target: the values the program reads are
// the ones the kernel was built with, a name that is not defined is E_NOEXS,
// and the calls work in a handler of the task-independent portion. The rules
// for max, the NUL and the kind of data are checked by the PC unit tests
// (test_sysconf.c).

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

static INT number(const char *name) {
  W value = -1;
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, tk_get_cfn((UB *)name, &value, 1), name);
  return value;
}

static void the_numbers_are_the_limits_the_kernel_was_built_with(void) {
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
  TEST_ASSERT_EQUAL_INT(CFN_MAX_OPNDEV, number("TMaxOpnDev"));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_REQDEV, number("TMaxReqDev"));
}

// tk_dly_tsk(1) started in the middle of a tick ends at the second tick edge
// after it, which is between one and two ticks away. TTimPeriod is the length
// of that tick in milliseconds. A stalled host only makes a wait longer, so
// every sample must last more than a tick and the shortest must last less than
// two.
static void the_timer_period_is_the_length_of_the_tick(void) {
  enum { SAMPLES = 5 };
  const UW period_mtime = (UW)number("TTimPeriod") * TEST_MTIME_PER_MS;
  UW shortest = ~(UW)0;
  for (UINT i = 0; i < SAMPLES; ++i) {
    const UW start = test_mtime_mid_tick();
    TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
    const UW elapsed = test_mtime() - start;
    TEST_ASSERT_GREATER_THAN_UINT32(period_mtime, elapsed);
    if (elapsed < shortest) {
      shortest = elapsed;
    }
  }
  TEST_ASSERT_LESS_THAN_UINT32(2 * period_mtime, shortest);
}

static void the_system_name_is_read_as_a_string(void) {
  UB text[32];
  for (UINT i = 0; i < sizeof text; ++i) {
    text[i] = 'x';
  }
  TEST_ASSERT_EQUAL_INT(12, tk_get_cfs((UB *)"TSysName", text, 32));
  TEST_ASSERT_EQUAL_STRING("tsukumo-core", (const char *)text);
}

static void a_name_that_is_not_defined_is_e_noexs(void) {
  W value;
  UB text[4];
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_cfn((UB *)"TSVCLimit", &value, 1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS,
                        tk_get_cfs((UB *)"TSysStkSz", text, sizeof text));
}

static volatile INT s_number;
static volatile INT s_length;
static volatile UINT s_calls;

static void sysconf_handler(void *exinf) {
  (void)exinf;
  W value = -1;
  UB text[16];
  s_number = tk_get_cfn((UB *)"TMaxTskId", &value, 1) == 1 ? value : -1;
  s_length = tk_get_cfs((UB *)"TSysName", text, sizeof text);
  s_calls = s_calls + 1;
}

static void the_calls_work_in_a_handler_of_the_task_independent_portion(void) {
  s_calls = 0;
  s_number = s_length = E_SYS;
  const ID almid =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)sysconf_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL_INT(CFN_MAX_TSKID, s_number);
  TEST_ASSERT_EQUAL_INT(12, s_length);
}

static const test_case_t s_cases[] = {
    CASE(the_numbers_are_the_limits_the_kernel_was_built_with),
    CASE(the_timer_period_is_the_length_of_the_tick),
    CASE(the_system_name_is_read_as_a_string),
    CASE(a_name_that_is_not_defined_is_e_noexs),
    CASE(the_calls_work_in_a_handler_of_the_task_independent_portion),
};

TEST_SUITE_MAIN("sysconf", s_cases, 5000)
