/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The system memory allocation library: Kmalloc, Kcalloc, Krealloc and Kfree.
// The allocator is the variable-size memory pool, which has its own tests, so
// these tests check what the library adds and promises: the sizes and
// addresses of the blocks, the contents that Krealloc keeps, the NULL results,
// and that all the memory comes back when it is freed. The last is a model
// test: a long run of random calls against a table of what each block holds.

#include <limits.h>
#include <stdint.h>

#include <sys/config.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

// The pool of the library lives in a static of the kernel, which host_reset()
// does not know of.
extern ID tkmc_kmalloc_pool;

// The area holds one block of at most this many bytes: the pool and the block
// each take a header of 8 bytes.
enum { LARGEST = TKM_KMALLOC_SIZE - 16 };

static void start(void) {
  tkmc_kmalloc_pool = 0;
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static void fill(void *block, UB value, size_t size) {
  UB *bytes = block;
  for (size_t i = 0; i < size; ++i) {
    bytes[i] = value;
  }
}

static void expect_filled(const void *block, UB value, size_t size,
                          const char *what) {
  const UB *bytes = block;
  for (size_t i = 0; i < size; ++i) {
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(value, bytes[i], what);
  }
}

// ---- Kmalloc
// -----------------------------------------------------------------

static void test_a_block_of_the_whole_area_is_the_largest_one(void) {
  start();
  void *whole = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL(whole);
  TEST_ASSERT_NULL_MESSAGE(Kmalloc(1), "the area is used up");
  Kfree(whole);
  TEST_ASSERT_NULL(Kmalloc(LARGEST + 1));
  TEST_ASSERT_NULL(Kmalloc(SIZE_MAX));
  void *again = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL_MESSAGE(again, "the freed area was not recovered");
}

static void test_kmalloc_of_zero_bytes_is_null(void) {
  start();
  TEST_ASSERT_NULL(Kmalloc(0));
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST), "a call of 0 took memory");
}

static void test_a_block_is_a_multiple_of_8_and_holds_the_bytes_asked(void) {
  start();
  static const size_t sizes[] = {1, 2, 7, 8, 9, 15, 16, 17, 100};
  void *blocks[sizeof sizes / sizeof sizes[0]];
  for (UINT i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
    blocks[i] = Kmalloc(sizes[i]);
    TEST_ASSERT_NOT_NULL(blocks[i]);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, (uintptr_t)blocks[i] % 8, "alignment");
    fill(blocks[i], (UB)(0x10 + i), sizes[i]);
  }
  // No block overwrote another one.
  for (UINT i = 0; i < sizeof sizes / sizeof sizes[0]; ++i) {
    expect_filled(blocks[i], (UB)(0x10 + i), sizes[i], "a block was clobbered");
  }
}

// ---- Kcalloc
// -----------------------------------------------------------------

static void test_kcalloc_clears_the_block_that_a_freed_one_dirtied(void) {
  start();
  UB *dirty = Kmalloc(200);
  TEST_ASSERT_NOT_NULL(dirty);
  fill(dirty, 0xA5, 200);
  Kfree(dirty);
  UB *clean = Kcalloc(20, 10);
  TEST_ASSERT_NOT_NULL(clean);
  expect_filled(clean, 0, 200, "not cleared");
}

static void test_kcalloc_of_nothing_or_of_too_much_is_null(void) {
  start();
  TEST_ASSERT_NULL(Kcalloc(0, 8));
  TEST_ASSERT_NULL(Kcalloc(8, 0));
  TEST_ASSERT_NULL(Kcalloc(0, 0));
  // A product that does not fit in size_t must not wrap to a small block.
  TEST_ASSERT_NULL(Kcalloc(SIZE_MAX, 2));
  TEST_ASSERT_NULL(Kcalloc(2, SIZE_MAX));
  TEST_ASSERT_NULL(Kcalloc(SIZE_MAX / 2 + 1, 2));
  // 2^N + 16 wraps to 16 in size_t, which would be a valid small block.
  TEST_ASSERT_NULL(Kcalloc(SIZE_MAX / 16 + 2, 16));
  TEST_ASSERT_NULL(Kcalloc(LARGEST, LARGEST));
  TEST_ASSERT_NULL(Kcalloc(1, LARGEST + 1));
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST), "a refused call took memory");
}

static void test_kcalloc_takes_one_block_of_the_whole_product(void) {
  start();
  UB *block = Kcalloc(LARGEST / 8, 8);
  TEST_ASSERT_NOT_NULL(block);
  expect_filled(block, 0, LARGEST, "not cleared");
}

// ---- Krealloc
// ----------------------------------------------------------------

static void test_krealloc_of_null_allocates_like_kmalloc(void) {
  start();
  TEST_ASSERT_NULL(Krealloc(NULL, 0));
  UB *block = Krealloc(NULL, 40);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x3C, 40);
}

