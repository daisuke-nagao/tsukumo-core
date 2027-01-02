/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Variable-size memory pools on the target. A pointer has 32 bits on RV32 and
// 64 on the PC, where the unit tests run, and the presets build the kernel at
// every optimization level, so the blocks and the headers that lie between them
// in the buffer are checked on the target. What a task gets when its wait for a
// block ends is checked here too, as the PC cannot run a task on after a
// wake-up: the value the call returns, the block it writes, and that interrupts
// are enabled again. The order of the checks, the queues and the states are
// checked on the PC (test/host/test_variable_memory_pool.c).
//
// Every case deletes the pools it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MPLID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

// A pool keeps a header of 8 bytes in front of each block, and the areas it
// divides the buffer into are multiples of 8 bytes.
enum { UNIT = 8, POOL_BYTES = 1024, GUARD_BYTES = 16, GUARD = 0x5a };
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

static ID make_pool(void) {
  return tk_cre_mpl(&(T_CMPL){.mplatr = TA_TFIFO | TA_USERBUF,
                              .mplsz = POOL_BYTES,
                              .bufptr = s_buffer});
}

// The task wtsk is the first to wait for the pool (0: none waits). The pool has
// frsz bytes that blocks can take from its free areas together, and maxsz in
// the largest block that it could give at once.
static void check_pool(ID mplid, ID wtsk, SZ frsz, SZ maxsz,
                       const char *where) {
  T_RMPL state = {.wtsk = -1, .frsz = -1, .maxsz = -1};
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mpl(mplid, &state), where);
  TEST_ASSERT_EQUAL_MESSAGE(wtsk, state.wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(frsz, state.frsz, where);
  TEST_ASSERT_EQUAL_MESSAGE(maxsz, state.maxsz, where);
}

static void check_free(ID mplid, SZ frsz, SZ maxsz, const char *where) {
  check_pool(mplid, 0, frsz, maxsz, where);
}

// What a pool offers while no block is out.
static T_RMPL s_unused;

// Blocks of 1 byte, each in the smallest area that a pool makes.
enum { SMALLEST_AREA = 16 };
static void *s_rest[POOL_BYTES / SMALLEST_AREA];
static UINT s_rest_count;

static ID create_pool(void) {
  const ID mplid = make_pool();
  TEST_ASSERT_GREATER_THAN(0, mplid);
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mpl(mplid, &s_unused));
  return mplid;
}

// Takes all the memory that is still free. What a pool offers afterwards comes
// from the blocks that the case gives back, and not from the rest of the
// buffer, whose size depends on the method of TKM_MPL_ALLOCATOR.
static void take_rest(ID mplid) {
  s_rest_count = 0;
  while (s_rest_count < POOL_BYTES / SMALLEST_AREA &&
         tk_get_mpl(mplid, 1, &s_rest[s_rest_count], TMO_POL) == E_OK) {
    ++s_rest_count;
  }
  check_free(mplid, 0, 0, "every block is out");
}

static void give_rest_back(ID mplid) {
  while (s_rest_count > 0) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, s_rest[--s_rest_count]));
  }
  check_free(mplid, s_unused.frsz, s_unused.maxsz, "every block is back");
}

// Blocks of 113, 17, 56, 24 and 241 bytes take areas of 128, 32, 64, 32 and 256
// bytes. Every area here, also one that joins others, is a power of 2 long: a
// pool can give such an area as one block with every method.
enum { BLOCKS = 5 };
static const SZ SIZES[BLOCKS] = {113, 17, 56, 24, 241};

// The order in which the blocks go back, with what the pool offers after each
// one. The areas lie in the order of the blocks, so the steps join the free
// areas in each way: a block with a free area on neither side, on both sides,
// after it only, and before it only.
static const struct {
  UINT block;
  SZ frsz;
  SZ maxsz;
} STEPS[BLOCKS] = {
    {1, 24, 24},   // Neither side: one free area of 32 bytes.
    {3, 48, 24},   // Neither side: two areas of 32 bytes.
    {2, 120, 120}, // Both sides: one area of 128 bytes.
    {0, 248, 248}, // The area after it: 256 bytes.
    {4, 504, 504}, // The area before it: 512 bytes.
};

