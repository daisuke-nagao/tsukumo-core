/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Message-buffer creation and deletion: argument precedence, the free-list
// lifecycle, and the contexts in which the object calls are permitted.

#include <string.h>

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { BUFFER_BYTES = 512, TEST_MBF_ID = 4 };

static unsigned char s_buffers[CFN_MAX_MBFID][BUFFER_BYTES];
_Alignas(4) static unsigned char s_unaligned_buffer[BUFFER_BYTES + 1];
static int s_extended_info;

static T_CMBF packet(ATR mbfatr, SZ bufsz, INT maxmsz, void *bufptr) {
  return (T_CMBF){.exinf = &s_extended_info,
                  .mbfatr = mbfatr,
                  .bufsz = bufsz,
                  .maxmsz = maxmsz,
                  .bufptr = bufptr};
}

static ID create_message_buffer(ATR mbfatr, SZ bufsz, INT maxmsz,
                                void *bufptr) {
  T_CMBF pk = packet(mbfatr, bufsz, maxmsz, bufptr);
  ID mbfid = tk_cre_mbf(&pk);
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  return mbfid;
}

static void exhaust_message_buffers(void) {
  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    ID mbfid =
        create_message_buffer(TA_USERBUF | TA_TFIFO, 64, 16, s_buffers[i]);
    TEST_ASSERT_EQUAL(i + 1, mbfid);
  }
}

static void check_created_fields(ID mbfid, const T_CMBF *pk) {
  const MBFCB *mbfcb = &tkmc_mbfcbs[mbfid - 1];
  TEST_ASSERT_EQUAL(mbfid, mbfcb->mbfid);
  TEST_ASSERT_EQUAL_PTR(pk->exinf, mbfcb->exinf);
  TEST_ASSERT_EQUAL_HEX(pk->mbfatr, mbfcb->mbfatr);
  TEST_ASSERT_EQUAL(pk->bufsz, mbfcb->bufsz);
  TEST_ASSERT_EQUAL(pk->maxmsz, mbfcb->maxmsz);
  TEST_ASSERT_EQUAL_PTR(pk->bufsz == 0 ? NULL : pk->bufptr, mbfcb->bufptr);
  TEST_ASSERT_FALSE(host_in_queue(&tkmc_free_mbfcb, &mbfcb->free_link));
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR mbfatr;
  SZ bufsz;
  INT maxmsz;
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
    {"bad fields", FALSE, TA_USERBUF | TA_TPRI, 1, 8, NULL, TRUE, E_PAR},
    {"ISR", FALSE, TA_USERBUF | TA_TFIFO, 64, 16, s_buffers[0], TRUE, E_CTX},
    {"full table", FALSE, TA_USERBUF | TA_TFIFO, 64, 16, s_buffers[0], FALSE,
     E_LIMIT},
};

