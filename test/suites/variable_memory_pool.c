/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Variable-size memory pools on the target. A pointer has 32 bits here and 64
// on the PC, where the unit tests run, and the presets build the kernel at
// every optimization level, so the blocks and the headers that lie between them
// in the buffer are checked on the target. The order of the checks, the queues
// and the states are checked on the PC
// (test/host/test_variable_memory_pool.c).
//
// Every case deletes the pools it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MPLID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

// A pool keeps a header of 8 bytes in front of each block, and the areas it
// divides the buffer into are multiples of 8 bytes.
enum { UNIT = 8, POOL_BYTES = 256, GUARD_BYTES = 16, GUARD = 0x5a };
enum { AREA_BYTES = GUARD_BYTES + POOL_BYTES + GUARD_BYTES };

// The buffer of a pool, with a guard on each side.
static _Alignas(16) UB s_area[AREA_BYTES];
static UB *const s_buffer = s_area + GUARD_BYTES;

static void fill(UB *start, UINT bytes, UB value) {
  for (UINT i = 0; i < bytes; ++i) {
    start[i] = value;
  }
}

static void check_filled(const UB *start, UINT bytes, UB value,
                         const char *where) {
  for (UINT i = 0; i < bytes; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(value, start[i], where);
  }
}

static ID create_pool(void) {
  const ID mplid = tk_cre_mpl(&(T_CMPL){.mplatr = TA_TFIFO | TA_USERBUF,
                                        .mplsz = POOL_BYTES,
                                        .bufptr = s_buffer});
  TEST_ASSERT_GREATER_THAN(0, mplid);
  return mplid;
}

// The pool has no waiter, frsz bytes that blocks can take from its free areas
// together, and maxsz in the largest block that it could give at once.
static void check_free(ID mplid, SZ frsz, SZ maxsz, const char *where) {
  T_RMPL state = {.wtsk = -1, .frsz = -1, .maxsz = -1};
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mpl(mplid, &state), where);
  TEST_ASSERT_EQUAL_MESSAGE(0, state.wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(frsz, state.frsz, where);
  TEST_ASSERT_EQUAL_MESSAGE(maxsz, state.maxsz, where);
}

// Blocks of 1, 8, 24 and 100 bytes take areas of 16, 16, 32 and 112 bytes. The
// 80 bytes that are left hold one more block, of 72 bytes.
enum { BLOCKS = 5 };
static const SZ SIZES[BLOCKS] = {1, 8, 24, 100, 72};

// The order in which the blocks go back, with what the pool offers after each
// one. The areas lie in the order of the blocks, so the steps join the free
// areas in each way: a block with a free area on neither side, on both sides,
// after it only, and before it only.
static const struct {
  UINT block;
  SZ frsz;
  SZ maxsz;
} STEPS[BLOCKS] = {
    {1, 8, 8},     // Neither side: one free area of 16 bytes.
    {3, 112, 104}, // Neither side: areas of 16 and 112 bytes.
    {2, 152, 152}, // Both sides: one area of 160 bytes.
    {0, 168, 168}, // The area after it: 176 bytes.
    {4, 248, 248}, // The area before it: the whole pool.
};

// The blocks come out whole: each one is a multiple of 8 bytes into the buffer,
// ends inside it, and holds its own bytes while the others come out and go
// back. The pool joins the areas that go back, so that all of the buffer is
// one block again, and the same blocks come out in the next round.
static void
memory_pool_hands_out_blocks_inside_buffer_and_merges_them_back(void) {
  fill(s_area, sizeof(s_area), GUARD);
  const ID mplid = create_pool();
  check_free(mplid, POOL_BYTES - UNIT, POOL_BYTES - UNIT, "a new pool");

  for (UINT round = 0; round < 2; ++round) {
    void *block[BLOCKS];
    for (UINT i = 0; i < BLOCKS; ++i) {
      block[i] = NULL;
      TEST_ASSERT_EQUAL_MESSAGE(E_OK,
                                tk_get_mpl(mplid, SIZES[i], &block[i], TMO_POL),
                                "the blocks come out");
      const UW offset = (UW)block[i] - (UW)s_buffer;
      TEST_ASSERT_EQUAL_UINT_MESSAGE(0, offset % UNIT, "a multiple of 8");
      TEST_ASSERT_GREATER_OR_EQUAL_UINT_MESSAGE(UNIT, offset, "after a header");
      TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(POOL_BYTES, offset + (UW)SIZES[i],
                                             "inside the buffer");
      if (i == BLOCKS - 2) {
        check_free(mplid, 72, 72, "the last block is the only one left");
      }
    }
    check_free(mplid, 0, 0, "every block is out");
    void *none = NULL;
    TEST_ASSERT_EQUAL(E_TMOUT, tk_get_mpl(mplid, 1, &none, TMO_POL));
    TEST_ASSERT_NULL(none);
    for (UINT i = 0; i < BLOCKS; ++i) {
      fill(block[i], (UINT)SIZES[i], (UB)(i + 1));
    }

    for (UINT step = 0; step < BLOCKS; ++step) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK,
                                tk_rel_mpl(mplid, block[STEPS[step].block]),
                                "a block goes back");
      check_free(mplid, STEPS[step].frsz, STEPS[step].maxsz, "after a release");
      for (UINT later = step + 1; later < BLOCKS; ++later) {
        const UINT i = STEPS[later].block;
        check_filled(block[i], (UINT)SIZES[i], (UB)(i + 1),
                     "a block that is still out");
      }
    }
    check_filled(s_area, GUARD_BYTES, GUARD, "the guard before the pool");
    check_filled(s_buffer + POOL_BYTES, GUARD_BYTES, GUARD,
                 "the guard after the pool");
  }
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
}

static const test_case_t s_cases[] = {
    CASE(memory_pool_hands_out_blocks_inside_buffer_and_merges_them_back),
};

TEST_SUITE_MAIN("variable-memory-pool", s_cases, 5000)
