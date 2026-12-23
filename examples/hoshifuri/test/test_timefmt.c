/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <unity.h>

#include "timefmt.h"

enum { JST_OFFSET_S = 9 * 3600 };

// time_t is 32-bit on some hosts and the MSVC gmtime rejects large values.
static int gmtime64(int64_t t, struct tm *out) {
#ifdef _WIN32
  __time64_t tt = (__time64_t)t;
  return _gmtime64_s(out, &tt);
#else
  time_t tt = (time_t)t;
  return gmtime_r(&tt, out) ? 0 : -1;
#endif
}

void setUp(void) {}
void tearDown(void) {}

// Deterministic xorshift64 so that a failure reproduces.
static uint64_t rng_state = 0x9E3779B97F4A7C15ull;
static uint64_t next_random(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 7;
  rng_state ^= rng_state << 17;
  return rng_state;
}

static SYSTIM systim_of(uint64_t ms) {
  SYSTIM t;
  t.hi = (W)(uint32_t)(ms >> 32);
  t.lo = (UW)(uint32_t)ms;
  return t;
}

static uint64_t value_of(UW hi, UW lo) { return ((uint64_t)hi << 32) | lo; }

static void check_div64(uint64_t v, UW divisor) {
  UW hi = (UW)(v >> 32), lo = (UW)v;
  UW rem = tf_div64(&hi, &lo, divisor);
  char msg[96];
  snprintf(msg, sizeof msg, "v=%llu divisor=%u", (unsigned long long)v,
           (unsigned)divisor);
  TEST_ASSERT_EQUAL_UINT64_MESSAGE(v / divisor, value_of(hi, lo), msg);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)(v % divisor), rem, msg);
}

void test_div64_agrees_with_native_division_for_any_value_and_divisor(void) {
  static const UW fixed[] = {1,       2,        3,        1000,
                             1000000, 0xFFFFFF, 0x800000, 0x1000000 - 2};
  static const uint64_t edges[] = {0,
                                   1,
                                   999,
                                   1000,
                                   0xFFFFFFFFull,
                                   0x100000000ull,
                                   0xFFFFFFFF00000000ull,
                                   0xFFFFFFFFFFFFFFFFull};
  for (size_t i = 0; i < sizeof edges / sizeof edges[0]; i++)
    for (size_t j = 0; j < sizeof fixed / sizeof fixed[0]; j++)
      check_div64(edges[i], fixed[j]);

  for (int n = 0; n < 6000; n++) {
    uint64_t v = next_random();
    switch (n % 4) {
    case 0:
      v &= 0xFFFFFFFFull;
      break; // hi = 0
    case 1:
      v |= 0xFFFFFFFF00000000ull;
      break; // hi = 0xFFFFFFFF
    case 2:
      v >>= (next_random() % 64);
      break; // any magnitude
    default:
      break;
    }
    UW divisor = (n % 3 == 0)
                     ? fixed[(n / 3) % (sizeof fixed / sizeof fixed[0])]
                     : (UW)(next_random() % 0xFFFFFF) + 1;
    check_div64(v, divisor);
  }
}

static void expect_jst(uint64_t utc_ms, const char *expected) {
  SYSTIM t = systim_of(utc_ms);
  char out[20];
  memset(out, 'x', sizeof out);
  tf_format_jst(&t, out);
  TEST_ASSERT_EQUAL_STRING(expected, out);
}

void test_format_jst_matches_the_host_calendar_for_1970_to_2105(void) {
  // The seconds plus the JST offset must still fit in 32 bits.
  const uint64_t max_s = 0xFFFFFFFFull - JST_OFFSET_S;
  for (int n = 0; n < 6000; n++) {
    uint64_t s = next_random() % (max_s + 1);
    if (n == 0)
      s = 0;
    if (n == 1)
      s = max_s;
    uint64_t ms = s * 1000 + (next_random() % 1000);

    struct tm tmv;
    TEST_ASSERT_EQUAL_INT(0, gmtime64((int64_t)(s + JST_OFFSET_S), &tmv));
    char expected[20];
    snprintf(expected, sizeof expected, "%04d-%02d-%02d %02d:%02d:%02d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour,
             tmv.tm_min, tmv.tm_sec);

    SYSTIM t = systim_of(ms);
    char out[20];
    tf_format_jst(&t, out);
    char msg[64];
    snprintf(msg, sizeof msg, "utc_ms=%llu", (unsigned long long)ms);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, out, msg);
  }
}

void test_format_jst_epoch_is_nine_in_the_morning(void) {
  expect_jst(0, "1970-01-01 09:00:00");
}

void test_format_jst_crosses_the_new_year_at_utc_1500(void) {
  // 2025-12-31 15:00:00 UTC
  expect_jst(1767193200000ull, "2026-01-01 00:00:00");
}

void test_format_jst_knows_2024_and_2000_leap_days_but_not_2100(void) {
  expect_jst(1709164800000ull - 9 * 3600000ull, "2024-02-29 00:00:00");
  expect_jst(951782400000ull - 9 * 3600000ull + 12 * 3600000ull,
             "2000-02-29 12:00:00");
  // 2100-02-28 23:59:59 JST plus one second: 2100 is not a leap year.
  expect_jst(4107542399000ull - 9 * 3600000ull + 1000, "2100-03-01 00:00:00");
}

void test_format_jst_drops_the_milliseconds(void) {
  expect_jst(999, "1970-01-01 09:00:00");
  expect_jst(1767193200000ull + 999, "2026-01-01 00:00:00");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_div64_agrees_with_native_division_for_any_value_and_divisor);
  RUN_TEST(test_format_jst_matches_the_host_calendar_for_1970_to_2105);
  RUN_TEST(test_format_jst_epoch_is_nine_in_the_morning);
  RUN_TEST(test_format_jst_crosses_the_new_year_at_utc_1500);
  RUN_TEST(test_format_jst_knows_2024_and_2000_leap_days_but_not_2100);
  RUN_TEST(test_format_jst_drops_the_milliseconds);
  return UNITY_END();
}