// The blocks come out whole: each one is a multiple of 8 bytes into the buffer,
// ends inside it, and holds its own bytes while the others come out and go
// back. The pool joins the areas that go back, so that all of the buffer is
// one block again, and the same blocks come out in the next round.
static void
memory_pool_hands_out_blocks_inside_buffer_and_merges_them_back(void) {
  fill(s_area, sizeof(s_area), GUARD);
  const ID mplid = create_pool();
#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT
  check_free(mplid, POOL_BYTES - UNIT, POOL_BYTES - UNIT, "a new pool");
#endif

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
    }
    take_rest(mplid);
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
    give_rest_back(mplid);
    check_filled(s_area, GUARD_BYTES, GUARD, "the guard before the pool");
    check_filled(s_buffer + POOL_BYTES, GUARD_BYTES, GUARD,
                 "the guard after the pool");
  }
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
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
static ID s_mplid;
static SZ s_asked;
static void *s_block;
static volatile INT s_result;
static volatile BOOL s_interrupts_on;

static void get_block_and_record(void *arg) {
  (void)arg;
  s_result = tk_get_mpl(s_mplid, s_asked, &s_block, WAIT_LIMIT_MS);
  s_interrupts_on = test_irq_enabled();
  test_checkpoint();
}

// Blocks of 56 bytes take areas of 64 bytes, which lie side by side.
enum { HELD = 4, HELD_BYTES = 56 };

// A pool with every block out, so that nothing is free.
static void make_full_pool(void *block[HELD]) {
  s_mplid = create_pool();
  for (UINT i = 0; i < HELD; ++i) {
    block[i] = NULL;
    TEST_ASSERT_EQUAL(E_OK,
                      tk_get_mpl(s_mplid, HELD_BYTES, &block[i], TMO_POL));
  }
  take_rest(s_mplid);
  s_block = &s_no_block;
}

// A full pool, and a child that waits for a block of asked bytes. Returns the
// child.
static ID make_full_pool_and_start_waiting_child(SZ asked, void *block[HELD]) {
  make_full_pool(block);
  s_asked = asked;
  s_result = RESULT_UNSET;
  s_interrupts_on = FALSE;

  const ID child = test_spawn(get_block_and_record, CHILD_PRIORITY, NULL);
  T_RTSK waiting;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(child, &waiting));
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, waiting.tskstat);
  TEST_ASSERT_EQUAL_HEX32(TTW_MPL, waiting.tskwait);
  TEST_ASSERT_EQUAL(s_mplid, waiting.wid);
  check_pool(s_mplid, child, 0, 0, "the child waits");
  return child;
}

// The blocks that are still out go back, and the pool is one free area again.
static void give_back_blocks_and_delete_pool(void *const block[HELD]) {
  for (UINT i = 0; i < HELD; ++i) {
    if (block[i] != NULL) {
      TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(s_mplid, block[i]));
    }
  }
  give_rest_back(s_mplid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(s_mplid));
}

// What the child gets. It waits for asked bytes, and the blocks in back go back
// in this order: the last one serves it, and the ones before leave it waiting.
// It gets the block at the address of block[start], and the pool offers frsz
// bytes after that, all in one area.
static const struct {
  const char *what;
  SZ asked;
  UINT back[2];
  UINT backs;
  UINT start;
  SZ frsz;
} SERVED[] = {
    {"an area that is the size asked for", HELD_BYTES, {2}, 1, 2, 0},
    // The rest of the area, 32 bytes, keeps a header of 8 bytes.
    {"an area that is larger than the size asked for", 24, {2}, 1, 2, 24},
    {"two areas that join to the size asked for", 120, {1, 2}, 2, 1, 0},
};

