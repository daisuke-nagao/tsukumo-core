/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Fixed-size memory pools: creation (argument precedence, the attributes and
// the sizes and addresses that are accepted or refused, the contexts in which
// the call is permitted), the state a pool reports, and deletion.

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

// A free block holds the link to the next one, so the size and the address of a
// block are multiples of the size of a pointer: 4 bytes on RV32, 8 on RV64 and
// on the PC, where these tests run.
enum {
  LINK_BYTES = sizeof(void *),
  BLOCK_BYTES = 4 * LINK_BYTES,
  BLOCK_COUNT = 6,
  POOL_BYTES = BLOCK_COUNT * BLOCK_BYTES,
};

_Alignas(16) static unsigned char s_pools[CFN_MAX_MPFID][POOL_BYTES];
_Alignas(16) static unsigned char s_unaligned_pool[POOL_BYTES + 1];
static int s_extended_info;

// Addresses that creation must accept or refuse without touching them, so they
// need not be memory: the kernel only does arithmetic with them. The highest
// address a pool may end at (the end itself is one past its last byte) is the
// last multiple of the link size.
#define FAKE_BUFFER ((void *)0x10000)
#define HIGHEST_END (UINTPTR_MAX - (LINK_BYTES - 1))

static T_CMPF packet(ATR mpfatr, SZ mpfcnt, SZ blfsz, void *bufptr) {
  return (T_CMPF){.exinf = &s_extended_info,
                  .mpfatr = mpfatr,
                  .mpfcnt = mpfcnt,
                  .blfsz = blfsz,
                  .bufptr = bufptr};
}

static ID create_pool(ATR mpfatr, SZ mpfcnt, SZ blfsz, void *bufptr) {
  T_CMPF pk = packet(mpfatr, mpfcnt, blfsz, bufptr);
  ID mpfid = tk_cre_mpf(&pk);
  TEST_ASSERT_GREATER_THAN(0, mpfid);
  return mpfid;
}

static void exhaust_pools(void) {
  for (UINT i = 0; i < CFN_MAX_MPFID; ++i) {
    ID mpfid = create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES,
                           s_pools[i]);
    TEST_ASSERT_EQUAL(i + 1, mpfid);
  }
}

// A packet that holds values the kernel never reports, so that a refused call
// that writes to it, and an accepted call that leaves a field out, both show.
static int s_unwritten;

static T_RMPF unwritten_state(void) {
  return (T_RMPF){.exinf = &s_unwritten, .wtsk = -1, .frbcnt = -1};
}

static void assert_unwritten(const T_RMPF *state, const char *where) {
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, state->exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->frbcnt, where);
}

