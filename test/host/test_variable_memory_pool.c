/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Variable-size memory pools: creation (argument precedence, the attributes and
// the sizes and addresses that are accepted or refused, the contexts in which
// the call is permitted), reference, deletion, the acquisition and release of
// blocks (how a pool splits and merges its areas), and the tasks that wait for
// a block.

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "timer.h"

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

// A packet that holds values the kernel never reports, so that a refused call
// that writes to it, and an accepted call that leaves a field out, both show.
static int s_unwritten;

static T_RMPL unwritten_state(void) {
  return (T_RMPL){.exinf = &s_unwritten, .wtsk = -1, .frsz = -1, .maxsz = -1};
}

static void assert_unwritten(const T_RMPL *state, const char *where) {
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, state->exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->frsz, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->maxsz, where);
}

// Refers to the pool, and checks what it reports and that the call changed
// nothing and left interrupts as they were.
static void check_state(ID mplid, void *exinf, ID wtsk, SZ frsz, SZ maxsz,
                        const char *where) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  const BOOL interrupts = host_interrupts_enabled();
  T_RMPL state = unwritten_state();
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mpl(mplid, &state), where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(interrupts, host_interrupts_enabled(), where);
  host_assert_unchanged(&before, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(exinf, state.exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(wtsk, state.wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(frsz, state.frsz, where);
  TEST_ASSERT_EQUAL_MESSAGE(maxsz, state.maxsz, where);
}

// A created pool has the fields of its packet, no task waiting, and is off the
// list of free control blocks. It is one free area, and a block takes a header
// of one unit besides its own bytes, so it offers a unit less than its size.
static void check_created_fields(ID mplid, const T_CMPL *pk) {
  check_state(mplid, pk->exinf, 0, pk->mplsz - UNIT, pk->mplsz - UNIT,
              "a created pool");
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

// ---------------------------------------------------------------------------
// tk_ref_mpl().

// The checks come in this order: the ID, the packet, the context, and then
// whether the pool exists. Each row also has every later failure present. A
// refused call writes nothing to the packet and changes nothing.
static void
test_tk_ref_mpl_checks_id_then_packet_then_context_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mplid;
    BOOL null_packet;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MPLID + 1, TRUE, TRUE, E_ID},
      {"ID 0 with a packet", 0, FALSE, TRUE, E_ID},
      {"a NULL packet", MISSING, TRUE, TRUE, E_PAR},
      {"a missing pool in an ISR", MISSING, FALSE, TRUE, E_CTX},
      {"an existing pool in an ISR", EXISTING, FALSE, TRUE, E_CTX},
      {"a pool that was never created", MISSING, FALSE, FALSE, E_NOEXS},
  };
  TEST_ASSERT_EQUAL(EXISTING,
                    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    T_RMPL state = unwritten_state();

    const ER result =
        tk_ref_mpl(rows[i].mplid, rows[i].null_packet ? NULL : &state);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    assert_unwritten(&state, where);
    if (rows[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

// Two pools that differ in every field the call reports, referred to in turn,
// so that the call reads the pool it is given.
static void
test_tk_ref_mpl_reports_extended_information_and_free_sizes_of_each_pool(void) {
  static int other_info;
  T_CMPL first = packet(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  T_CMPL second = {.exinf = &other_info,
                   .mplatr = TA_USERBUF | TA_TPRI,
                   .mplsz = 2 * SMALLEST_POOL,
                   .bufptr = s_pools[1]};
  ID first_id = tk_cre_mpl(&first);
  ID second_id = tk_cre_mpl(&second);
  TEST_ASSERT_GREATER_THAN(0, first_id);
  TEST_ASSERT_GREATER_THAN(0, second_id);

  check_state(first_id, &s_extended_info, 0, POOL_BYTES - UNIT,
              POOL_BYTES - UNIT, "the first pool");
  check_state(second_id, &other_info, 0, 2 * SMALLEST_POOL - UNIT,
              2 * SMALLEST_POOL - UNIT, "the second pool");
  check_state(first_id, &s_extended_info, 0, POOL_BYTES - UNIT,
              POOL_BYTES - UNIT, "the first again");
  host_check_kernel_state();
}

// tk_ref_mpl() is not a wait call: the start-up code may call it before the
// first task, and a task with interrupts disabled, which stay disabled.
static void test_tk_ref_mpl_allows_no_current_task_and_task_di(void) {
  ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  TEST_ASSERT_NULL(current);
  check_state(mplid, &s_extended_info, 0, POOL_BYTES - UNIT, POOL_BYTES - UNIT,
              "no current task");

  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  UINT intsts = 0;
  DI(intsts);
  T_RMPL state = unwritten_state();
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mpl(mplid, &state));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(POOL_BYTES - UNIT, state.frsz);
  EI(intsts);
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_del_mpl().

// The checks come in this order: the ID, the context, and then whether the pool
// exists. Each row also has every later failure present. A refused call changes
// nothing, so the pool that exists survives the call made from an ISR.
static void test_tk_del_mpl_checks_id_then_context_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mplid;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MPLID + 1, TRUE, E_ID},
      {"a missing pool in an ISR", MISSING, TRUE, E_CTX},
      {"an existing pool in an ISR", EXISTING, TRUE, E_CTX},
      {"a pool that was never created", MISSING, FALSE, E_NOEXS},
  };
  TEST_ASSERT_EQUAL(EXISTING,
                    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, tk_del_mpl(rows[i].mplid),
                              where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    if (rows[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
      host_leave(context);
    }
  }
  check_state(EXISTING, &s_extended_info, 0, POOL_BYTES - UNIT,
              POOL_BYTES - UNIT, "the surviving pool");
  host_check_kernel_state();
}

// A deleted pool is gone: it cannot be referred to or deleted again, the pools
// next to it are as they were, and the buffer is as the application left it.
// Its control block is free for the next pool, and only that one is.
static void test_tk_del_mpl_removes_the_pool_and_frees_its_control_block(void) {
  static int other_info;
  enum { VICTIM = 3 };
  exhaust_pools();
  unsigned char original[POOL_BYTES];
  memcpy(original, s_pools[VICTIM - 1], POOL_BYTES);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(VICTIM));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL_MEMORY(original, s_pools[VICTIM - 1], POOL_BYTES);

  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RMPL state = unwritten_state();
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_mpl(VICTIM, &state));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mpl(VICTIM));
  host_assert_unchanged(&before, "a deleted pool");
  assert_unwritten(&state, "a deleted pool");
  check_state(VICTIM - 1, &s_extended_info, 0, POOL_BYTES - UNIT,
              POOL_BYTES - UNIT, "the pool before");
  check_state(VICTIM + 1, &s_extended_info, 0, POOL_BYTES - UNIT,
              POOL_BYTES - UNIT, "the pool after");

  T_CMPL replacement = {.exinf = &other_info,
                        .mplatr = TA_USERBUF | TA_TPRI,
                        .mplsz = SMALLEST_POOL,
                        .bufptr = s_pools[VICTIM - 1]};
  TEST_ASSERT_EQUAL(VICTIM, tk_cre_mpl(&replacement));
  check_state(VICTIM, &other_info, 0, SMALLEST_POOL - UNIT,
              SMALLEST_POOL - UNIT, "the pool in its place");
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpl(&replacement));
  host_check_kernel_state();
}

// Every control block comes back once: after all pools are deleted, as many
// can be created, each with an ID of its own.
static void test_tk_del_mpl_returns_every_control_block_once(void) {
  exhaust_pools();
  for (ID mplid = 1; mplid <= CFN_MAX_MPLID; ++mplid) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
  }

  UINT created = 0;
  for (UINT i = 0; i < CFN_MAX_MPLID; ++i) {
    const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[i]);
    TEST_ASSERT_LESS_OR_EQUAL(CFN_MAX_MPLID, mplid);
    TEST_ASSERT_EQUAL_UINT(0, created & (1u << mplid));
    created |= 1u << mplid;
  }
  T_CMPL pk = packet(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpl(&pk));
  host_check_kernel_state();
}

// tk_del_mpl() is no wait call: a task with interrupts disabled may call it,
// and they stay disabled.
static void test_tk_del_mpl_allows_task_di_and_keeps_interrupts_off(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  ID mplid = create_pool(TA_USERBUF | TA_TPRI, POOL_BYTES, s_pools[0]);
  UINT intsts = 0;
  DI(intsts);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mpl(mplid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_get_mpl(), for a request that a free area can serve or that is polled.

// The checks come in this order: the ID, the parameters, the context, whether
// the pool exists, and then whether the pool is large enough for the request at
// all. Each row also has every later failure present. A refused call changes
// nothing, the buffer included, and does not write the address of a block.
static void
test_tk_get_mpl_checks_id_then_parameters_then_context_then_existence_then_size(
    void) {
  typedef enum { TASK, ISR, DI_TASK, DISPATCH_DISABLED, NO_TASK } where_t;
  enum { EXISTING = 1, MISSING = 2, TOO_LARGE = POOL_BYTES - UNIT + 1 };
  static const struct {
    const char *name;
    ID mplid;
    BOOL null_blk;
    SZ blksz;
    TMO tmout;
    where_t where;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, 0, TMO_FEVR - 1, ISR, E_ID},
      {"an ID above the limit", CFN_MAX_MPLID + 1, TRUE, 0, TMO_FEVR - 1, ISR,
       E_ID},
      {"a NULL block pointer", MISSING, TRUE, 1, TMO_POL, ISR, E_PAR},
      {"a block size of 0", MISSING, FALSE, 0, TMO_POL, ISR, E_PAR},
      {"a negative block size", MISSING, FALSE, -1, TMO_POL, ISR, E_PAR},
      {"the lowest block size", MISSING, FALSE, INT_MIN, TMO_POL, ISR, E_PAR},
      {"a time limit below TMO_FEVR", MISSING, FALSE, 1, TMO_FEVR - 1, ISR,
       E_PAR},
      {"a missing pool in an ISR", MISSING, FALSE, TOO_LARGE, TMO_POL, ISR,
       E_CTX},
      {"an existing pool in an ISR", EXISTING, FALSE, TOO_LARGE, TMO_POL, ISR,
       E_CTX},
      {"an existing pool with interrupts off", EXISTING, FALSE, TOO_LARGE,
       TMO_POL, DI_TASK, E_CTX},
      {"an existing pool with dispatch disabled", EXISTING, FALSE, TOO_LARGE,
       TMO_POL, DISPATCH_DISABLED, E_CTX},
      {"an existing pool with no current task", EXISTING, FALSE, TOO_LARGE,
       TMO_POL, NO_TASK, E_CTX},
      {"a pool that was never created", MISSING, FALSE, TOO_LARGE, TMO_POL,
       TASK, E_NOEXS},
      {"a block one byte larger than the pool can hold", EXISTING, FALSE,
       TOO_LARGE, TMO_POL, TASK, E_PAR},
      {"a block that the pool can never hold, with TMO_FEVR", EXISTING, FALSE,
       TOO_LARGE, TMO_FEVR, TASK, E_PAR},
      {"the largest block size", EXISTING, FALSE, INT_MAX, TMO_POL, TASK,
       E_PAR},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TCB *const running = current;
  TEST_ASSERT_EQUAL(EXISTING,
                    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    if (rows[i].where == NO_TASK) {
      current = NULL;
    }
    if (rows[i].where == DISPATCH_DISABLED) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_dis_dsp(), where);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    unsigned char buffer[POOL_BYTES];
    memcpy(buffer, s_pools[0], POOL_BYTES);
    void *blk = &s_unwritten;

    const host_context_t context =
        host_enter(rows[i].where == ISR, rows[i].where == DI_TASK);
    const ER result = tk_get_mpl(rows[i].mplid, rows[i].blksz,
                                 rows[i].null_blk ? NULL : &blk, rows[i].tmout);
    const BOOL in_isr = tkmc_in_isr();
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].where == ISR, in_isr, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(buffer, s_pools[0], POOL_BYTES, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk, where);
    current = running;
    if (rows[i].where == DISPATCH_DISABLED) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ena_dsp(), where);
    }
  }
  host_check_kernel_state();
}