// The block that the child gets comes out of the area that went back, with
// E_OK, and the child runs on with interrupts enabled. The child ends holding
// the block, and the case gives it back.
static void
tk_get_mpl_returns_e_ok_and_block_of_released_area_to_waiting_task(void) {
  for (UINT row = 0; row < sizeof(SERVED) / sizeof(SERVED[0]); ++row) {
    const char *const what = SERVED[row].what;
    void *block[HELD];
    const ID child =
        make_full_pool_and_start_waiting_child(SERVED[row].asked, block);
    void *const expected = block[SERVED[row].start];

    for (UINT n = 0; n < SERVED[row].backs; ++n) {
      const UINT i = SERVED[row].back[n];
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpl(s_mplid, block[i]), what);
      block[i] = NULL;
      if (n + 1 < SERVED[row].backs) {
        TEST_ASSERT_EQUAL_MESSAGE(RESULT_UNSET, s_result, what);
        check_pool(s_mplid, child, HELD_BYTES, HELD_BYTES, what);
      }
    }

    const INT result = s_result;
    void *const got = s_block;
    const BOOL interrupts_on = s_interrupts_on;
    test_join_expect(row + 1); // The case counts the checkpoints of every row.
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, what);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(expected, got, what);
    TEST_ASSERT_TRUE_MESSAGE(interrupts_on, what);
    check_free(s_mplid, SERVED[row].frsz, SERVED[row].frsz, what);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpl(s_mplid, got), what);
    give_back_blocks_and_delete_pool(block);
  }
}

// A child that waits for a block and keeps its own record, so that two children
// can wait for the same pool.
typedef struct {
  SZ asked;
  TMO limit;
  void *block;
  volatile INT result;
  volatile BOOL interrupts_on;
} waiter_t;

static void get_block_into_waiter(void *arg) {
  waiter_t *const waiter = arg;
  waiter->result =
      tk_get_mpl(s_mplid, waiter->asked, &waiter->block, waiter->limit);
  waiter->interrupts_on = test_irq_enabled();
  test_checkpoint();
}

// The first waiter has the first claim on memory, so the second child waits
// behind the first although the free area holds its block. When the time limit
// of the first child runs out, in the timer interrupt, the pool gives the free
// area to the second child: it gets E_OK and the block, and runs on with
// interrupts enabled. The case does not touch the pool until then, so nothing
// else could have served the second child. The limit is long so that a stalled
// host is unlikely to run it out before the second child waits.
enum { FIRST_LIMIT_MS = 200, TOO_BIG_BYTES = 120 };
_Static_assert(TOO_BIG_BYTES > HELD_BYTES,
               "more than the area that goes back holds");

static void
tk_get_mpl_gives_free_area_to_next_waiter_when_first_waiter_times_out(void) {
  void *block[HELD];
  make_full_pool(block);
  waiter_t first = {.asked = TOO_BIG_BYTES,
                    .limit = FIRST_LIMIT_MS,
                    .block = &s_no_block,
                    .result = RESULT_UNSET};
  waiter_t second = {.asked = HELD_BYTES,
                     .limit = WAIT_LIMIT_MS,
                     .block = &s_no_block,
                     .result = RESULT_UNSET};

  const ID first_child =
      test_spawn(get_block_into_waiter, CHILD_PRIORITY, &first);
  void *const freed = block[0];
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(s_mplid, freed));
  block[0] = NULL;
  check_pool(s_mplid, first_child, HELD_BYTES, HELD_BYTES,
             "the first child waits on");

  const ID second_child =
      test_spawn(get_block_into_waiter, CHILD_PRIORITY, &second);
  T_RTSK waiting;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(second_child, &waiting));
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, waiting.tskstat);
  TEST_ASSERT_EQUAL_HEX32(TTW_MPL, waiting.tskwait);
  check_pool(s_mplid, first_child, HELD_BYTES, HELD_BYTES,
             "the second child waits behind the first");

  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(FIRST_LIMIT_MS + 100));

  const INT first_result = first.result;
  void *const first_got = first.block;
  const BOOL first_interrupts_on = first.interrupts_on;
  const INT second_result = second.result;
  void *const second_got = second.block;
  const BOOL second_interrupts_on = second.interrupts_on;
  test_join_expect(2);
  TEST_ASSERT_EQUAL(E_TMOUT, first_result);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, first_got);
  TEST_ASSERT_TRUE(first_interrupts_on);
  TEST_ASSERT_EQUAL(E_OK, second_result);
  TEST_ASSERT_EQUAL_PTR(freed, second_got);
  TEST_ASSERT_TRUE(second_interrupts_on);
  check_free(s_mplid, 0, 0, "the second child holds the area");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(s_mplid, second_got));
  give_back_blocks_and_delete_pool(block);
}

