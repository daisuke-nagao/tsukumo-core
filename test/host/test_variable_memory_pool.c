/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Variable-size memory pools: creation (argument precedence, the attributes and
// the sizes and addresses that are accepted or refused, the contexts in which
// the call is permitted).

#include <limits.h>
#include <stdint.h>
#include <string.h>

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// The buffer of a pool is a multiple of the unit of the areas, which is also
// the alignment of the buffer, and holds at least a header and the smallest
// block, which is one unit.
enum {
  UNIT = TKMC_MPL_UNIT,
  SMALLEST_POOL = 2 * UNIT,
  POOL_BYTES = 256,
  FILL = 0xa5,
};

_Alignas(16) static unsigned char s_pools[CFN_MAX_MPLID][POOL_BYTES];
_Alignas(16) static unsigned char s_unaligned_pool[POOL_BYTES + UNIT];
static int s_extended_info;

// Addresses that creation must refuse without touching them, so they need not
// be memory: the kernel only does arithmetic with them. A pool whose end is one
// past the highest address, which is 0 again, runs past the end of the address
// space, and so does every pool that starts above it.
#define LOWEST_WRAPPING_BEGIN ((void *)(UINTPTR_MAX - POOL_BYTES + 1))
#define LOW_ADDRESS ((void *)UNIT)

static T_CMPL packet(ATR mplatr, SZ mplsz, void *bufptr) {
  return (T_CMPL){.exinf = &s_extended_info,
                  .mplatr = mplatr,
                  .mplsz = mplsz,
                  .bufptr = bufptr};
}

static ID create_pool(ATR mplatr, SZ mplsz, void *bufptr) {
  T_CMPL pk = packet(mplatr, mplsz, bufptr);
  ID mplid = tk_cre_mpl(&pk);
  TEST_ASSERT_GREATER_THAN(0, mplid);
  return mplid;
}

static void exhaust_pools(void) {
  for (UINT i = 0; i < CFN_MAX_MPLID; ++i) {
    ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[i]);
    TEST_ASSERT_EQUAL(i + 1, mplid);
  }
}

// Fills the buffers with a value that is no header, so that a header written
// into them, and bytes written beside it, both show.
static void fill_buffers(void) {
  memset(s_pools, FILL, sizeof s_pools);
  memset(s_unaligned_pool, FILL, sizeof s_unaligned_pool);
}

static void assert_filled(const unsigned char *buffer, size_t bytes,
                          const char *where) {
  for (size_t i = 0; i < bytes; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FILL, buffer[i], where);
  }
}

// A created pool has the fields of its packet, no task waiting, and is off the
// list of free control blocks.
static void check_created_fields(ID mplid, const T_CMPL *pk) {
  const MPLCB *mplcb = &tkmc_mplcbs[mplid - 1];
  TEST_ASSERT_EQUAL(mplid, mplcb->mplid);
  TEST_ASSERT_EQUAL_PTR(pk->exinf, mplcb->exinf);
  TEST_ASSERT_EQUAL_HEX(pk->mplatr, mplcb->mplatr);
  TEST_ASSERT_EQUAL(pk->mplsz, mplcb->mplsz);
  TEST_ASSERT_EQUAL_PTR(pk->bufptr, mplcb->bufptr);
  TEST_ASSERT_TRUE(tkmc_list_empty(&mplcb->wait_queue));
  TEST_ASSERT_FALSE(host_in_queue(&tkmc_free_mplcb, &mplcb->free_link));
}

// Creation writes one header, at the start of the pool: a free area that
// reaches its end. The rest of s_pools[0], which holds FILL bytes before the
// call, stays as it was.
static void check_only_first_header_written(size_t offset, SZ mplsz,
                                            const char *where) {
  unsigned char expected[POOL_BYTES];
  memset(expected, FILL, sizeof expected);
  const tkmc_area header = {.size = (UW)mplsz, .used = 0};
  memcpy(expected + offset, &header, sizeof header);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(expected, s_pools[0], POOL_BYTES, where);
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR mplatr;
  SZ mplsz;
  void *bufptr;
  BOOL in_isr;
  ER expected;
} create_refusal_t;