static const struct {
  const char *name;
  SZ blksz;
  SZ taken; // Bytes of the area that the block takes, header included
} s_sizes[] = {
    {"1 byte", 1, 2 * UNIT},
    {"the unit", UNIT, 2 * UNIT},
    {"one byte past the unit", UNIT + 1, 3 * UNIT},
    {"two units", 2 * UNIT, 3 * UNIT},
    {"one byte past two units", 2 * UNIT + 1, 4 * UNIT},
    // A free area is kept only if it can hold a header and the smallest block;
    // else the block takes it whole.
    {"a block that leaves the smallest free area", POOL_BYTES - 3 * UNIT,
     POOL_BYTES - SMALLEST_POOL},
    {"a block that leaves too little for a free area",
     POOL_BYTES - 3 * UNIT + 1, POOL_BYTES},
    {"a block that leaves one unit", POOL_BYTES - 2 * UNIT, POOL_BYTES},
    {"a block that leaves nothing", POOL_BYTES - 2 * UNIT + 1, POOL_BYTES},
    {"the largest block", POOL_BYTES - UNIT, POOL_BYTES},
};

// A pool that is one free area gives a block of any size up to its size less
// the header at once, whatever the time limit. The block starts a header into
// the buffer and at an address that is a multiple of the unit; the pool keeps
// what is left as one free area if it can; and the kernel writes the headers of
// the areas and nothing else: the block is not cleared.
static void test_tk_get_mpl_takes_blocks_of_every_size_without_waiting(void) {
  static const struct {
    const char *name;
    TMO tmout;
  } limits[] = {
      {"TMO_POL", TMO_POL},
      {"a finite time limit", HOST_WAIT_MS},
      {"TMO_FEVR", TMO_FEVR},
  };
  for (UINT l = 0; l < HOST_COUNT(limits); ++l) {
    for (UINT i = 0; i < HOST_COUNT(s_sizes); ++i) {
      const char *where = s_sizes[i].name;
      host_reset();
      host_set_current(host_make_task(HOST_HIGH_PRIORITY));
      fill_buffers();
      const ID mplid =
          create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
      void *blk = &s_unwritten;

      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_get_mpl(mplid, s_sizes[i].blksz, &blk, limits[l].tmout),
          where);
      TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + UNIT, blk, where);

      unsigned char expected[POOL_BYTES];
      memset(expected, FILL, sizeof expected);
      const tkmc_area first = {.size = (UW)s_sizes[i].taken, .used = 1};
      memcpy(expected, &first, sizeof first);
      SZ free_bytes = 0;
      if (s_sizes[i].taken < POOL_BYTES) {
        const tkmc_area rest = {.size = (UW)(POOL_BYTES - s_sizes[i].taken),
                                .used = 0};
        memcpy(expected + s_sizes[i].taken, &rest, sizeof rest);
        free_bytes = rest.size - UNIT;
      }
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(expected, s_pools[0], POOL_BYTES, where);
      check_state(mplid, &s_extended_info, 0, free_bytes, free_bytes, where);
      host_check_kernel_state();
    }
  }
}

typedef struct {
  unsigned char *start;
  SZ bytes;
  unsigned char fill;
} block_t;

// A block that is out holds what its task wrote until the task gives it back;
// the pool's own bookkeeping never lands in it.
static void fill_block(const block_t *block) {
  memset(block->start, block->fill, (size_t)block->bytes);
}

static BOOL is_filled(const block_t *block) {
  for (SZ i = 0; i < block->bytes; ++i) {
    if (block->start[i] != block->fill) {
      return FALSE;
    }
  }
  return TRUE;
}

// Runs of requests of the sizes that a small generator picks (the same runs
// every time) on a pool that has no free area but the one that creation made,
// checked against a model of that area. A request is served exactly when the
// area is large enough for the block and its header; the block is at an address
// that is a multiple of the unit and inside the buffer, apart from the blocks
// that are out; a request that does not fit fails a poll with E_TMOUT; the pool
// reports what the model has left. Nothing but its task touches a block that is
// out.
static void
test_tk_get_mpl_hands_out_disjoint_blocks_while_the_area_lasts(void) {
  enum { RUNS = 20, STEPS = 40, MAX_BLOCKS = POOL_BYTES / SMALLEST_POOL };
  UINT absorbed = 0;
  UINT refused = 0;

  for (UINT run = 0; run < RUNS; ++run) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
    block_t out[MAX_BLOCKS];
    UINT held = 0;
    SZ free_area = POOL_BYTES; // Bytes of the one free area, header included
    UINT seed = run + 1;

    for (UINT step = 0; step < STEPS; ++step) {
      // The low bits of this generator repeat after a few hundred steps.
      const SZ blksz = 1 + (SZ)((host_next_random(&seed) >> 8) % 48);
      const SZ taken = UNIT + (blksz + UNIT - 1) / UNIT * UNIT;
      void *blk = &s_unwritten;
      const ER result = tk_get_mpl(mplid, blksz, &blk, TMO_POL);

      if (taken <= free_area) {
        TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, "a request that fits");
        TEST_ASSERT_EQUAL_UINT_MESSAGE(0, (uintptr_t)blk % UNIT,
                                       "a block that is not aligned");
        TEST_ASSERT_TRUE_MESSAGE((unsigned char *)blk >= s_pools[0] + UNIT &&
                                     (unsigned char *)blk + blksz <=
                                         s_pools[0] + POOL_BYTES,
                                 "a block that is not inside the buffer");
        for (UINT k = 0; k < held; ++k) {
          TEST_ASSERT_TRUE_MESSAGE(
              (unsigned char *)blk + blksz <= out[k].start ||
                  out[k].start + out[k].bytes <= (unsigned char *)blk,
              "a block overlaps one that is out");
        }
        out[held] = (block_t){.start = blk,
                              .bytes = blksz,
                              .fill = (unsigned char)(1 + step % 255)};
        fill_block(&out[held]);
        ++held;
        free_area -= taken;
        if (free_area < SMALLEST_POOL) {
          // What is left cannot be an area, so the block took it too.
          absorbed += free_area > 0;
          free_area = 0;
        }
      } else {
        TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, result,
                                  "a request that does not fit");
        TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk,
                                      "a request that does not fit");
        ++refused;
      }
      for (UINT k = 0; k < held; ++k) {
        TEST_ASSERT_TRUE_MESSAGE(is_filled(&out[k]),
                                 "a block was written while it was out");
      }
      const SZ free_bytes = free_area > 0 ? free_area - UNIT : 0;
      check_state(mplid, &s_extended_info, 0, free_bytes, free_bytes,
                  "after a request");
      host_check_kernel_state();
    }
  }
  // The runs must have met both a block that took the end of the area with it
  // and a request that did not fit.
  TEST_ASSERT_GREATER_THAN(0, absorbed);
  TEST_ASSERT_GREATER_THAN(0, refused);
}

// A poll of a pool with no area large enough fails at once and changes nothing;
// a request of exactly what the free area holds is served.
static void test_tk_get_mpl_polls_a_pool_that_has_no_room_with_e_tmout(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blk = &s_unwritten;
  // 100 bytes take 112 with the header, and leave a free area of 144 bytes.
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 100, &blk, TMO_POL));

  host_snapshot_t before;
  host_take_snapshot(&before);
  unsigned char buffer[POOL_BYTES];
  memcpy(buffer, s_pools[0], POOL_BYTES);
  blk = &s_unwritten;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_get_mpl(mplid, 137, &blk, TMO_POL));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a poll that finds no room");
  TEST_ASSERT_EQUAL_MEMORY(buffer, s_pools[0], POOL_BYTES);
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, blk);
  check_state(mplid, &s_extended_info, 0, 136, 136, "the pool after the poll");

  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 136, &blk, TMO_POL));
  check_state(mplid, &s_extended_info, 0, 0, 0, "the pool with no room left");
  blk = &s_unwritten;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_get_mpl(mplid, 1, &blk, TMO_POL));
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, blk);
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_rel_mpl(), for a pool where no task waits.

// The checks come in this order: the ID, the pointer, the context, whether the
// pool exists, and then whether the address is the start of a block that is
// out. Each row also has every later failure present. A refused call changes
// nothing, in either pool.
//
// Pool 1 holds two blocks and pool 2 one, each of 24 bytes, so each area is 32
// bytes. Offsets are from the start of the buffer of pool 1; the buffer of pool
// 2 follows it.
//   pool 1:  0 header, 8 block, 32 header, 40 block, 64 header of the free
//            area, 72 its first byte for a block
//   pool 2:  POOL_BYTES header, POOL_BYTES + 8 block
static void
test_tk_rel_mpl_checks_id_then_pointer_then_context_then_existence_then_address(
    void) {
  enum { HELD = 1, MISSING = 3, FIRST_BLOCK = UNIT, FREE_BLOCK = 9 * UNIT };
  static const struct {
    const char *name;
    ID mplid;
    BOOL null_blk;
    intptr_t offset;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, 0, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MPLID + 1, TRUE, 0, TRUE, E_ID},
      {"a NULL block, an ISR and a missing pool", MISSING, TRUE, 0, TRUE,
       E_PAR},
      {"a NULL block and a missing pool", MISSING, TRUE, 0, FALSE, E_PAR},
      {"an ISR and a missing pool", MISSING, FALSE, 0, TRUE, E_CTX},
      {"an ISR and a pool that holds the block", HELD, FALSE, FIRST_BLOCK, TRUE,
       E_CTX},
      {"a pool that was never created", MISSING, FALSE, 0, FALSE, E_NOEXS},
      {"the header of the first area", HELD, FALSE, 0, FALSE, E_PAR},
      {"one byte past the start of a block", HELD, FALSE, FIRST_BLOCK + 1,
       FALSE, E_PAR},
      {"an address inside a block", HELD, FALSE, 2 * UNIT, FALSE, E_PAR},
      {"the header of the next area", HELD, FALSE, 4 * UNIT, FALSE, E_PAR},
      {"the block of the free area", HELD, FALSE, FREE_BLOCK, FALSE, E_PAR},
      {"the end of the buffer", HELD, FALSE, POOL_BYTES, FALSE, E_PAR},
      {"a block of the other pool", HELD, FALSE, POOL_BYTES + UNIT, FALSE,
       E_PAR},
      {"an address below the buffer", HELD, FALSE, -UNIT, FALSE, E_PAR},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  TEST_ASSERT_EQUAL(HELD,
                    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]));
  TEST_ASSERT_EQUAL(2,
                    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[1]));
  void *blk = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(1, 24, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(1, 24, &blk, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(2, 24, &blk, TMO_POL));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_snapshot_t before;
    host_take_snapshot(&before);
    unsigned char buffers[sizeof s_pools];
    memcpy(buffers, s_pools, sizeof buffers);
    void *const address =
        rows[i].null_blk
            ? NULL
            : (void *)((uintptr_t)s_pools[0] + (uintptr_t)rows[i].offset);

    const host_context_t context = host_enter(rows[i].in_isr, FALSE);
    const ER result = tk_rel_mpl(rows[i].mplid, address);
    const BOOL in_isr = tkmc_in_isr();
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].in_isr, in_isr, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(buffers, s_pools, sizeof buffers, where);
  }
  host_check_kernel_state();
}

