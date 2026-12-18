/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_get_cfn() when an application changes the limits of the build. The build
// of this executable gives every CFN_MAX_*ID a value of its own, so a name that
// reports the limit of another object shows. The default limits repeat (16
// four times, 8 four times, 4 three times), which test_sysconf.c cannot tell
// apart.

#include <tk/tkernel.h>
#include <unity.h>

void setUp(void) {}
void tearDown(void) {}

static INT number(char *name) {
  W value = -1;
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, tk_get_cfn((UB *)name, &value, 1), name);
  return value;
}

static void test_each_name_reports_the_limit_of_its_own_object(void) {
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

// The fifteen limits of this build differ, so the check above is not vacuous.
static void test_the_limits_of_this_build_are_all_different(void) {
  static char *const names[] = {
      "TMaxTskId", "TMaxSemId",  "TMaxFlgId",  "TMaxMbxId",  "TMaxMtxId",
      "TMaxMbfId", "TMaxMpfId",  "TMaxMplId",  "TMaxCycId",  "TMaxAlmId",
      "TMaxSsyId", "TMaxSsyPri", "TMaxRegDev", "TMaxOpnDev", "TMaxReqDev"};
  enum { COUNT = sizeof names / sizeof names[0] };
  for (UINT i = 0; i < COUNT; ++i) {
    for (UINT j = i + 1; j < COUNT; ++j) {
      TEST_ASSERT_NOT_EQUAL_MESSAGE(number(names[i]), number(names[j]),
                                    names[j]);
    }
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_each_name_reports_the_limit_of_its_own_object);
  RUN_TEST(test_the_limits_of_this_build_are_all_different);
  return UNITY_END();
}