static void test_tk_cre_mbf_checks_arguments_before_isr_and_limit(void) {
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const char *where = s_precedence[i].name;
    host_reset();
    exhaust_message_buffers();

    host_context_t context = {0};
    if (s_precedence[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CMBF pk = packet(s_precedence[i].mbfatr, s_precedence[i].bufsz,
                       s_precedence[i].maxmsz, s_precedence[i].bufptr);
    host_snapshot_t before;
    host_take_snapshot(&before);
    const BOOL interrupts = host_interrupts_enabled();

    ID result = tk_cre_mbf(s_precedence[i].packet_is_null ? NULL : &pk);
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

typedef struct {
  const char *name;
  ATR mbfatr;
  SZ bufsz;
  INT maxmsz;
  void *bufptr;
} create_accept_t;

static const create_accept_t s_accepted[] = {
    {"TA_TFIFO", TA_USERBUF | TA_TFIFO, 64, 16, s_buffers[0]},
    {"TA_TPRI with an unaligned buffer", TA_USERBUF | TA_TPRI, 64, 16,
     s_unaligned_buffer + 1},
    {"zero buffer and NULL pointer", TA_USERBUF | TA_TFIFO, 0, 1, NULL},
    {"zero buffer with an ignored pointer", TA_USERBUF | TA_TFIFO, 0, 1,
     s_buffers[2]},
    {"maximum message size exceeds buffer size", TA_USERBUF | TA_TPRI, 4, 8,
     s_buffers[3]},
};

static void test_tk_cre_mbf_accepts_attributes_and_size_boundaries(void) {
  for (UINT i = 0; i < HOST_COUNT(s_accepted); ++i) {
    const char *where = s_accepted[i].name;
    host_reset();
    T_CMBF pk = packet(s_accepted[i].mbfatr, s_accepted[i].bufsz,
                       s_accepted[i].maxmsz, s_accepted[i].bufptr);
    unsigned char original[BUFFER_BYTES];
    if (pk.bufptr != NULL) {
      memset(pk.bufptr, 0xa5, sizeof(original));
      memcpy(original, pk.bufptr, sizeof(original));
    }

    ID mbfid = tk_cre_mbf(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mbfid, where);
    check_created_fields(mbfid, &pk);
    if (pk.bufptr != NULL) {
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(original, pk.bufptr, sizeof(original),
                                       where);
    }
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mbf(mbfid), where);
    if (pk.bufptr != NULL) {
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(original, pk.bufptr, sizeof(original),
                                       where);
    }
    TEST_ASSERT_TRUE_MESSAGE(
        host_in_queue(&tkmc_free_mbfcb, &tkmc_mbfcbs[mbfid - 1].free_link),
        where);
    host_check_kernel_state();
  }
}

static void
test_tk_cre_mbf_rejects_negative_sizes_and_nonzero_null_buffer(void) {
  static const struct {
    const char *name;
    SZ bufsz;
    INT maxmsz;
    void *bufptr;
  } refused[] = {
      {"negative buffer size", -1, 1, s_buffers[0]},
      {"negative maximum message size", 64, -1, s_buffers[0]},
      {"zero maximum message size", 64, 0, s_buffers[0]},
      {"nonzero size with NULL pointer", 1, 1, NULL},
  };

  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    const char *where = refused[i].name;
    host_reset();
    T_CMBF pk = packet(TA_USERBUF | TA_TFIFO, refused[i].bufsz,
                       refused[i].maxmsz, refused[i].bufptr);
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL_MESSAGE(E_PAR, tk_cre_mbf(&pk), where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    host_check_kernel_state();
  }
}

static void
test_tk_cre_and_del_mbf_allow_task_di_and_restore_disabled_state(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  T_CMBF pk = packet(TA_USERBUF | TA_TPRI, 64, 16, s_buffers[0]);
  UINT intsts = 0;
  DI(intsts);

  ID mbfid = tk_cre_mbf(&pk);
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  check_created_fields(mbfid, &pk);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_TRUE(
      host_in_queue(&tkmc_free_mbfcb, &tkmc_mbfcbs[mbfid - 1].free_link));

  EI(intsts);
  host_check_kernel_state();
}

static void test_tk_cre_mbf_reuses_deleted_slot_and_refuses_when_full(void) {
  exhaust_message_buffers();
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mbfcb));

  T_CMBF full = packet(TA_USERBUF | TA_TFIFO, 64, 16, s_buffers[0]);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mbf(&full));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before,
                        "a refused create at the message-buffer limit");

  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(TEST_MBF_ID));
  TEST_ASSERT_TRUE(
      host_in_queue(&tkmc_free_mbfcb, &tkmc_mbfcbs[TEST_MBF_ID - 1].free_link));
  T_CMBF replacement =
      packet(TA_USERBUF | TA_TPRI, 128, 256, s_buffers[CFN_MAX_MBFID - 1]);
  ID reused = tk_cre_mbf(&replacement);
  TEST_ASSERT_EQUAL(TEST_MBF_ID, reused);
  check_created_fields(reused, &replacement);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mbfcb));

  for (ID mbfid = 1; mbfid <= CFN_MAX_MBFID; ++mbfid) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  }
  host_check_kernel_state();
}

static void test_tk_del_mbf_checks_id_then_context_then_existence(void) {
  host_context_t context = host_enter(TRUE, FALSE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_ID, tk_del_mbf(0));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "an invalid ID in an ISR");

  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_mbf(1));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a missing ID in an ISR");
  TEST_ASSERT_TRUE(tkmc_in_isr());
  host_leave(context);

  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mbf(1));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a missing message buffer");

  ID mbfid = create_message_buffer(TA_USERBUF | TA_TFIFO, 64, 16, s_buffers[0]);
  context = host_enter(TRUE, FALSE);
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_mbf(mbfid));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "an existing ID in an ISR");
  host_leave(context);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  host_check_kernel_state();
}

void run_message_buffer_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mbf_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_mbf_accepts_attributes_and_size_boundaries);
  RUN_TEST(test_tk_cre_mbf_rejects_negative_sizes_and_nonzero_null_buffer);
  RUN_TEST(test_tk_cre_and_del_mbf_allow_task_di_and_restore_disabled_state);
  RUN_TEST(test_tk_cre_mbf_reuses_deleted_slot_and_refuses_when_full);
  RUN_TEST(test_tk_del_mbf_checks_id_then_context_then_existence);
}
