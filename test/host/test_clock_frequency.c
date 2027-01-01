/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The conversions between counts of the machine timer and time, at the
// frequency of the board: the ns of ofs, and the counts of WaitUsec() and
// WaitNsec(). The expected values are numbers, not the kernel's formula.

#include <stdint.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

#if TKM_BOARD_MTIME_FREQUENCY == 10000000
#define AT_BOARD(at_10m, at_1m, at_3m) (at_10m)
#elif TKM_BOARD_MTIME_FREQUENCY == 1000000
#define AT_BOARD(at_10m, at_1m, at_3m) (at_1m)
#elif TKM_BOARD_MTIME_FREQUENCY == 3276800
#define AT_BOARD(at_10m, at_1m, at_3m) (at_3m)
#else
#error "no expected values for this frequency"
#endif

static void run_a_task(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static UD moved_during(void (*wait)(UW), UW time, UD start, UD step) {
  host_mtime = start;
  host_mtime_step = step;
  wait(time);
  host_mtime_step = 0;
  return host_mtime - start;
}

static void test_ofs_is_the_ns_of_the_counts_since_the_tick(void) {
  static const struct {
    UW counts;
    UW ofs;
  } rows[] = {
      {0, 0},
      {1, AT_BOARD(100, 1000, 305)},
      {2, AT_BOARD(200, 2000, 610)},
      {HOST_TICK - 1, AT_BOARD(9999900, 9999000, 9999694)},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    run_a_task();
    host_mtime = 5 * (UD)HOST_TICK + rows[i].counts;
    SYSTIM tim = {.hi = 0x55555555, .lo = 0xaaaaaaaau};
    UW ofs = 0xaaaaaaaau;
    TEST_ASSERT_EQUAL(E_OK, td_get_otm(&tim, &ofs));
    TEST_ASSERT_EQUAL_INT32(0, tim.hi);
    TEST_ASSERT_EQUAL_UINT32(50, tim.lo);
    TEST_ASSERT_EQUAL_UINT32(rows[i].ofs, ofs);
    SYSTIM_U tim_u = 0x55555555;
    ofs = 0xaaaaaaaau;
    TEST_ASSERT_EQUAL(E_OK, td_get_otm_u(&tim_u, &ofs));
    TEST_ASSERT_EQUAL_INT64(50000, tim_u);
    TEST_ASSERT_EQUAL_UINT32(rows[i].ofs, ofs);
  }
}

static void test_waits_last_the_time_rounded_up_to_whole_counts(void) {
  static const struct {
    const char *name;
    void (*wait)(UW);
    UW time;
    UD counts;
  } rows[] = {
      {"1 us", WaitUsec, 1, AT_BOARD(10, 1, 4)},
      {"625 us", WaitUsec, 625, AT_BOARD(6250, 625, 2048)},
      {"999 us", WaitUsec, 999, AT_BOARD(9990, 999, 3274)},
      {"100 s", WaitUsec, 100000000,
       AT_BOARD(1000000000, 100000000, 327680000)},
      {"1 ns", WaitNsec, 1, AT_BOARD(1, 1, 1)},
      {"100 ns", WaitNsec, 100, AT_BOARD(1, 1, 1)},
      {"101 ns", WaitNsec, 101, AT_BOARD(2, 1, 1)},
      {"306 ns", WaitNsec, 306, AT_BOARD(4, 1, 2)},
      {"1000 ns", WaitNsec, 1000, AT_BOARD(10, 1, 4)},
      {"1001 ns", WaitNsec, 1001, AT_BOARD(11, 2, 4)},
      {"625 us in ns", WaitNsec, 625000, AT_BOARD(6250, 625, 2048)},
      {"4294967200 ns", WaitNsec, 4294967200u,
       AT_BOARD(42949672, 4294968, 14073749)},
      {"4294967201 ns", WaitNsec, 4294967201u,
       AT_BOARD(42949673, 4294968, 14073749)},
      {"4294967295 ns", WaitNsec, 4294967295u,
       AT_BOARD(42949673, 4294968, 14073749)},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    run_a_task();
    const UD counts = rows[i].counts;
    TEST_ASSERT_EQUAL_UINT64_MESSAGE(
        3 * counts, moved_during(rows[i].wait, rows[i].time, 0, counts),
        rows[i].name);
    TEST_ASSERT_EQUAL_UINT64_MESSAGE(
        2 * (counts + 1),
        moved_during(rows[i].wait, rows[i].time, 0, counts + 1), rows[i].name);
  }
}

void run_clock_frequency_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_ofs_is_the_ns_of_the_counts_since_the_tick);
  RUN_TEST(test_waits_last_the_time_rounded_up_to_whole_counts);
}