// A wait that nobody ends returns E_TMOUT, and not before its time limit. Only
// a lower bound is checked: a stalled host makes the wait longer, never
// shorter. The call writes nothing, and leaves the pool with no waiter.
enum { TIMEOUT_MS = 50 };

static void tk_get_mpl_times_out_not_before_limit_and_leaves_pointer(void) {
  void *block[HELD];
  make_full_pool(block);

  const UW start = test_mtime_mid_tick();
  const ER result = tk_get_mpl(s_mplid, HELD_BYTES, &s_block, TIMEOUT_MS);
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
  check_free(s_mplid, 0, 0, "no task waits after the time-out");
  give_back_blocks_and_delete_pool(block);
}

// tk_rel_wai() ends the wait of the child with E_RLWAI, and the child writes
// nothing.
static void
tk_get_mpl_returns_e_rlwai_after_tk_rel_wai_and_leaves_pointer(void) {
  void *block[HELD];
  const ID child = make_full_pool_and_start_waiting_child(HELD_BYTES, block);

  const ER released = tk_rel_wai(child);

  const INT result = s_result;
  void *const got = s_block;
  const BOOL interrupts_on = s_interrupts_on;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_EQUAL(E_RLWAI, result);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, got);
  TEST_ASSERT_TRUE(interrupts_on);
  check_free(s_mplid, 0, 0, "no task waits after the release");
  give_back_blocks_and_delete_pool(block);
}

// tk_del_mpl() ends the wait of the child with E_DLT, and the child writes
// nothing. The pool is gone, so the case has nothing to give back.
static void tk_get_mpl_returns_e_dlt_after_tk_del_mpl_and_leaves_pointer(void) {
  void *block[HELD];
  make_full_pool_and_start_waiting_child(HELD_BYTES, block);

  const ER deleted = tk_del_mpl(s_mplid);

  const INT result = s_result;
  void *const got = s_block;
  const BOOL interrupts_on = s_interrupts_on;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_EQUAL(E_DLT, result);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, got);
  TEST_ASSERT_TRUE(interrupts_on);
  T_RMPL pool;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_mpl(s_mplid, &pool));
}

// A wait call is refused with interrupts disabled, even when a free area could
// hold the block. The refusal takes no block, writes nothing, and leaves
// interrupts disabled. The asserts come after EI(): a failed assert would leave
// them disabled.
static void
tk_get_mpl_with_interrupts_disabled_returns_e_ctx_and_takes_no_block(void) {
  const ID mplid = create_pool();
  s_block = &s_no_block;

  UINT intsts;
  DI(intsts);
  const ER taken = tk_get_mpl(mplid, UNIT, &s_block, TMO_FEVR);
  const BOOL off_after_get = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_EQUAL(E_CTX, taken);
  TEST_ASSERT_TRUE(off_after_get);
  TEST_ASSERT_EQUAL_PTR(&s_no_block, s_block);
  check_free(mplid, s_unused.frsz, s_unused.maxsz,
             "the refused call took no block");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
}