static void test_krealloc_to_a_bigger_size_keeps_the_contents(void) {
  start();
  UB *block = Kmalloc(24);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x6E, 24);
  UB *other = Kmalloc(40); // So that the block cannot grow where it is.
  TEST_ASSERT_NOT_NULL(other);
  UB *grown = Krealloc(block, 500);
  TEST_ASSERT_NOT_NULL(grown);
  expect_filled(grown, 0x6E, 24, "the contents were not kept");
  fill(grown, 0x71, 500);
  Kfree(grown);
  Kfree(other);
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST), "the old block was not freed");
}

static void test_krealloc_to_a_smaller_size_keeps_the_contents(void) {
  start();
  UB *block = Kmalloc(100);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x2B, 100);
  UB *shrunk = Krealloc(block, 10);
  TEST_ASSERT_NOT_NULL(shrunk);
  expect_filled(shrunk, 0x2B, 10, "the contents were not kept");
  UB *regrown = Krealloc(shrunk, 100);
  TEST_ASSERT_NOT_NULL(regrown);
  expect_filled(regrown, 0x2B, 10, "the contents were not kept");
}

// The specification: memory that a reallocation makes unnecessary is freed. A
// shrink works where nothing else could be allocated, so it cannot move the
// block.
static void test_krealloc_to_a_smaller_size_frees_the_rest_in_place(void) {
  start();
  UB *block = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x5A, 8);
  UB *shrunk = Krealloc(block, 8);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(block, shrunk, "a shrink moved the block");
  expect_filled(shrunk, 0x5A, 8, "the contents were not kept");
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(1024), "the rest was not freed");
}

// The freed tail belongs to others, so the block may not grow into it again
// without asking: the size that it was shrunk to is all that it owns.
static void
test_a_block_that_was_shrunk_does_not_grow_into_the_freed_tail(void) {
  start();
  UB *block = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x5A, 8);
  UB *shrunk = Krealloc(block, 8);
  TEST_ASSERT_NOT_NULL(shrunk);
  UB *other = Kmalloc(1024);
  TEST_ASSERT_NOT_NULL(other);
  fill(other, 0xA5, 1024);

  UB *grown = Krealloc(shrunk, 64);
  TEST_ASSERT_NOT_NULL(grown);
  fill(grown, 0x11, 64);
  expect_filled(other, 0xA5, 1024, "the grown block overran another block");
  TEST_ASSERT_TRUE_MESSAGE(grown + 64 <= other || other + 1024 <= grown,
                           "two blocks overlap");
  Kfree(grown);
  Kfree(other);
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST), "memory was lost");
}

static void test_krealloc_to_zero_frees_the_block_and_returns_null(void) {
  start();
  void *block = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL(block);
  TEST_ASSERT_NULL(Krealloc(block, 0));
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST), "the block was not freed");
}

// The specification: a block that cannot be made is freed, and NULL is
// returned. This is unlike realloc() of the C library.
static void test_krealloc_that_cannot_make_the_block_frees_the_old_one(void) {
  start();
  UB *block = Kmalloc(LARGEST / 2);
  TEST_ASSERT_NOT_NULL(block);
  TEST_ASSERT_NULL(Krealloc(block, LARGEST));
  TEST_ASSERT_NULL(Krealloc(NULL, SIZE_MAX));
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST), "the old block was kept");
}

// ---- Contexts
// ----------------------------------------------------------------

// The specification leaves the calls from the task-independent portion and
// with dispatch disabled undefined. The library takes no block there, and a
// Kfree in a handler gives none back, so that the call returns and the
// memory stays consistent.
static void test_a_handler_gets_no_block_and_frees_none(void) {
  start();
  void *small = Kmalloc(8);
  TEST_ASSERT_NOT_NULL(small);
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_NULL(Kmalloc(8));
  TEST_ASSERT_NULL(Kcalloc(2, 4));
  TEST_ASSERT_NULL(Krealloc(NULL, 8));
  Kfree(small);
  host_leave(entered);
  TEST_ASSERT_NULL_MESSAGE(Kmalloc(LARGEST), "a Kfree in a handler freed it");
  Kfree(small);
  void *whole = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL_MESSAGE(whole, "the block was lost or freed twice");
}

// The calls never wait, so a ban of memory-pool waits (tk_dis_wai) must not
// make them fail, and a Krealloc that failed would free the caller's data.
static void test_a_task_that_banned_memory_pool_waits_still_gets_memory(void) {
  start();
  TEST_ASSERT_GREATER_OR_EQUAL(0, tk_dis_wai(TSK_SELF, TTW_MPL));
  UB *block = Kmalloc(16);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x4D, 16);
  UB *grown = Krealloc(block, 64);
  TEST_ASSERT_NOT_NULL(grown);
  expect_filled(grown, 0x4D, 16, "the contents were not kept");
  TEST_ASSERT_NOT_NULL(Kcalloc(4, 4));
}

