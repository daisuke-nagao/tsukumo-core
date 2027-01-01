/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Fixed-size memory pools on the target. A pointer has 32 bits on RV32 and 64
// on the PC, where the unit tests run, so the sizes and the addresses of the
// blocks are checked on the target: the least block has the size of a pointer,
// the link that a free block keeps. What a task gets when its wait for a block
// ends is checked here too, as the PC cannot run a task on after a wake-up: the
// value the call returns, the block it writes, and that interrupts are enabled
// again. The order of the checks, the queues and the states are checked on the
// PC (test/host/test_fixed_memory_pool.c).
//
// Every case deletes the pools it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MPFID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { BLOCKS = 5, LARGE_BLOCK_BYTES = 16, GUARD_BYTES = 16, GUARD = 0x5a };
enum { AREA_BYTES = GUARD_BYTES + BLOCKS * LARGE_BLOCK_BYTES + GUARD_BYTES };

// The buffer of a pool, with a guard on each side. A pool of the least block
// size does not reach the end of it.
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

static ID make_pool_at(SZ mpfcnt, SZ blfsz, void *bufptr) {
  return tk_cre_mpf(&(T_CMPF){.mpfatr = TA_TFIFO | TA_USERBUF,
                              .mpfcnt = mpfcnt,
                              .blfsz = blfsz,
                              .bufptr = bufptr});
}

static ID make_pool(UINT blfsz) {
  return make_pool_at(BLOCKS, (SZ)blfsz, s_buffer);
}

static ID create_pool(UINT blfsz) {
  const ID mpfid = make_pool(blfsz);
  TEST_ASSERT_GREATER_THAN(0, mpfid);
  return mpfid;
}

// The pool has no waiter and frbcnt free blocks.
static void check_free_blocks(ID mpfid, SZ frbcnt, const char *where) {
  T_RMPF state = {.wtsk = -1, .frbcnt = -1};
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mpf(mpfid, &state), where);
  TEST_ASSERT_EQUAL_MESSAGE(0, state.wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(frbcnt, state.frbcnt, where);
}

// Takes every block with polls. Each block is the start of a block of the
// buffer, and none comes out twice; the result has a bit for each block, in the
// order of the buffer.
static UINT take_every_block(ID mpfid, UINT blfsz, void *block[BLOCKS],
                             const char *where) {
  UINT taken = 0;
  for (UINT i = 0; i < BLOCKS; ++i) {
    block[i] = NULL;
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_get_mpf(mpfid, &block[i], TMO_POL),
                              where);
    const UW offset = (UW)block[i] - (UW)s_buffer;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, offset % blfsz, where);
    TEST_ASSERT_LESS_THAN_UINT_MESSAGE(BLOCKS, offset / blfsz, where);
    const UINT bit = 1U << (offset / blfsz);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, taken & bit, where);
    taken |= bit;
  }
  return taken;
}

// The blocks come out whole: each one holds its own bytes after all of them
// are out, and the guards on both sides of the pool are as they were. They go
// back, and come out again: a block that went back is not lost.
static void check_pool_of_blocks_of(UINT blfsz, const char *where) {
  fill(s_area, sizeof(s_area), GUARD);
  const ID mpfid = create_pool(blfsz);
  for (UINT round = 0; round < 2; ++round) {
    void *block[BLOCKS];
    const UINT taken = take_every_block(mpfid, blfsz, block, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE((1U << BLOCKS) - 1, taken, where);
    check_free_blocks(mpfid, 0, where);
    for (UINT i = 0; i < BLOCKS; ++i) {
      fill(block[i], blfsz, (UB)(i + 1));
    }
    for (UINT i = 0; i < BLOCKS; ++i) {
      check_filled(block[i], blfsz, (UB)(i + 1), where);
    }
    void *none = NULL;
    TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, tk_get_mpf(mpfid, &none, TMO_POL),
                              where);
    TEST_ASSERT_NULL_MESSAGE(none, where);

    for (UINT i = BLOCKS; i-- > 0;) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpf(mpfid, block[i]), where);
    }
    check_free_blocks(mpfid, BLOCKS, where);
    check_filled(s_area, GUARD_BYTES, GUARD, where);
    const UINT used = GUARD_BYTES + BLOCKS * blfsz;
    check_filled(s_area + used, sizeof(s_area) - used, GUARD, where);
  }
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mpf(mpfid), where);
}