// A returned block makes its area free, and a free area that touches another
// one is a single free area with it. The pool reports what the free areas hold,
// a header less for each of them, so a merge shows in the total. Once every
// block is back, a request for the whole pool is served at the start of the
// buffer. A block that is still out keeps what its task wrote.
static void
test_tk_rel_mpl_merges_a_returned_area_with_the_free_areas_next_to_it(void) {
  enum { BLOCKS = 3, BLOCK_BYTES = 24 };
  // Each area takes 32 bytes, so the free area after the three has 160 bytes.
  static const struct {
    const char *name;
    UINT order[BLOCKS]; // The block that comes back at each step
    SZ frsz[BLOCKS];    // What the pool reports after that step
    SZ maxsz[BLOCKS];
  } rows[] = {
      {"in the order they were taken",
       {0, 1, 2},
       {176, 208, 248},
       {152, 152, 248}},
      {"in the reverse order", {2, 1, 0}, {184, 216, 248}, {184, 216, 248}},
      {"the middle block first", {1, 0, 2}, {176, 208, 248}, {152, 152, 248}},
      {"the outer blocks first", {0, 2, 1}, {176, 208, 248}, {152, 184, 248}},
  };
  for (UINT r = 0; r < HOST_COUNT(rows); ++r) {
    const char *where = rows[r].name;
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    fill_buffers();
    const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
    block_t blocks[BLOCKS];
    for (UINT k = 0; k < BLOCKS; ++k) {
      void *blk = &s_unwritten;
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_get_mpl(mplid, BLOCK_BYTES, &blk, TMO_POL), where);
      blocks[k] = (block_t){.start = blk,
                            .bytes = BLOCK_BYTES,
                            .fill = (unsigned char)(0x11 * (k + 1))};
      fill_block(&blocks[k]);
    }
    check_state(mplid, &s_extended_info, 0, 152, 152, where);

    BOOL back[BLOCKS] = {FALSE, FALSE, FALSE};
    for (UINT step = 0; step < BLOCKS; ++step) {
      const UINT k = rows[r].order[step];
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpl(mplid, blocks[k].start),
                                where);
      TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
      back[k] = TRUE;
      for (UINT j = 0; j < BLOCKS; ++j) {
        if (!back[j]) {
          TEST_ASSERT_TRUE_MESSAGE(is_filled(&blocks[j]), where);
        }
      }
      check_state(mplid, &s_extended_info, 0, rows[r].frsz[step],
                  rows[r].maxsz[step], where);
      host_check_kernel_state();
    }

    void *blk = &s_unwritten;
    TEST_ASSERT_EQUAL_MESSAGE(
        E_OK, tk_get_mpl(mplid, POOL_BYTES - UNIT, &blk, TMO_POL), where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + UNIT, blk, where);
    check_state(mplid, &s_extended_info, 0, 0, 0, where);
    host_check_kernel_state();
  }
}

// The first area has no area before it, and the last has none after it: a block
// that is one of them, or both, goes back all the same.
static void test_tk_rel_mpl_returns_the_blocks_at_the_ends_of_the_buffer(void) {
  enum { WHOLE = POOL_BYTES - UNIT, HALF = POOL_BYTES / 2 - UNIT };
  static const struct {
    const char *name;
    UINT blocks;
    SZ blksz;
    UINT order[2]; // The block that comes back at each step
    SZ frsz[2];    // What the pool reports after that step
  } rows[] = {
      {"one block as large as the pool", 1, WHOLE, {0}, {WHOLE}},
      {"two blocks, the first back first", 2, HALF, {0, 1}, {HALF, WHOLE}},
      {"two blocks, the last back first", 2, HALF, {1, 0}, {HALF, WHOLE}},
  };
  for (UINT r = 0; r < HOST_COUNT(rows); ++r) {
    const char *where = rows[r].name;
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    fill_buffers();
    const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
    void *blocks[2] = {NULL, NULL};
    for (UINT k = 0; k < rows[r].blocks; ++k) {
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_get_mpl(mplid, rows[r].blksz, &blocks[k], TMO_POL), where);
    }
    check_state(mplid, &s_extended_info, 0, 0, 0, where);

    for (UINT step = 0; step < rows[r].blocks; ++step) {
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_rel_mpl(mplid, blocks[rows[r].order[step]]), where);
      check_state(mplid, &s_extended_info, 0, rows[r].frsz[step],
                  rows[r].frsz[step], where);
      host_check_kernel_state();
    }
  }
}

// Gives a block back to the pool and checks that the pool refuses it with
// E_PAR and changes nothing.
static void assert_refused(ID mplid, void *blk, const char *where) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  unsigned char buffer[POOL_BYTES];
  memcpy(buffer, s_pools[0], POOL_BYTES);

  TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_rel_mpl(mplid, blk), where);
  TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
  host_assert_unchanged(&before, where);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(buffer, s_pools[0], POOL_BYTES, where);
}

// A block that came back is no longer out: giving it back again is refused,
// both while its area is free on its own and after the area has become part of
// a larger free area, where the old header of the block is still among the
// bytes.
static void test_tk_rel_mpl_refuses_a_block_that_came_back(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blocks[3] = {NULL, NULL, NULL};
  for (UINT k = 0; k < HOST_COUNT(blocks); ++k) {
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 24, &blocks[k], TMO_POL));
  }

  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[1]));
  assert_refused(mplid, blocks[1], "the middle block, free on its own");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[0]));
  assert_refused(mplid, blocks[0], "the first block, merged with the second");
  assert_refused(mplid, blocks[1], "the middle block, inside a free area");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[2]));
  for (UINT k = 0; k < HOST_COUNT(blocks); ++k) {
    assert_refused(mplid, blocks[k], "a block of a pool that is all free");
  }
  check_state(mplid, &s_extended_info, 0, POOL_BYTES - UNIT, POOL_BYTES - UNIT,
              "the pool after the refusals");
  host_check_kernel_state();
}

// The pool tells the blocks apart by its own headers. A task may store any
// bytes in its block, a header of an area in use included, and the address
// behind such bytes is still not a block.
static void
test_tk_rel_mpl_refuses_an_address_after_bytes_that_look_like_a_header(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blk = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 40, &blk, TMO_POL));
  const tkmc_area lookalike = {.size = 2 * UNIT, .used = 1};
  memcpy((unsigned char *)blk + UNIT, &lookalike, sizeof lookalike);

  assert_refused(mplid, (unsigned char *)blk + 2 * UNIT,
                 "the address behind bytes that look like a header");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));
  check_state(mplid, &s_extended_info, 0, POOL_BYTES - UNIT, POOL_BYTES - UNIT,
              "the pool after the block came back");
  host_check_kernel_state();
}

// tk_rel_mpl() is no wait call: a task with interrupts disabled may call it,
// and they stay disabled, whether the call succeeds or not.
static void test_tk_rel_mpl_allows_task_di_and_keeps_interrupts_off(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blk = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 24, &blk, TMO_POL));
  UINT intsts = 0;
  DI(intsts);

  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blk));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpl(mplid, blk));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_NOEXS, tk_rel_mpl(mplid + 1, blk));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// The free area that a block comes from.

