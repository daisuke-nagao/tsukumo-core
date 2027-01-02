/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// What a variable-size memory pool promises with every method of
// TKM_MPL_ALLOCATOR. CMake builds this file once for each method. Where a block
// lies in the pool is not promised, so no test here depends on it.

#include <string.h>

#include <sys/config.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "mpl_allocator.h"
#include "variable_memory_pool.h"

enum { POOL_BYTES = 8192, SLOTS = 64, TASKS = 24, STEPS = 20000 };

extern ID tkmc_kmalloc_pool;

typedef struct {
  UB *blk;
  SZ size;
  UB value;
} slot_t;

_Alignas(16) static UB s_buffer[POOL_BYTES + 16];
static slot_t s_slots[SLOTS];
static UINT s_random;

void setUp(void) {
  host_reset();
  tkmc_kmalloc_pool = 0;
  s_random = 1;
  memset(s_buffer, 0xa5, sizeof(s_buffer));
  memset(s_slots, 0, sizeof(s_slots));
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}
void tearDown(void) {}

static UINT next_random(void) {
  s_random = s_random * 1103515245U + 12345U;
  return (s_random >> 8) & 0xffffffU;
}

static ID create_pool(SZ mplsz) {
  return tk_cre_mpl(&(T_CMPL){
      .mplatr = TA_USERBUF | TA_TFIFO, .mplsz = mplsz, .bufptr = s_buffer});
}

static T_RMPL state_of(ID mplid) {
  T_RMPL state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mpl(mplid, &state));
  return state;
}

static void expect_kept(const slot_t *slot) {
  for (SZ i = 0; i < slot->size; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(slot->value, slot->blk[i],
                                   "a block lost its contents");
  }
}

static void fill(slot_t *slot, UB *blk, SZ size) {
  *slot = (slot_t){.blk = blk, .size = size, .value = (UB)next_random()};
  memset(blk, slot->value, (size_t)size);
}

static void expect_apart(const slot_t *slot) {
  TEST_ASSERT_EQUAL_UINT(0, (uintptr_t)slot->blk % 8);
  TEST_ASSERT_TRUE(slot->blk >= s_buffer);
  for (UINT i = 0; i < SLOTS; ++i) {
    const slot_t *const other = &s_slots[i];
    TEST_ASSERT_TRUE_MESSAGE(other == slot || other->blk == NULL ||
                                 other->blk + other->size <= slot->blk ||
                                 slot->blk + slot->size <= other->blk,
                             "two blocks overlap");
  }
}

// The size in bytes of the smallest pool.
#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT
enum { LEAST = 16 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_HALF_FIT
enum { LEAST = 48 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_TLSF
enum { LEAST = 88 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_O1HEAP
enum { LEAST = 48 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
enum { LEAST = 48 };
#endif

// Every size has one answer: E_PAR, or a pool that gives its largest block. So
// no size makes a pool that can give nothing, and none writes past its end.
static void test_a_pool_gives_its_largest_block_and_refuses_a_larger_one(void) {
  SZ smallest = 0;
  for (SZ mplsz = 8; mplsz <= POOL_BYTES; mplsz += 8) {
    memset(s_buffer, 0xa5, sizeof(s_buffer));
    host_snapshot_t before;
    host_take_snapshot(&before);
    const ID mplid = create_pool(mplsz);
    if (mplid < E_OK) {
      TEST_ASSERT_EQUAL(E_PAR, mplid);
      TEST_ASSERT_EQUAL_MESSAGE(0, smallest, "a larger pool was refused");
      host_assert_unchanged(&before, "a pool that is too small");
      TEST_ASSERT_EACH_EQUAL_HEX8(0xa5, s_buffer, sizeof(s_buffer));
      continue;
    }
    smallest = smallest == 0 ? mplsz : smallest;
    const SZ largest = state_of(mplid).maxsz;
    TEST_ASSERT_GREATER_OR_EQUAL(8, largest);
    TEST_ASSERT_LESS_OR_EQUAL(mplsz - 8, largest);
    void *blk = NULL;
    TEST_ASSERT_EQUAL(E_PAR, tk_get_mpl(mplid, largest + 1, &blk, TMO_FEVR));
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, largest, &blk, TMO_POL));
    memset(blk, 0, (size_t)largest);
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));
    TEST_ASSERT_EQUAL(largest, state_of(mplid).maxsz);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xa5, s_buffer[mplsz], "wrote past the end");
    TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
  }
  TEST_ASSERT_EQUAL(LEAST, smallest);
}

