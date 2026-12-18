/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// SetOBJNAME stores an object name of up to four ASCII characters in the
// variable that is an exinf. It is a macro of the public header, so these
// tests use it as an application does, on the exinf of a T_CTSK, and look at
// the bytes that it leaves.

#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

// A variable between two guards, so that a store too wide or misplaced shows.
typedef struct {
  UW before;
  UW exinf;
  UW after;
} Guarded;

static Guarded fresh(void) {
  return (Guarded){
      .before = 0xA5A5A5A5, .exinf = 0xFFFFFFFF, .after = 0x5A5A5A5A};
}

static void expect_bytes(const char *expected, const Guarded *g) {
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xA5A5A5A5, g->before, "before the variable");
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x5A5A5A5A, g->after, "after the variable");
  TEST_ASSERT_EQUAL_MEMORY(expected, &g->exinf, 4);
}

static void test_a_name_of_four_characters_is_the_exinf_in_order(void) {
  Guarded g = fresh();
  SetOBJNAME(g.exinf, (const UB *)"TEST");
  expect_bytes("TEST", &g);
}

static void test_a_name_of_four_characters_is_the_exinf_of_a_task(void) {
  T_CTSK ctsk;
  memset(&ctsk, 0xFF, sizeof ctsk);
  SetOBJNAME(ctsk.exinf, "TEST");
  TEST_ASSERT_EQUAL_MEMORY("TEST", &ctsk.exinf, 4);
}

// The exinf of a task is a pointer: wider than four bytes on the host. The
// macro writes the first four bytes and no more, also for a short name, whose
// padding would otherwise reach the rest.
static void test_a_variable_wider_than_four_bytes_keeps_its_other_bytes(void) {
  T_CTSK ctsk;
  memset(&ctsk, 0xFF, sizeof ctsk);
  SetOBJNAME(ctsk.exinf, "AB");
  TEST_ASSERT_EQUAL_MEMORY("AB\0", &ctsk.exinf, 4);
  const UB *bytes = (const UB *)&ctsk.exinf;
  for (size_t i = 4; i < sizeof ctsk.exinf; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, bytes[i], "a byte past the fourth");
  }
}

static void test_a_shorter_name_is_padded_with_nul_and_reads_no_further(void) {
  // The bytes after the NUL differ from the pad, so a copy of four bytes
  // whatever the length would show them.
  static const UB name[] = {'A', 'B', '\0', 'X', 'Y', 'Z'};
  Guarded g = fresh();
  SetOBJNAME(g.exinf, name);
  expect_bytes("AB\0", &g);
}

static void test_an_empty_name_clears_the_exinf(void) {
  Guarded g = fresh();
  SetOBJNAME(g.exinf, (const UB *)"");
  expect_bytes("\0\0\0", &g);
}

static void test_the_first_four_characters_of_a_longer_name_are_taken(void) {
  Guarded g = fresh();
  SetOBJNAME(g.exinf, (const UB *)"LONGER");
  expect_bytes("LONG", &g);
}

static const UB *count_call(const UB *name, int *calls) {
  ++*calls;
  return name;
}

static void test_the_name_is_evaluated_once(void) {
  Guarded g = fresh();
  int calls = 0;
  SetOBJNAME(g.exinf, count_call((const UB *)"ONCE", &calls));
  TEST_ASSERT_EQUAL_INT(1, calls);
  expect_bytes("ONCE", &g);
}

static void test_the_macro_is_one_statement_of_an_if_and_else(void) {
  Guarded g = fresh();
  volatile int yes = 1;
  if (yes)
    SetOBJNAME(g.exinf, (const UB *)"THEN");
  else
    SetOBJNAME(g.exinf, (const UB *)"ELSE");
  expect_bytes("THEN", &g);
  yes = 0;
  if (yes)
    SetOBJNAME(g.exinf, (const UB *)"THEN");
  else
    SetOBJNAME(g.exinf, (const UB *)"ELSE");
  expect_bytes("ELSE", &g);
}

void run_objname_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_name_of_four_characters_is_the_exinf_in_order);
  RUN_TEST(test_a_name_of_four_characters_is_the_exinf_of_a_task);
  RUN_TEST(test_a_variable_wider_than_four_bytes_keeps_its_other_bytes);
  RUN_TEST(test_a_shorter_name_is_padded_with_nul_and_reads_no_further);
  RUN_TEST(test_an_empty_name_clears_the_exinf);
  RUN_TEST(test_the_first_four_characters_of_a_longer_name_are_taken);
  RUN_TEST(test_the_name_is_evaluated_once);
  RUN_TEST(test_the_macro_is_one_statement_of_an_if_and_else);
}