// A block comes from the smallest free area that can hold it, and from the one
// at the lowest address among equals, so that the large areas stay whole for
// large requests. Three holes of 72, 40 and 40 bytes, kept apart by blocks that
// stay out, and the free end of 56 bytes, serve a run of requests in an order
// that differs from the order of the addresses.
static void test_tk_get_mpl_takes_the_smallest_free_area_that_fits(void) {
  static const SZ layout[] = {64, 8, 32, 8, 32, 8};
  static const struct {
    const char *name;
    SZ blksz;
    ER expected;
    size_t offset; // Of the block, from the start of the buffer
    SZ frsz;       // What the pool reports after the call
    SZ maxsz;
  } steps[] = {
      {"the first of two holes of 40 bytes", 32, E_OK, 96, 144, 64},
      {"the second hole of 40 bytes", 32, E_OK, 152, 112, 64},
      {"the end of 56 bytes, not the hole of 72", 32, E_OK, 208, 72, 64},
      {"the hole of 72, as the 16 bytes left are too small", 32, E_OK, 8, 32,
       24},
      {"the 16 bytes left, not the 32 before them", 8, E_OK, 248, 24, 24},
      {"the last 32 bytes", 24, E_OK, 48, 0, 0},
      {"no free area", 1, E_TMOUT, 0, 0, 0},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blocks[HOST_COUNT(layout)];
  for (UINT k = 0; k < HOST_COUNT(layout); ++k) {
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, layout[k], &blocks[k], TMO_POL));
  }
  // The blocks of 8 bytes stay out, so the three holes do not merge.
  for (UINT k = 0; k < HOST_COUNT(layout); k += 2) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[k]));
  }
  check_state(mplid, &s_extended_info, 0, 176, 64, "the holes and the end");

  for (UINT i = 0; i < HOST_COUNT(steps); ++i) {
    const char *where = steps[i].name;
    void *blk = &s_unwritten;
    void *const expected_blk = steps[i].expected == E_OK
                                   ? (void *)(s_pools[0] + steps[i].offset)
                                   : (void *)&s_unwritten;
    TEST_ASSERT_EQUAL_MESSAGE(steps[i].expected,
                              tk_get_mpl(mplid, steps[i].blksz, &blk, TMO_POL),
                              where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(expected_blk, blk, where);
    check_state(mplid, &s_extended_info, 0, steps[i].frsz, steps[i].maxsz,
                where);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// A model of the pool.

// The model lists the areas of a pool in the order of their addresses and
// applies the rules of the pool to the list: a request takes the smallest free
// area that holds it (the lowest of equals), a free rest of 16 bytes or more is
// split off and a smaller one stays with the block, and a block that goes back
// merges with the free areas next to it.
typedef struct {
  SZ offset; // From the start of the buffer
  SZ size;   // Header included
  BOOL used;
} model_area_t;

typedef struct {
  model_area_t areas[POOL_BYTES / SMALLEST_POOL];
  UINT count;
} model_t;

static void model_init(model_t *model) {
  model->areas[0] = (model_area_t){.offset = 0, .size = POOL_BYTES};
  model->count = 1;
}

static SZ model_size_for(SZ blksz) {
  return UNIT + (blksz + UNIT - 1) / UNIT * UNIT;
}

// The index of the smallest free area of at least `size` bytes, or -1.
static int model_best(const model_t *model, SZ size) {
  int best = -1;
  for (UINT i = 0; i < model->count; ++i) {
    const model_area_t *area = &model->areas[i];
    if (!area->used && area->size >= size &&
        (best < 0 || area->size < model->areas[best].size)) {
      best = (int)i;
    }
  }
  return best;
}

static int model_first(const model_t *model, SZ size) {
  for (UINT i = 0; i < model->count; ++i) {
    if (!model->areas[i].used && model->areas[i].size >= size) {
      return (int)i;
    }
  }
  return -1;
}

static void model_remove(model_t *model, UINT i) {
  memmove(&model->areas[i], &model->areas[i + 1],
          (model->count - i - 1) * sizeof model->areas[0]);
  --model->count;
}

static void model_take(model_t *model, UINT i, SZ size) {
  model_area_t *area = &model->areas[i];
  const SZ rest = area->size - size;
  if (rest >= SMALLEST_POOL) {
    memmove(&model->areas[i + 2], &model->areas[i + 1],
            (model->count - i - 1) * sizeof model->areas[0]);
    ++model->count;
    model->areas[i + 1] =
        (model_area_t){.offset = area->offset + size, .size = rest};
    area->size = size;
  }
  area->used = TRUE;
}

static UINT model_find_offset(const model_t *model, SZ offset) {
  for (UINT i = 0; i < model->count; ++i) {
    if (model->areas[i].offset == offset) {
      return i;
    }
  }
  TEST_FAIL_MESSAGE("a block that is no area of the model");
  return 0;
}

static void model_give_back(model_t *model, UINT i) {
  model->areas[i].used = FALSE;
  if (i + 1 < model->count && !model->areas[i + 1].used) {
    model->areas[i].size += model->areas[i + 1].size;
    model_remove(model, i + 1);
  }
  if (i > 0 && !model->areas[i - 1].used) {
    model->areas[i - 1].size += model->areas[i].size;
    model_remove(model, i);
  }
}

static void model_free_sizes(const model_t *model, SZ *frsz, SZ *maxsz) {
  *frsz = 0;
  *maxsz = 0;
  for (UINT i = 0; i < model->count; ++i) {
    if (!model->areas[i].used) {
      const SZ block_bytes = model->areas[i].size - UNIT;
      *frsz += block_bytes;
      if (block_bytes > *maxsz) {
        *maxsz = block_bytes;
      }
    }
  }
}

typedef struct {
  block_t block;
  SZ offset; // Of the area, from the start of the buffer
} held_t;

// Runs of requests and returns, of sizes and in an order that a small generator
// picks (the same runs every time), on a pool of 256 bytes. Every call gives
// the result, the block address and the free sizes that the model gives; a
// block that is out keeps what its task wrote; and once every block is back,
// the pool is one free area again. The runs must have met each rule: a request
// that finds no room, a rest too small to split off, a smallest area that is
// not the first that fits, and a block that goes back next to a free area on
// one side, on the other, and on both.
static void test_tk_get_mpl_and_tk_rel_mpl_follow_a_model_of_the_areas(void) {
  enum { RUNS = 30, STEPS = 150, MAX_HELD = POOL_BYTES / SMALLEST_POOL };
  UINT refused = 0;
  UINT absorbed = 0;
  UINT not_first_fit = 0;
  UINT merged_before = 0;
  UINT merged_after = 0;
  UINT merged_both = 0;

  for (UINT run = 0; run < RUNS; ++run) {
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    fill_buffers();
    const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
    model_t model;
    model_init(&model);
    held_t held[MAX_HELD];
    UINT held_count = 0;
    UINT seed = run + 1;

    for (UINT step = 0; step < STEPS; ++step) {
      // The low bits of this generator repeat after a few hundred steps.
      const BOOL take =
          held_count == 0 || (host_next_random(&seed) >> 8) % 5 < 3;
      if (take) {
        const SZ blksz = 1 + (SZ)((host_next_random(&seed) >> 8) % 56);
        const SZ size = model_size_for(blksz);
        const int best = model_best(&model, size);
        void *blk = &s_unwritten;
        const ER result = tk_get_mpl(mplid, blksz, &blk, TMO_POL);
        if (best < 0) {
          TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, result, "a request with no room");
          TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk,
                                        "a request with no room");
          ++refused;
        } else {
          const SZ offset = model.areas[best].offset;
          TEST_ASSERT_EQUAL_MESSAGE(E_OK, result, "a request with room");
          TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + offset + UNIT, blk,
                                        "the area of a request");
          not_first_fit += model_first(&model, size) != best;
          absorbed += model.areas[best].size > size &&
                      model.areas[best].size - size < SMALLEST_POOL;
          model_take(&model, (UINT)best, size);
          held[held_count] =
              (held_t){.block = {.start = blk,
                                 .bytes = blksz,
                                 .fill = (unsigned char)(1 + step % 255)},
                       .offset = offset};
          fill_block(&held[held_count].block);
          ++held_count;
        }
      } else {
        const UINT k = (host_next_random(&seed) >> 8) % held_count;
        const UINT i = model_find_offset(&model, held[k].offset);
        const BOOL before = i > 0 && !model.areas[i - 1].used;
        const BOOL after = i + 1 < model.count && !model.areas[i + 1].used;
        merged_before += before && !after;
        merged_after += after && !before;
        merged_both += before && after;
        TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpl(mplid, held[k].block.start),
                                  "a block that is out");
        model_give_back(&model, i);
        held[k] = held[--held_count];
      }

      for (UINT k = 0; k < held_count; ++k) {
        TEST_ASSERT_TRUE_MESSAGE(is_filled(&held[k].block),
                                 "a block was written while it was out");
      }
      SZ frsz = 0;
      SZ maxsz = 0;
      model_free_sizes(&model, &frsz, &maxsz);
      check_state(mplid, &s_extended_info, 0, frsz, maxsz, "after a step");
      host_check_kernel_state();
    }

    while (held_count > 0) {
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_rel_mpl(mplid, held[--held_count].block.start),
          "a block that is out");
    }
    check_state(mplid, &s_extended_info, 0, POOL_BYTES - UNIT,
                POOL_BYTES - UNIT, "the pool with every block back");
    host_check_kernel_state();
  }
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, refused, "requests with no room");
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, absorbed, "rests that were too small");
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, not_first_fit, "smaller areas behind");
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, merged_before,
                                   "merges with the area before");
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, merged_after,
                                   "merges with the area after");
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, merged_both, "merges with both areas");
}

// ---------------------------------------------------------------------------
// tk_get_mpl(), for a task that waits for a block.

// A pool with one block out, of blksz bytes, so that a request that the rest of
// the buffer cannot hold waits. The running task must be set.
static ID create_pool_with_a_block_out(void *buffer, ATR mplatr, SZ blksz) {
  const ID mplid = create_pool(TA_USERBUF | mplatr, POOL_BYTES, buffer);
  void *taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, blksz, &taken, TMO_POL));
  return mplid;
}

// A new task of a priority asks the pool for a block and waits; *p_blk is where
// the block would go. Returns the ID of the task, which stays the running one.
static ID start_waiting_for_a_block(ID mplid, PRI priority, SZ blksz,
                                    void **p_blk, TMO tmout) {
  const ID tskid = host_make_task(priority);
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_get_mpl(mplid, blksz, p_blk, tmout));
  return tskid;
}

// A task that asks a pool for a block that no free area can hold waits: the
// pool names it as its first waiter, its state says what it waits for, and the
// pointer for the block is not written. A wait with a time limit ends with
// E_TMOUT when the limit has run out and not a tick before; a wait with
// TMO_FEVR does not end.
static void
test_tk_get_mpl_waits_until_its_time_limit_runs_out_if_no_free_area_holds_it(
    void) {
  enum { FIRST = 1, SECOND = 2, WHOLE = POOL_BYTES - UNIT };
  static const struct {
    const char *name;
    TMO tmout;
    ATR mplatr;
    SZ taken;      // The block that is out
    SZ requested;  // The block that the waiter asks for
    UINT tskstat;  // as tk_ref_tsk() reports it
    SZ free_bytes; // What is left of the pool, as frsz and as maxsz
  } rows[] = {
      {"a time limit, a pool with no free area", HOST_WAIT_MS, TA_TFIFO, WHOLE,
       1, TTS_WAI, 0},
      {"TMO_FEVR", TMO_FEVR, TA_TFIFO, WHOLE, 1, TTS_WAI, 0},
      {"TMO_FEVR on a TA_NODISWAI pool", TMO_FEVR, TA_NODISWAI, WHOLE, 1,
       TTS_WAI | TTS_NODISWAI, 0},
      {"a time limit, a free area that is too small", HOST_WAIT_MS, TA_TFIFO,
       200, 100, TTS_WAI, 40},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    TEST_ASSERT_EQUAL_MESSAGE(
        FIRST, create_pool_with_a_block_out(s_pools[0], TA_TFIFO, WHOLE),
        where);
    TEST_ASSERT_EQUAL_MESSAGE(
        SECOND,
        create_pool_with_a_block_out(s_pools[1], rows[i].mplatr, rows[i].taken),
        where);
    void *blk = &s_unwritten;
    const ID waiter = start_waiting_for_a_block(
        SECOND, HOST_HIGH_PRIORITY, rows[i].requested, &blk, rows[i].tmout);

    const T_RTSK task = host_refer(waiter);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(rows[i].tskstat, task.tskstat, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTW_MPL, task.tskwait, where);
    TEST_ASSERT_EQUAL_MESSAGE(SECOND, task.wid, where);
    check_state(FIRST, &s_extended_info, 0, 0, 0, where);
    check_state(SECOND, &s_extended_info, waiter, rows[i].free_bytes,
                rows[i].free_bytes, where);

    // The last tick before the time limit runs out; for TMO_FEVR, twice as long
    // as that limit.
    const UINT ticks = tkmc_ms_to_ticks(HOST_WAIT_MS);
    host_tick(rows[i].tmout == TMO_FEVR ? 2 * ticks : ticks - 1);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(rows[i].tskstat, host_refer(waiter).tskstat,
                                  where);
    check_state(SECOND, &s_extended_info, waiter, rows[i].free_bytes,
                rows[i].free_bytes, where);

    if (rows[i].tmout != TMO_FEVR) {
      // A cause no wait ends with, so that a wait that ends without one fails.
      host_tcb(waiter)->wupcause = E_SYS;
      host_tick(1);
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
      TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, host_tcb(waiter)->wupcause, where);
      check_state(SECOND, &s_extended_info, 0, rows[i].free_bytes,
                  rows[i].free_bytes, where);
    }
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk, where);
    host_check_kernel_state();
  }
}