// After any run of calls the blocks lie apart and keep their contents, a block
// can be had if it has at most maxsz bytes and not otherwise, a wrong address
// is refused, and the free memory joins again when every block is back.
static void random_run(SZ mplsz, UINT largest_request) {
  const ID mplid = create_pool(mplsz);
  TEST_ASSERT_GREATER_THAN(0, mplid);
  const T_RMPL unused = state_of(mplid);
  UINT refused = 0;
  for (UINT step = 0; step < STEPS; ++step) {
    slot_t *const slot = &s_slots[next_random() % SLOTS];
    const UINT what = next_random() % 8;
    if (slot->blk == NULL) {
      const SZ maxsz = state_of(mplid).maxsz;
      const SZ size = what == 0 && maxsz > 0
                          ? maxsz
                          : 1 + (SZ)(next_random() % largest_request);
      void *blk = NULL;
      const ER ercd = tk_get_mpl(mplid, size, &blk, TMO_POL);
      if (ercd == E_OK) {
        TEST_ASSERT_LESS_OR_EQUAL_MESSAGE(maxsz, size,
                                          "more than maxsz was to be had");
        fill(slot, blk, size);
        expect_apart(slot);
      } else {
        TEST_ASSERT_EQUAL(size > unused.maxsz ? E_PAR : E_TMOUT, ercd);
        TEST_ASSERT_GREATER_THAN_MESSAGE(maxsz, size,
                                         "maxsz was not to be had");
        ++refused;
      }
      continue;
    }
    expect_kept(slot);
    if (what == 0) {
      slot->size = 1 + (SZ)(next_random() % (UINT)slot->size);
      TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, slot->blk, slot->size));
      expect_kept(slot);
      continue;
    }
    TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, slot->blk + 4));
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, slot->blk));
    TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, slot->blk));
    slot->blk = NULL;
  }
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, refused, "the pool was never full");
  host_check_kernel_state();
  for (UINT i = 0; i < SLOTS; ++i) {
    if (s_slots[i].blk != NULL) {
      expect_kept(&s_slots[i]);
      TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, s_slots[i].blk));
      s_slots[i].blk = NULL;
    }
  }
  const T_RMPL after = state_of(mplid);
  TEST_ASSERT_EQUAL_MESSAGE(unused.frsz, after.frsz, "memory was lost");
  TEST_ASSERT_EQUAL_MESSAGE(unused.maxsz, after.maxsz, "areas did not join");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
}
static void test_a_random_run_keeps_every_promise(void) {
  for (UINT seed = 1; seed <= 10; ++seed) {
    s_random = seed * 7919;
    random_run(POOL_BYTES, 400);
    random_run(POOL_BYTES, 4000);
    random_run(1000, 100);
  }
}