// Also as the very first call, which creates the pool with interrupts off.
static void test_a_task_with_interrupts_disabled_gets_no_block(void) {
  start();
  host_context_t entered = host_enter(FALSE, TRUE);
  TEST_ASSERT_NULL(Kmalloc(8));
  TEST_ASSERT_FALSE_MESSAGE(host_interrupts_enabled(),
                            "the call enabled interrupts");
  host_leave(entered);
  void *whole = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL_MESSAGE(whole, "the refused call took memory");
  Kfree(whole);
  entered = host_enter(FALSE, TRUE);
  TEST_ASSERT_NULL(Kmalloc(8));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  host_leave(entered);
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST),
                               "the refused call took memory");
}

static void test_a_task_with_dispatch_disabled_gets_no_block(void) {
  start();
  tk_dis_dsp();
  TEST_ASSERT_NULL(Kmalloc(8));
  tk_ena_dsp();
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST),
                               "the refused call took memory");
}

static void test_kfree_of_null_does_nothing(void) {
  start();
  Kfree(NULL);
  void *block = Kmalloc(LARGEST);
  TEST_ASSERT_NOT_NULL(block);
  Kfree(NULL);
  TEST_ASSERT_NULL(Kmalloc(1));
}

// ---- The memory pool
// ---------------------------------------------------------

// The pool of the library takes one of the variable-size memory pools of the
// system, when the first call is made.
static void test_the_first_call_takes_one_variable_size_memory_pool(void) {
  start();
  static _Alignas(8) UB areas[CFN_MAX_MPLID][32];
  TEST_ASSERT_NOT_NULL(Kmalloc(8));
  for (INT i = 0; i < CFN_MAX_MPLID - 1; ++i) {
    TEST_ASSERT_GREATER_THAN_MESSAGE(
        0,
        tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF,
                             .mplsz = sizeof areas[i],
                             .bufptr = areas[i]}),
        "a pool was missing");
  }
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF,
                                                  .mplsz = sizeof areas[0],
                                                  .bufptr = areas[0]}));
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(8), "the library lost its pool");
}

static void test_without_a_free_pool_the_library_returns_null(void) {
  start();
  static _Alignas(8) UB areas[CFN_MAX_MPLID][32];
  for (INT i = 0; i < CFN_MAX_MPLID; ++i) {
    TEST_ASSERT_GREATER_THAN(0, tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF,
                                                     .mplsz = sizeof areas[i],
                                                     .bufptr = areas[i]}));
  }
  TEST_ASSERT_NULL(Kmalloc(8));
}

// A program that does not call the library has all its pools, which the
// library takes none of before the first call.
static void test_a_pool_is_taken_by_a_call_and_not_by_a_refused_call(void) {
  start();
  TEST_ASSERT_NULL(Kmalloc(0));
  TEST_ASSERT_NULL(Kmalloc(TKM_KMALLOC_SIZE));
  static _Alignas(8) UB areas[CFN_MAX_MPLID][32];
  for (INT i = 0; i < CFN_MAX_MPLID; ++i) {
    TEST_ASSERT_GREATER_THAN_MESSAGE(
        0,
        tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF,
                             .mplsz = sizeof areas[i],
                             .bufptr = areas[i]}),
        "a refused call took a pool");
  }
}

// ---- A model of the library
// --------------------------------------------------

enum { SLOTS = 40, STEPS = 6000, MAX_BLOCK = 900 };

typedef struct {
  UB *ptr;
  size_t size; // What the caller asked for last.
  UB value;
} slot_t;

static UINT s_seed;

static UINT next_random(void) {
  s_seed = s_seed * 1103515245u + 12345u;
  return (s_seed >> 8) & 0xFFFFFF;
}

static void check_slot(const slot_t *slot, const char *what) {
  if (slot->ptr != NULL) {
    expect_filled(slot->ptr, slot->value, slot->size, what);
  }
}