static void
memory_pool_hands_out_each_block_once_inside_buffer_and_takes_it_back(void) {
  check_pool_of_blocks_of(sizeof(void *), "the least block size");
  check_pool_of_blocks_of(LARGE_BLOCK_BYTES, "blocks of 16 bytes");
}

// A child that waits for a block. It outranks the case, so it waits before
// test_spawn() returns and has run on before the call that ends its wait
// returns: what the case reads then is what the child saw. The call has a time
// limit, so that a wait that nothing ends fails an assert and does not hang the
// suite.
enum { CHILD_PRIORITY = 2, WAIT_LIMIT_MS = 2000 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

// The result of a call that has not returned.
enum { RESULT_UNSET = 0x7fffffff };

// The pointer that a call is given holds the address of s_no_block until a
// block reaches it: a call that writes anything else to it, NULL included,
// fails the check.
static UB s_no_block;
static ID s_mpfid;
static void *s_block;
static volatile INT s_result;
static volatile BOOL s_interrupts_on;

static void get_block_and_record(void *arg) {
  (void)arg;
  s_result = tk_get_mpf(s_mpfid, &s_block, WAIT_LIMIT_MS);
  s_interrupts_on = test_irq_enabled();
  test_checkpoint();
}

// A pool with every block out, and a child that waits for one. Returns the
// child.
static ID make_pool_and_start_waiting_child(void *block[BLOCKS]) {
  s_mpfid = create_pool(LARGE_BLOCK_BYTES);
  take_every_block(s_mpfid, LARGE_BLOCK_BYTES, block, "the pool");
  s_result = RESULT_UNSET;
  s_block = &s_no_block;
  s_interrupts_on = FALSE;

  const ID child = test_spawn(get_block_and_record, CHILD_PRIORITY, NULL);
  T_RTSK waiting;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(child, &waiting));
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, waiting.tskstat);
  TEST_ASSERT_EQUAL_HEX32(TTW_MPF, waiting.tskwait);
  TEST_ASSERT_EQUAL(s_mpfid, waiting.wid);
  T_RMPF pool;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mpf(s_mpfid, &pool));
  TEST_ASSERT_EQUAL(child, pool.wtsk);
  TEST_ASSERT_EQUAL(0, pool.frbcnt);
  return child;
}

static void give_back_every_block_and_delete_pool(void *block[BLOCKS]) {
  for (UINT i = 0; i < BLOCKS; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpf(s_mpfid, block[i]));
  }
  check_free_blocks(s_mpfid, BLOCKS, "every block is back");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(s_mpfid));
}

// The release goes to the child: it gets that block, with E_OK, and runs on
// with interrupts enabled. The child ends holding the block, and the case gives
// it back.
static void tk_get_mpf_returns_e_ok_and_released_block_to_waiting_task(void) {
  void *block[BLOCKS];
  make_pool_and_start_waiting_child(block);
  const INT before = s_result;

  const ER released = tk_rel_mpf(s_mpfid, block[2]);

  const INT result = s_result;
  void *const got = s_block;
  const BOOL interrupts_on = s_interrupts_on;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(RESULT_UNSET, before);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL_PTR(block[2], got);
  TEST_ASSERT_TRUE(interrupts_on);
  check_free_blocks(s_mpfid, 0, "the child has the block");
  give_back_every_block_and_delete_pool(block);
}

// A wait that nobody ends returns E_TMOUT, and not before its time limit. Only
// a lower bound is checked: a stalled host makes the wait longer, never
// shorter. The call writes nothing, and leaves the pool with no waiter.
enum { TIMEOUT_MS = 50 };