static void test_an_address_outside_the_blocks_is_refused(void) {
  const ID mplid = create_pool(1024);
  const T_RMPL unused = state_of(mplid);
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 100, &blk, TMO_POL));
  static UB s_before[sizeof(s_buffer)];
  memcpy(s_before, s_buffer, sizeof(s_buffer));
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UB *p = s_buffer; p <= s_buffer + 1032; p += 4) {
    if (p != blk) {
      TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, p));
    }
  }
  TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, (void *)8));
  TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, (void *)(UINTPTR_MAX - 7)));
  // The low 32 bits are those of the block.
  TEST_ASSERT_EQUAL(E_PAR,
                    tk_rel_mpl(mplid, (void *)((uintptr_t)blk + (1ULL << 32))));
  host_assert_unchanged(&before, "a release of no block");
  TEST_ASSERT_EQUAL_MEMORY(s_before, s_buffer, sizeof(s_buffer));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));
  TEST_ASSERT_EQUAL(unused.maxsz, state_of(mplid).maxsz);
}

// The pool ends where s_buffer ends, so that AddressSanitizer reports a check
// that reads behind it.
static void test_the_check_of_an_address_reads_nothing_behind_the_pool(void) {
  const ID mplid = create_pool(sizeof(s_buffer));
  const uintptr_t end = (uintptr_t)s_buffer + sizeof(s_buffer);
  TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, (void *)end));
  TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, (void *)(end + 8)));
}

// Taking one free area must not hide another of a nearby size from a smaller
// request: a pool with no other free memory gives both.
static void test_two_free_areas_of_nearby_sizes_are_both_found(void) {
  const ID mplid = create_pool(1024);
  void *first;
  void *second;
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 64, &first, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 8, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 80, &second, TMO_POL));
  while (tk_get_mpl(mplid, 8, &blk, TMO_POL) == E_OK) {
  }
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, first));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, second));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 32, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 32, &blk, TMO_POL));
}

// A request that the smaller of two free areas holds leaves the larger one
// whole, so that a larger request can still have it. The areas are those of
// blocks of `small` and `large` bytes, and the pool has no other free memory.
static void expect_taken_from_smaller_area(SZ request, SZ small, SZ large) {
  const ID mplid = create_pool(1024);
  void *first;
  void *second;
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, small, &first, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 8, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, large, &second, TMO_POL));
  while (tk_get_mpl(mplid, 8, &blk, TMO_POL) == E_OK) {
  }
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, first));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, second));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, request, &blk, TMO_POL));
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_get_mpl(mplid, large, &blk, TMO_POL),
                            "the small request took from the larger area");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
}
static void test_a_small_request_leaves_the_larger_area_to_a_larger_one(void) {
  expect_taken_from_smaller_area(56, 56, 120);
  expect_taken_from_smaller_area(24, 56, 120);
#if TKM_MPL_ALLOCATOR == TKM_MPL_TLSF
  // Areas of 64 and 96 bytes: the same power of 2, but not the same list.
  expect_taken_from_smaller_area(56, 56, 88);
#elif TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
  // Areas of 80 and 128 bytes. The smaller one is in the list that a search
  // without tries leaves out, because that list can have areas too small.
  expect_taken_from_smaller_area(72, 72, 120);
#endif
}

// The shortest rest that a pool can use is 16 bytes, a header and 8 bytes of
// block. The pool has no free memory but one area of 32 bytes, which therefore
// gives two blocks.
static void test_the_shortest_rest_of_an_area_stays_free(void) {
  const ID mplid = create_pool(1024);
  void *area;
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 24, &area, TMO_POL));
  while (tk_get_mpl(mplid, 8, &blk, TMO_POL) == E_OK) {
  }
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, area));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 8, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 8, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_get_mpl(mplid, 8, &blk, TMO_POL));
}

static void test_a_block_that_shrinks_gives_the_rest_of_its_area_back(void) {
  const ID mplid = create_pool(1024);
  const SZ largest = state_of(mplid).maxsz;
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 8, &blk, TMO_POL));
  const T_RMPL small = state_of(mplid);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));

  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, largest, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, blk, 8));
  const T_RMPL shrunk = state_of(mplid);
  TEST_ASSERT_EQUAL(small.frsz, shrunk.frsz);
  TEST_ASSERT_EQUAL(small.maxsz, shrunk.maxsz);
}

