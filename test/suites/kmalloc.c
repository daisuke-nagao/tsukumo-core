/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The system memory allocation library between real tasks: blocks that tasks
// hold at the same time never share a byte, a block that Krealloc() moves keeps
// its contents while other tasks allocate and free, one task frees what another
// allocated, and a task with dispatch disabled gets no block. The PC tests
// (test_kmalloc.c) check the sizes, the addresses, the NULL results and a long
// random run.

#include <sys/config.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "mpl_allocator.h"
#include "runner.h"

enum {
  ROUNDS = 4,
  HOLD_MS = 20,
  PAUSE_MS = 10,
  FIRST_PRIORITY = 2,
  SECOND_PRIORITY = 3
};
_Static_assert(SECOND_PRIORITY < TEST_CASE_PRIORITY,
               "a child must preempt the case, to start contending at once");

// The largest block: the pool takes some of the area for itself, which depends
// on the method of TKM_MPL_ALLOCATOR, and the block takes a header of 8 bytes.
static size_t largest(void) {
  return (size_t)tkmc_mpl_max_block(TKM_KMALLOC_SIZE) - 8;
}

static void fill(UB *block, UB value, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    block[i] = value;
  }
}

static void expect_filled(const UB *block, UB value, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    TEST_ASSERT_EQUAL_UINT8(value, block[i]);
  }
}

// What a case leaves behind: the area can give its largest block.
static void expect_area_whole(void) {
  void *whole = Kmalloc(largest());
  TEST_ASSERT_NOT_NULL(whole);
  Kfree(whole);
}

// ---- The memory pool of the library -----------------------------------------

static void first_caller(void *arg) {
  (void)arg;
  void *block = Kmalloc(64);
  TEST_ASSERT_NOT_NULL(block);
  Kfree(block);
  test_checkpoint();
}

// Must be the first case: it needs a library that no call has used yet. The
// calls run one after the other (the first child never blocks), so this checks
// the number of pools, not the exclusion of two first calls.
static void the_first_calls_of_two_tasks_take_one_memory_pool(void) {
  // Enough for a pool with each method of TKM_MPL_ALLOCATOR.
  static _Alignas(8) UB areas[CFN_MAX_MPLID][96];
  test_spawn(first_caller, FIRST_PRIORITY, NULL);
  test_spawn(first_caller, SECOND_PRIORITY, NULL);
  test_join_expect(2);

  ID pools[CFN_MAX_MPLID];
  INT count = 0;
  for (; count < CFN_MAX_MPLID; ++count) {
    T_CMPL pk = {.mplatr = TA_USERBUF,
                 .mplsz = sizeof areas[count],
                 .bufptr = areas[count]};
    pools[count] = tk_cre_mpl(&pk);
    if (pools[count] < E_OK) {
      break;
    }
  }
  for (INT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(pools[i]));
  }
  TEST_ASSERT_EQUAL_MESSAGE(CFN_MAX_MPLID - 1, count,
                            "the library took more or less than one pool");
  expect_area_whole();
}

// ---- Blocks of tasks that run together --------------------------------------

typedef struct {
  UB tag;
  UINT share; // The size of the block is the largest one divided by this.
} churn_t;

static void churner(void *arg) {
  const churn_t *churn = arg;
  const size_t size = largest() / churn->share;
  for (INT round = 0; round < ROUNDS; ++round) {
    // Kcalloc() on memory that the other task dirtied and freed.
    UB *block = Kcalloc(1, size);
    TEST_ASSERT_NOT_NULL(block);
    expect_filled(block, 0, size);
    fill(block, churn->tag, size);
    tk_dly_tsk(HOLD_MS);
    expect_filled(block, churn->tag, size);
    Kfree(block);
    tk_dly_tsk(PAUSE_MS);
  }
  test_checkpoint();
}

static churn_t g_churn[] = {{0xA1, 4}, {0xB2, 3}};

static void tasks_that_hold_blocks_together_never_share_a_byte(void) {
  test_spawn(churner, FIRST_PRIORITY, &g_churn[0]);
  test_spawn(churner, SECOND_PRIORITY, &g_churn[1]);
  test_join_expect(2);
  expect_area_whole();
}

static void grower(void *arg) {
  (void)arg;
  size_t size = 16;
  UB *block = Kmalloc(size);
  TEST_ASSERT_NOT_NULL(block);
  fill(block, 0x5A, size);
  while (size * 3 <= largest() / 4) {
    tk_dly_tsk(PAUSE_MS);
    UB *moved = Krealloc(block, size * 3);
    TEST_ASSERT_NOT_NULL(moved);
    expect_filled(moved, 0x5A, size);
    size *= 3;
    fill(moved, 0x5A, size);
    block = moved;
  }
  Kfree(block);
  test_checkpoint();
}

static void
a_block_that_krealloc_moves_keeps_its_contents_among_other_tasks(void) {
  test_spawn(churner, FIRST_PRIORITY, &g_churn[0]);
  test_spawn(grower, SECOND_PRIORITY, NULL);
  test_join_expect(2);
  expect_area_whole();
}

// ---- One task frees what another allocated ----------------------------------

static void *volatile g_largest;

static void allocate_the_largest_block(void *arg) {
  (void)arg;
  g_largest = Kmalloc(largest());
  TEST_ASSERT_NOT_NULL(g_largest);
  test_checkpoint();
}

static void one_task_frees_what_another_task_allocated(void) {
  g_largest = NULL;
  test_spawn(allocate_the_largest_block, FIRST_PRIORITY, NULL);
  test_join_expect(1);
  TEST_ASSERT_NULL_MESSAGE(Kmalloc(largest()),
                           "the memory is held by the other task");
  Kfree(g_largest);
  expect_area_whole();
}

// ---- Dispatch disabled ------------------------------------------------------

// The specification leaves the call with dispatch disabled undefined. The
// library takes no block there and goes on working afterwards.
static void a_task_with_dispatch_disabled_gets_no_block(void) {
  void *block = Kmalloc(8);
  TEST_ASSERT_NOT_NULL(block);
  TEST_ASSERT_EQUAL(E_OK, tk_dis_dsp());
  TEST_ASSERT_NULL(Kmalloc(8));
  TEST_ASSERT_EQUAL(E_OK, tk_ena_dsp());
  Kfree(block);
  expect_area_whole();
}

static const test_case_t s_cases[] = {
    CASE(the_first_calls_of_two_tasks_take_one_memory_pool),
    CASE(tasks_that_hold_blocks_together_never_share_a_byte),
    CASE(a_block_that_krealloc_moves_keeps_its_contents_among_other_tasks),
    CASE(one_task_frees_what_another_task_allocated),
    CASE(a_task_with_dispatch_disabled_gets_no_block),
};

TEST_SUITE_MAIN("kmalloc", s_cases, 5000)