// tk_rel_wai() ends the wait with E_RLWAI. The task leaves the pool, and the
// time limit goes with it: the limit that was left ends nothing afterwards.
static void
test_tk_get_mpl_wait_released_by_tk_rel_wai_leaves_pool_and_time_limit(void) {
  static const struct {
    const char *name;
    TMO tmout;
  } rows[] = {
      {"a time limit", HOST_WAIT_MS},
      {"TMO_FEVR", TMO_FEVR},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    const ID mplid =
        create_pool_with_a_block_out(s_pools[0], TA_TFIFO, POOL_BYTES - UNIT);
    void *blk = &s_unwritten;
    const ID waiter = start_waiting_for_a_block(mplid, HOST_HIGH_PRIORITY, 1,
                                                &blk, rows[i].tmout);
    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    // A cause no wait ends with, so that a wait that ends without one fails.
    host_tcb(waiter)->wupcause = E_SYS;

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(waiter), where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_RLWAI, host_tcb(waiter)->wupcause, where);
    check_state(mplid, &s_extended_info, 0, 0, 0, where);

    host_tick(2 * tkmc_ms_to_ticks(HOST_WAIT_MS));
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_RLWAI, host_tcb(waiter)->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk, where);
    host_check_kernel_state();
  }
}

// Four tasks that come to wait for a block one after the other, at the
// priorities 5, 4, 6 and 4, and the order in which a queue of each kind keeps
// them, first waiter first, as indexes into the priorities: by arrival under
// TA_TFIFO; by priority under TA_TPRI, where tasks of one priority keep the
// order of arrival.
enum { QUEUED = 4 };
static const PRI s_queued_priorities[QUEUED] = {
    HOST_LOW_PRIORITY, HOST_HIGH_PRIORITY, HOST_LOW_PRIORITY + 1,
    HOST_HIGH_PRIORITY};
static const struct {
  const char *name;
  ATR mplatr;
  UINT order[QUEUED];
} s_queue_orders[] = {
    {"TA_TFIFO", TA_TFIFO, {0, 1, 2, 3}},
    {"TA_TPRI", TA_TPRI, {1, 3, 0, 2}},
};

// The pool names the first waiter; each waiter leaves in turn, and the next one
// is named.
static void test_tk_get_mpl_queues_waiters_by_arrival_or_by_priority(void) {
  for (UINT i = 0; i < HOST_COUNT(s_queue_orders); ++i) {
    const char *where = s_queue_orders[i].name;
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY + 2));
    const ID mplid = create_pool_with_a_block_out(
        s_pools[0], s_queue_orders[i].mplatr, POOL_BYTES - UNIT);
    ID waiter[QUEUED];
    void *blk[QUEUED];
    for (UINT k = 0; k < QUEUED; ++k) {
      blk[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mplid, s_queued_priorities[k], 1,
                                            &blk[k], TMO_FEVR);
    }
    host_set_current(host_make_task(HOST_LOW_PRIORITY + 2));

    for (UINT k = 0; k < QUEUED; ++k) {
      const ID first = waiter[s_queue_orders[i].order[k]];
      check_state(mplid, &s_extended_info, first, 0, 0, where);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(first), where);
    }
    check_state(mplid, &s_extended_info, 0, 0, 0, where);
    host_check_kernel_state();
  }
}

// The first waiter holds the others back: a task that comes while tasks wait
// does not take a block ahead of them, even one that a free area could hold. It
// takes one at once only if it would be the first waiter itself, which under
// TA_TPRI is a task of a higher priority than the first waiter; a poll that
// would not be first fails. Here the first waiter, at priority 5, asks for more
// than the free area of 128 bytes holds, and the caller asks for less.
static void test_tk_get_mpl_leaves_a_free_block_to_the_first_waiter(void) {
  enum { HELD = 120, TOO_LARGE = 200, SMALL = 40 };
  typedef enum { WAITS, TAKES_AT_ONCE, TIMES_OUT } outcome_t;
  static const struct {
    const char *name;
    ATR mplatr;
    PRI priority;
    TMO tmout;
    outcome_t outcome;
  } rows[] = {
      {"TA_TFIFO, a higher priority", TA_TFIFO, HOST_HIGH_PRIORITY, TMO_FEVR,
       WAITS},
      {"TA_TFIFO, a higher priority, a poll", TA_TFIFO, HOST_HIGH_PRIORITY,
       TMO_POL, TIMES_OUT},
      {"TA_TPRI, a higher priority", TA_TPRI, HOST_HIGH_PRIORITY, TMO_FEVR,
       TAKES_AT_ONCE},
      {"TA_TPRI, a higher priority, a poll", TA_TPRI, HOST_HIGH_PRIORITY,
       TMO_POL, TAKES_AT_ONCE},
      {"TA_TPRI, the same priority", TA_TPRI, HOST_LOW_PRIORITY, TMO_FEVR,
       WAITS},
      {"TA_TPRI, the same priority, a poll", TA_TPRI, HOST_LOW_PRIORITY,
       TMO_POL, TIMES_OUT},
      {"TA_TPRI, a lower priority", TA_TPRI, HOST_LOW_PRIORITY + 1, TMO_FEVR,
       WAITS},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY + 2));
    fill_buffers();
    const ID mplid =
        create_pool_with_a_block_out(s_pools[0], rows[i].mplatr, HELD);
    void *first_blk = &s_unwritten;
    const ID first = start_waiting_for_a_block(mplid, HOST_LOW_PRIORITY,
                                               TOO_LARGE, &first_blk, TMO_FEVR);
    check_state(mplid, &s_extended_info, first, 120, 120, where);

    void *blk = &s_unwritten;
    const ID caller = host_make_task(rows[i].priority);
    host_set_current(caller);
    if (rows[i].outcome == WAITS) {
      HOST_EXPECT_WAIT(tk_get_mpl(mplid, SMALL, &blk, rows[i].tmout));
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTW_MPL, host_refer(caller).tskwait, where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk, where);
      check_state(mplid, &s_extended_info, first, 120, 120, where);
    } else if (rows[i].outcome == TIMES_OUT) {
      TEST_ASSERT_EQUAL_MESSAGE(
          E_TMOUT, tk_get_mpl(mplid, SMALL, &blk, rows[i].tmout), where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk, where);
      check_state(mplid, &s_extended_info, first, 120, 120, where);
    } else {
      // The free area of 128 bytes serves it, and leaves 80.
      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_get_mpl(mplid, SMALL, &blk, rows[i].tmout), where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + 128 + UNIT, blk, where);
      check_state(mplid, &s_extended_info, first, 72, 72, where);
    }
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, first_blk, where);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// tk_del_mpl(), for a pool that tasks wait for a block of.

// Deleting the pool ends the wait of every task that waits for a block of it,
// whatever its time limit, with E_DLT, and writes none of their block
// pointers. A task that waits for another pool is left alone, the time limit
// that was left ends nothing later, and the pool that takes the control block
// over has no waiter.
static void test_tk_del_mpl_ends_every_wait_with_e_dlt(void) {
  enum { VICTIM = 1, OTHER = 2, WAITERS = 3, WHOLE = POOL_BYTES - UNIT };
  static const TMO limits[WAITERS] = {TMO_FEVR, HOST_WAIT_MS, TMO_FEVR};
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL(VICTIM,
                    create_pool_with_a_block_out(s_pools[0], TA_TFIFO, WHOLE));
  TEST_ASSERT_EQUAL(OTHER,
                    create_pool_with_a_block_out(s_pools[1], TA_TFIFO, WHOLE));
  // No control block is free but the one of VICTIM when it is deleted, so that
  // the next pool is made in it.
  for (UINT i = OTHER; i < CFN_MAX_MPLID; ++i) {
    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[i]);
  }
  ID waiter[WAITERS];
  void *blk[WAITERS];
  for (UINT i = 0; i < WAITERS; ++i) {
    blk[i] = &s_unwritten;
    waiter[i] = start_waiting_for_a_block(VICTIM, HOST_HIGH_PRIORITY, 1,
                                          &blk[i], limits[i]);
  }
  void *other_blk = &s_unwritten;
  const ID bystander = start_waiting_for_a_block(OTHER, HOST_HIGH_PRIORITY, 1,
                                                 &other_blk, TMO_FEVR);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  for (UINT i = 0; i < WAITERS; ++i) {
    // A cause no wait ends with, so that a wait that ends without one fails.
    host_tcb(waiter[i])->wupcause = E_SYS;
  }

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(VICTIM));
  host_tick(2 * tkmc_ms_to_ticks(HOST_WAIT_MS));
  for (UINT i = 0; i < WAITERS; ++i) {
    char where[32];
    snprintf(where, sizeof(where), "waiter %u", i);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[i]).tskstat,
                                  where);
    TEST_ASSERT_EQUAL_MESSAGE(E_DLT, host_tcb(waiter[i])->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blk[i], where);
  }
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, host_refer(bystander).tskstat);
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, other_blk);
  check_state(OTHER, &s_extended_info, bystander, 0, 0, "the other pool");

  const T_CMPL pk = packet(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  TEST_ASSERT_EQUAL(VICTIM, tk_cre_mpl(&pk));
  check_state(VICTIM, &s_extended_info, 0, WHOLE, WHOLE,
              "the pool in its place");
  host_check_kernel_state();
}

// The deleting task is asked to switch when a task it released outranks it,
// and only then. The released tasks become ready in the order of the queue, so
// that the one that runs next is the first of those with the highest priority.
static void
test_tk_del_mpl_requests_a_switch_only_when_a_released_task_outranks_the_caller(
    void) {
  enum { WAITERS = 3, CALLER = -1 };
  static const struct {
    const char *name;
    ATR mplatr;
    PRI caller;
    PRI waiters[WAITERS];
    int runs_next; // The index of the waiter that runs next, or CALLER.
  } rows[] = {
      {"TA_TFIFO, the caller is outranked",
       TA_TFIFO,
       HOST_LOW_PRIORITY,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       1},
      {"TA_TPRI, the caller is outranked",
       TA_TPRI,
       HOST_LOW_PRIORITY,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       1},
      {"the caller outranks every waiter",
       TA_TFIFO,
       HOST_HIGH_PRIORITY - 1,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       CALLER},
      {"every waiter is below the caller",
       TA_TFIFO,
       HOST_LOW_PRIORITY,
       {HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY + 1},
       CALLER},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID caller = host_make_task(rows[i].caller);
    host_set_current(caller);
    const ID mplid = create_pool_with_a_block_out(s_pools[0], rows[i].mplatr,
                                                  POOL_BYTES - UNIT);
    ID waiter[WAITERS];
    void *blk[WAITERS];
    for (UINT k = 0; k < WAITERS; ++k) {
      blk[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mplid, rows[i].waiters[k], 1,
                                            &blk[k], TMO_FEVR);
    }
    host_set_current(caller);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mpl(mplid), where);
    const BOOL switches = rows[i].runs_next != CALLER;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + (switches ? 1 : 0),
                                   host_write_count(HOST_MSIP), where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(switches ? waiter[rows[i].runs_next] : caller), next, where);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// tk_rel_mpl(), for a pool that tasks wait for a block of.