#if TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
// One list holds all the free areas, as their sizes are from 64 to 127 bytes,
// and one of them is long enough. The search finds it in 3 of its places in the
// list, whatever the order of the list is.
static void test_a_search_tries_three_areas_of_a_list(void) {
  enum { AREAS = 8 };
  UINT found = 0;
  for (UINT fits = 0; fits < AREAS; ++fits) {
    const ID mplid = create_pool(1024);
    void *blks[AREAS];
    void *blk;
    for (UINT i = 0; i < AREAS; ++i) {
      TEST_ASSERT_EQUAL(
          E_OK, tk_get_mpl(mplid, i == fits ? 88 : 64, &blks[i], TMO_POL));
      TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 8, &blk, TMO_POL));
    }
    while (tk_get_mpl(mplid, 8, &blk, TMO_POL) == E_OK) {
    }
    for (UINT i = 0; i < AREAS; ++i) {
      TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blks[i]));
    }
    const ER ercd = tk_get_mpl(mplid, 88, &blk, TMO_POL);
    TEST_ASSERT_TRUE(ercd == E_OK || ercd == E_TMOUT);
    found += ercd == E_OK ? 1 : 0;
    TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
  }
  TEST_ASSERT_EQUAL(3, found);
}
#endif

// The bytes of a block can look like a header by chance. A method that finds an
// area by its header alone still refuses the address unless everything agrees.
// Its header has the size of the area, with bit 0 set while it is in use, and
// the size of the area before it. Each row has the bytes of a block with an
// area of 16 bytes at 0, one in use at 16 and one behind that, but for one
// thing that does not agree.
static void test_bytes_that_look_like_headers_are_refused(void) {
  const ID mplid = create_pool(1024);
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 64, &blk, TMO_POL));
  const UW to_end = (UW)(s_buffer + 1024 - ((UB *)blk + 16));
  const struct {
    const char *what;
    UINT block; // The word whose address goes back
    UW words[12];
  } ROWS[] = {
      {"the area before has another size",
       6,
       {24, 0, 0, 0, 16 | 1, 16, 0, 0, 16, 16}},
      {"the area after says another size",
       6,
       {16, 0, 0, 0, 16 | 1, 16, 0, 0, 16, 24}},
      {"not in use", 6, {16, 0, 0, 0, 16, 16, 0, 0, 16, 16}},
      {"another bit set", 6, {16, 0, 0, 0, 16 | 3, 16, 0, 0, 16, 16}},
      {"too short for a block", 6, {16, 0, 0, 0, 8 | 1, 16, 16, 8}},
      {"runs past the end of the pool", 6, {16, 0, 0, 0, (to_end + 8) | 1, 16}},
      {"at no multiple of 8", 7, {0, 16, 0, 0, 0, 16 | 1, 16, 0, 0, 16, 16}},
      {"no area before", 6, {16, 0, 0, 0, 16 | 1, 0, 0, 0, 16, 16}},
      {"the size before is no multiple of 8",
       6,
       {16, 0, 0, 0, 16 | 1, 13, 0, 0, 16, 16}},
      {"the area before starts before the pool",
       6,
       {16, 0, 0, 0, 16 | 1, 4096, 0, 0, 16, 16}},
  };
  for (UINT i = 0; i < sizeof(ROWS) / sizeof(ROWS[0]); ++i) {
    memcpy(blk, ROWS[i].words, sizeof(ROWS[i].words));
    host_snapshot_t before;
    host_take_snapshot(&before);
    const SZ frsz = state_of(mplid).frsz;
    TEST_ASSERT_EQUAL_MESSAGE(
        E_PAR, tk_rel_mpl(mplid, (UW *)blk + ROWS[i].block), ROWS[i].what);
    host_assert_unchanged(&before, ROWS[i].what);
    TEST_ASSERT_EQUAL_MESSAGE(frsz, state_of(mplid).frsz, ROWS[i].what);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));
}