static void tk_get_mpf_times_out_not_before_limit_and_leaves_pointer(void) {
  void *block[BLOCKS];
  s_mpfid = create_pool(LARGE_BLOCK_BYTES);
  take_every_block(s_mpfid, LARGE_BLOCK_BYTES, block, "the pool");
  s_block = &s_no_block;

  const UW start = test_mtime_mid_tick();
  const ER result = tk_get_mpf(s_mpfid, &s_block, TIMEOUT_MS);
  const UW elapsed = (UW)(test_mtime() - start);

  const BOOL interrupts_on = test_irq_enabled();
  T_RTSK own;
  const ER referred = tk_ref_tsk(TSK_SELF, &own);
  TEST_ASSERT_EQUAL(E_TMOUT, result);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TIMEOUT_MS * TEST_MTIME_PER_MS, elapsed);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, s_block);
  TEST_ASSERT_TRUE(interrupts_on);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX(TTS_RUN, own.tskstat);
  TEST_ASSERT_EQUAL_HEX32(0, own.tskwait);
  check_free_blocks(s_mpfid, 0, "no task waits after the time-out");
  give_back_every_block_and_delete_pool(block);
}

// tk_rel_wai() ends the wait of the child with E_RLWAI, and the child writes
// nothing.
static void
tk_get_mpf_returns_e_rlwai_after_tk_rel_wai_and_leaves_pointer(void) {
  void *block[BLOCKS];
  const ID child = make_pool_and_start_waiting_child(block);
  const INT before = s_result;

  const ER released = tk_rel_wai(child);

  const INT result = s_result;
  void *const got = s_block;
  const BOOL interrupts_on = s_interrupts_on;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(RESULT_UNSET, before);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_EQUAL(E_RLWAI, result);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, got);
  TEST_ASSERT_TRUE(interrupts_on);
  check_free_blocks(s_mpfid, 0, "no task waits after the release");
  give_back_every_block_and_delete_pool(block);
}

// tk_del_mpf() ends the wait of the child with E_DLT, and the child writes
// nothing. The pool is gone, so the case has nothing to give back.
static void tk_get_mpf_returns_e_dlt_after_tk_del_mpf_and_leaves_pointer(void) {
  void *block[BLOCKS];
  make_pool_and_start_waiting_child(block);
  const INT before = s_result;

  const ER deleted = tk_del_mpf(s_mpfid);

  const INT result = s_result;
  void *const got = s_block;
  const BOOL interrupts_on = s_interrupts_on;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(RESULT_UNSET, before);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_EQUAL(E_DLT, result);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, got);
  TEST_ASSERT_TRUE(interrupts_on);
  T_RMPF pool;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_mpf(s_mpfid, &pool));
}

// A wait call is refused with interrupts disabled, even when a block is free.
// The refusal takes no block, writes nothing, and leaves interrupts disabled.
// The asserts come after EI(): a failed assert would leave them disabled.
static void
tk_get_mpf_with_interrupts_disabled_returns_e_ctx_and_takes_no_block(void) {
  const ID mpfid = create_pool(LARGE_BLOCK_BYTES);
  s_block = &s_no_block;

  UINT intsts;
  DI(intsts);
  const ER taken = tk_get_mpf(mpfid, &s_block, TMO_FEVR);
  const BOOL off_after_get = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_EQUAL(E_CTX, taken);
  TEST_ASSERT_TRUE(off_after_get);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, s_block);
  check_free_blocks(mpfid, BLOCKS, "the refused call took no block");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(mpfid));
}

// Only tk_get_mpf() may wait. A task with interrupts disabled may create a
// pool, refer to it, give a block back to it, and delete it, and each call
// leaves interrupts disabled. The block is taken between the two windows, as
// tk_get_mpf() is refused with interrupts disabled.
static void
memory_pool_calls_that_cannot_wait_succeed_with_interrupts_disabled(void) {
  UINT intsts;
  DI(intsts);
  const ID mpfid = make_pool(LARGE_BLOCK_BYTES);
  const BOOL off_after_create = !test_irq_enabled();
  T_RMPF fresh = {.wtsk = -1, .frbcnt = -1};
  const ER referred = mpfid > 0 ? tk_ref_mpf(mpfid, &fresh) : E_SYS;
  const BOOL off_after_refer = !test_irq_enabled();
  EI(intsts);
  TEST_ASSERT_GREATER_THAN(0, mpfid);
  TEST_ASSERT_TRUE(off_after_create);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_TRUE(off_after_refer);
  TEST_ASSERT_EQUAL(0, fresh.wtsk);
  TEST_ASSERT_EQUAL(BLOCKS, fresh.frbcnt);

  void *block = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(mpfid, &block, TMO_POL));

  DI(intsts);
  const ER released = tk_rel_mpf(mpfid, block);
  const BOOL off_after_release = !test_irq_enabled();
  const ER deleted = tk_del_mpf(mpfid);
  const BOOL off_after_delete = !test_irq_enabled();
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_TRUE(off_after_release);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_TRUE(off_after_delete);
}