// A release gives the memory it frees to the waiters in the order of the queue,
// as far as it reaches. The first waiter has the first claim: while its request
// does not fit, nobody is served, though a free area could hold the request of
// a task behind it. One release can serve several waiters, one after the other.
// Four blocks of 56 bytes (areas of 64) fill the pool, and three tasks wait for
// 117, 17 and 49 bytes, which need areas of 128, 32 and 64 once rounded up to
// the unit; the caller gives the blocks back in the order 1, 3, 2, 0.
static void
test_tk_rel_mpl_serves_waiters_in_queue_order_for_as_long_as_the_first_one_fits(
    void) {
  enum { BLOCKS = 4, WAITERS = 3, NOBODY = -1 };
  static const SZ requests[WAITERS] = {117, 17, 49};
  // Where the block of each waiter starts, as an offset into the buffer.
  static const size_t offsets[WAITERS] = {72, 200, 8};
  static const struct {
    const char *name;
    UINT released;   // The block the caller gives back
    UINT served;     // How many waiters have a block after the call
    int first;       // The waiter that is first in the queue then, or NOBODY
    SZ free_bytes;   // What tk_ref_mpl() reports as frsz
    SZ largest_free; // and as maxsz
  } steps[] = {
      {"the first request does not fit and the second one would", 1, 0, 0, 56,
       56},
      {"no free area is larger", 3, 0, 0, 112, 56},
      {"the first two requests fit, one after the other", 2, 2, 2, 24, 24},
      {"the last request fits exactly", 0, 3, NOBODY, 24, 24},
  };
  static const struct {
    const char *name;
    ATR mplatr;
  } attributes[] = {{"TA_TFIFO", TA_TFIFO}, {"TA_TPRI", TA_TPRI}};
  for (UINT i = 0; i < HOST_COUNT(attributes); ++i) {
    host_reset();
    const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
    host_set_current(holder);
    const ID mplid =
        create_pool(TA_USERBUF | attributes[i].mplatr, POOL_BYTES, s_pools[0]);
    void *block[BLOCKS];
    for (UINT b = 0; b < BLOCKS; ++b) {
      TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 56, &block[b], TMO_POL));
    }
    ID waiter[WAITERS];
    void *got[WAITERS];
    for (UINT k = 0; k < WAITERS; ++k) {
      got[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mplid, HOST_HIGH_PRIORITY,
                                            requests[k], &got[k], TMO_FEVR);
      // A cause no wait ends with, so that a wait that ends without one fails.
      host_tcb(waiter[k])->wupcause = E_SYS;
    }

    for (UINT s = 0; s < HOST_COUNT(steps); ++s) {
      char where[80];
      snprintf(where, sizeof(where), "%s, %s", attributes[i].name,
               steps[s].name);
      host_set_current(holder);

      TEST_ASSERT_EQUAL_MESSAGE(
          E_OK, tk_rel_mpl(mplid, block[steps[s].released]), where);
      for (UINT k = 0; k < WAITERS; ++k) {
        if (k < steps[s].served) {
          TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + offsets[k], got[k], where);
          TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[k]).tskstat,
                                        where);
          TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(waiter[k])->wupcause, where);
        } else {
          TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, got[k], where);
          TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, host_refer(waiter[k]).tskstat,
                                        where);
          TEST_ASSERT_EQUAL_MESSAGE(E_SYS, host_tcb(waiter[k])->wupcause,
                                    where);
        }
      }
      check_state(mplid, &s_extended_info,
                  steps[s].first == NOBODY ? 0 : waiter[steps[s].first],
                  steps[s].free_bytes, steps[s].largest_free, where);
      host_check_kernel_state();
    }
  }
}

// The queue decides who is first: with TA_TFIFO the task that came first, with
// TA_TPRI the task of the higher priority, though it came later. A pool of a
// block of 56 bytes (area of 64) and one of 184 (area of 192) is full, and X,
// which asks for 17 bytes (area of 32), comes before Y, which asks for 117
// (area of 128) and has the higher priority. The caller gives the blocks back
// one after the other. Under TA_TPRI the first release frees 64 bytes, and
// nobody is served: Y is first and does not fit, though X would.
static void
test_tk_rel_mpl_serves_first_waiter_of_a_queue_ordered_by_arrival_or_by_priority(
    void) {
  enum { X = 0, Y = 1, WAITERS = 2, RELEASES = 2, NONE = -1, NOBODY = -1 };
  static const struct {
    const char *name;
    ATR mplatr;
    struct {
      int got[WAITERS]; // The offset of the block of X and Y, or NONE
      int first;        // The waiter that is first in the queue then
      SZ free_bytes;
      SZ largest_free;
    } steps[RELEASES];
  } rows[] = {
      {"TA_TFIFO",
       TA_TFIFO,
       {{{8, NONE}, Y, 24, 24}, {{8, 40}, NOBODY, 88, 88}}},
      {"TA_TPRI",
       TA_TPRI,
       {{{NONE, NONE}, Y, 56, 56}, {{136, 8}, NOBODY, 88, 88}}},
  };
  static const SZ requests[WAITERS] = {[X] = 17, [Y] = 117};
  static const PRI priorities[WAITERS] = {[X] = HOST_LOW_PRIORITY,
                                          [Y] = HOST_HIGH_PRIORITY};
  static const SZ blksz[RELEASES] = {56, 184};
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
    host_set_current(holder);
    const ID mplid =
        create_pool(TA_USERBUF | rows[i].mplatr, POOL_BYTES, s_pools[0]);
    void *block[RELEASES];
    for (UINT b = 0; b < RELEASES; ++b) {
      TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, blksz[b], &block[b], TMO_POL));
    }
    ID waiter[WAITERS];
    void *got[WAITERS];
    for (UINT k = 0; k < WAITERS; ++k) {
      got[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mplid, priorities[k], requests[k],
                                            &got[k], TMO_FEVR);
    }

    for (UINT s = 0; s < RELEASES; ++s) {
      char where[48];
      snprintf(where, sizeof(where), "%s, release %u", rows[i].name, s);
      host_set_current(holder);

      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpl(mplid, block[s]), where);
      for (UINT k = 0; k < WAITERS; ++k) {
        const int offset = rows[i].steps[s].got[k];
        TEST_ASSERT_EQUAL_PTR_MESSAGE(offset == NONE
                                          ? (void *)&s_unwritten
                                          : (void *)(s_pools[0] + offset),
                                      got[k], where);
      }
      const int first = rows[i].steps[s].first;
      check_state(mplid, &s_extended_info, first == NOBODY ? 0 : waiter[first],
                  rows[i].steps[s].free_bytes, rows[i].steps[s].largest_free,
                  where);
      host_check_kernel_state();
    }
  }
}

// The caller gives back the one block of a pool, and three tasks that wait for
// 1 byte each are all served by the call, in the order of the queue, one area
// of 16 bytes after the other. The wait of each ends with E_OK, and its time
// limit goes with it. A task switch is requested when a task that was served
// outranks the caller, and not otherwise; the task that runs next is the first
// of the highest priority among them in the order of the queue.
static void
test_tk_rel_mpl_requests_a_switch_only_when_a_served_task_outranks_the_caller(
    void) {
  enum { WAITERS = 3, CALLER = -1 };
  static const struct {
    const char *name;
    ATR mplatr;
    PRI caller;
    PRI waiters[WAITERS];
    UINT place[WAITERS]; // The place of each waiter in the queue, from 0
    int runs_next;       // The index of the waiter that runs next, or CALLER
  } rows[] = {
      {"TA_TFIFO, the caller is outranked",
       TA_TFIFO,
       HOST_LOW_PRIORITY,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       {0, 1, 2},
       1},
      {"TA_TPRI, the caller is outranked",
       TA_TPRI,
       HOST_LOW_PRIORITY,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       {2, 0, 1},
       1},
      {"the caller outranks every waiter",
       TA_TFIFO,
       HOST_HIGH_PRIORITY - 1,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       {0, 1, 2},
       CALLER},
      {"every waiter is below the caller",
       TA_TFIFO,
       HOST_LOW_PRIORITY,
       {HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY + 1},
       {0, 1, 2},
       CALLER},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID caller = host_make_task(rows[i].caller);
    host_set_current(caller);
    const ID mplid =
        create_pool(TA_USERBUF | rows[i].mplatr, POOL_BYTES, s_pools[0]);
    void *whole;
    TEST_ASSERT_EQUAL_MESSAGE(
        E_OK, tk_get_mpl(mplid, POOL_BYTES - UNIT, &whole, TMO_POL), where);
    ID waiter[WAITERS];
    void *got[WAITERS];
    for (UINT k = 0; k < WAITERS; ++k) {
      got[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mplid, rows[i].waiters[k], 1,
                                            &got[k], HOST_WAIT_MS);
    }
    host_set_current(caller);
    for (UINT k = 0; k < WAITERS; ++k) {
      // A cause no wait ends with, so that a wait that ends without one fails.
      host_tcb(waiter[k])->wupcause = E_SYS;
    }
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpl(mplid, whole), where);
    const BOOL switches = rows[i].runs_next != CALLER;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + (switches ? 1 : 0),
                                   host_write_count(HOST_MSIP), where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(switches ? waiter[rows[i].runs_next] : caller), next, where);

    // The time limit that was left ends nothing later.
    host_tick(2 * tkmc_ms_to_ticks(HOST_WAIT_MS));
    for (UINT k = 0; k < WAITERS; ++k) {
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          s_pools[0] + UNIT + 2 * UNIT * rows[i].place[k], got[k], where);
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[k]).tskstat,
                                    where);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(waiter[k])->wupcause, where);
    }
    check_state(mplid, &s_extended_info, 0, POOL_BYTES - 3 * 2 * UNIT - UNIT,
                POOL_BYTES - 3 * 2 * UNIT - UNIT, where);
    host_check_kernel_state();
  }
}