// Refers to the pool, and checks what it reports and that the call changed
// nothing and left interrupts as they were.
static void check_state(ID mpfid, void *exinf, ID wtsk, SZ frbcnt,
                        const char *where) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  const BOOL interrupts = host_interrupts_enabled();
  T_RMPF state = unwritten_state();
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mpf(mpfid, &state), where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(interrupts, host_interrupts_enabled(), where);
  host_assert_unchanged(&before, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(exinf, state.exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(wtsk, state.wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(frbcnt, state.frbcnt, where);
}

// A created pool reports the extended information it was given, every block
// free and no task waiting. The control block holds the rest of the packet, has
// handed out nothing, and is off the list of free control blocks.
static void check_created_fields(ID mpfid, const T_CMPF *pk) {
  check_state(mpfid, pk->exinf, 0, pk->mpfcnt, "a created pool");
  const MPFCB *mpfcb = &tkmc_mpfcbs[mpfid - 1];
  TEST_ASSERT_EQUAL(mpfid, mpfcb->mpfid);
  TEST_ASSERT_EQUAL_HEX(pk->mpfatr, mpfcb->mpfatr);
  TEST_ASSERT_EQUAL(pk->mpfcnt, mpfcb->mpfcnt);
  TEST_ASSERT_EQUAL(pk->blfsz, mpfcb->blfsz);
  TEST_ASSERT_EQUAL_PTR(pk->bufptr, mpfcb->bufptr);
  TEST_ASSERT_EQUAL(0, mpfcb->carved);
  TEST_ASSERT_NULL(mpfcb->freelist);
  TEST_ASSERT_FALSE(host_in_queue(&tkmc_free_mpfcb, &mpfcb->free_link));
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR mpfatr;
  SZ mpfcnt;
  SZ blfsz;
  void *bufptr;
  BOOL in_isr;
  ER expected;
} create_refusal_t;

// Each row also has all later failure conditions present: an exhausted table,
// and where relevant an ISR. The first failing check must determine the result.
static const create_refusal_t s_precedence[] = {
    {"NULL packet", TRUE, TA_USERBUF | TA_DSNAME, -1, -1, NULL, TRUE, E_PAR},
    {"reserved attribute", FALSE, TA_DSNAME, -1, -1, NULL, TRUE, E_RSATR},
    {"missing TA_USERBUF", FALSE, TA_TPRI, -1, -1, NULL, TRUE, E_NOSPT},
    {"bad fields", FALSE, TA_USERBUF | TA_TPRI, 0, BLOCK_BYTES, s_pools[0],
     TRUE, E_PAR},
    {"ISR", FALSE, TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0],
     TRUE, E_CTX},
    {"full table", FALSE, TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES,
     s_pools[0], FALSE, E_LIMIT},
};

static void test_tk_cre_mpf_checks_arguments_before_isr_and_limit(void) {
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const char *where = s_precedence[i].name;
    host_reset();
    exhaust_pools();

    host_context_t context = {0};
    if (s_precedence[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CMPF pk = packet(s_precedence[i].mpfatr, s_precedence[i].mpfcnt,
                       s_precedence[i].blfsz, s_precedence[i].bufptr);
    host_snapshot_t before;
    host_take_snapshot(&before);
    const BOOL interrupts = host_interrupts_enabled();

    ID result = tk_cre_mpf(s_precedence[i].packet_is_null ? NULL : &pk);
    TEST_ASSERT_EQUAL_MESSAGE(s_precedence[i].expected, result, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(interrupts, host_interrupts_enabled(),
                                   where);
    if (s_precedence[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
    }
    host_assert_unchanged(&before, where);
    if (s_precedence[i].in_isr) {
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

static const struct {
  const char *name;
  ATR mpfatr;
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

static void test_tk_cre_mpf_accepts_attributes_and_leaves_buffer_alone(void) {
  for (UINT i = 0; i < HOST_COUNT(s_attributes); ++i) {
    const char *where = s_attributes[i].name;
    host_reset();
    memset(s_pools[0], 0xa5, POOL_BYTES);
    unsigned char original[POOL_BYTES];
    memcpy(original, s_pools[0], POOL_BYTES);
    T_CMPF pk =
        packet(s_attributes[i].mpfatr, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);

    ID mpfid = tk_cre_mpf(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mpfid, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    check_created_fields(mpfid, &pk);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(original, s_pools[0], POOL_BYTES, where);
    host_check_kernel_state();
  }
}

static const struct {
  const char *name;
  SZ mpfcnt;
  SZ blfsz;
  void *bufptr;
} s_limits[] = {
    {"one block of the smallest size", 1, LINK_BYTES, s_pools[0]},
    {"one block that fills the buffer", 1, POOL_BYTES, s_pools[0]},
    {"the most blocks of the smallest size", INT_MAX / LINK_BYTES, LINK_BYTES,
     FAKE_BUFFER},
    {"one block of the largest size", 1, INT_MAX - INT_MAX % LINK_BYTES,
     FAKE_BUFFER},
    {"a pool that ends at the highest address", BLOCK_COUNT, BLOCK_BYTES,
     (void *)(HIGHEST_END - POOL_BYTES)},
};

static void test_tk_cre_mpf_accepts_sizes_and_addresses_at_the_limits(void) {
  for (UINT i = 0; i < HOST_COUNT(s_limits); ++i) {
    const char *where = s_limits[i].name;
    host_reset();
    T_CMPF pk = packet(TA_USERBUF | TA_TFIFO, s_limits[i].mpfcnt,
                       s_limits[i].blfsz, s_limits[i].bufptr);

    ID mpfid = tk_cre_mpf(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mpfid, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    check_created_fields(mpfid, &pk);
    host_check_kernel_state();
  }
}

static const struct {
  const char *name;
  SZ mpfcnt;
  SZ blfsz;
  void *bufptr;
} s_bad_pools[] = {
    {"no blocks", 0, BLOCK_BYTES, s_pools[0]},
    {"negative block count", -1, BLOCK_BYTES, s_pools[0]},
    // As an unsigned number, -1 blocks of BLOCK_BYTES wrap to a size that fits
    // below a buffer at a low address, so only the count itself can refuse it.
    {"negative block count with a buffer at a low address", -1, BLOCK_BYTES,
     (void *)LINK_BYTES},
    {"block size 0", BLOCK_COUNT, 0, s_pools[0]},
    {"negative block size", BLOCK_COUNT, -BLOCK_BYTES, s_pools[0]},
    {"block size too small for the link", BLOCK_COUNT, LINK_BYTES / 2,
     s_pools[0]},
    {"block size that is no multiple of the link size", BLOCK_COUNT,
     LINK_BYTES + LINK_BYTES / 2, s_pools[0]},
    {"a pool of one byte more than INT_MAX", INT_MAX / LINK_BYTES + 1,
     LINK_BYTES, FAKE_BUFFER},
    {"a size in bytes that overflows INT", INT_MAX, BLOCK_BYTES, FAKE_BUFFER},
    {"NULL buffer", BLOCK_COUNT, BLOCK_BYTES, NULL},
    {"buffer one byte past an aligned address", BLOCK_COUNT, BLOCK_BYTES,
     s_unaligned_pool + 1},
    {"buffer half a link past an aligned address", BLOCK_COUNT, BLOCK_BYTES,
     s_pools[0] + LINK_BYTES / 2},
    {"a pool that ends past the highest address", BLOCK_COUNT, BLOCK_BYTES,
     (void *)(HIGHEST_END - POOL_BYTES + LINK_BYTES)},
};

static void test_tk_cre_mpf_rejects_bad_sizes_and_addresses(void) {
  for (UINT i = 0; i < HOST_COUNT(s_bad_pools); ++i) {
    const char *where = s_bad_pools[i].name;
    host_reset();
    T_CMPF pk = packet(TA_USERBUF | TA_TFIFO, s_bad_pools[i].mpfcnt,
                       s_bad_pools[i].blfsz, s_bad_pools[i].bufptr);
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_cre_mpf(&pk), where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

static void
test_tk_cre_and_del_mpf_allow_task_di_and_restore_disabled_state(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  T_CMPF pk =
      packet(TA_USERBUF | TA_TPRI, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  UINT intsts = 0;
  DI(intsts);

  ID mpfid = tk_cre_mpf(&pk);
  TEST_ASSERT_GREATER_THAN(0, mpfid);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  check_created_fields(mpfid, &pk);

  for (UINT i = 1; i < CFN_MAX_MPFID; ++i) {
    TEST_ASSERT_GREATER_THAN(0, tk_cre_mpf(&pk));
  }
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpf(&pk));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(mpfid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mpf(mpfid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  host_check_kernel_state();
}

static void test_tk_cre_mpf_returns_ids_in_order_and_refuses_when_full(void) {
  exhaust_pools();
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mpfcb));

  T_CMPF full =
      packet(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpf(&full));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a refused create at the pool limit");
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_ref_mpf().

// The checks come in this order: the ID, the packet, the context, and then
// whether the pool exists. Each row also has every later failure present. A
// refused call writes nothing to the packet and changes nothing.
static void
test_tk_ref_mpf_checks_id_then_packet_then_context_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mpfid;
    BOOL null_packet;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MPFID + 1, TRUE, TRUE, E_ID},
      {"ID 0 with a packet", 0, FALSE, TRUE, E_ID},
      {"a NULL packet", MISSING, TRUE, TRUE, E_PAR},
      {"a missing pool in an ISR", MISSING, FALSE, TRUE, E_CTX},
      {"an existing pool in an ISR", EXISTING, FALSE, TRUE, E_CTX},
      {"a pool that was never created", MISSING, FALSE, FALSE, E_NOEXS},
  };
  TEST_ASSERT_EQUAL(EXISTING, create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                          BLOCK_BYTES, s_pools[0]));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    T_RMPF state = unwritten_state();

    const ER result =
        tk_ref_mpf(rows[i].mpfid, rows[i].null_packet ? NULL : &state);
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
test_tk_ref_mpf_reports_extended_information_and_free_blocks_of_each_pool(
    void) {
  static int other_info;
  const T_CMPF first =
      packet(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  const T_CMPF second = {.exinf = &other_info,
                         .mpfatr = TA_USERBUF | TA_TPRI,
                         .mpfcnt = 1,
                         .blfsz = LINK_BYTES,
                         .bufptr = s_pools[1]};
  ID first_id = tk_cre_mpf(&first);
  ID second_id = tk_cre_mpf(&second);
  TEST_ASSERT_GREATER_THAN(0, first_id);
  TEST_ASSERT_GREATER_THAN(0, second_id);

  check_state(first_id, &s_extended_info, 0, BLOCK_COUNT, "the first pool");
  check_state(second_id, &other_info, 0, 1, "the second pool");
  check_state(first_id, &s_extended_info, 0, BLOCK_COUNT, "the first again");
  host_check_kernel_state();
}

// tk_ref_mpf() is not a wait call: the start-up code may call it before the
// first task, and a task with interrupts disabled, which stay disabled.
static void test_tk_ref_mpf_allows_no_current_task_and_task_di(void) {
  ID mpfid =
      create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  TEST_ASSERT_NULL(current);
  check_state(mpfid, &s_extended_info, 0, BLOCK_COUNT, "no current task");

  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  UINT intsts = 0;
  DI(intsts);
  T_RMPF state = unwritten_state();
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mpf(mpfid, &state));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(BLOCK_COUNT, state.frbcnt);
  EI(intsts);
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_del_mpf().

// The checks come in this order: the ID, the context, and then whether the pool
// exists. Each row also has every later failure present. A refused call changes
// nothing, so the pool that exists survives the call made from an ISR.
static void test_tk_del_mpf_checks_id_then_context_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mpfid;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MPFID + 1, TRUE, E_ID},
      {"a missing pool in an ISR", MISSING, TRUE, E_CTX},
      {"an existing pool in an ISR", EXISTING, TRUE, E_CTX},
      {"a pool that was never created", MISSING, FALSE, E_NOEXS},
  };
  TEST_ASSERT_EQUAL(EXISTING, create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                          BLOCK_BYTES, s_pools[0]));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, tk_del_mpf(rows[i].mpfid),
                              where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    if (rows[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
      host_leave(context);
    }
  }
  check_state(EXISTING, &s_extended_info, 0, BLOCK_COUNT, "the surviving pool");
  host_check_kernel_state();
}

// A deleted pool is gone: it cannot be referred to or deleted again, the pools
// next to it are as they were, and the buffer is as the application left it.
// Its control block is free for the next pool, and only that one is.
static void test_tk_del_mpf_removes_the_pool_and_frees_its_control_block(void) {
  static int other_info;
  enum { VICTIM = 3 };
  exhaust_pools();
  memset(s_pools[VICTIM - 1], 0xa5, POOL_BYTES);
  unsigned char original[POOL_BYTES];
  memcpy(original, s_pools[VICTIM - 1], POOL_BYTES);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(VICTIM));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL_MEMORY(original, s_pools[VICTIM - 1], POOL_BYTES);

  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RMPF state = unwritten_state();
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_mpf(VICTIM, &state));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mpf(VICTIM));
  host_assert_unchanged(&before, "a deleted pool");
  check_state(VICTIM - 1, &s_extended_info, 0, BLOCK_COUNT, "the pool before");
  check_state(VICTIM + 1, &s_extended_info, 0, BLOCK_COUNT, "the pool after");

  const T_CMPF replacement = {.exinf = &other_info,
                              .mpfatr = TA_USERBUF | TA_TPRI,
                              .mpfcnt = 1,
                              .blfsz = LINK_BYTES,
                              .bufptr = s_pools[VICTIM - 1]};
  TEST_ASSERT_EQUAL(VICTIM, tk_cre_mpf(&replacement));
  check_state(VICTIM, &other_info, 0, 1, "the pool in its place");
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpf(&replacement));
  host_check_kernel_state();
}

// Every control block comes back once: after all pools are deleted, as many
// can be created, each with an ID of its own.
static void test_tk_del_mpf_returns_every_control_block_once(void) {
  exhaust_pools();
  for (ID mpfid = 1; mpfid <= CFN_MAX_MPFID; ++mpfid) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(mpfid));
  }

  UINT created = 0;
  for (UINT i = 0; i < CFN_MAX_MPFID; ++i) {
    const ID mpfid = create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                 BLOCK_BYTES, s_pools[i]);
    TEST_ASSERT_LESS_OR_EQUAL(CFN_MAX_MPFID, mpfid);
    TEST_ASSERT_EQUAL_UINT(0, created & (1u << mpfid));
    created |= 1u << mpfid;
  }
  const T_CMPF pk =
      packet(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mpf(&pk));
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_get_mpf(), for a pool that has a free block or is polled.

// The checks come in this order: the ID, the parameters, the context, and then
// whether the pool exists. Each row also has every later failure present. A
// refused call changes nothing, and does not write the address of a block.
static void
test_tk_get_mpf_checks_id_then_parameters_then_context_then_existence(void) {
  typedef enum { TASK, ISR, DI_TASK, DISPATCH_DISABLED, NO_TASK } where_t;
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mpfid;
    BOOL null_blf;
    TMO tmout;
    where_t where;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, TMO_FEVR - 1, ISR, E_ID},
      {"an ID above the limit", CFN_MAX_MPFID + 1, TRUE, TMO_FEVR - 1, ISR,
       E_ID},
      {"a NULL block pointer", MISSING, TRUE, TMO_POL, ISR, E_PAR},
      {"a time limit below TMO_FEVR", MISSING, FALSE, TMO_FEVR - 1, ISR, E_PAR},
      {"a missing pool in an ISR", MISSING, FALSE, TMO_POL, ISR, E_CTX},
      {"an existing pool in an ISR", EXISTING, FALSE, TMO_POL, ISR, E_CTX},
      {"an existing pool with interrupts off", EXISTING, FALSE, TMO_POL,
       DI_TASK, E_CTX},
      {"an existing pool with dispatch disabled", EXISTING, FALSE, TMO_POL,
       DISPATCH_DISABLED, E_CTX},
      {"an existing pool with no current task", EXISTING, FALSE, TMO_POL,
       NO_TASK, E_CTX},
      {"a pool that was never created", MISSING, FALSE, TMO_POL, TASK, E_NOEXS},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TCB *const running = current;
  TEST_ASSERT_EQUAL(EXISTING, create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                          BLOCK_BYTES, s_pools[0]));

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
    void *blf = &s_unwritten;

    const host_context_t context =
        host_enter(rows[i].where == ISR, rows[i].where == DI_TASK);
    const ER result = tk_get_mpf(rows[i].mpfid, rows[i].null_blf ? NULL : &blf,
                                 rows[i].tmout);
    const BOOL in_isr = tkmc_in_isr();
    host_leave(context);

    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].where == ISR, in_isr, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blf, where);
    current = running;
    if (rows[i].where == DISPATCH_DISABLED) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ena_dsp(), where);
    }
  }
  host_check_kernel_state();
}