// The bytes of one block look like the header of a block, at every place and
// with every size for the area before it that stays in the pool. No such area
// starts inside the block. What a pool keeps in front of its first area is no
// area either, although a word there can have that size.
static void test_a_header_without_an_area_before_it_is_refused(void) {
  enum { SIZE = 480 };
  const ID mplid = create_pool(1024);
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, SIZE, &blk, TMO_POL));
  memset(blk, 0, SIZE);
  const SZ frsz = state_of(mplid).frsz;
  for (UW at = 0; at + 24 <= SIZE; at += 8) {
    UW *const header = (UW *)((UB *)blk + at);
    header[0] = 16 | 1;
    header[5] = 16;
    for (UB *before = s_buffer; before < (UB *)header; before += 8) {
      header[1] = (UW)((UB *)header - before);
      TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, header + 2));
    }
    memset(header, 0, 24);
  }
  TEST_ASSERT_EQUAL(frsz, state_of(mplid).frsz);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));
}

// The figures of docs/kernel/behavior/memory-pools.md: the free bytes of an
// unused pool of 8192 bytes, the largest block that it can give, and what a
// block of 48 bytes takes from it. They tell the methods apart.
static void test_the_method_is_the_one_that_was_selected(void) {
#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT
  enum { FREE = 8184, LARGEST = 8184, TAKEN = 56 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_HALF_FIT
  enum { FREE = 8120, LARGEST = 4088, TAKEN = 56 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_TLSF
  enum { FREE = 7888, LARGEST = 7672, TAKEN = 56 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_O1HEAP
  enum { FREE = 8120, LARGEST = 4088, TAKEN = 64 };
#elif TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
  enum { FREE = 8120, LARGEST = 8120, TAKEN = 56 };
#endif
  const ID mplid = create_pool(8192);
  const T_RMPL unused = state_of(mplid);
  TEST_ASSERT_EQUAL(FREE, unused.frsz);
  TEST_ASSERT_EQUAL(LARGEST, unused.maxsz);
  void *blk;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 48, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(TAKEN, unused.frsz - state_of(mplid).frsz);
}

// A request of up to the largest block waits, and the release of the last block
// serves it at the latest, whatever the method rounds the request to.
static void test_a_waiter_is_served_when_every_block_is_back(void) {
  const ID mplid = create_pool(1024);
  const SZ largest = state_of(mplid).maxsz;
  void *blks[64];
  UINT count = 0;
  while (count < 64 && tk_get_mpl(mplid, 24, &blks[count], TMO_POL) == E_OK) {
    ++count;
  }
  TEST_ASSERT_GREATER_THAN(1, count);
  const ID releaser = host_make_task(HOST_LOW_PRIORITY);
  void *served = NULL;
  const ID waiter = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_get_mpl(mplid, largest, &served, TMO_FEVR));
  host_set_current(releaser);
  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blks[i]));
  }
  TEST_ASSERT_NOT_NULL(served);
  host_check_kernel_state();
}