// A task that waits for a block and is also suspended is still the first
// waiter: the block goes to it, and it stays suspended until it is resumed. The
// waiter behind it, whose request does not fit in what is left, keeps waiting.
static void
test_tk_rel_mpl_gives_a_block_to_a_suspended_waiter_and_keeps_it_suspended(
    void) {
  enum { FIRST_REQUEST = 117, SECOND_REQUEST = 200 };
  const ID caller = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(caller);
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *whole;
  TEST_ASSERT_EQUAL(E_OK,
                    tk_get_mpl(mplid, POOL_BYTES - UNIT, &whole, TMO_POL));
  void *got_first = &s_unwritten;
  void *got_second = &s_unwritten;
  const ID first = start_waiting_for_a_block(
      mplid, HOST_HIGH_PRIORITY, FIRST_REQUEST, &got_first, TMO_FEVR);
  const ID second = start_waiting_for_a_block(
      mplid, HOST_HIGH_PRIORITY, SECOND_REQUEST, &got_second, TMO_FEVR);
  host_set_current(caller);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(first));
  TEST_ASSERT_EQUAL_HEX(TTS_WAS, host_refer(first).tskstat);
  // A cause no wait ends with, so that a wait that ends without one fails.
  host_tcb(first)->wupcause = E_SYS;
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, whole));
  TEST_ASSERT_EQUAL_PTR(s_pools[0] + UNIT, got_first);
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, got_second);
  TEST_ASSERT_EQUAL_HEX(TTS_SUS, host_refer(first).tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(first)->wupcause);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, host_refer(second).tskstat);
  // Neither waiter is ready, though both outrank the caller.
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), next);
  check_state(mplid, &s_extended_info, second, 120, 120, "the pool");
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// A first waiter that leaves a pool without a block.

// The first waiter holds the others back, so when it leaves without a block,
// the waiter behind it gets its turn: it takes the free memory if its request
// fits, and so do the waiters after it, one after the other, until a request
// does not fit. The first waiter leaves in each way that a wait ends without a
// block: its time limit runs out, tk_rel_wai(), tk_ter_tsk() and tk_dis_wai().
// The caller holds a block of 120 bytes, so a free area of 128 bytes is left
// (the pool has 256), and four tasks wait for 200, 40, 56 and 100 bytes, which
// need areas of 208, 48, 64 and 112 bytes: only the first request does not fit.
static void
test_tk_get_mpl_first_waiter_that_leaves_lets_the_next_waiters_take_the_free_memory(
    void) {
  enum {
    HELD = 120,
    FREE = POOL_BYTES - HELD - 2 * UNIT, // The block the free area offers
    WAITERS = 4,
    SERVED = 2
  };
  static const SZ requests[WAITERS] = {200, 40, 56, 100};
  // The free area starts at 128, and the second waiter's area has 48 bytes.
  static const size_t offsets[SERVED] = {128 + UNIT, 128 + 48 + UNIT};
  typedef enum { TIME_LIMIT, RELEASED, TERMINATED, DISABLED } leave_t;
  static const struct {
    const char *name;
    leave_t leave;
    UINT tskstat; // Of the first waiter afterwards
    ER cause;     // Its wake-up cause, if it is ready
  } rows[] = {
      {"its time limit runs out", TIME_LIMIT, TTS_RDY, E_TMOUT},
      {"tk_rel_wai()", RELEASED, TTS_RDY, E_RLWAI},
      {"tk_ter_tsk()", TERMINATED, TTS_DMT, E_OK},
      {"tk_dis_wai()", DISABLED, TTS_RDY, E_DISWAI},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
    host_set_current(holder);
    const ID mplid = create_pool_with_a_block_out(s_pools[0], TA_TFIFO, HELD);
    ID waiter[WAITERS];
    void *got[WAITERS];
    for (UINT k = 0; k < WAITERS; ++k) {
      got[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(
          mplid, HOST_HIGH_PRIORITY, requests[k], &got[k],
          k == 0 && rows[i].leave == TIME_LIMIT ? HOST_WAIT_MS : TMO_FEVR);
    }
    host_set_current(holder);
    for (UINT k = 0; k < WAITERS; ++k) {
      // A cause no wait ends with, so that a wait that ends without one fails.
      host_tcb(waiter[k])->wupcause = E_SYS;
    }
    check_state(mplid, &s_extended_info, waiter[0], FREE, FREE, where);

    switch (rows[i].leave) {
    case TIME_LIMIT:
      host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS));
      break;
    case RELEASED:
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(waiter[0]), where);
      break;
    case TERMINATED:
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ter_tsk(waiter[0]), where);
      break;
    case DISABLED:
      TEST_ASSERT_EQUAL_MESSAGE(0, tk_dis_wai(waiter[0], TTW_MPL), where);
      break;
    }

    TEST_ASSERT_EQUAL_HEX_MESSAGE(rows[i].tskstat,
                                  host_refer(waiter[0]).tskstat, where);
    if (rows[i].tskstat == TTS_RDY) {
      TEST_ASSERT_EQUAL_MESSAGE(rows[i].cause, host_tcb(waiter[0])->wupcause,
                                where);
    }
    for (UINT k = 0; k < WAITERS; ++k) {
      const BOOL served = k >= 1 && k <= SERVED;
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          served ? (void *)(s_pools[0] + offsets[k - 1]) : (void *)&s_unwritten,
          got[k], where);
      if (served) {
        TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[k]).tskstat,
                                      where);
        TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(waiter[k])->wupcause, where);
      }
    }
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, host_refer(waiter[3]).tskstat,
                                  where);
    TEST_ASSERT_EQUAL_MESSAGE(E_SYS, host_tcb(waiter[3])->wupcause, where);
    // 16 bytes are left of the free area: a header and 8 bytes.
    check_state(mplid, &s_extended_info, waiter[3], UNIT, UNIT, where);
    host_check_kernel_state();
  }
}

// A pool that is deleted ends every wait with E_DLT, also the wait of a task
// whose request a free area could hold, which waits behind a first waiter that
// does not fit: the first waiter that leaves does not give it the memory.
static void
test_tk_del_mpl_ends_the_wait_of_a_task_that_a_free_area_could_hold(void) {
  enum { HELD = 120, WAITERS = 2 };
  static const SZ requests[WAITERS] = {200, 40};
  const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
  host_set_current(holder);
  const ID mplid = create_pool_with_a_block_out(s_pools[0], TA_TFIFO, HELD);
  ID waiter[WAITERS];
  void *got[WAITERS];
  for (UINT k = 0; k < WAITERS; ++k) {
    got[k] = &s_unwritten;
    waiter[k] = start_waiting_for_a_block(mplid, HOST_HIGH_PRIORITY,
                                          requests[k], &got[k], TMO_FEVR);
  }
  host_set_current(holder);
  for (UINT k = 0; k < WAITERS; ++k) {
    // A cause no wait ends with, so that a wait that ends without one fails.
    host_tcb(waiter[k])->wupcause = E_SYS;
  }

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(mplid));
  for (UINT k = 0; k < WAITERS; ++k) {
    char where[24];
    snprintf(where, sizeof(where), "waiter %u", k);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[k]).tskstat,
                                  where);
    TEST_ASSERT_EQUAL_MESSAGE(E_DLT, host_tcb(waiter[k])->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, got[k], where);
  }
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// A waiter that changes its priority.

// A queue in the order of priority puts a task that changes its priority in
// its new place, and the first waiter has the first claim on memory, so the
// change can give the free memory to a waiter: when the new first waiter's
// request fits, it takes the memory. A queue in the order of arrival does not
// follow the priority, so nobody gets anything there. Two tasks wait, Y first,
// for 200 bytes, which no free area holds, and X, for 40 bytes, which the free
// area of 128 bytes holds. The pool is the second one, so that a kernel that
// looks at the first pool fails. The caller changes the priority of X or Y.
static void
test_tk_chg_pri_of_a_waiter_gives_the_new_first_waiter_its_turn(void) {
  enum {
    HELD = 120,
    FREE_AT = HELD + UNIT,              // Where the free area starts
    FREE = POOL_BYTES - FREE_AT - UNIT, // The block it offers
    X = 0,
    Y = 1,
    WAITERS = 2,
    X_AREA = 48,             // The area for 40 bytes
    X_BLOCK = FREE_AT + UNIT // Where its block starts
  };
  static const SZ requests[WAITERS] = {[X] = 40, [Y] = 200};
  static const UINT arrival[WAITERS] = {Y, X};
  static const PRI priorities[WAITERS] = {[X] = HOST_LOW_PRIORITY,
                                          [Y] = HOST_HIGH_PRIORITY};
  static const struct {
    const char *name;
    ATR mplatr;
    int changed;  // X or Y
    PRI priority; // The priority it gets
    BOOL served;  // Whether X gets its block
  } rows[] = {
      {"TA_TPRI, the first waiter drops below the one behind it", TA_TPRI, Y,
       HOST_LOW_PRIORITY + 1, TRUE},
      {"TA_TPRI, the waiter behind the first one rises above it", TA_TPRI, X,
       HOST_HIGH_PRIORITY - 1, TRUE},
      {"TA_TPRI, the first waiter rises", TA_TPRI, Y, HOST_HIGH_PRIORITY - 1,
       FALSE},
      {"TA_TPRI, the waiter behind the first one drops", TA_TPRI, X,
       HOST_LOW_PRIORITY + 1, FALSE},
      {"TA_TFIFO, the waiter behind the first one rises above it", TA_TFIFO, X,
       HOST_HIGH_PRIORITY - 1, FALSE},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
    host_set_current(holder);
    create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[1]);
    const ID mplid =
        create_pool_with_a_block_out(s_pools[0], rows[i].mplatr, HELD);
    TEST_ASSERT_EQUAL_MESSAGE(2, mplid, where);
    ID waiter[WAITERS];
    void *got[WAITERS];
    for (UINT a = 0; a < WAITERS; ++a) {
      const UINT k = arrival[a];
      got[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mplid, priorities[k], requests[k],
                                            &got[k], TMO_FEVR);
    }
    host_set_current(holder);
    for (UINT k = 0; k < WAITERS; ++k) {
      // A cause no wait ends with, so that a wait that ends without one fails.
      host_tcb(waiter[k])->wupcause = E_SYS;
    }
    check_state(mplid, &s_extended_info, waiter[Y], FREE, FREE, where);

    TEST_ASSERT_EQUAL_MESSAGE(
        E_OK, tk_chg_pri(waiter[rows[i].changed], rows[i].priority), where);
    if (rows[i].served) {
      TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + X_BLOCK, got[X], where);
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[X]).tskstat,
                                    where);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(waiter[X])->wupcause, where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(waiter[X]), next, where);
      check_state(mplid, &s_extended_info, waiter[Y], FREE - X_AREA,
                  FREE - X_AREA, where);
    } else {
      TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, got[X], where);
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, host_refer(waiter[X]).tskstat,
                                    where);
      TEST_ASSERT_EQUAL_MESSAGE(E_SYS, host_tcb(waiter[X])->wupcause, where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(holder), next, where);
      check_state(mplid, &s_extended_info, waiter[Y], FREE, FREE, where);
    }
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, got[Y], where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, host_refer(waiter[Y]).tskstat,
                                  where);
    host_check_kernel_state();
  }
}

// ---- tkmc_mpl_shrink(), which Krealloc() uses to give back the end of a block