// The bit of the block that starts at blf, counted from the start of the
// buffer; 0 if blf is not the start of a block of a pool of BLOCK_COUNT blocks.
static UINT block_bit(const void *blf, const void *buffer) {
  const uintptr_t offset = (uintptr_t)blf - (uintptr_t)buffer;
  if (offset % BLOCK_BYTES != 0 || offset / BLOCK_BYTES >= BLOCK_COUNT) {
    return 0;
  }
  return 1u << (offset / BLOCK_BYTES);
}

// Takes every block of a pool of BLOCK_COUNT free blocks over buffer: each
// block of the buffer comes out once, and the pool counts the free ones down
// to none.
static void take_every_block(ID mpfid, const void *buffer, TMO tmout,
                             const char *where) {
  UINT taken = 0;
  for (SZ i = 0; i < BLOCK_COUNT; ++i) {
    void *blf = &s_unwritten;
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_get_mpf(mpfid, &blf, tmout), where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    const UINT bit = block_bit(blf, buffer);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, bit, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, taken & bit, where);
    taken |= bit;
    check_state(mpfid, &s_extended_info, 0, BLOCK_COUNT - 1 - i, where);
  }
  TEST_ASSERT_EQUAL_HEX_MESSAGE((1u << BLOCK_COUNT) - 1, taken, where);
}