// Each row also has all later failure conditions present: an exhausted table,
// and where relevant an ISR. The first failing check must determine the result.
// The rows that would be accepted but for the table or the ISR have a size that
// differs from the one of the pools that fill the table, so that a header they
// wrote would show.
static const create_refusal_t s_precedence[] = {
    {"NULL packet", TRUE, TA_USERBUF | TA_DSNAME, -1, NULL, TRUE, E_PAR},
    {"reserved attribute", FALSE, TA_DSNAME, -1, NULL, TRUE, E_RSATR},
    {"missing TA_USERBUF", FALSE, TA_TPRI, -1, NULL, TRUE, E_NOSPT},
    {"bad fields", FALSE, TA_USERBUF | TA_TPRI, 0, s_pools[0], TRUE, E_PAR},
    {"ISR", FALSE, TA_USERBUF | TA_TFIFO, POOL_BYTES / 2, s_pools[0], TRUE,
     E_CTX},
    {"full table", FALSE, TA_USERBUF | TA_TFIFO, POOL_BYTES / 2, s_pools[0],
     FALSE, E_LIMIT},
};

static void test_tk_cre_mpl_checks_arguments_before_isr_and_limit(void) {
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const char *where = s_precedence[i].name;
    host_reset();
    exhaust_pools();

    host_context_t context = {0};
    if (s_precedence[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CMPL pk = packet(s_precedence[i].mplatr, s_precedence[i].mplsz,
                       s_precedence[i].bufptr);
    host_snapshot_t before;
    host_take_snapshot(&before);
    unsigned char buffer[POOL_BYTES];
    memcpy(buffer, s_pools[0], POOL_BYTES);
    const BOOL interrupts = host_interrupts_enabled();

    ID result = tk_cre_mpl(s_precedence[i].packet_is_null ? NULL : &pk);
    TEST_ASSERT_EQUAL_MESSAGE(s_precedence[i].expected, result, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(interrupts, host_interrupts_enabled(),
                                   where);
    if (s_precedence[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
    }
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(buffer, s_pools[0], POOL_BYTES, where);
    if (s_precedence[i].in_isr) {
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

static const struct {
  const char *name;
  ATR mplatr;
} s_attributes[] = {
    {"TA_TFIFO", TA_USERBUF | TA_TFIFO},
    {"TA_TPRI", TA_USERBUF | TA_TPRI},
    {"TA_NODISWAI", TA_USERBUF | TA_NODISWAI},
    {"TA_TPRI and TA_NODISWAI", TA_USERBUF | TA_TPRI | TA_NODISWAI},
    // The kernel has one privilege level, and the specification has it accept
    // the protection levels all the same.
    {"TA_RNG1", TA_USERBUF | TA_RNG1},
    {"TA_RNG2", TA_USERBUF | TA_RNG2},
    {"TA_RNG3 and TA_TPRI", TA_USERBUF | TA_RNG3 | TA_TPRI},
};

static void
test_tk_cre_mpl_accepts_attributes_and_writes_only_first_header(void) {
  for (UINT i = 0; i < HOST_COUNT(s_attributes); ++i) {
    const char *where = s_attributes[i].name;
    host_reset();
    fill_buffers();
    T_CMPL pk = packet(s_attributes[i].mplatr, POOL_BYTES, s_pools[0]);

    ID mplid = tk_cre_mpl(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mplid, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    check_created_fields(mplid, &pk);
    check_only_first_header_written(0, POOL_BYTES, where);
    host_check_kernel_state();
  }
}

static const struct {
  const char *name;
  SZ mplsz;
  size_t offset; // From the start of s_pools[0]
} s_limits[] = {
    {"the smallest pool", SMALLEST_POOL, 0},
    {"a pool that fills the buffer", POOL_BYTES, 0},
    // Only the unit is needed, not more: the buffer is at a multiple of it that
    // is no multiple of twice the unit.
    {"a buffer at an odd multiple of the unit", POOL_BYTES - UNIT, UNIT},
};

static void test_tk_cre_mpl_accepts_sizes_and_addresses_at_the_limits(void) {
  for (UINT i = 0; i < HOST_COUNT(s_limits); ++i) {
    const char *where = s_limits[i].name;
    host_reset();
    fill_buffers();
    T_CMPL pk = packet(TA_USERBUF | TA_TFIFO, s_limits[i].mplsz,
                       s_pools[0] + s_limits[i].offset);

    ID mplid = tk_cre_mpl(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mplid, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    check_created_fields(mplid, &pk);
    check_only_first_header_written(s_limits[i].offset, s_limits[i].mplsz,
                                    where);
    host_check_kernel_state();
  }
}

static const struct {
  const char *name;
  SZ mplsz;
  void *bufptr;
} s_bad_pools[] = {
    {"size 0", 0, s_pools[0]},
    {"size of one header", UNIT, s_pools[0]},
    {"size one byte below the smallest pool", SMALLEST_POOL - 1, s_pools[0]},
    {"size one byte past a multiple of the unit", POOL_BYTES - UNIT + 1,
     s_pools[0]},
    {"size of a multiple of half the unit that is no multiple of the unit",
     POOL_BYTES - UNIT / 2, s_pools[0]},
    {"negative size", -POOL_BYTES, s_pools[0]},
    // As an unsigned number, a negative size is so large that only the end of
    // the pool, past the address space, would refuse it, and not at a low
    // address, where only the size itself can.
    {"negative size with a buffer at a low address", -POOL_BYTES, LOW_ADDRESS},
    {"the lowest size", INT_MIN, LOW_ADDRESS},
    {"NULL buffer", POOL_BYTES, NULL},
    {"buffer one byte past an aligned address", POOL_BYTES,
     s_unaligned_pool + 1},
    {"buffer half a unit past an aligned address", POOL_BYTES,
     s_pools[0] + UNIT / 2},
    {"a pool that ends where the address space does", POOL_BYTES,
     LOWEST_WRAPPING_BEGIN},
    {"a pool that runs past the end of the address space", POOL_BYTES,
     (void *)(UINTPTR_MAX - SMALLEST_POOL + 1)},
};

static void test_tk_cre_mpl_rejects_bad_sizes_and_addresses(void) {
  for (UINT i = 0; i < HOST_COUNT(s_bad_pools); ++i) {
    const char *where = s_bad_pools[i].name;
    host_reset();
    fill_buffers();
    T_CMPL pk = packet(TA_USERBUF | TA_TFIFO, s_bad_pools[i].mplsz,
                       s_bad_pools[i].bufptr);
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_cre_mpl(&pk), where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    assert_filled(s_pools[0], sizeof s_pools, where);
    assert_filled(s_unaligned_pool, sizeof s_unaligned_pool, where);
    host_check_kernel_state();
  }
}

static void test_tk_cre_mpl_allows_task_di_and_keeps_interrupts_off(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  UINT intsts = 0;
  DI(intsts);

  T_CMPL pk = packet(TA_USERBUF | TA_TPRI, POOL_BYTES, s_pools[0]);
  ID mplid = tk_cre_mpl(&pk);
  TEST_ASSERT_GREATER_THAN(0, mplid);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  check_created_fields(mplid, &pk);

  for (UINT i = 1; i < CFN_MAX_MPLID; ++i) {
    pk.bufptr = s_pools[i];
    TEST_ASSERT_GREATER_THAN(0, tk_cre_mpl(&pk));
  }
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpl(&pk));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  host_check_kernel_state();
}

static void test_tk_cre_mpl_returns_ids_in_order_and_refuses_when_full(void) {
  exhaust_pools();
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mplcb));

  T_CMPL full = packet(TA_USERBUF | TA_TFIFO, POOL_BYTES / 2, s_pools[0]);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpl(&full));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a refused create at the pool limit");
  host_check_kernel_state();
}

void run_variable_memory_pool_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mpl_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_mpl_accepts_attributes_and_writes_only_first_header);
  RUN_TEST(test_tk_cre_mpl_accepts_sizes_and_addresses_at_the_limits);
  RUN_TEST(test_tk_cre_mpl_rejects_bad_sizes_and_addresses);
  RUN_TEST(test_tk_cre_mpl_allows_task_di_and_keeps_interrupts_off);
  RUN_TEST(test_tk_cre_mpl_returns_ids_in_order_and_refuses_when_full);
}
