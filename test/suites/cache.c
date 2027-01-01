/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// SetCacheMode() and ControlCache() on the target, which has no cache. The
// calls return the size of an area of RAM, leave its contents as they were,
// and refuse the write-back and write-through modes, which the profile does not
// offer. They also work in a handler of the task-independent portion. The size
// checks and the mode rows are checked by the PC unit tests (test_cache.c).

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

static unsigned char s_area[64];

static void fill_area(void) {
  for (UINT i = 0; i < sizeof s_area; ++i) {
    s_area[i] = (unsigned char)(i * 7 + 1);
  }
}

static BOOL area_is_intact(void) {
  for (UINT i = 0; i < sizeof s_area; ++i) {
    if (s_area[i] != (unsigned char)(i * 7 + 1)) {
      return FALSE;
    }
  }
  return TRUE;
}

static void the_calls_return_the_size_of_an_area_and_keep_its_contents(void) {
  fill_area();
  TEST_ASSERT_EQUAL(sizeof s_area, SetCacheMode(s_area, sizeof s_area, CM_OFF));
  TEST_ASSERT_EQUAL(sizeof s_area,
                    ControlCache(s_area, sizeof s_area, CC_FLUSH));
  TEST_ASSERT_EQUAL(sizeof s_area,
                    ControlCache(s_area, sizeof s_area, CC_INVALIDATE));
  TEST_ASSERT_EQUAL(sizeof s_area, ControlCache(s_area, sizeof s_area,
                                                CC_FLUSH | CC_INVALIDATE));
  TEST_ASSERT_TRUE_MESSAGE(area_is_intact(), "a call changed the area");
}

static void write_back_and_write_through_are_refused(void) {
  TEST_ASSERT_EQUAL(E_NOSPT, SetCacheMode(s_area, sizeof s_area, CM_WB));
  TEST_ASSERT_EQUAL(E_NOSPT, SetCacheMode(s_area, sizeof s_area, CM_WT));
  TEST_ASSERT_EQUAL(E_PAR, SetCacheMode(s_area, 0, CM_OFF));
  TEST_ASSERT_EQUAL(E_PAR, ControlCache(s_area, 0, CC_FLUSH));
}

// The calls take the first 4 GiB, which are all of the addresses on RV32 and
// hold the RAM and the devices of every board on RV64. Neither call touches the
// area, so nothing has to be there.
static void an_area_that_passes_4_gib_is_refused(void) {
  TEST_ASSERT_EQUAL(16, SetCacheMode((void *)0xfffffff0u, 16, CM_OFF));
  TEST_ASSERT_EQUAL(16, ControlCache((void *)0xfffffff0u, 16, CC_FLUSH));
  const tkm_ureg refused[] = {
      0xfffffff1u,
#if __riscv_xlen == 64
      (UD)1 << 32,
      ((UD)1 << 32) + 0x1000,
      (UD)1 << 63,
#endif
  };
  for (UINT i = 0; i < sizeof refused / sizeof refused[0]; ++i) {
    TEST_ASSERT_EQUAL(E_PAR, SetCacheMode((void *)refused[i], 16, CM_OFF));
    TEST_ASSERT_EQUAL(E_PAR, ControlCache((void *)refused[i], 16, CC_FLUSH));
  }
}

static volatile SZ s_set_result;
static volatile SZ s_control_result;
static volatile UINT s_calls;

static void cache_handler(void *exinf) {
  (void)exinf;
  s_set_result = SetCacheMode(s_area, sizeof s_area, CM_OFF);
  s_control_result = ControlCache(s_area, sizeof s_area, CC_FLUSH);
  s_calls = s_calls + 1;
}

static void the_calls_work_in_a_handler_of_the_task_independent_portion(void) {
  s_calls = 0;
  s_set_result = s_control_result = E_SYS;
  const ID almid =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)cache_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL(sizeof s_area, s_set_result);
  TEST_ASSERT_EQUAL(sizeof s_area, s_control_result);
}

static const test_case_t s_cases[] = {
    CASE(the_calls_return_the_size_of_an_area_and_keep_its_contents),
    CASE(write_back_and_write_through_are_refused),
    CASE(an_area_that_passes_4_gib_is_refused),
    CASE(the_calls_work_in_a_handler_of_the_task_independent_portion),
};

TEST_SUITE_MAIN("cache", s_cases, 5000)