// A pool hands out each of its blocks once, whole and inside the buffer, and
// does not make the task wait while one is free, whatever the time limit. The
// kernel neither clears nor writes a block it hands out.
static void test_tk_get_mpf_hands_out_every_block_once_without_waiting(void) {
  static const struct {
    const char *name;
    TMO tmout;
  } limits[] = {
      {"TMO_POL", TMO_POL},
      {"a finite time limit", HOST_WAIT_MS},
      {"TMO_FEVR", TMO_FEVR},
  };
  for (UINT l = 0; l < HOST_COUNT(limits); ++l) {
    const char *where = limits[l].name;
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    memset(s_pools[0], 0xa5, POOL_BYTES);
    unsigned char original[POOL_BYTES];
    memcpy(original, s_pools[0], POOL_BYTES);
    const ID mpfid = create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                 BLOCK_BYTES, s_pools[0]);

    take_every_block(mpfid, s_pools[0], limits[l].tmout, where);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(original, s_pools[0], POOL_BYTES, where);
    host_check_kernel_state();
  }
}

// A poll of a pool with no free block fails at once and changes nothing.
static void test_tk_get_mpf_polls_an_empty_pool_with_e_tmout(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID mpfid =
      create_pool(TA_USERBUF | TA_TFIFO, 1, BLOCK_BYTES, s_pools[0]);
  void *blf = &s_unwritten;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(mpfid, &blf, TMO_POL));
  TEST_ASSERT_EQUAL_PTR(s_pools[0], blf);

  host_snapshot_t before;
  host_take_snapshot(&before);
  blf = &s_unwritten;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_get_mpf(mpfid, &blf, TMO_POL));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a poll of an empty pool");
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, blf);
  check_state(mpfid, &s_extended_info, 0, 0, "the empty pool");
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// tk_get_mpf(), for a task that waits for a block.

// A pool of one block with that block out, so that the next get waits. The
// running task must be set.
static ID create_empty_pool(void *buffer, ATR mpfatr) {
  const ID mpfid = create_pool(TA_USERBUF | mpfatr, 1, BLOCK_BYTES, buffer);
  void *taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(mpfid, &taken, TMO_POL));
  return mpfid;
}

// A new task of a priority asks the pool for a block and waits; *p_blf is where
// the block would go. Returns the ID of the task, which stays the running one.
static ID start_waiting_for_a_block(ID mpfid, PRI priority, void **p_blf,
                                    TMO tmout) {
  const ID tskid = host_make_task(priority);
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_get_mpf(mpfid, p_blf, tmout));
  return tskid;
}