// A block of 200 bytes (area of 208) leaves a free area of 48 at the end. Cut
// to 40 bytes (area of 48), its end and that free area become one area of 208,
// so a block of 200 bytes fits again, right behind the first block.
static void test_tkmc_mpl_shrink_frees_the_end_of_a_block_and_merges_it(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *block = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 200, &block, TMO_POL));
  TEST_ASSERT_EQUAL_PTR(s_pools[0] + UNIT, block);
  memset(block, 0x3C, 40);

  TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, block, 40));
  check_state(mplid, &s_extended_info, 0, 200, 200, "the pool after the cut");
  for (UINT i = 0; i < 40; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x3C, ((unsigned char *)block)[i],
                                   "the kept bytes");
  }
  void *next = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 200, &next, TMO_POL));
  TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + 48 + UNIT, next,
                                "the freed end was not offered");
  // The cut block is still a block that can be given back.
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, block));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, next));
  check_state(mplid, &s_extended_info, 0, POOL_BYTES - UNIT, POOL_BYTES - UNIT,
              "the pool after both blocks came back");
  host_check_kernel_state();
}

// A rest of one unit holds a header and no block, so the area keeps it.
static void test_tkmc_mpl_shrink_keeps_a_rest_that_holds_no_block(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *block = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 24, &block, TMO_POL)); // area of 32
  const SZ free_bytes = POOL_BYTES - 32 - UNIT;

  TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, block, 16)); // area of 24
  check_state(mplid, &s_extended_info, 0, free_bytes, free_bytes,
              "a rest of one unit");
  TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, block, 24));
  TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, block, 200));
  check_state(mplid, &s_extended_info, 0, free_bytes, free_bytes,
              "a request that is not smaller");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, block));
  check_state(mplid, &s_extended_info, 0, POOL_BYTES - UNIT, POOL_BYTES - UNIT,
              "the pool after the block came back");
  host_check_kernel_state();
}

// The freed end serves the first waiter at once, as a tk_rel_mpl() does.
static void
test_tkmc_mpl_shrink_serves_a_waiter_that_the_freed_end_holds(void) {
  const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
  host_set_current(holder);
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *block = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 200, &block, TMO_POL));
  void *got = &s_unwritten;
  const ID waiter =
      start_waiting_for_a_block(mplid, HOST_HIGH_PRIORITY, 150, &got, TMO_FEVR);
  host_tcb(waiter)->wupcause = E_SYS;

  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tkmc_mpl_shrink(mplid, block, 40));
  TEST_ASSERT_EQUAL_PTR(s_pools[0] + 48 + UNIT, got);
  TEST_ASSERT_EQUAL_HEX(TTS_RDY, host_refer(waiter).tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(waiter)->wupcause);
  host_check_kernel_state();
}

static void test_tkmc_mpl_shrink_refuses_what_tk_rel_mpl_refuses(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *block = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, 100, &block, TMO_POL));
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL(E_ID, tkmc_mpl_shrink(0, block, 8));
  TEST_ASSERT_EQUAL(E_ID, tkmc_mpl_shrink(CFN_MAX_MPLID + 1, block, 8));
  TEST_ASSERT_EQUAL(E_PAR, tkmc_mpl_shrink(mplid, NULL, 8));
  TEST_ASSERT_EQUAL(E_PAR, tkmc_mpl_shrink(mplid, block, 0));
  TEST_ASSERT_EQUAL(E_PAR, tkmc_mpl_shrink(mplid, block, POOL_BYTES));
  TEST_ASSERT_EQUAL_MESSAGE(E_PAR,
                            tkmc_mpl_shrink(mplid, (UB *)block + UNIT, 8),
                            "an address inside the block");
  TEST_ASSERT_EQUAL_MESSAGE(E_PAR,
                            tkmc_mpl_shrink(mplid, s_pools[0] + 112 + UNIT, 8),
                            "the start of the free area");
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_CTX, tkmc_mpl_shrink(mplid, block, 8));
  host_leave(entered);
  TEST_ASSERT_EQUAL(E_NOEXS, tkmc_mpl_shrink(mplid + 1, block, 8));
  host_assert_unchanged(&before, "the refusals");
  check_state(mplid, &s_extended_info, 0, POOL_BYTES - 112 - UNIT,
              POOL_BYTES - 112 - UNIT, "the pool after the refusals");
}

// Among free areas that fit a request exactly, the one at the lowest address is
// taken, wherever it stands in the pool, and an area that is too large is used
// only when none fits exactly.
static void
test_tk_get_mpl_takes_the_first_of_the_areas_that_fit_exactly(void) {
  static const SZ layout[] = {32, 8, 32, 8, 32, 8};
  static const struct {
    const char *name;
    size_t offset; // Of the block, from the start of the buffer
  } steps[] = {
      {"the first of three areas that fit exactly", 8},
      {"the second one", 64},
      {"the last one", 120},
      {"no area fits exactly", 176},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blocks[HOST_COUNT(layout)];
  for (UINT k = 0; k < HOST_COUNT(layout); ++k) {
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, layout[k], &blocks[k], TMO_POL));
  }
  for (UINT k = 0; k < HOST_COUNT(layout); k += 2) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[k]));
  }
  for (UINT i = 0; i < HOST_COUNT(steps); ++i) {
    void *blk = &s_unwritten;
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_get_mpl(mplid, 32, &blk, TMO_POL),
                              steps[i].name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0] + steps[i].offset, blk,
                                  steps[i].name);
  }
  host_check_kernel_state();
}

// Waiters that get their blocks in one call take the areas that fit exactly in
// the order of the addresses.
static void test_waiters_take_the_lowest_of_the_areas_that_fit_exactly(void) {
  static const SZ layout[] = {32, 8, 32, 8, 136};
  static const SZ requested[] = {200, 32, 32};
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  fill_buffers();
  const ID mplid = create_pool(TA_USERBUF | TA_TFIFO, POOL_BYTES, s_pools[0]);
  void *blocks[HOST_COUNT(layout)];
  for (UINT k = 0; k < HOST_COUNT(layout); ++k) {
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpl(mplid, layout[k], &blocks[k], TMO_POL));
  }
  check_state(mplid, &s_extended_info, 0, 0, 0, "no free area");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[0]));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpl(mplid, blocks[2]));

  ID waiter[HOST_COUNT(requested)];
  void *got[HOST_COUNT(requested)];
  for (UINT i = 0; i < HOST_COUNT(requested); ++i) {
    got[i] = &s_unwritten;
    waiter[i] = start_waiting_for_a_block(mplid, HOST_HIGH_PRIORITY,
                                          requested[i], &got[i], TMO_FEVR);
  }
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(waiter[0]));

  TEST_ASSERT_EQUAL(E_RLWAI, host_tcb(waiter[0])->wupcause);
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, got[0]);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(waiter[1])->wupcause);
  TEST_ASSERT_EQUAL_PTR(s_pools[0] + 8, got[1]);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(waiter[2])->wupcause);
  TEST_ASSERT_EQUAL_PTR(s_pools[0] + 64, got[2]);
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
  RUN_TEST(test_tk_ref_mpl_checks_id_then_packet_then_context_then_existence);
  RUN_TEST(
      test_tk_ref_mpl_reports_extended_information_and_free_sizes_of_each_pool);
  RUN_TEST(test_tk_ref_mpl_allows_no_current_task_and_task_di);
  RUN_TEST(test_tk_del_mpl_checks_id_then_context_then_existence);
  RUN_TEST(test_tk_del_mpl_removes_the_pool_and_frees_its_control_block);
  RUN_TEST(test_tk_del_mpl_returns_every_control_block_once);
  RUN_TEST(test_tk_del_mpl_allows_task_di_and_keeps_interrupts_off);
  RUN_TEST(
      test_tk_get_mpl_checks_id_then_parameters_then_context_then_existence_then_size);
  RUN_TEST(test_tk_get_mpl_takes_blocks_of_every_size_without_waiting);
  RUN_TEST(test_tk_get_mpl_hands_out_disjoint_blocks_while_the_area_lasts);
  RUN_TEST(test_tk_get_mpl_polls_a_pool_that_has_no_room_with_e_tmout);
  RUN_TEST(
      test_tk_rel_mpl_checks_id_then_pointer_then_context_then_existence_then_address);
  RUN_TEST(
      test_tk_rel_mpl_merges_a_returned_area_with_the_free_areas_next_to_it);
  RUN_TEST(test_tk_rel_mpl_returns_the_blocks_at_the_ends_of_the_buffer);
  RUN_TEST(test_tk_rel_mpl_refuses_a_block_that_came_back);
  RUN_TEST(
      test_tk_rel_mpl_refuses_an_address_after_bytes_that_look_like_a_header);
  RUN_TEST(test_tk_rel_mpl_allows_task_di_and_keeps_interrupts_off);
  RUN_TEST(test_tk_get_mpl_takes_the_smallest_free_area_that_fits);
  RUN_TEST(test_tk_get_mpl_and_tk_rel_mpl_follow_a_model_of_the_areas);
  RUN_TEST(
      test_tk_get_mpl_waits_until_its_time_limit_runs_out_if_no_free_area_holds_it);
  RUN_TEST(
      test_tk_get_mpl_wait_released_by_tk_rel_wai_leaves_pool_and_time_limit);
  RUN_TEST(test_tk_get_mpl_queues_waiters_by_arrival_or_by_priority);
  RUN_TEST(test_tk_get_mpl_leaves_a_free_block_to_the_first_waiter);
  RUN_TEST(test_tk_del_mpl_ends_every_wait_with_e_dlt);
  RUN_TEST(
      test_tk_del_mpl_requests_a_switch_only_when_a_released_task_outranks_the_caller);
  RUN_TEST(
      test_tk_rel_mpl_serves_waiters_in_queue_order_for_as_long_as_the_first_one_fits);
  RUN_TEST(
      test_tk_rel_mpl_serves_first_waiter_of_a_queue_ordered_by_arrival_or_by_priority);
  RUN_TEST(
      test_tk_rel_mpl_requests_a_switch_only_when_a_served_task_outranks_the_caller);
  RUN_TEST(
      test_tk_rel_mpl_gives_a_block_to_a_suspended_waiter_and_keeps_it_suspended);
  RUN_TEST(
      test_tk_get_mpl_first_waiter_that_leaves_lets_the_next_waiters_take_the_free_memory);
  RUN_TEST(test_tk_del_mpl_ends_the_wait_of_a_task_that_a_free_area_could_hold);
  RUN_TEST(test_tk_chg_pri_of_a_waiter_gives_the_new_first_waiter_its_turn);
  RUN_TEST(test_tkmc_mpl_shrink_frees_the_end_of_a_block_and_merges_it);
  RUN_TEST(test_tkmc_mpl_shrink_keeps_a_rest_that_holds_no_block);
  RUN_TEST(test_tkmc_mpl_shrink_serves_a_waiter_that_the_freed_end_holds);
  RUN_TEST(test_tkmc_mpl_shrink_refuses_what_tk_rel_mpl_refuses);
  RUN_TEST(test_tk_get_mpl_takes_the_first_of_the_areas_that_fit_exactly);
  RUN_TEST(test_waiters_take_the_lowest_of_the_areas_that_fit_exactly);
}
