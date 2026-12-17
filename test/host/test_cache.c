/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// SetCacheMode() and ControlCache() on a target with no cache. ControlCache()
// does nothing and returns the size of the area. SetCacheMode() can only set
// CM_OFF, since the cache is off already; the write-back and write-through
// modes, which the profile does not offer, are E_NOSPT. Neither call touches
// the machine, and both work in every context.

#include <limits.h>
#include <stdint.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static void *at(uintptr_t address) { return (void *)address; }

static void test_both_calls_return_the_size_of_the_area_they_handled(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  static const SZ sizes[] = {1, 32, 4096, INT_MAX};
  for (UINT i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
    TEST_ASSERT_EQUAL(sizes[i],
                      SetCacheMode(at(0x80000000u), sizes[i], CM_OFF));
    TEST_ASSERT_EQUAL(
        sizes[i], SetCacheMode(at(0x80000000u), sizes[i], CM_OFF | CM_CONT));
    TEST_ASSERT_EQUAL(sizes[i],
                      ControlCache(at(0x80000000u), sizes[i], CC_FLUSH));
    TEST_ASSERT_EQUAL(sizes[i],
                      ControlCache(at(0x80000000u), sizes[i], CC_INVALIDATE));
    TEST_ASSERT_EQUAL(sizes[i], ControlCache(at(0x80000000u), sizes[i],
                                             CC_FLUSH | CC_INVALIDATE));
  }
}

static void test_the_last_byte_of_the_address_space_is_in_an_area(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(0x100, SetCacheMode(at(0xffffff00u), 0x100, CM_OFF));
  TEST_ASSERT_EQUAL(0x100, ControlCache(at(0xffffff00u), 0x100, CC_FLUSH));
  TEST_ASSERT_EQUAL(1, ControlCache(at(0xffffffffu), 1, CC_FLUSH));
  TEST_ASSERT_EQUAL(E_PAR, SetCacheMode(at(0xffffff00u), 0x101, CM_OFF));
  TEST_ASSERT_EQUAL(E_PAR, ControlCache(at(0xffffff00u), 0x101, CC_FLUSH));
  TEST_ASSERT_EQUAL(E_PAR, ControlCache(at(0xffffffffu), 2, CC_FLUSH));
}

static void test_a_size_below_1_is_e_par_before_the_mode_is_looked_at(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  static const SZ sizes[] = {0, -1, INT_MIN};
  // Address 0 is where a size of 0 would look like the whole address space.
  static const uintptr_t addresses[] = {0, 0x80000000u};
  for (UINT a = 0; a < sizeof addresses / sizeof addresses[0]; ++a) {
    void *addr = at(addresses[a]);
    for (UINT i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
      TEST_ASSERT_EQUAL(E_PAR, SetCacheMode(addr, sizes[i], CM_OFF));
      TEST_ASSERT_EQUAL(E_PAR, SetCacheMode(addr, sizes[i], CM_WB));
      TEST_ASSERT_EQUAL(E_PAR, SetCacheMode(addr, sizes[i], 0x8000));
      TEST_ASSERT_EQUAL(E_PAR, ControlCache(addr, sizes[i], CC_FLUSH));
      TEST_ASSERT_EQUAL(E_PAR, ControlCache(addr, sizes[i], 0x8000));
    }
  }
}

static void test_set_cache_mode_refuses_modes_that_the_target_cannot_set(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  static const struct {
    UINT mode;
    ER result;
  } rows[] = {
      {CM_WB, E_NOSPT},
      {CM_WT, E_NOSPT},
      {CM_WB | CM_CONT, E_NOSPT},
      {CM_WT | CM_CONT, E_NOSPT},
      // Both cache modes at once name no mode.
      {CM_WB | CM_WT, E_PAR},
      {CM_WB | CM_WT | CM_CONT, E_PAR},
      // A mode of the implementation that this one does not have.
      {0x8000, E_NOSPT},
      {CM_OFF | 0x8000, E_NOSPT},
      {CM_WB | 0x8000, E_NOSPT},
      // An unknown bit is looked at before the two cache modes together.
      {CM_WB | CM_WT | 0x8000, E_NOSPT},
      // Bits next to the known ones are unknown too.
      {0x4, E_NOSPT},
      {0x20, E_NOSPT},
  };
  for (UINT i = 0; i < sizeof rows / sizeof rows[0]; ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].result,
                              SetCacheMode(at(0x80000000u), 64, rows[i].mode),
                              "SetCacheMode()");
  }
}

static void test_control_cache_refuses_a_mode_without_a_known_control(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(E_PAR, ControlCache(at(0x80000000u), 64, 0));
  TEST_ASSERT_EQUAL(E_NOSPT, ControlCache(at(0x80000000u), 64, 0x8000));
  TEST_ASSERT_EQUAL(E_NOSPT,
                    ControlCache(at(0x80000000u), 64, CC_FLUSH | 0x8000));
  // Bits next to the known ones, and a bit of SetCacheMode, are unknown too.
  TEST_ASSERT_EQUAL(E_NOSPT, ControlCache(at(0x80000000u), 64, 0x4));
  TEST_ASSERT_EQUAL(E_NOSPT, ControlCache(at(0x80000000u), 64, CM_CONT));
}

typedef enum {
  CTX_TASK,
  CTX_ISR,
  CTX_ISR_INTERRUPTS_OFF,
  CTX_NO_TASK
} context_t;

static void test_the_calls_touch_no_hardware_and_work_in_every_context(void) {
  for (context_t context = CTX_TASK; context <= CTX_NO_TASK; ++context) {
    host_reset();
    if (context != CTX_NO_TASK) {
      host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    }
    host_context_t entered = {0};
    if (context == CTX_ISR || context == CTX_ISR_INTERRUPTS_OFF) {
      entered = host_enter(TRUE, context == CTX_ISR_INTERRUPTS_OFF);
    } else if (context == CTX_NO_TASK) {
      entered = host_enter(FALSE, FALSE);
    }
    const BOOL interrupts_before = host_interrupts_enabled();
    TEST_ASSERT_EQUAL(64, SetCacheMode(at(0x80000000u), 64, CM_OFF));
    TEST_ASSERT_EQUAL(64, ControlCache(at(0x80000000u), 64, CC_FLUSH));
    TEST_ASSERT_EQUAL(interrupts_before, host_interrupts_enabled());
    TEST_ASSERT_EQUAL_UINT(0, host_log_count);
    if (context != CTX_TASK) {
      host_leave(entered);
    }
  }
}

void run_cache_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_both_calls_return_the_size_of_the_area_they_handled);
  RUN_TEST(test_the_last_byte_of_the_address_space_is_in_an_area);
  RUN_TEST(test_a_size_below_1_is_e_par_before_the_mode_is_looked_at);
  RUN_TEST(test_set_cache_mode_refuses_modes_that_the_target_cannot_set);
  RUN_TEST(test_control_cache_refuses_a_mode_without_a_known_control);
  RUN_TEST(test_the_calls_touch_no_hardware_and_work_in_every_context);
}