// Only tk_get_mpl() may wait. A task with interrupts disabled may create a
// pool, refer to it, give a block back to it, and delete it, and each call
// leaves interrupts disabled. The block is taken between the two windows, as
// tk_get_mpl() is refused with interrupts disabled.
static void
memory_pool_calls_that_cannot_wait_succeed_with_interrupts_disabled(void) {
  UINT intsts;
  DI(intsts);
  const ID mplid = make_pool();
  const BOOL off_after_create = !test_irq_enabled();
  T_RMPL fresh = {.wtsk = -1, .frsz = -1, .maxsz = -1};
  const ER referred = mplid > 0 ? tk_ref_mpl(mplid, &fresh) : E_SYS;
  const BOOL off_after_refer = !test_irq_enabled();
  EI(intsts);
  TEST_ASSERT_GREATER_THAN(0, mplid);
  TEST_ASSERT_TRUE(off_after_create);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_TRUE(off_after_refer);
  TEST_ASSERT_EQUAL(0, fresh.wtsk);
  check_free(mplid, fresh.frsz, fresh.maxsz,
             "the same with interrupts enabled");

  void *block = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, UNIT, &block, TMO_POL));

  DI(intsts);
  const ER released = tk_rel_mpl(mplid, block);
  const BOOL off_after_release = !test_irq_enabled();
  const ER deleted = tk_del_mpl(mplid);
  const BOOL off_after_delete = !test_irq_enabled();
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_TRUE(off_after_release);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_TRUE(off_after_delete);
}

// The size of the least pool.
#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT
enum { LEAST = 16 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_TLSF
enum { LEAST = 88 };
#else
enum { LEAST = 48 };
#endif

// The pools that tk_cre_mpl() takes or refuses here, also at the end of the
// address space. The call writes into the buffer of a pool that it takes, so
// such a row needs a real buffer. A row that it refuses may name an address
// that nothing is mapped at: the call does not touch the buffer then.
typedef struct {
  const char *what;
  SZ mplsz;
  UB *bufptr;
  BOOL accepted;
} pool_shape_t;

static void tk_cre_mpl_accepts_or_refuses_pool_by_size_and_address(void) {
  // The least pool below the end of the address space.
  UB *const top = (UB *)-(tkm_ureg)LEAST;
  const pool_shape_t shapes[] = {
      {"the least pool", LEAST, s_buffer, TRUE},
      {"an address that is no multiple of 16", LEAST + 8, s_buffer + 8, TRUE},
      {"a size below the least pool", LEAST - 8, s_buffer, FALSE},
      {"a size that is no multiple of 8", LEAST + 4, s_buffer, FALSE},
      {"an address that is no multiple of 8", LEAST + 8, s_buffer + 4, FALSE},
      {"a NULL address", LEAST, NULL, FALSE},
      {"a pool that ends at the end of the address space", LEAST, top, FALSE},
      {"a pool that runs past the end of the address space", LEAST + 16, top,
       FALSE},
  };

  for (UINT i = 0; i < sizeof(shapes) / sizeof(shapes[0]); ++i) {
    const pool_shape_t *const shape = &shapes[i];
    const ID result = tk_cre_mpl(&(T_CMPL){.mplatr = TA_TFIFO | TA_USERBUF,
                                           .mplsz = shape->mplsz,
                                           .bufptr = shape->bufptr});
    if (shape->accepted) {
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, result, shape->what);
      T_RMPL state;
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mpl(result, &state), shape->what);
      TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(UNIT, state.maxsz, shape->what);
      void *largest;
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_get_mpl(result, state.maxsz, &largest, TMO_POL),
          shape->what);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mpl(result), shape->what);
    } else {
      TEST_ASSERT_EQUAL_MESSAGE(E_PAR, result, shape->what);
    }
  }
}

static const test_case_t s_cases[] = {
    CASE(memory_pool_hands_out_blocks_inside_buffer_and_merges_them_back),
    CASE(tk_get_mpl_returns_e_ok_and_block_of_released_area_to_waiting_task),
    CASE(tk_get_mpl_gives_free_area_to_next_waiter_when_first_waiter_times_out),
    CASE(tk_get_mpl_times_out_not_before_limit_and_leaves_pointer),
    CASE(tk_get_mpl_returns_e_rlwai_after_tk_rel_wai_and_leaves_pointer),
    CASE(tk_get_mpl_returns_e_dlt_after_tk_del_mpl_and_leaves_pointer),
    CASE(tk_get_mpl_with_interrupts_disabled_returns_e_ctx_and_takes_no_block),
    CASE(memory_pool_calls_that_cannot_wait_succeed_with_interrupts_disabled),
    CASE(tk_cre_mpl_accepts_or_refuses_pool_by_size_and_address),
};

TEST_SUITE_MAIN("variable-memory-pool", s_cases, 5000)