// A task that asks a pool with no free block for one waits: the pool names it
// as its first waiter, its state says what it waits for, and the pointer for
// the block is not written. A wait with a time limit ends with E_TMOUT when the
// limit has run out and not a tick before; a wait with TMO_FEVR does not end.
static void
test_tk_get_mpf_waits_on_an_empty_pool_until_its_time_limit_runs_out(void) {
  enum { FIRST = 1, SECOND = 2 };
  static const struct {
    const char *name;
    TMO tmout;
    ATR mpfatr;
    UINT tskstat; // as tk_ref_tsk() reports it
  } rows[] = {
      {"a time limit", HOST_WAIT_MS, TA_TFIFO, TTS_WAI},
      {"TMO_FEVR", TMO_FEVR, TA_TFIFO, TTS_WAI},
      {"TMO_FEVR on a TA_NODISWAI pool", TMO_FEVR, TA_NODISWAI,
       TTS_WAI | TTS_NODISWAI},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    TEST_ASSERT_EQUAL_MESSAGE(FIRST, create_empty_pool(s_pools[0], TA_TFIFO),
                              where);
    TEST_ASSERT_EQUAL_MESSAGE(
        SECOND, create_empty_pool(s_pools[1], rows[i].mpfatr), where);
    void *blf = &s_unwritten;
    const ID waiter = start_waiting_for_a_block(SECOND, HOST_HIGH_PRIORITY,
                                                &blf, rows[i].tmout);

    const T_RTSK task = host_refer(waiter);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(rows[i].tskstat, task.tskstat, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTW_MPF, task.tskwait, where);
    TEST_ASSERT_EQUAL_MESSAGE(SECOND, task.wid, where);
    check_state(FIRST, &s_extended_info, 0, 0, where);
    check_state(SECOND, &s_extended_info, waiter, 0, where);

    // The last tick before the time limit runs out; for TMO_FEVR, twice as long
    // as that limit.
    const UINT ticks = tkmc_ms_to_ticks(HOST_WAIT_MS);
    host_tick(rows[i].tmout == TMO_FEVR ? 2 * ticks : ticks - 1);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(rows[i].tskstat, host_refer(waiter).tskstat,
                                  where);
    check_state(SECOND, &s_extended_info, waiter, 0, where);

    if (rows[i].tmout != TMO_FEVR) {
      // A cause no wait ends with, so that a wait that ends without one fails.
      host_tcb(waiter)->wupcause = E_SYS;
      host_tick(1);
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
      TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, host_tcb(waiter)->wupcause, where);
      check_state(SECOND, &s_extended_info, 0, 0, where);
    }
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blf, where);
    host_check_kernel_state();
  }
}

// tk_rel_wai() ends the wait with E_RLWAI. The task leaves the pool, and the
// time limit goes with it: the limit that was left ends nothing afterwards.
static void
test_tk_get_mpf_wait_released_by_tk_rel_wai_leaves_pool_and_time_limit(void) {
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
    const ID mpfid = create_empty_pool(s_pools[0], TA_TFIFO);
    void *blf = &s_unwritten;
    const ID waiter = start_waiting_for_a_block(mpfid, HOST_HIGH_PRIORITY, &blf,
                                                rows[i].tmout);
    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    // A cause no wait ends with, so that a wait that ends without one fails.
    host_tcb(waiter)->wupcause = E_SYS;

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(waiter), where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_RLWAI, host_tcb(waiter)->wupcause, where);
    check_state(mpfid, &s_extended_info, 0, 0, where);

    host_tick(2 * tkmc_ms_to_ticks(HOST_WAIT_MS));
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_RLWAI, host_tcb(waiter)->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blf, where);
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
  ATR mpfatr;
  UINT order[QUEUED];
} s_queue_orders[] = {
    {"TA_TFIFO", TA_TFIFO, {0, 1, 2, 3}},
    {"TA_TPRI", TA_TPRI, {1, 3, 0, 2}},
};

// The pool names the first waiter; each waiter leaves in turn, and the next one
// is named.
static void test_tk_get_mpf_queues_waiters_by_arrival_or_by_priority(void) {
  for (UINT i = 0; i < HOST_COUNT(s_queue_orders); ++i) {
    const char *where = s_queue_orders[i].name;
    host_reset();
    host_set_current(host_make_task(HOST_LOW_PRIORITY + 2));
    const ID mpfid = create_empty_pool(s_pools[0], s_queue_orders[i].mpfatr);
    ID waiter[QUEUED];
    void *blf[QUEUED];
    for (UINT k = 0; k < QUEUED; ++k) {
      blf[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mpfid, s_queued_priorities[k],
                                            &blf[k], TMO_FEVR);
    }
    host_set_current(host_make_task(HOST_LOW_PRIORITY + 2));

    for (UINT k = 0; k < QUEUED; ++k) {
      const ID first = waiter[s_queue_orders[i].order[k]];
      check_state(mpfid, &s_extended_info, first, 0, where);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(first), where);
    }
    check_state(mpfid, &s_extended_info, 0, 0, where);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// tk_del_mpf(), for a pool that tasks wait for a block of.

// Deleting the pool ends the wait of every task that waits for a block of it,
// whatever its time limit, with E_DLT, and writes none of their block
// pointers. A task that waits for another pool is left alone, the time limit
// that was left ends nothing later, and the pool that takes the control block
// over has no waiter.
static void test_tk_del_mpf_ends_every_wait_with_e_dlt(void) {
  enum { VICTIM = 1, OTHER = 2, WAITERS = 3 };
  static const TMO limits[WAITERS] = {TMO_FEVR, HOST_WAIT_MS, TMO_FEVR};
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL(VICTIM, create_empty_pool(s_pools[0], TA_TFIFO));
  TEST_ASSERT_EQUAL(OTHER, create_empty_pool(s_pools[1], TA_TFIFO));
  // No control block is free but the one of VICTIM when it is deleted, so that
  // the next pool is made in it.
  for (UINT i = OTHER; i < CFN_MAX_MPFID; ++i) {
    create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[i]);
  }
  ID waiter[WAITERS];
  void *blf[WAITERS];
  for (UINT i = 0; i < WAITERS; ++i) {
    blf[i] = &s_unwritten;
    waiter[i] = start_waiting_for_a_block(VICTIM, HOST_HIGH_PRIORITY, &blf[i],
                                          limits[i]);
  }
  void *other_blf = &s_unwritten;
  const ID bystander = start_waiting_for_a_block(OTHER, HOST_HIGH_PRIORITY,
                                                 &other_blf, TMO_FEVR);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  for (UINT i = 0; i < WAITERS; ++i) {
    // A cause no wait ends with, so that a wait that ends without one fails.
    host_tcb(waiter[i])->wupcause = E_SYS;
  }

  TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(VICTIM));
  host_tick(2 * tkmc_ms_to_ticks(HOST_WAIT_MS));
  for (UINT i = 0; i < WAITERS; ++i) {
    char where[32];
    snprintf(where, sizeof(where), "waiter %u", i);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter[i]).tskstat,
                                  where);
    TEST_ASSERT_EQUAL_MESSAGE(E_DLT, host_tcb(waiter[i])->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, blf[i], where);
  }
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, host_refer(bystander).tskstat);
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, other_blf);
  check_state(OTHER, &s_extended_info, bystander, 0, "the other pool");

  const T_CMPF pk =
      packet(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  TEST_ASSERT_EQUAL(VICTIM, tk_cre_mpf(&pk));
  check_state(VICTIM, &s_extended_info, 0, BLOCK_COUNT,
              "the pool in its place");
  host_check_kernel_state();
}