// After any run of calls: no two blocks overlap, each block is a multiple of 8,
// and each holds what was put in it, also after Krealloc() moved it; and when
// everything is freed, the whole area is available again.
static void test_a_long_random_run_keeps_every_block_apart_and_whole(void) {
  start();
  s_seed = 12345;
  static slot_t slots[SLOTS];
  for (INT i = 0; i < SLOTS; ++i) {
    slots[i] = (slot_t){0};
  }
  UINT calls_that_failed = 0;
  for (INT step = 0; step < STEPS; ++step) {
    slot_t *slot = &slots[next_random() % SLOTS];
    const size_t size = 1 + next_random() % MAX_BLOCK;
    const UB value = (UB)(next_random() | 1);
    switch (next_random() % 4) {
    case 0: // Kmalloc into an empty slot.
    case 1:
      if (slot->ptr == NULL) {
        slot->ptr = Kmalloc(size);
        if (slot->ptr == NULL) {
          ++calls_that_failed;
        } else {
          slot->size = size;
          slot->value = value;
          fill(slot->ptr, value, size);
        }
      } else {
        check_slot(slot, "a block was clobbered");
        Kfree(slot->ptr);
        slot->ptr = NULL;
      }
      break;
    case 2: // Krealloc.
      if (slot->ptr != NULL) {
        check_slot(slot, "a block was clobbered");
        const size_t kept = size < slot->size ? size : slot->size;
        UB *moved = Krealloc(slot->ptr, size);
        if (moved == NULL) {
          // The old block is gone, as the specification says.
          ++calls_that_failed;
          slot->ptr = NULL;
        } else {
          expect_filled(moved, slot->value, kept, "Krealloc lost the contents");
          slot->ptr = moved;
          slot->size = size;
          slot->value = value;
          fill(moved, value, size);
        }
      }
      break;
    default: // Kcalloc.
      if (slot->ptr == NULL) {
        slot->ptr = Kcalloc(1, size);
        if (slot->ptr == NULL) {
          ++calls_that_failed;
        } else {
          expect_filled(slot->ptr, 0, size, "Kcalloc did not clear");
          slot->size = size;
          slot->value = value;
          fill(slot->ptr, value, size);
        }
      }
      break;
    }
    if (slot->ptr != NULL) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(0, (uintptr_t)slot->ptr % 8, "alignment");
    }
  }
  // The blocks that are left do not overlap, and hold what was put in them.
  for (INT i = 0; i < SLOTS; ++i) {
    check_slot(&slots[i], "a block was clobbered at the end");
    for (INT j = i + 1; j < SLOTS; ++j) {
      if (slots[i].ptr != NULL && slots[j].ptr != NULL) {
        const uintptr_t a = (uintptr_t)slots[i].ptr;
        const uintptr_t b = (uintptr_t)slots[j].ptr;
        TEST_ASSERT_TRUE_MESSAGE(a + slots[i].size <= b ||
                                     b + slots[j].size <= a,
                                 "two blocks overlap");
      }
    }
  }
  // The run used a good part of the area, so it did test the full area.
  TEST_ASSERT_GREATER_THAN_UINT(0, calls_that_failed);
  for (INT i = 0; i < SLOTS; ++i) {
    Kfree(slots[i].ptr);
  }
  TEST_ASSERT_NOT_NULL_MESSAGE(Kmalloc(LARGEST),
                               "memory was lost: the area is not whole");
}

void run_kmalloc_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_block_of_the_whole_area_is_the_largest_one);
  RUN_TEST(test_kmalloc_of_zero_bytes_is_null);
  RUN_TEST(test_a_block_is_a_multiple_of_8_and_holds_the_bytes_asked);
  RUN_TEST(test_kcalloc_clears_the_block_that_a_freed_one_dirtied);
  RUN_TEST(test_kcalloc_of_nothing_or_of_too_much_is_null);
  RUN_TEST(test_kcalloc_takes_one_block_of_the_whole_product);
  RUN_TEST(test_krealloc_of_null_allocates_like_kmalloc);
  RUN_TEST(test_krealloc_to_a_bigger_size_keeps_the_contents);
  RUN_TEST(test_krealloc_to_a_smaller_size_keeps_the_contents);
  RUN_TEST(test_krealloc_to_a_smaller_size_frees_the_rest_in_place);
  RUN_TEST(test_a_block_that_was_shrunk_does_not_grow_into_the_freed_tail);
  RUN_TEST(test_krealloc_to_zero_frees_the_block_and_returns_null);
  RUN_TEST(test_krealloc_that_cannot_make_the_block_frees_the_old_one);
  RUN_TEST(test_a_handler_gets_no_block_and_frees_none);
  RUN_TEST(test_a_task_that_banned_memory_pool_waits_still_gets_memory);
  RUN_TEST(test_a_task_with_interrupts_disabled_gets_no_block);
  RUN_TEST(test_a_task_with_dispatch_disabled_gets_no_block);
  RUN_TEST(test_kfree_of_null_does_nothing);
  RUN_TEST(test_the_first_call_takes_one_variable_size_memory_pool);
  RUN_TEST(test_without_a_free_pool_the_library_returns_null);
  RUN_TEST(test_a_pool_is_taken_by_a_call_and_not_by_a_refused_call);
  RUN_TEST(test_a_long_random_run_keeps_every_block_apart_and_whole);
}