// The pools that tk_cre_mpf() takes or refuses at the size of a pointer here, 4
// bytes on RV32 and 8 on RV64, and at the end of the address space. Creation
// does not touch the buffer, so a row may name an address that nothing is
// mapped at.
typedef struct {
  const char *what;
  SZ mpfcnt;
  SZ blfsz;
  UB *bufptr;
  BOOL accepted;
} pool_shape_t;

static void tk_cre_mpf_accepts_or_refuses_pool_by_size_and_address(void) {
  enum {
    LINK = sizeof(void *), // The least block, which takes one pointer.
    // The most blocks of that size that fit in INT_MAX bytes.
    LARGEST_COUNT = 0x7FFFFFFF / LINK,
    TOP_BYTES = 16, // From top to the end of the address space.
  };
  UB *const bottom = (UB *)LINK;
  UB *const top = (UB *)-(tkm_ureg)TOP_BYTES;
  const pool_shape_t shapes[] = {
      {"blocks of 3 pointers at an address that is no multiple of 2 pointers",
       BLOCKS, 3 * LINK, s_buffer + LINK, TRUE},
      {"blocks of 1.5 pointers", BLOCKS, LINK + LINK / 2, s_buffer, FALSE},
      {"a buffer 1 byte past a multiple of a pointer", BLOCKS, LINK,
       s_buffer + 1, FALSE},
      {"a buffer half a pointer past a multiple of a pointer", BLOCKS, LINK,
       s_buffer + LINK / 2, FALSE},
      {"a pool that ends below the end of the address space",
       TOP_BYTES / LINK - 1, LINK, top, TRUE},
      {"a pool that runs past the end of the address space",
       TOP_BYTES / LINK + 1, LINK, top, FALSE},
      {"the most blocks that fit in INT_MAX bytes", LARGEST_COUNT, LINK, bottom,
       TRUE},
      {"a pool of INT_MAX + 1 bytes", LARGEST_COUNT + 1, LINK, bottom, FALSE},
      {"a pool of 2^32 bytes, a size of 0 in 32 bits", 0x10000000, 16, bottom,
       FALSE},
  };

  for (UINT i = 0; i < sizeof(shapes) / sizeof(shapes[0]); ++i) {
    const pool_shape_t *const shape = &shapes[i];
    const ID result = make_pool_at(shape->mpfcnt, shape->blfsz, shape->bufptr);
    if (result > 0) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mpf(result), shape->what);
    }
    if (shape->accepted) {
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, result, shape->what);
    } else {
      TEST_ASSERT_EQUAL_MESSAGE(E_PAR, result, shape->what);
    }
  }
}

static const test_case_t s_cases[] = {
    CASE(memory_pool_hands_out_each_block_once_inside_buffer_and_takes_it_back),
    CASE(tk_get_mpf_returns_e_ok_and_released_block_to_waiting_task),
    CASE(tk_get_mpf_times_out_not_before_limit_and_leaves_pointer),
    CASE(tk_get_mpf_returns_e_rlwai_after_tk_rel_wai_and_leaves_pointer),
    CASE(tk_get_mpf_returns_e_dlt_after_tk_del_mpf_and_leaves_pointer),
    CASE(tk_get_mpf_with_interrupts_disabled_returns_e_ctx_and_takes_no_block),
    CASE(memory_pool_calls_that_cannot_wait_succeed_with_interrupts_disabled),
    CASE(tk_cre_mpf_accepts_or_refuses_pool_by_size_and_address),
};

TEST_SUITE_MAIN("fixed-memory-pool", s_cases, 5000)