// The deleting task is asked to switch when a task it released outranks it,
// and only then. The released tasks become ready in the order of the queue, so
// that the one that runs next is the first of those with the highest priority.
static void
test_tk_del_mpf_requests_a_switch_only_when_a_released_task_outranks_the_caller(
    void) {
  enum { WAITERS = 3, CALLER = -1 };
  static const struct {
    const char *name;
    ATR mpfatr;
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
    const ID mpfid = create_empty_pool(s_pools[0], rows[i].mpfatr);
    ID waiter[WAITERS];
    void *blf[WAITERS];
    for (UINT k = 0; k < WAITERS; ++k) {
      blf[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mpfid, rows[i].waiters[k], &blf[k],
                                            TMO_FEVR);
    }
    host_set_current(caller);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mpf(mpfid), where);
    const BOOL switches = rows[i].runs_next != CALLER;
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + (switches ? 1 : 0),
                                   host_write_count(HOST_MSIP), where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        host_tcb(switches ? waiter[rows[i].runs_next] : caller), next, where);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// tk_rel_mpf(), and the blocks it gives back to tk_get_mpf().

// The checks come in this order: the ID, the block (not NULL), the context,
// whether the pool exists, and then whether the address is the start of a block
// the pool has handed out. Each row also has every later failure present. A
// refused call changes nothing, in the kernel and in the buffers.
static void
test_tk_rel_mpf_checks_id_then_block_then_context_then_existence_then_address(
    void) {
  enum { EXISTING = 1, OTHER = 2, MISSING = 3 };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(EXISTING, create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                          BLOCK_BYTES, s_pools[0]));
  TEST_ASSERT_EQUAL(OTHER, create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT,
                                       BLOCK_BYTES, s_pools[1]));
  void *taken[2];
  void *other_taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(EXISTING, &taken[0], TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(EXISTING, &taken[1], TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(OTHER, &other_taken, TMO_POL));

  const struct {
    const char *name;
    ID mpfid;
    void *blf;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, NULL, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MPFID + 1, NULL, TRUE, E_ID},
      {"a NULL block", MISSING, NULL, TRUE, E_PAR},
      {"a missing pool in an ISR", MISSING, taken[0], TRUE, E_CTX},
      {"an existing pool in an ISR", EXISTING, taken[0], TRUE, E_CTX},
      {"a pool that was never created", MISSING, taken[0], FALSE, E_NOEXS},
      {"an address below the buffer", EXISTING,
       (void *)((uintptr_t)s_pools[0] - BLOCK_BYTES), FALSE, E_PAR},
      {"an address inside a block", EXISTING, (UB *)taken[1] + 1, FALSE, E_PAR},
      {"a block that was never handed out", EXISTING,
       s_pools[0] + 2 * BLOCK_BYTES, FALSE, E_PAR},
      {"a block of the pool above, just past the buffer", EXISTING, other_taken,
       FALSE, E_PAR},
      {"a block of the pool below", OTHER, taken[0], FALSE, E_PAR},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    unsigned char buffers[sizeof(s_pools)];
    memcpy(buffers, s_pools, sizeof(buffers));
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);

    const ER result = tk_rel_mpf(rows[i].mpfid, rows[i].blf);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(buffers, s_pools, sizeof(buffers), where);
    if (rows[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

// A block that is out holds what its task wrote until the task gives it back;
// the pool's own bookkeeping never lands in it.
static void fill_block(void *block, unsigned char fill) {
  memset(block, fill, BLOCK_BYTES);
}

static BOOL is_filled(const void *block, unsigned char fill) {
  const unsigned char *bytes = block;
  for (UINT i = 0; i < BLOCK_BYTES; ++i) {
    if (bytes[i] != fill) {
      return FALSE;
    }
  }
  return TRUE;
}

// A long run of gets and releases that a small generator picks (the same run
// every time), checked against a model that knows which blocks are out. A get
// succeeds exactly when the model has a free block, and hands out a block of
// the buffer that is not out; a release takes a block back, and the pool
// reports the free count of the model. Nothing but its task touches a block
// that is out.
static void test_tk_get_and_rel_mpf_track_which_blocks_are_out(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID mpfid =
      create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  void *out[BLOCK_COUNT];
  unsigned char fill[BLOCK_COUNT];
  UINT held = 0;
  UINT times_full = 0;
  UINT times_empty = 0;
  UINT seed = 1;

  for (UINT step = 0; step < 2000; ++step) {
    // The low bits of this generator repeat after a few hundred steps.
    const UINT pick = host_next_random(&seed) >> 8;
    if (held < BLOCK_COUNT && (held == 0 || (pick & 1) == 0)) {
      void *blf = &s_unwritten;
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_get_mpf(mpfid, &blf, TMO_POL),
                                "a get while a block is free");
      TEST_ASSERT_NOT_EQUAL_MESSAGE(0, block_bit(blf, s_pools[0]),
                                    "a block that is not one of the pool's");
      for (UINT k = 0; k < held; ++k) {
        TEST_ASSERT_TRUE_MESSAGE(out[k] != blf,
                                 "a block that is out was handed out again");
      }
      out[held] = blf;
      fill[held] = (unsigned char)(1 + step % 255);
      fill_block(blf, fill[held]);
      ++held;
      if (held == BLOCK_COUNT) {
        ++times_full;
        void *none = &s_unwritten;
        TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, tk_get_mpf(mpfid, &none, TMO_POL),
                                  "a get while every block is out");
        TEST_ASSERT_EQUAL_PTR(&s_unwritten, none);
      }
    } else {
      const UINT k = (pick >> 1) % held;
      TEST_ASSERT_TRUE_MESSAGE(is_filled(out[k], fill[k]),
                               "a block was written while it was out");
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpf(mpfid, out[k]),
                                "a release of a block that is out");
      out[k] = out[held - 1];
      fill[k] = fill[held - 1];
      --held;
      if (held == 0) {
        ++times_empty;
      }
    }
    for (UINT k = 0; k < held; ++k) {
      TEST_ASSERT_TRUE_MESSAGE(is_filled(out[k], fill[k]),
                               "a block that is out was written by a call");
    }
    check_state(mpfid, &s_extended_info, 0, BLOCK_COUNT - held, "after a call");
    host_check_kernel_state();
  }
  // The run must have gone through both extremes more than once.
  TEST_ASSERT_GREATER_THAN(10, times_full);
  TEST_ASSERT_GREATER_THAN(10, times_empty);

  while (held > 0) {
    TEST_ASSERT_EQUAL(E_OK, tk_rel_mpf(mpfid, out[--held]));
  }
  check_state(mpfid, &s_extended_info, 0, BLOCK_COUNT, "everything returned");
  take_every_block(mpfid, s_pools[0], TMO_POL, "every block, after the run");
  host_check_kernel_state();
}