// No task waits for memory that the pool can give: host_check_kernel_state()
// looks at the request of the first waiter after every call. In a
// pool in the order of priority a task can take a block ahead of the waiters,
// and the search of a method may find more after that than before.
static void test_no_task_waits_while_its_request_fits(void) {
  static void *blks[TASKS]; // What each task has, or NULL
  UINT waits = 0;
  UINT ahead = 0; // Blocks that a task took while another one waited
  for (UINT seed = 1; seed <= 10; ++seed) {
    host_reset();
    memset(blks, 0, sizeof(blks));
    s_random = seed * 7919;
    const ID mplid = tk_cre_mpl(&(T_CMPL){
        .mplatr = TA_USERBUF | TA_TPRI, .mplsz = 1024, .bufptr = s_buffer});
    TEST_ASSERT_GREATER_THAN(0, mplid);
    const T_RMPL unused = state_of(mplid);
    ID tasks[TASKS];
    for (UINT i = 0; i < TASKS; ++i) {
      tasks[i] = host_make_task((PRI)(HOST_HIGH_PRIORITY + i % 3));
    }
    for (UINT step = 0; step < STEPS; ++step) {
      const UINT i = next_random() % TASKS;
      if (host_refer(tasks[i]).tskstat == TTS_WAI) {
        continue;
      }
      host_set_current(tasks[i]);
      if (blks[i] != NULL) {
        TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blks[i]));
        blks[i] = NULL;
      } else {
        const SZ size = 1 + (SZ)(next_random() % 120);
        const BOOL others_wait = state_of(mplid).wtsk != 0;
        BOOL waited;
        volatile ER ercd = E_SYS;
        HOST_TRY_WAIT(waited,
                      ercd = tk_get_mpl(mplid, size, &blks[i], TMO_FEVR));
        if (waited) {
          ++waits;
        } else {
          TEST_ASSERT_EQUAL(E_OK, ercd);
          TEST_ASSERT_NOT_NULL(blks[i]);
          ahead += others_wait ? 1 : 0;
        }
      }
      host_check_kernel_state();
      host_log_count = 0; // The log has no room for so many calls
    }

    // A task that is served on the way gives its block back in a later round.
    for (BOOL some_out = TRUE; some_out;) {
      some_out = FALSE;
      for (UINT i = 0; i < TASKS; ++i) {
        if (blks[i] != NULL) {
          host_set_current(tasks[i]);
          TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blks[i]));
          blks[i] = NULL;
          some_out = TRUE;
        }
      }
    }
    const T_RMPL after = state_of(mplid);
    TEST_ASSERT_EQUAL(0, after.wtsk);
    TEST_ASSERT_EQUAL_MESSAGE(unused.frsz, after.frsz, "memory was lost");
    TEST_ASSERT_EQUAL_MESSAGE(unused.maxsz, after.maxsz, "areas did not join");
  }
  TEST_ASSERT_GREATER_THAN(0, waits);
  TEST_ASSERT_GREATER_THAN(0, ahead);
}

static void test_kmalloc_gives_the_largest_block_less_its_own_header(void) {
  const SZ largest = tkmc_mpl_max_block(TKM_KMALLOC_SIZE) - 8;
  TEST_ASSERT_NULL(Kmalloc((size_t)largest + 1));
  void *const blk = Kmalloc((size_t)largest);
  TEST_ASSERT_NOT_NULL(blk);
  memset(blk, 0, (size_t)largest);
  Kfree(blk);
  TEST_ASSERT_NOT_NULL(Kmalloc((size_t)largest));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_pool_gives_its_largest_block_and_refuses_a_larger_one);
  RUN_TEST(test_a_random_run_keeps_every_promise);
  RUN_TEST(test_an_address_outside_the_blocks_is_refused);
  RUN_TEST(test_the_check_of_an_address_reads_nothing_behind_the_pool);
  RUN_TEST(test_a_waiter_is_served_when_every_block_is_back);
  RUN_TEST(test_two_free_areas_of_nearby_sizes_are_both_found);
  RUN_TEST(test_a_small_request_leaves_the_larger_area_to_a_larger_one);
  RUN_TEST(test_the_shortest_rest_of_an_area_stays_free);
  RUN_TEST(test_a_block_that_shrinks_gives_the_rest_of_its_area_back);
  RUN_TEST(test_bytes_that_look_like_headers_are_refused);
  RUN_TEST(test_a_header_without_an_area_before_it_is_refused);
  RUN_TEST(test_the_method_is_the_one_that_was_selected);
  RUN_TEST(test_no_task_waits_while_its_request_fits);
#if TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
  RUN_TEST(test_a_search_tries_three_areas_of_a_list);
#endif
  RUN_TEST(test_kmalloc_gives_the_largest_block_less_its_own_header);
  return UNITY_END();
}