// tk_rel_mpf() is not a wait call: a task with interrupts disabled may call it,
// and they stay disabled whether the call succeeds or is refused.
static void test_tk_rel_mpf_allows_task_di_and_keeps_interrupts_off(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID mpfid =
      create_pool(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES, s_pools[0]);
  void *blf;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(mpfid, &blf, TMO_POL));
  UINT intsts = 0;
  DI(intsts);

  TEST_ASSERT_EQUAL(E_NOEXS, tk_rel_mpf(mpfid + 1, blf));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_PAR, tk_rel_mpf(mpfid, (UB *)blf + 1));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpf(mpfid, blf));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  check_state(mpfid, &s_extended_info, 0, BLOCK_COUNT, "the block is back");
  host_check_kernel_state();
}

// A block that is released while tasks wait for one goes straight to the first
// waiter, in the order of the queue, into the pointer the waiter gave; the pool
// never counts it as free. Blocks released when nobody waits are free again.
// Two blocks, four waiters, six releases: the holder of the two blocks gives
// them back, and then each task that got one gives it back, in the order they
// were served.
static void test_tk_rel_mpf_gives_each_block_to_the_first_waiter(void) {
  enum { BLOCKS = 2, RELEASES = 6 };
  for (UINT i = 0; i < HOST_COUNT(s_queue_orders); ++i) {
    const UINT *order = s_queue_orders[i].order;
    host_reset();
    const ID holder = host_make_task(HOST_LOW_PRIORITY + 2);
    host_set_current(holder);
    const ID mpfid = create_pool(TA_USERBUF | s_queue_orders[i].mpfatr, BLOCKS,
                                 BLOCK_BYTES, s_pools[0]);
    void *block[BLOCKS];
    for (UINT b = 0; b < BLOCKS; ++b) {
      TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(mpfid, &block[b], TMO_POL));
    }
    ID waiter[QUEUED];
    void *got[QUEUED];
    for (UINT k = 0; k < QUEUED; ++k) {
      got[k] = &s_unwritten;
      waiter[k] = start_waiting_for_a_block(mpfid, s_queued_priorities[k],
                                            &got[k], TMO_FEVR);
    }

    for (UINT r = 0; r < RELEASES; ++r) {
      char where[48];
      snprintf(where, sizeof(where), "%s, release %u", s_queue_orders[i].name,
               r);
      host_set_current(r < BLOCKS ? holder : waiter[order[r - BLOCKS]]);

      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpf(mpfid, block[r % BLOCKS]),
                                where);
      if (r < QUEUED) {
        TEST_ASSERT_EQUAL_PTR_MESSAGE(block[r % BLOCKS], got[order[r]], where);
        TEST_ASSERT_EQUAL_HEX_MESSAGE(
            TTS_RDY, host_refer(waiter[order[r]]).tskstat, where);
      }
      for (UINT k = r + 1; k < QUEUED; ++k) {
        TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, got[order[k]], where);
      }
      check_state(mpfid, &s_extended_info,
                  r + 1 < QUEUED ? waiter[order[r + 1]] : 0,
                  r < QUEUED ? 0 : r - QUEUED + 1, where);
      host_check_kernel_state();
    }
  }
}

// The wait of the first waiter ends with E_OK, and its time limit goes with it.
// A task switch is requested when that waiter outranks the caller, and not
// otherwise.
static void
test_tk_rel_mpf_wakes_first_waiter_with_e_ok_and_requests_switch_only_if_it_outranks_caller(
    void) {
  static const struct {
    const char *name;
    PRI waiter;
    BOOL switches;
  } rows[] = {
      {"a waiter that outranks the caller", HOST_HIGH_PRIORITY, TRUE},
      {"a waiter below the caller", HOST_LOW_PRIORITY + 1, FALSE},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID caller = host_make_task(HOST_LOW_PRIORITY);
    host_set_current(caller);
    const ID mpfid = create_empty_pool(s_pools[0], TA_TFIFO);
    void *got = &s_unwritten;
    const ID waiter =
        start_waiting_for_a_block(mpfid, rows[i].waiter, &got, HOST_WAIT_MS);
    host_set_current(caller);
    // A cause no wait ends with, so that a wait that ends without one fails.
    host_tcb(waiter)->wupcause = E_SYS;
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_mpf(mpfid, s_pools[0]), where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(s_pools[0], got, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(waiter).tskstat, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(waiter)->wupcause, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests + (rows[i].switches ? 1 : 0),
                                   host_write_count(HOST_MSIP), where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(rows[i].switches ? waiter : caller),
                                  next, where);

    // The time limit that was left ends nothing later.
    host_tick(2 * tkmc_ms_to_ticks(HOST_WAIT_MS));
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(waiter)->wupcause, where);
    check_state(mpfid, &s_extended_info, 0, 0, where);
    host_check_kernel_state();
  }
}

// A task that waits for a block and is also suspended is still the first
// waiter: the block goes to it, and it stays suspended until it is resumed. The
// waiter behind it keeps waiting.
static void
test_tk_rel_mpf_gives_block_to_suspended_first_waiter_and_keeps_it_suspended(
    void) {
  const ID caller = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(caller);
  const ID mpfid = create_empty_pool(s_pools[0], TA_TFIFO);
  void *got_first = &s_unwritten;
  void *got_second = &s_unwritten;
  const ID first = start_waiting_for_a_block(mpfid, HOST_HIGH_PRIORITY,
                                             &got_first, TMO_FEVR);
  const ID second = start_waiting_for_a_block(mpfid, HOST_HIGH_PRIORITY,
                                              &got_second, TMO_FEVR);
  host_set_current(caller);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(first));
  TEST_ASSERT_EQUAL_HEX(TTS_WAS, host_refer(first).tskstat);
  // A cause no wait ends with, so that a wait that ends without one fails.
  host_tcb(first)->wupcause = E_SYS;
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpf(mpfid, s_pools[0]));
  TEST_ASSERT_EQUAL_PTR(s_pools[0], got_first);
  TEST_ASSERT_EQUAL_PTR(&s_unwritten, got_second);
  TEST_ASSERT_EQUAL_HEX(TTS_SUS, host_refer(first).tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(first)->wupcause);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, host_refer(second).tskstat);
  // Neither waiter is ready, though both outrank the caller.
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  TEST_ASSERT_EQUAL_PTR(host_tcb(caller), next);
  check_state(mpfid, &s_extended_info, second, 0, "the pool");
  host_check_kernel_state();
}

// A release that is refused serves nobody: the waiter keeps waiting, with its
// pointer unwritten, and nothing else changes.
static void test_tk_rel_mpf_refusal_leaves_the_waiter_waiting(void) {
  const ID caller = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(caller);
  const ID mpfid = create_empty_pool(s_pools[0], TA_TFIFO);
  void *got = &s_unwritten;
  const ID waiter =
      start_waiting_for_a_block(mpfid, HOST_HIGH_PRIORITY, &got, TMO_FEVR);
  host_set_current(caller);

  const struct {
    const char *name;
    void *blf;
  } rows[] = {
      {"an address inside the block", s_pools[0] + 1},
      {"an address below the buffer",
       (void *)((uintptr_t)s_pools[0] - BLOCK_BYTES)},
      {"an address of another buffer", s_pools[1]},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_rel_mpf(mpfid, rows[i].blf), where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, got, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, host_refer(waiter).tskstat, where);
  }
  check_state(mpfid, &s_extended_info, waiter, 0, "the pool");
  host_check_kernel_state();
}

// A pool created in the control block of a deleted one has every block free,
// whatever the old pool had handed out and taken back, and the blocks that
// were still out of the old pool cannot be given back to it.
static void
test_tk_cre_mpf_after_tk_del_mpf_starts_with_every_block_free(void) {
  enum { VICTIM = 3, OUT = 3 };
  exhaust_pools();
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  void *out[OUT];
  for (UINT i = 0; i < OUT; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(VICTIM, &out[i], TMO_POL));
  }
  TEST_ASSERT_EQUAL(E_OK, tk_rel_mpf(VICTIM, out[1]));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(VICTIM));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_rel_mpf(VICTIM, out[0]));

  const T_CMPF pk = packet(TA_USERBUF | TA_TFIFO, BLOCK_COUNT, BLOCK_BYTES,
                           s_pools[VICTIM - 1]);
  TEST_ASSERT_EQUAL(VICTIM, tk_cre_mpf(&pk));
  check_state(VICTIM, &s_extended_info, 0, BLOCK_COUNT, "the new pool");
  take_every_block(VICTIM, s_pools[VICTIM - 1], TMO_POL, "the new pool");
  host_check_kernel_state();
}

void run_fixed_memory_pool_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mpf_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_mpf_accepts_attributes_and_leaves_buffer_alone);
  RUN_TEST(test_tk_cre_mpf_accepts_sizes_and_addresses_at_the_limits);
  RUN_TEST(test_tk_cre_mpf_rejects_bad_sizes_and_addresses);
  RUN_TEST(test_tk_cre_and_del_mpf_allow_task_di_and_restore_disabled_state);
  RUN_TEST(test_tk_cre_mpf_returns_ids_in_order_and_refuses_when_full);
  RUN_TEST(test_tk_ref_mpf_checks_id_then_packet_then_context_then_existence);
  RUN_TEST(
      test_tk_ref_mpf_reports_extended_information_and_free_blocks_of_each_pool);
  RUN_TEST(test_tk_ref_mpf_allows_no_current_task_and_task_di);
  RUN_TEST(test_tk_del_mpf_checks_id_then_context_then_existence);
  RUN_TEST(test_tk_del_mpf_removes_the_pool_and_frees_its_control_block);
  RUN_TEST(test_tk_del_mpf_returns_every_control_block_once);
  RUN_TEST(
      test_tk_get_mpf_checks_id_then_parameters_then_context_then_existence);
  RUN_TEST(test_tk_get_mpf_hands_out_every_block_once_without_waiting);
  RUN_TEST(test_tk_get_mpf_polls_an_empty_pool_with_e_tmout);
  RUN_TEST(
      test_tk_get_mpf_waits_on_an_empty_pool_until_its_time_limit_runs_out);
  RUN_TEST(
      test_tk_get_mpf_wait_released_by_tk_rel_wai_leaves_pool_and_time_limit);
  RUN_TEST(test_tk_get_mpf_queues_waiters_by_arrival_or_by_priority);
  RUN_TEST(test_tk_del_mpf_ends_every_wait_with_e_dlt);
  RUN_TEST(
      test_tk_del_mpf_requests_a_switch_only_when_a_released_task_outranks_the_caller);
  RUN_TEST(
      test_tk_rel_mpf_checks_id_then_block_then_context_then_existence_then_address);
  RUN_TEST(test_tk_get_and_rel_mpf_track_which_blocks_are_out);
  RUN_TEST(test_tk_rel_mpf_allows_task_di_and_keeps_interrupts_off);
  RUN_TEST(test_tk_rel_mpf_gives_each_block_to_the_first_waiter);
  RUN_TEST(
      test_tk_rel_mpf_wakes_first_waiter_with_e_ok_and_requests_switch_only_if_it_outranks_caller);
  RUN_TEST(
      test_tk_rel_mpf_gives_block_to_suspended_first_waiter_and_keeps_it_suspended);
  RUN_TEST(test_tk_rel_mpf_refusal_leaves_the_waiter_waiting);
  RUN_TEST(test_tk_cre_mpf_after_tk_del_mpf_starts_with_every_block_free);
}
