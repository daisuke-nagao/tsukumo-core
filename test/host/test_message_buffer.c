/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Message buffers: creation and deletion (argument precedence, the free-list
// lifecycle, the contexts in which the object calls are permitted), and the
// sends and receives that need no wait (the ring buffer, its fit rule, FIFO
// order), receive waits and the sends that end them, and send waits and the
// receives that end them.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "timer.h"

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

// ---------------------------------------------------------------------------
// Sends and receives that need no wait.

// The ring under test sits between two guards, so a copy that runs past either
// end of bufptr shows. RING_FILL marks ring bytes no message has written yet.
enum {
  RING_BYTES = 32,
  RING_MAXMSZ = 8,
  GUARD_BYTES = 8,
  GUARD = 0x5a,
  RING_FILL = 0xe7,
  OUT_SENTINEL = 0xc3,
  HEADER_BYTES = 4,
};

static unsigned char s_guarded[GUARD_BYTES + BUFFER_BYTES + GUARD_BYTES];
static unsigned char *const s_ring = s_guarded + GUARD_BYTES;
static unsigned char s_message[BUFFER_BYTES];
static unsigned char s_received[BUFFER_BYTES + GUARD_BYTES];

// Makes a task the running one, so that the wait calls pass the context check.
static void run_a_task(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static ID create_ring(ATR mbfatr, SZ bufsz, INT maxmsz) {
  memset(s_guarded, GUARD, sizeof(s_guarded));
  memset(s_ring, RING_FILL, (size_t)bufsz);
  return create_message_buffer(TA_USERBUF | mbfatr, bufsz, maxmsz, s_ring);
}

static void check_guards(SZ bufsz, const char *where) {
  for (size_t i = 0; i < sizeof(s_guarded); ++i) {
    if (i >= GUARD_BYTES && i < GUARD_BYTES + (size_t)bufsz) {
      continue;
    }
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(GUARD, s_guarded[i], where);
  }
}

// The bytes of a message: seed tells messages apart, so a receive that returns
// the wrong one, or a mix of two, fails the comparison.
static unsigned char body_byte(UINT seed, INT i) {
  return (unsigned char)(seed * 37U + (UINT)i * 11U + 1U);
}

static ER send_message(ID mbfid, UINT seed, INT msgsz, TMO tmout) {
  for (INT i = 0; i < msgsz; ++i) {
    s_message[i] = body_byte(seed, i);
  }
  return tk_snd_mbf(mbfid, s_message, msgsz, tmout);
}

static void send_ok(ID mbfid, UINT seed, INT msgsz, const char *where) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, send_message(mbfid, seed, msgsz, TMO_POL),
                                where);
  TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
}

// Receives with tmout and checks the size, the bytes, and that nothing past the
// size was written.
static void receive_expect(ID mbfid, UINT seed, INT msgsz, TMO tmout,
                           const char *where) {
  memset(s_received, OUT_SENTINEL, sizeof(s_received));
  TEST_ASSERT_EQUAL_INT_MESSAGE(msgsz, tk_rcv_mbf(mbfid, s_received, tmout),
                                where);
  TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
  for (INT i = 0; i < msgsz; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(body_byte(seed, i), s_received[i], where);
  }
  for (size_t i = (size_t)msgsz; i < sizeof(s_received); ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(OUT_SENTINEL, s_received[i], where);
  }
}

static void receive_ok(ID mbfid, UINT seed, INT msgsz, const char *where) {
  receive_expect(mbfid, seed, msgsz, TMO_POL, where);
}

// Checks that a refused call changed nothing: the kernel, the ring, its guards,
// and the receiver's buffer.
typedef struct {
  host_snapshot_t kernel;
  unsigned char guarded[sizeof(s_guarded)];
} ring_snapshot_t;

static void take_ring_snapshot(ring_snapshot_t *s) {
  host_take_snapshot(&s->kernel);
  memcpy(s->guarded, s_guarded, sizeof(s_guarded));
  memset(s_received, OUT_SENTINEL, sizeof(s_received));
}

static void assert_ring_unchanged(const ring_snapshot_t *s, const char *where) {
  TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
  host_assert_unchanged(&s->kernel, where);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->guarded, s_guarded, sizeof(s_guarded),
                                   where);
  for (size_t i = 0; i < sizeof(s_received); ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(OUT_SENTINEL, s_received[i], where);
  }
}

// Sends and receives so that the next message is written at start, with one
// message (whose seed and size are returned) still in the ring. The ring is
// never empty on the way, so an implementation that moves its positions back
// to 0 whenever the ring empties is driven to the same start position.
// Returns after checking each message it took out.
static void place_next_write_at(ID mbfid, INT start, UINT *keeper_seed,
                                INT *keeper_size) {
  enum { STEP_MIN = HEADER_BYTES + 1, STEP_MAX = HEADER_BYTES + RING_MAXMSZ };
  UINT seed = 1000;
  INT size = 1;
  send_ok(mbfid, seed, size, "the first keeper");

  INT distance = ((start - STEP_MIN) % RING_BYTES + RING_BYTES) % RING_BYTES;
  if (distance != 0 && distance < STEP_MIN) {
    distance += RING_BYTES;
  }
  const INT steps = (distance + STEP_MAX - 1) / STEP_MAX;
  for (INT k = 0; k < steps; ++k) {
    const INT step = distance / steps + (k < distance % steps ? 1 : 0);
    send_ok(mbfid, seed + 1, step - HEADER_BYTES, "a keeper");
    receive_ok(mbfid, seed, size, "the keeper before");
    seed += 1;
    size = step - HEADER_BYTES;
  }
  *keeper_seed = seed;
  *keeper_size = size;
}

// Every start position in the ring, for sizes that put the end of the 4-byte
// length at every offset from the end of the ring (the length split 1|3, 2|2
// and 3|1, the body split, no split). The send must write exactly the length,
// least significant byte first, and the body, at start and onwards modulo the
// size, and nothing else; the receive must return both messages whole.
static void test_tk_snd_and_rcv_mbf_wrap_length_and_body_at_every_start(void) {
  static const INT sizes[] = {1, 3, 4, 5, RING_MAXMSZ};
  for (INT start = 0; start < RING_BYTES; ++start) {
    for (UINT k = 0; k < HOST_COUNT(sizes); ++k) {
      const INT msgsz = sizes[k];
      char where[64];
      snprintf(where, sizeof(where), "start %d, size %d", (int)start,
               (int)msgsz);
      host_reset();
      run_a_task();
      ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
      UINT keeper_seed = 0;
      INT keeper_size = 0;
      place_next_write_at(mbfid, start, &keeper_seed, &keeper_size);

      unsigned char expected[RING_BYTES];
      memcpy(expected, s_ring, sizeof(expected));
      for (INT i = 0; i < HEADER_BYTES; ++i) {
        expected[(start + i) % RING_BYTES] =
            (unsigned char)((UINT)msgsz >> (8 * i));
      }
      for (INT i = 0; i < msgsz; ++i) {
        expected[(start + HEADER_BYTES + i) % RING_BYTES] = body_byte(7, i);
      }
      send_ok(mbfid, 7, msgsz, where);
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(expected, s_ring, sizeof(expected),
                                       where);
      check_guards(RING_BYTES, where);

      receive_ok(mbfid, keeper_seed, keeper_size, where);
      receive_ok(mbfid, 7, msgsz, where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
      check_guards(RING_BYTES, where);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mbf(mbfid), where);
    }
  }
  host_check_kernel_state();
}

// A message whose size has a different nonzero value in each of its 4 bytes:
// its length must be written least significant byte first, all 4 bytes of it,
// and read back whole. The length is placed across the end of the ring (2|2),
// behind a message left in it.
enum {
  WIDE_MSGSZ = 0x01020305,
  WIDE_BYTES = HEADER_BYTES + WIDE_MSGSZ + HEADER_BYTES + 1,
};
static unsigned char s_wide_ring[WIDE_BYTES];
static unsigned char s_wide_message[WIDE_MSGSZ];
static unsigned char s_wide_received[WIDE_MSGSZ + GUARD_BYTES];

static void test_tk_snd_and_rcv_mbf_carry_all_four_bytes_of_the_length(void) {
  enum { FIRST = WIDE_MSGSZ - 2, KEEPER = 1 };
  run_a_task();
  ID mbfid = create_message_buffer(TA_USERBUF | TA_TFIFO, WIDE_BYTES,
                                   WIDE_MSGSZ, s_wide_ring);
  // The first message ends where the keeper starts, and the keeper ends 2
  // bytes before the end of the ring. Receiving the first leaves exactly
  // room for the wide message, which starts there.
  memset(s_wide_message, 0x11, FIRST);
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_wide_message, FIRST, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, send_message(mbfid, 5, KEEPER, TMO_POL));
  TEST_ASSERT_EQUAL_INT(FIRST, tk_rcv_mbf(mbfid, s_wide_received, TMO_POL));

  for (INT i = 0; i < WIDE_MSGSZ; ++i) {
    s_wide_message[i] = body_byte(9, i);
  }
  TEST_ASSERT_EQUAL(E_OK,
                    tk_snd_mbf(mbfid, s_wide_message, WIDE_MSGSZ, TMO_POL));
  static const unsigned char length[HEADER_BYTES] = {0x05, 0x03, 0x02, 0x01};
  TEST_ASSERT_EQUAL_HEX8(length[0], s_wide_ring[WIDE_BYTES - 2]);
  TEST_ASSERT_EQUAL_HEX8(length[1], s_wide_ring[WIDE_BYTES - 1]);
  TEST_ASSERT_EQUAL_HEX8(length[2], s_wide_ring[0]);
  TEST_ASSERT_EQUAL_HEX8(length[3], s_wide_ring[1]);

  receive_ok(mbfid, 5, KEEPER, "the keeper");
  memset(s_wide_received, OUT_SENTINEL, sizeof(s_wide_received));
  TEST_ASSERT_EQUAL_INT(WIDE_MSGSZ,
                        tk_rcv_mbf(mbfid, s_wide_received, TMO_POL));
  TEST_ASSERT_EQUAL_MEMORY(s_wide_message, s_wide_received, WIDE_MSGSZ);
  for (size_t i = WIDE_MSGSZ; i < sizeof(s_wide_received); ++i) {
    TEST_ASSERT_EQUAL_HEX8(OUT_SENTINEL, s_wide_received[i]);
  }
  TEST_ASSERT_EQUAL_INT(E_TMOUT, tk_rcv_mbf(mbfid, s_wide_received, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  host_check_kernel_state();
}

// A message fits when the free space holds its 4-byte length and its body. A
// ring filled exactly to the last byte is full, not empty: it refuses even the
// smallest message, and gives back what it holds in order.
static void
test_tk_snd_mbf_fits_exactly_when_free_space_is_length_and_body(void) {
  enum { FIT_BYTES = 16, FIT_MAXMSZ = 12 };
  static const struct {
    const char *name;
    INT before; // Size of a message sent first; 0 for none.
    INT msgsz;
    ER expected;
  } rows[] = {
      {"an empty ring exactly fits", 0, FIT_MAXMSZ, E_OK},
      {"free space is the length and the body", 3, 5, E_OK},
      {"free space is one byte short", 3, 6, E_TMOUT},
      {"free space is the length alone", 8, 1, E_TMOUT},
      {"free space is below the length", 9, 1, E_TMOUT},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    run_a_task();
    ID mbfid = create_ring(TA_TFIFO, FIT_BYTES, FIT_MAXMSZ);
    if (rows[i].before != 0) {
      send_ok(mbfid, 1, rows[i].before, where);
    }
    ring_snapshot_t before;
    take_ring_snapshot(&before);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        rows[i].expected, send_message(mbfid, 2, rows[i].msgsz, TMO_POL),
        where);
    if (rows[i].expected != E_OK) {
      assert_ring_unchanged(&before, where);
    } else {
      take_ring_snapshot(&before);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_TMOUT, send_message(mbfid, 3, 1, TMO_POL),
                                    where);
      assert_ring_unchanged(&before, where);
    }
    if (rows[i].before != 0) {
      receive_ok(mbfid, 1, rows[i].before, where);
    }
    if (rows[i].expected == E_OK) {
      receive_ok(mbfid, 2, rows[i].msgsz, where);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
    check_guards(FIT_BYTES, where);
  }
  host_check_kernel_state();
}

// Random sends and receives against a model of the ring: each send fits when
// the model's free space holds its length and body, each receive returns the
// oldest message the model holds. Sizes differ and the positions travel round
// the ring many times, so FIFO order holds across the wrap.
static void test_tk_snd_and_rcv_mbf_keep_fifo_order_across_wraps(void) {
  enum { MODEL_BYTES = 29, MODEL_MAXMSZ = 11, OPERATIONS = 2000, QUEUE = 8 };
  run_a_task();
  ID mbfid = create_ring(TA_TFIFO, MODEL_BYTES, MODEL_MAXMSZ);
  UINT seeds[QUEUE];
  INT sizes[QUEUE];
  UINT head = 0;
  UINT count = 0;
  INT free_bytes = MODEL_BYTES;
  UINT random = 12345;
  UINT next_seed = 1;
  UINT sent = 0;
  UINT wrapped = 0;
  INT written = 0;

  for (UINT op = 0; op < OPERATIONS; ++op) {
    char where[64];
    snprintf(where, sizeof(where), "operation %u", (unsigned)op);
    if (host_next_random(&random) % 2 == 0) {
      const INT msgsz = (INT)(host_next_random(&random) % MODEL_MAXMSZ) + 1;
      const BOOL fits = free_bytes >= HEADER_BYTES + msgsz;
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          fits ? E_OK : E_TMOUT, send_message(mbfid, next_seed, msgsz, TMO_POL),
          where);
      if (fits) {
        TEST_ASSERT_LESS_THAN_UINT_MESSAGE(QUEUE, count, where);
        seeds[(head + count) % QUEUE] = next_seed;
        sizes[(head + count) % QUEUE] = msgsz;
        ++count;
        ++next_seed;
        ++sent;
        free_bytes -= HEADER_BYTES + msgsz;
        written += HEADER_BYTES + msgsz;
        if (written >= MODEL_BYTES) {
          written -= MODEL_BYTES;
          ++wrapped;
        }
      }
    } else if (count == 0) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
    } else {
      receive_ok(mbfid, seeds[head], sizes[head], where);
      free_bytes += HEADER_BYTES + sizes[head];
      head = (head + 1) % QUEUE;
      --count;
    }
  }
  check_guards(MODEL_BYTES, "after the random operations");
  // The sequence must have done what it is here for.
  TEST_ASSERT_GREATER_THAN_UINT(OPERATIONS / 4, sent);
  TEST_ASSERT_GREATER_THAN_UINT(20, wrapped);
  host_check_kernel_state();
}

// A call that cannot finish at once polls with E_TMOUT and changes nothing.
// With any other time limit it waits, as TTW_SMBF or TTW_RMBF, on the timer
// queue only with a limit, and writes nothing yet: not the ring, not the
// receiver's buffer. That covers a ring of size 0, a full ring, an empty one,
// and messages whose length and body cannot fit any ring, at sizes where
// adding the 4-byte length overflows INT.
static void
test_tk_snd_and_rcv_mbf_that_cannot_finish_at_once_poll_or_wait(void) {
  enum { SMALL_BYTES = 8 };
  typedef enum { SEND, RECEIVE } call_t;
  static const struct {
    const char *name;
    SZ bufsz;
    INT maxmsz;
    INT before; // Size of a message sent first; 0 for none.
    call_t call;
    INT msgsz;
  } rows[] = {
      {"send to a ring of size 0", 0, 4, 0, SEND, 1},
      {"receive from a ring of size 0", 0, 4, 0, RECEIVE, 0},
      {"send to a full ring", SMALL_BYTES, 4, 4, SEND, 1},
      {"receive from an empty ring", SMALL_BYTES, 4, 0, RECEIVE, 0},
      {"INT_MAX bytes to a ring of size 0", 0, INT_MAX, 0, SEND, INT_MAX},
      {"INT_MAX - 3 bytes to a ring of size 0", 0, INT_MAX, 0, SEND,
       INT_MAX - 3},
      {"INT_MAX bytes to an empty ring", SMALL_BYTES, INT_MAX, 0, SEND,
       INT_MAX},
      {"INT_MAX - 3 bytes to an empty ring", SMALL_BYTES, INT_MAX, 0, SEND,
       INT_MAX - 3},
  };
  static const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    for (UINT k = 0; k < HOST_COUNT(limits); ++k) {
      char where[96];
      snprintf(where, sizeof(where), "%s, limit %d", rows[i].name,
               (int)limits[k]);
      host_reset();
      host_make_task(HOST_LOW_PRIORITY); // Runs while the caller waits.
      const ID caller = host_make_task(HOST_HIGH_PRIORITY);
      host_set_current(caller);
      ID mbfid = create_ring(TA_TFIFO, rows[i].bufsz, rows[i].maxmsz);
      if (rows[i].before != 0) {
        send_ok(mbfid, 1, rows[i].before, where);
      }
      ring_snapshot_t before;
      take_ring_snapshot(&before);
      // A send of INT_MAX bytes reads past s_message if it copies at all;
      // ASan reports it.
      if (limits[k] == TMO_POL) {
        const INT result =
            rows[i].call == SEND
                ? tk_snd_mbf(mbfid, s_message, rows[i].msgsz, TMO_POL)
                : tk_rcv_mbf(mbfid, s_received, TMO_POL);
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_TMOUT, result, where);
        assert_ring_unchanged(&before, where);
        host_check_kernel_state();
        continue;
      }
      if (rows[i].call == SEND) {
        HOST_EXPECT_WAIT(
            tk_snd_mbf(mbfid, s_message, rows[i].msgsz, limits[k]));
      } else {
        HOST_EXPECT_WAIT(tk_rcv_mbf(mbfid, s_received, limits[k]));
      }
      const TCB *tcb = host_tcb(caller);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, tcb->tskstat, where);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(rows[i].call == SEND ? TTW_SMBF : TTW_RMBF,
                                     tcb->tskwait, where);
      TEST_ASSERT_EQUAL_MESSAGE(limits[k] != TMO_FEVR,
                                host_in_queue(&tkmc_timer_queue, &tcb->head),
                                where);
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(before.guarded, s_guarded,
                                       sizeof(s_guarded), where);
      for (size_t b = 0; b < sizeof(s_received); ++b) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(OUT_SENTINEL, s_received[b], where);
      }
      host_check_kernel_state();
    }
  }
}

// A call that needs no wait succeeds whatever its time limit.
static void test_tk_snd_and_rcv_mbf_without_wait_succeed_for_every_limit(void) {
  static const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  run_a_task();
  ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
  for (UINT k = 0; k < HOST_COUNT(limits); ++k) {
    char where[32];
    snprintf(where, sizeof(where), "limit %d", (int)limits[k]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_OK, send_message(mbfid, k + 1, 3, limits[k]), where);
    receive_expect(mbfid, k + 1, 3, limits[k], where);
  }
  host_check_kernel_state();
}

// A deleted message buffer leaves nothing behind for the next one made in the
// same control block over the same memory: the old message is gone, the whole
// ring is free again, and the positions start over.
static void test_tk_cre_mbf_starts_a_recreated_ring_empty(void) {
  enum { RECREATED_MAXMSZ = RING_BYTES - HEADER_BYTES };
  run_a_task();
  exhaust_message_buffers();
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(TEST_MBF_ID));
  memset(s_guarded, GUARD, sizeof(s_guarded));
  memset(s_ring, RING_FILL, RING_BYTES);
  ID mbfid = create_message_buffer(TA_USERBUF | TA_TFIFO, RING_BYTES,
                                   RECREATED_MAXMSZ, s_ring);
  TEST_ASSERT_EQUAL(TEST_MBF_ID, mbfid);
  // Both positions away from 0, and a message left in the ring.
  send_ok(mbfid, 1, 5, "the first message");
  receive_ok(mbfid, 1, 5, "the first message");
  send_ok(mbfid, 2, 7, "the message left behind");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));

  ID again = create_message_buffer(TA_USERBUF | TA_TFIFO, RING_BYTES,
                                   RECREATED_MAXMSZ, s_ring);
  TEST_ASSERT_EQUAL(TEST_MBF_ID, again);
  TEST_ASSERT_EQUAL_INT(E_TMOUT, tk_rcv_mbf(again, s_received, TMO_POL));
  // Only a ring that is wholly free takes a message of its whole size.
  send_ok(again, 3, RECREATED_MAXMSZ, "a message as large as the ring");
  receive_ok(again, 3, RECREATED_MAXMSZ, "a message as large as the ring");
  send_ok(again, 4, 2, "a message unlike the earlier ones");
  receive_ok(again, 4, 2, "a message unlike the earlier ones");
  check_guards(RING_BYTES, "the recreated ring");

  for (ID id = 1; id <= CFN_MAX_MBFID; ++id) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(id));
  }
  host_check_kernel_state();
}

// Errors from a task: those in the arguments the buffer does not hold first,
// then E_NOEXS, then a size above the maximum of the buffer (which needs the
// buffer, so a deleted one reports E_NOEXS even for it). A refusal changes
// nothing, even with room in the ring. A receive from a deleted buffer whose
// ring had size 0, and so looks empty, is refused before it could wait.
static void
test_tk_snd_and_rcv_mbf_report_errors_in_order_without_changes(void) {
  typedef enum { SEND, RECEIVE } call_t;
  enum { DELETED = -1, DELETED_SIZE_0 = -2 };
  static const struct {
    const char *name;
    call_t call;
    ID id; // 0 for the buffer the test made; DELETED or DELETED_SIZE_0 for a
           // deleted one, whose ring had RING_BYTES or 0 bytes.
    BOOL null_msg;
    INT msgsz;
    TMO tmout;
    ER expected;
  } rows[] = {
      {"send: size 0", SEND, 0, FALSE, 0, TMO_POL, E_PAR},
      {"send: size -1", SEND, 0, FALSE, -1, TMO_POL, E_PAR},
      {"send: INT_MIN", SEND, 0, FALSE, INT_MIN, TMO_POL, E_PAR},
      {"send: NULL message", SEND, 0, TRUE, 1, TMO_POL, E_PAR},
      {"send: time below for ever", SEND, 0, FALSE, 1, TMO_FEVR - 1, E_PAR},
      {"send: NULL message to a deleted buffer", SEND, DELETED, TRUE, 1,
       TMO_POL, E_PAR},
      {"send: to a deleted buffer", SEND, DELETED, FALSE, 1, TMO_POL, E_NOEXS},
      {"send: above the old maximum to a deleted buffer", SEND, DELETED, FALSE,
       RING_MAXMSZ + 1, TMO_POL, E_NOEXS},
      {"send: above the maximum", SEND, 0, FALSE, RING_MAXMSZ + 1, TMO_POL,
       E_PAR},
      {"send: INT_MAX above the maximum", SEND, 0, FALSE, INT_MAX, TMO_FEVR,
       E_PAR},
      {"receive: NULL buffer", RECEIVE, 0, TRUE, 0, TMO_POL, E_PAR},
      {"receive: time below for ever", RECEIVE, 0, FALSE, 0, TMO_FEVR - 1,
       E_PAR},
      {"receive: NULL buffer from a deleted buffer", RECEIVE, DELETED, TRUE, 0,
       TMO_POL, E_PAR},
      {"receive: from a deleted buffer", RECEIVE, DELETED, FALSE, 0, TMO_POL,
       E_NOEXS},
      {"receive: for ever from a deleted buffer of size 0", RECEIVE,
       DELETED_SIZE_0, FALSE, 0, TMO_FEVR, E_NOEXS},
      {"receive: with a limit from a deleted buffer of size 0", RECEIVE,
       DELETED_SIZE_0, FALSE, 0, HOST_WAIT_MS, E_NOEXS},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    run_a_task();
    ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
    send_ok(mbfid, 1, 3, where); // A receive could succeed.
    ID id = mbfid;
    if (rows[i].id == DELETED || rows[i].id == DELETED_SIZE_0) {
      id = create_message_buffer(TA_USERBUF | TA_TFIFO,
                                 rows[i].id == DELETED ? RING_BYTES : 0,
                                 RING_MAXMSZ, s_buffers[1]);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mbf(id), where);
    }
    ring_snapshot_t before;
    take_ring_snapshot(&before);
    const INT result =
        rows[i].call == SEND
            ? tk_snd_mbf(id, rows[i].null_msg ? NULL : s_message, rows[i].msgsz,
                         rows[i].tmout)
            : tk_rcv_mbf(id, rows[i].null_msg ? NULL : s_received,
                         rows[i].tmout);
    TEST_ASSERT_EQUAL_INT_MESSAGE(rows[i].expected, result, where);
    assert_ring_unchanged(&before, where);
  }
  host_check_kernel_state();
}

// Receive waits. A receiver's buffer starts filled with OUT_SENTINEL and its
// size record with UNSET_MSGSZ, which no send writes, so a kernel that skips
// either write, or makes one it should not, fails.
enum {
  RECEIVERS = 3,
  LARGE_MAXMSZ = 2 * RING_MAXMSZ,
  OUT_BYTES = LARGE_MAXMSZ + GUARD_BYTES,
  UNSET_MSGSZ = -77,
};
static unsigned char s_out[RECEIVERS][OUT_BYTES];

// Makes a task at prio the running one and lets it wait in tk_rcv_mbf() with
// tmout, receiving into s_out[slot]. Another task must be ready to run while
// it waits. Returns its ID.
static ID wait_to_receive(ID mbfid, PRI prio, UINT slot, TMO tmout) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  memset(s_out[slot], OUT_SENTINEL, OUT_BYTES);
  HOST_EXPECT_WAIT(tk_rcv_mbf(mbfid, s_out[slot], tmout));
  TCB *tcb = host_tcb(tskid);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, tcb->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTW_RMBF, tcb->tskwait);
  tcb->wupcause = E_SYS;
  tcb->winfo.message_buffer.msgsz = UNSET_MSGSZ;
  return tskid;
}

// The receiver in slot holds the message of seed and msgsz bytes, and nothing
// past it was written. A msgsz of 0 checks that nothing was written at all.
static void check_received(UINT slot, UINT seed, INT msgsz, const char *where) {
  for (INT i = 0; i < msgsz; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(body_byte(seed, i), s_out[slot][i], where);
  }
  for (size_t i = (size_t)msgsz; i < OUT_BYTES; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(OUT_SENTINEL, s_out[slot][i], where);
  }
}

// The receiver's wait ended with cause, and no message was copied to it.
static void check_left_without_message(ID receiver, UINT slot, ER cause,
                                       const char *where) {
  const TCB *tcb = host_tcb(receiver);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, tcb->tskstat, where);
  TEST_ASSERT_EQUAL_MESSAGE(cause, tcb->wupcause, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(UNSET_MSGSZ, tcb->winfo.message_buffer.msgsz,
                                where);
  check_received(slot, 0, 0, where);
}

// A send to a buffer that a task waits to receive from copies the message
// straight into that task's buffer. It does not pass through the ring, so it
// works with a ring of size 0 and for a message too large for the ring, and
// with any time limit, TMO_POL included. The receiver is ready with the size
// recorded, nothing past the size is written, and the ring is still empty and
// untouched.
static void test_tk_snd_mbf_copies_into_a_waiting_receiver_past_the_ring(void) {
  static const struct {
    const char *name;
    SZ bufsz;
    INT maxmsz;
    INT msgsz;
    TMO wait; // The receiver's time limit.
  } rows[] = {
      {"a ring with room", RING_BYTES, RING_MAXMSZ, 5, TMO_FEVR},
      {"a ring of size 0", 0, RING_MAXMSZ, RING_MAXMSZ, HOST_WAIT_MS},
      {"a message larger than the ring", RING_MAXMSZ, LARGE_MAXMSZ,
       LARGE_MAXMSZ, TMO_FEVR},
  };
  static const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    for (UINT k = 0; k < HOST_COUNT(limits); ++k) {
      char where[96];
      snprintf(where, sizeof(where), "%s, send limit %d", rows[i].name,
               (int)limits[k]);
      host_reset();
      const ID sender = host_make_task(HOST_LOW_PRIORITY);
      ID mbfid = create_ring(TA_TFIFO, rows[i].bufsz, rows[i].maxmsz);
      const ID receiver =
          wait_to_receive(mbfid, HOST_HIGH_PRIORITY, 0, rows[i].wait);
      host_set_current(sender);
      unsigned char ring_before[sizeof(s_guarded)];
      memcpy(ring_before, s_guarded, sizeof(s_guarded));

      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_OK, send_message(mbfid, 7, rows[i].msgsz, limits[k]), where);
      TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
      const TCB *tcb = host_tcb(receiver);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, tcb->tskstat, where);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tcb->wupcause, where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(rows[i].msgsz,
                                    tcb->winfo.message_buffer.msgsz, where);
      check_received(0, 7, rows[i].msgsz, where);
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ring_before, s_guarded,
                                       sizeof(s_guarded), where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
      host_check_kernel_state();
    }
  }
}

// Receivers get messages in the order they began to wait, whatever their
// priorities, under TA_TPRI as under TA_TFIFO: the attribute orders senders
// only. They arrive here from the lowest priority to the highest, which a
// priority order would reverse.
static void test_tk_snd_mbf_serves_receivers_in_arrival_order(void) {
  static const ATR attributes[] = {TA_TFIFO, TA_TPRI};
  static const PRI prios[RECEIVERS] = {HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY,
                                       HOST_HIGH_PRIORITY};
  for (UINT a = 0; a < HOST_COUNT(attributes); ++a) {
    const char *where = attributes[a] == TA_TPRI ? "TA_TPRI" : "TA_TFIFO";
    host_reset();
    const ID sender = host_make_task(HOST_LOW_PRIORITY + 2);
    ID mbfid = create_ring(attributes[a], RING_BYTES, RING_MAXMSZ);
    ID receiver[RECEIVERS];
    for (UINT i = 0; i < RECEIVERS; ++i) {
      receiver[i] = wait_to_receive(mbfid, prios[i], i, TMO_FEVR);
    }
    host_set_current(sender);
    for (UINT i = 0; i < RECEIVERS; ++i) {
      send_ok(mbfid, 10 + i, (INT)i + 1, where);
      for (UINT j = 0; j < RECEIVERS; ++j) {
        const BOOL served = j <= i;
        TEST_ASSERT_EQUAL_UINT_MESSAGE(served ? TTS_RDY : TTS_WAI,
                                       host_tcb(receiver[j])->tskstat, where);
        check_received(j, 10 + j, served ? (INT)j + 1 : 0, where);
      }
      host_check_kernel_state();
    }
  }
}

// A refused send leaves a waiting receiver as it was: the size check, which
// keeps the copy inside the receiver's buffer, and the context check come
// before the receiver is looked at.
static void test_tk_snd_mbf_refused_leaves_a_waiting_receiver_waiting(void) {
  static const struct {
    const char *name;
    BOOL in_isr;
    BOOL interrupts_off;
    INT msgsz;
    ER expected;
  } rows[] = {
      {"a size above the maximum", FALSE, FALSE, RING_MAXMSZ + 1, E_PAR},
      {"from an ISR", TRUE, FALSE, 3, E_CTX},
      {"from a task with interrupts off", FALSE, TRUE, 3, E_CTX},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID sender = host_make_task(HOST_LOW_PRIORITY);
    ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
    const ID receiver = wait_to_receive(mbfid, HOST_HIGH_PRIORITY, 0, TMO_FEVR);
    host_set_current(sender);
    host_snapshot_t before;
    host_take_snapshot(&before);

    const host_context_t entered =
        host_enter(rows[i].in_isr, rows[i].interrupts_off);
    const ER result = send_message(mbfid, 5, rows[i].msgsz, TMO_POL);
    host_leave(entered);

    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(receiver)->tskstat, where);
    check_received(0, 0, 0, where);
    host_check_kernel_state();
  }
}

// A receiver whose wait ended without a message (its time limit ran out, or
// tk_rel_wai() from a task or a handler) is off the receive queue before it
// runs again: the next send puts its message in the ring for the next
// receiver, and the task that gave up gets nothing.
static void test_tk_snd_mbf_after_a_receiver_left_keeps_message_in_ring(void) {
  typedef enum { TIME_OUT, RELEASE_FROM_A_TASK, RELEASE_FROM_AN_ISR } end_t;
  static const struct {
    const char *name;
    end_t end;
    ER cause;
  } rows[] = {
      {"time-out", TIME_OUT, E_TMOUT},
      {"tk_rel_wai from a task", RELEASE_FROM_A_TASK, E_RLWAI},
      {"tk_rel_wai from an ISR", RELEASE_FROM_AN_ISR, E_RLWAI},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID sender = host_make_task(HOST_LOW_PRIORITY);
    ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
    const ID receiver =
        wait_to_receive(mbfid, HOST_HIGH_PRIORITY, 0, HOST_WAIT_MS);
    host_set_current(sender);
    if (rows[i].end == TIME_OUT) {
      host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS) - 1);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(receiver)->tskstat,
                                     "the wait ended a tick early");
      host_tick(1);
    } else {
      const host_context_t entered =
          host_enter(rows[i].end == RELEASE_FROM_AN_ISR, FALSE);
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(receiver), where);
      host_leave(entered);
    }
    check_left_without_message(receiver, 0, rows[i].cause, where);
    host_check_kernel_state();

    send_ok(mbfid, 9, 5, where);
    check_left_without_message(receiver, 0, rows[i].cause, where);
    receive_ok(mbfid, 9, 5, where);
    host_check_kernel_state();
  }
}

// Deleting a message buffer ends every receive wait with E_DLT, with a time
// limit or without, and writes nothing to the receivers' buffers.
static void test_tk_del_mbf_releases_every_receiver_with_deleted_cause(void) {
  static const TMO limits[RECEIVERS] = {TMO_FEVR, HOST_WAIT_MS, TMO_FEVR};
  const ID sender = host_make_task(HOST_LOW_PRIORITY + 2);
  ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
  ID receiver[RECEIVERS];
  for (UINT i = 0; i < RECEIVERS; ++i) {
    receiver[i] =
        wait_to_receive(mbfid, (PRI)(HOST_LOW_PRIORITY - i), i, limits[i]);
  }
  host_set_current(sender);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  for (UINT i = 0; i < RECEIVERS; ++i) {
    check_left_without_message(receiver[i], i, E_DLT, "a deleted buffer");
  }
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
  host_check_kernel_state();
}

// Send waits. Each sender sends from its own buffer: the kernel reads the
// message of a waiting sender only when it passes it on, so senders that
// shared one buffer would all pass on the last message written to it.
enum { SENDERS = 4 };
static unsigned char s_send[SENDERS][LARGE_MAXMSZ];

// Makes a task at prio the running one and lets it wait in tk_snd_mbf() with
// tmout, sending msgsz bytes of the message of seed from s_send[slot]. Another
// task must be ready to run while it waits. Returns its ID.
static ID wait_to_send(ID mbfid, PRI prio, UINT slot, UINT seed, INT msgsz,
                       TMO tmout) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  for (INT i = 0; i < msgsz; ++i) {
    s_send[slot][i] = body_byte(seed, i);
  }
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, s_send[slot], msgsz, tmout));
  TCB *tcb = host_tcb(tskid);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, tcb->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTW_SMBF, tcb->tskwait);
  tcb->wupcause = E_SYS;
  return tskid;
}

// The sender is still waiting, or is ready with cause.
static void check_sender(ID sender, BOOL waiting, ER cause, const char *where) {
  const TCB *tcb = host_tcb(sender);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(waiting ? TTS_WAI : TTS_RDY, tcb->tskstat,
                                 where);
  TEST_ASSERT_EQUAL_MESSAGE(waiting ? E_SYS : cause, tcb->wupcause, where);
}

// A receive that frees room in the ring sends the waiting senders' messages
// into it in the order of the send queue, as many as fit, and stops at the
// first that does not fit: a later, shorter message does not go ahead of it.
// The queue is in the order the senders began under TA_TFIFO, whatever their
// priorities, and under TA_TPRI by priority, then in the order they began.
// Each sender whose message went into the ring is ready with E_OK.
static void
test_tk_rcv_mbf_sends_waiting_senders_in_queue_order_while_they_fit(void) {
  // The messages in the ring at first, 8 + 12 + 12 bytes: it is full.
  static const INT ring_sizes[] = {4, RING_MAXMSZ, RING_MAXMSZ};
  // The size of the message of the sender at each place in the queue.
  static const INT queued_sizes[SENDERS] = {RING_MAXMSZ, 1, 1, 2};
  // How many senders are ready after each receive. The first frees 8 bytes:
  // short of the 12 the first sender needs, so none, although the second
  // sender's 5 would fit. The second frees 12 more, for the first two senders
  // (17 bytes); the third 12 more, for the other two (11).
  static const UINT ready_after[] = {0, 2, SENDERS};
  static const struct {
    const char *name;
    ATR mbfatr;
    PRI prio[SENDERS];   // In the order the senders begin to wait.
    UINT place[SENDERS]; // Where each one is in the queue.
  } rows[] = {
      {"TA_TFIFO",
       TA_TFIFO,
       {HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY, HOST_HIGH_PRIORITY,
        HOST_LOW_PRIORITY},
       {0, 1, 2, 3}},
      // The last sender goes between the first and the others.
      {"TA_TPRI",
       TA_TPRI,
       {HOST_LOW_PRIORITY + 1, HOST_HIGH_PRIORITY, HOST_LOW_PRIORITY + 1,
        HOST_LOW_PRIORITY},
       {2, 0, 3, 1}},
  };
  for (UINT r = 0; r < HOST_COUNT(rows); ++r) {
    const char *where = rows[r].name;
    host_reset();
    const ID receiver = host_make_task(HOST_LOW_PRIORITY + 2);
    host_set_current(receiver);
    ID mbfid = create_ring(rows[r].mbfatr, RING_BYTES, RING_MAXMSZ);
    for (UINT m = 0; m < HOST_COUNT(ring_sizes); ++m) {
      send_ok(mbfid, m + 1, ring_sizes[m], where);
    }
    ID sender[SENDERS];
    UINT at_place[SENDERS];
    for (UINT i = 0; i < SENDERS; ++i) {
      sender[i] = wait_to_send(mbfid, rows[r].prio[i], i, 20 + i,
                               queued_sizes[rows[r].place[i]],
                               i % 2 == 0 ? TMO_FEVR : HOST_WAIT_MS);
      at_place[rows[r].place[i]] = i;
    }
    host_check_kernel_state();
    host_set_current(receiver);

    for (UINT m = 0; m < HOST_COUNT(ring_sizes); ++m) {
      receive_ok(mbfid, m + 1, ring_sizes[m], where);
      for (UINT i = 0; i < SENDERS; ++i) {
        char what[64];
        snprintf(what, sizeof(what), "%s, receive %u, sender %u", where, m, i);
        check_sender(sender[i], rows[r].place[i] >= ready_after[m], E_OK, what);
      }
      host_check_kernel_state();
    }
    for (UINT p = 0; p < SENDERS; ++p) {
      receive_ok(mbfid, 20 + at_place[p], queued_sizes[p], where);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
    check_guards(RING_BYTES, where);
    host_check_kernel_state();
  }
}

// A send that finds senders waiting goes at once only if it would be first in
// the queue and fits: under TA_TPRI, when it outranks the first sender.
// Otherwise it goes where it belongs in the queue: a poll returns E_TMOUT and
// changes nothing, any other limit waits, and the receives send its message in
// its place. Two senders wait, of HOST_LOW_PRIORITY and below it, so that a
// send of a priority between theirs, which outranks only the second, waits.
static void
test_tk_snd_mbf_goes_ahead_of_waiting_senders_only_when_it_would_be_first(
    void) {
  enum { SHORT = 1, FIRST_SEED = 20, CALLER_SEED = 21, SECOND_SEED = 22 };
  static const struct {
    const char *name;
    ATR mbfatr;
    PRI prio;
    UINT place; // Where its message goes among the two waiting senders'.
  } rows[] = {
      {"TA_TPRI, higher priority", TA_TPRI, HOST_HIGH_PRIORITY, 0},
      {"TA_TPRI, same priority", TA_TPRI, HOST_LOW_PRIORITY, 1},
      {"TA_TPRI, between the senders", TA_TPRI, HOST_LOW_PRIORITY + 1, 1},
      {"TA_TFIFO, higher priority", TA_TFIFO, HOST_HIGH_PRIORITY, 2},
  };
  static const TMO limits[] = {TMO_POL, TMO_FEVR};
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    for (UINT k = 0; k < HOST_COUNT(limits); ++k) {
      char where[64];
      snprintf(where, sizeof(where), "%s, limit %d", rows[i].name,
               (int)limits[k]);
      const BOOL at_once = rows[i].place == 0;
      host_reset();
      const ID receiver = host_make_task(HOST_LOW_PRIORITY + 3);
      host_set_current(receiver);
      ID mbfid = create_ring(rows[i].mbfatr, RING_BYTES, RING_MAXMSZ);
      // 8 bytes left: room for the caller's 5, not for a sender's 12.
      send_ok(mbfid, 1, RING_MAXMSZ, where);
      send_ok(mbfid, 2, RING_MAXMSZ, where);
      const ID first = wait_to_send(mbfid, HOST_LOW_PRIORITY, 0, FIRST_SEED,
                                    RING_MAXMSZ, TMO_FEVR);
      const ID second = wait_to_send(mbfid, HOST_LOW_PRIORITY + 2, 2,
                                     SECOND_SEED, RING_MAXMSZ, TMO_FEVR);
      const ID caller = host_make_task(rows[i].prio);
      host_set_current(caller);
      s_send[1][0] = body_byte(CALLER_SEED, 0);

      BOOL caller_sends = TRUE;
      if (at_once) {
        TEST_ASSERT_EQUAL_MESSAGE(
            E_OK, tk_snd_mbf(mbfid, s_send[1], SHORT, limits[k]), where);
        check_sender(first, TRUE, E_OK, where);
      } else if (limits[k] == TMO_POL) {
        ring_snapshot_t before;
        take_ring_snapshot(&before);
        TEST_ASSERT_EQUAL_MESSAGE(
            E_TMOUT, tk_snd_mbf(mbfid, s_send[1], SHORT, TMO_POL), where);
        assert_ring_unchanged(&before, where);
        caller_sends = FALSE;
      } else {
        HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, s_send[1], SHORT, limits[k]));
        TEST_ASSERT_EQUAL_UINT_MESSAGE(TTW_SMBF, host_tcb(caller)->tskwait,
                                       where);
        host_tcb(caller)->wupcause = E_SYS;
      }
      host_check_kernel_state();

      // The receives send every waiting message into the ring as room comes;
      // the messages come out in the order they went in.
      host_set_current(receiver);
      receive_ok(mbfid, 1, RING_MAXMSZ, where);
      receive_ok(mbfid, 2, RING_MAXMSZ, where);
      static const UINT seeds[] = {FIRST_SEED, SECOND_SEED};
      for (UINT place = 0; place <= HOST_COUNT(seeds); ++place) {
        if (caller_sends && place == rows[i].place) {
          receive_ok(mbfid, CALLER_SEED, SHORT, where);
        }
        if (place < HOST_COUNT(seeds)) {
          receive_ok(mbfid, seeds[place], RING_MAXMSZ, where);
        }
      }
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
      check_sender(first, FALSE, E_OK, where);
      check_sender(second, FALSE, E_OK, where);
      if (caller_sends && !at_once) {
        check_sender(caller, FALSE, E_OK, where);
      }
      host_check_kernel_state();
    }
  }
}

// A receive that finds the ring empty and a sender waiting takes the message
// straight from the first sender, with any time limit, TMO_POL included. That
// is how a message passes through a ring of size 0 when the send comes first,
// and how one too large for the ring passes at all. The sender is ready with
// E_OK, and the ring is untouched. Then the receive sends what fits of the
// next senders into the ring: in a ring of size 0 nothing does, and the next
// receive takes from the next sender.
static void test_tk_rcv_mbf_takes_from_a_waiting_sender_past_the_ring(void) {
  enum { NEXT_MSGSZ = 2 };
  static const struct {
    const char *name;
    SZ bufsz;
    INT maxmsz;
    INT msgsz;
    TMO wait; // The first sender's time limit.
    BOOL next_fits;
  } rows[] = {
      {"a ring of size 0", 0, RING_MAXMSZ, RING_MAXMSZ, HOST_WAIT_MS, FALSE},
      {"a message larger than the ring", RING_MAXMSZ, LARGE_MAXMSZ,
       LARGE_MAXMSZ, TMO_FEVR, TRUE},
  };
  static const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    for (UINT k = 0; k < HOST_COUNT(limits); ++k) {
      char where[96];
      snprintf(where, sizeof(where), "%s, receive limit %d", rows[i].name,
               (int)limits[k]);
      host_reset();
      const ID receiver = host_make_task(HOST_LOW_PRIORITY + 1);
      ID mbfid = create_ring(TA_TFIFO, rows[i].bufsz, rows[i].maxmsz);
      const ID first = wait_to_send(mbfid, HOST_LOW_PRIORITY, 0, 30,
                                    rows[i].msgsz, rows[i].wait);
      // Its message fits a ring of 8 bytes, but it comes after the first.
      const ID next =
          wait_to_send(mbfid, HOST_LOW_PRIORITY, 1, 31, NEXT_MSGSZ, TMO_FEVR);
      host_set_current(receiver);
      unsigned char ring_before[sizeof(s_guarded)];
      memcpy(ring_before, s_guarded, sizeof(s_guarded));

      receive_expect(mbfid, 30, rows[i].msgsz, limits[k], where);
      check_sender(first, FALSE, E_OK, where);
      check_sender(next, !rows[i].next_fits, E_OK, where);
      if (!rows[i].next_fits) {
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ring_before, s_guarded,
                                         sizeof(s_guarded), where);
      }
      host_check_kernel_state();

      receive_ok(mbfid, 31, NEXT_MSGSZ, where);
      check_sender(next, FALSE, E_OK, where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL), where);
      check_guards(rows[i].bufsz, where);
      host_check_kernel_state();
    }
  }
}

// A refused receive leaves a waiting sender as it was: the context check comes
// before the senders are looked at.
static void test_tk_rcv_mbf_refused_leaves_a_waiting_sender_waiting(void) {
  static const struct {
    const char *name;
    BOOL in_isr;
    BOOL interrupts_off;
  } rows[] = {
      {"from an ISR", TRUE, FALSE},
      {"from a task with interrupts off", FALSE, TRUE},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID receiver = host_make_task(HOST_LOW_PRIORITY);
    ID mbfid = create_ring(TA_TFIFO, 0, RING_MAXMSZ);
    const ID sender =
        wait_to_send(mbfid, HOST_HIGH_PRIORITY, 0, 5, 3, TMO_FEVR);
    host_set_current(receiver);
    ring_snapshot_t before;
    take_ring_snapshot(&before);

    const host_context_t entered =
        host_enter(rows[i].in_isr, rows[i].interrupts_off);
    const INT result = tk_rcv_mbf(mbfid, s_received, TMO_POL);
    host_leave(entered);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, result, where);
    assert_ring_unchanged(&before, where);
    check_sender(sender, TRUE, E_OK, where);
    host_check_kernel_state();
  }
}

// A first sender whose wait ends without its message sent, and the senders
// behind it. The ring has 19 bytes left, after a 9-byte message (seed 1), and
// five senders wait, in this order:
//   A, 16 bytes: needs 20, does not fit, and holds back the rest;
//   B, 1 byte: needs 5 and fits once A is gone, leaving 14;
//   C, 2 bytes: needs 6 and fits after B, leaving 8;
//   D, 8 bytes: needs 12, and does not fit in the 8 left;
//   E, 1 byte: needs 5 and would fit after C, but does not go ahead of D.
enum { LEAVING_SENDERS = 5, LEAVING_MAXMSZ = LARGE_MAXMSZ };
static const INT s_leaving_sizes[LEAVING_SENDERS] = {16, 1, 2, 8, 1};
enum { SENDER_A, SENDER_B, SENDER_C, SENDER_D, SENDER_E };
static unsigned char s_leaving_send[LEAVING_SENDERS][LEAVING_MAXMSZ];

typedef enum {
  LEAVE_BY_TIME_OUT,
  LEAVE_BY_TASK_RELEASE,
  LEAVE_BY_ISR_RELEASE
} leave_t;

static UINT leaving_seed(UINT place) { return 40 + place; }

// Fills the ring as above and lets the five senders wait, each with its limit
// in limits. Returns the receiver, the running task, of a lower priority than
// the senders.
static ID wait_as_five_senders(ID *mbfid, ID sender[LEAVING_SENDERS],
                               const TMO limits[LEAVING_SENDERS],
                               const char *where) {
  const ID receiver = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(receiver);
  *mbfid = create_ring(TA_TFIFO, RING_BYTES, LEAVING_MAXMSZ);
  send_ok(*mbfid, 1, 9, where);
  for (UINT p = 0; p < LEAVING_SENDERS; ++p) {
    sender[p] = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(sender[p]);
    for (INT i = 0; i < s_leaving_sizes[p]; ++i) {
      s_leaving_send[p][i] = body_byte(leaving_seed(p), i);
    }
    HOST_EXPECT_WAIT(
        tk_snd_mbf(*mbfid, s_leaving_send[p], s_leaving_sizes[p], limits[p]));
    host_tcb(sender[p])->wupcause = E_SYS;
  }
  host_set_current(receiver);
  host_check_kernel_state();
  return receiver;
}

// Limits under which only the sender at place waits with a time limit.
static void only_limited(TMO limits[LEAVING_SENDERS], UINT place) {
  for (UINT p = 0; p < LEAVING_SENDERS; ++p) {
    limits[p] = p == place ? HOST_WAIT_MS : TMO_FEVR;
  }
}

// Ends the wait of the sender, as the row says.
static void leave(ID sender, leave_t how, const char *where) {
  if (how == LEAVE_BY_TIME_OUT) {
    host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS) - 1);
    check_sender(sender, TRUE, E_OK, "the wait ended a tick early");
    host_tick(1);
  } else {
    const host_context_t entered =
        host_enter(how == LEAVE_BY_ISR_RELEASE, FALSE);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(sender), where);
    host_leave(entered);
  }
}

// Receives the messages of the senders at the places listed, in that order,
// and checks that the ring is empty then.
static void receive_senders(ID mbfid, const UINT *places, UINT count,
                            const char *where) {
  for (UINT i = 0; i < count; ++i) {
    receive_ok(mbfid, leaving_seed(places[i]), s_leaving_sizes[places[i]],
               where);
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_TMOUT, tk_rcv_mbf(mbfid, s_received, TMO_POL),
                                where);
}

static const struct {
  const char *name;
  leave_t how;
  ER cause;
} s_leave_rows[] = {
    {"time-out", LEAVE_BY_TIME_OUT, E_TMOUT},
    {"tk_rel_wai from a task", LEAVE_BY_TASK_RELEASE, E_RLWAI},
    {"tk_rel_wai from an ISR", LEAVE_BY_ISR_RELEASE, E_RLWAI},
};

// When the first sender leaves without its message sent (its time limit, or
// tk_rel_wai() from a task or a handler), the messages of the senders behind
// it go into the ring in queue order while they fit, and stop at the first
// that does not: B and C go, D stops, and E, which would fit, waits behind D.
// A's message never reaches the ring.
static void
test_tk_snd_mbf_first_sender_that_leaves_lets_the_senders_behind_go(void) {
  for (UINT i = 0; i < HOST_COUNT(s_leave_rows); ++i) {
    const char *where = s_leave_rows[i].name;
    host_reset();
    ID mbfid;
    ID sender[LEAVING_SENDERS];
    TMO limits[LEAVING_SENDERS];
    only_limited(limits, SENDER_A);
    wait_as_five_senders(&mbfid, sender, limits, where);

    leave(sender[SENDER_A], s_leave_rows[i].how, where);
    check_sender(sender[SENDER_A], FALSE, s_leave_rows[i].cause, where);
    check_sender(sender[SENDER_B], FALSE, E_OK, where);
    check_sender(sender[SENDER_C], FALSE, E_OK, where);
    check_sender(sender[SENDER_D], TRUE, E_OK, where);
    check_sender(sender[SENDER_E], TRUE, E_OK, where);
    host_check_kernel_state();

    // The ring holds the first message, B's and C's; the receive of the first
    // makes room for D and E.
    receive_ok(mbfid, 1, 9, where);
    check_sender(sender[SENDER_D], FALSE, E_OK, where);
    check_sender(sender[SENDER_E], FALSE, E_OK, where);
    static const UINT order[] = {SENDER_B, SENDER_C, SENDER_D, SENDER_E};
    receive_senders(mbfid, order, HOST_COUNT(order), where);
    host_check_kernel_state();
  }
}

// One late timer interrupt in which the first sender's limit runs out, and
// the later limit of a sender behind it too: the handler ends the waits in
// the order of their deadlines, so A's time-out sends B before B's own limit
// is reached, and B gets E_OK. D's limit is later still, and D, which the
// chain stops at, stays on the timer queue with the ticks it has left.
static void
test_tk_snd_mbf_late_time_out_of_first_sender_sends_before_later_limits(void) {
  ID mbfid;
  ID sender[LEAVING_SENDERS];
  const TMO limits[LEAVING_SENDERS] = {HOST_WAIT_MS, 2 * HOST_WAIT_MS, TMO_FEVR,
                                       3 * HOST_WAIT_MS, TMO_FEVR};
  wait_as_five_senders(&mbfid, sender, limits, "late");
  const UINT a_ticks = host_tcb(sender[SENDER_A])->delay_ticks;
  const UINT b_ticks = host_tcb(sender[SENDER_B])->delay_ticks;
  const UINT d_ticks = host_tcb(sender[SENDER_D])->delay_ticks;
  TEST_ASSERT_GREATER_THAN_UINT(a_ticks, b_ticks);
  TEST_ASSERT_GREATER_THAN_UINT(b_ticks, d_ticks);

  host_mtime += (UD)b_ticks * HOST_TICK;
  tkmc_timer_handler();

  check_sender(sender[SENDER_A], FALSE, E_TMOUT, "late");
  check_sender(sender[SENDER_B], FALSE, E_OK, "late");
  check_sender(sender[SENDER_C], FALSE, E_OK, "late");
  check_sender(sender[SENDER_D], TRUE, E_OK, "late");
  check_sender(sender[SENDER_E], TRUE, E_OK, "late");
  const TCB *d = host_tcb(sender[SENDER_D]);
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_timer_queue, &d->head));
  TEST_ASSERT_EQUAL_UINT(d_ticks - b_ticks, d->delay_ticks);
  TEST_ASSERT_FALSE(
      host_in_queue(&tkmc_timer_queue, &host_tcb(sender[SENDER_B])->head));
  host_check_kernel_state();

  receive_ok(mbfid, 1, 9, "late");
  static const UINT order[] = {SENDER_B, SENDER_C, SENDER_D, SENDER_E};
  receive_senders(mbfid, order, HOST_COUNT(order), "late");
  host_check_kernel_state();
}

// A sender that leaves from behind the first sends nothing: the first one, and
// so what fits, is the same. B leaves here, by its time limit or tk_rel_wai(),
// and A still holds back the rest. The next receive sends A and C into the
// room it makes, and stops at D, with E behind it; the receive of A sends D
// and E.
static void
test_tk_snd_mbf_sender_that_leaves_behind_the_first_sends_nothing(void) {
  for (UINT i = 0; i < HOST_COUNT(s_leave_rows); ++i) {
    const char *where = s_leave_rows[i].name;
    host_reset();
    ID mbfid;
    ID sender[LEAVING_SENDERS];
    TMO limits[LEAVING_SENDERS];
    only_limited(limits, SENDER_B);
    wait_as_five_senders(&mbfid, sender, limits, where);
    unsigned char before[sizeof(s_guarded)];
    memcpy(before, s_guarded, sizeof(s_guarded));

    leave(sender[SENDER_B], s_leave_rows[i].how, where);
    check_sender(sender[SENDER_B], FALSE, s_leave_rows[i].cause, where);
    for (UINT p = SENDER_A; p < LEAVING_SENDERS; ++p) {
      if (p != SENDER_B) {
        check_sender(sender[p], TRUE, E_OK, where);
      }
    }
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(before, s_guarded, sizeof(s_guarded),
                                     where);
    host_check_kernel_state();

    receive_ok(mbfid, 1, 9, where);
    check_sender(sender[SENDER_A], FALSE, E_OK, where);
    check_sender(sender[SENDER_C], FALSE, E_OK, where);
    check_sender(sender[SENDER_D], TRUE, E_OK, where);
    check_sender(sender[SENDER_E], TRUE, E_OK, where);
    receive_ok(mbfid, leaving_seed(SENDER_A), s_leaving_sizes[SENDER_A], where);
    check_sender(sender[SENDER_D], FALSE, E_OK, where);
    check_sender(sender[SENDER_E], FALSE, E_OK, where);
    static const UINT order[] = {SENDER_C, SENDER_D, SENDER_E};
    receive_senders(mbfid, order, HOST_COUNT(order), where);
    host_check_kernel_state();
  }
}

// Deleting a message buffer ends every send wait with E_DLT, with a time limit
// or without, and leaves no sender on the timer queue. It sends nothing, even
// where the first sender leaving would let the next go: B's message fits once
// A is gone.
static void test_tk_del_mbf_releases_every_sender_with_deleted_cause(void) {
  {
    const char *where = "a deleted ring with room behind the first sender";
    ID mbfid;
    ID sender[LEAVING_SENDERS];
    TMO limits[LEAVING_SENDERS];
    only_limited(limits, SENDER_D);
    wait_as_five_senders(&mbfid, sender, limits, where);
    unsigned char before[sizeof(s_guarded)];
    memcpy(before, s_guarded, sizeof(s_guarded));

    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
    for (UINT p = 0; p < LEAVING_SENDERS; ++p) {
      check_sender(sender[p], FALSE, E_DLT, where);
    }
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(before, s_guarded, sizeof(s_guarded),
                                     where);
    TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
    host_check_kernel_state();
  }

  host_reset();
  static const TMO limits[] = {TMO_FEVR, HOST_WAIT_MS, TMO_FEVR};
  const ID other = host_make_task(HOST_LOW_PRIORITY + 2);
  ID mbfid = create_ring(TA_TPRI, 0, RING_MAXMSZ);
  ID sender[HOST_COUNT(limits)];
  for (UINT i = 0; i < HOST_COUNT(limits); ++i) {
    sender[i] = wait_to_send(mbfid, (PRI)(HOST_LOW_PRIORITY - i), i, 50 + i,
                             (INT)i + 1, limits[i]);
  }
  host_check_kernel_state();
  host_set_current(other);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  for (UINT i = 0; i < HOST_COUNT(limits); ++i) {
    check_sender(sender[i], FALSE, E_DLT, "a deleted buffer");
  }
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// The state a message buffer reports.

// The fields of T_RMBF that change with the buffer's state; exinf and maxmsz
// are those of the creation.
typedef struct {
  ID wtsk;
  ID stsk;
  INT msgsz;
  SZ frbufsz;
} mbf_state_t;

static int s_unwritten;

// A packet with a value the kernel never reports in each field, so that a
// field the kernel does not write fails the comparison.
static T_RMBF unwritten_state(void) {
  return (T_RMBF){.exinf = &s_unwritten,
                  .wtsk = -1,
                  .stsk = -1,
                  .msgsz = -1,
                  .frbufsz = -1,
                  .maxmsz = -1};
}

static void assert_unwritten(const T_RMBF *state, const char *where) {
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, state->exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->stsk, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(-1, state->msgsz, where);
  TEST_ASSERT_EQUAL_MESSAGE(-1, state->frbufsz, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(-1, state->maxmsz, where);
}

// Refers to the buffer, checks what it reports, and that the call changed
// nothing: not the kernel, the ring or its guards.
static void check_state(ID mbfid, INT maxmsz, mbf_state_t expected,
                        const char *where) {
  ring_snapshot_t before;
  take_ring_snapshot(&before);
  T_RMBF state = unwritten_state();
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mbf(mbfid, &state), where);
  assert_ring_unchanged(&before, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_extended_info, state.exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(expected.wtsk, state.wtsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(expected.stsk, state.stsk, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected.msgsz, state.msgsz, where);
  TEST_ASSERT_EQUAL_MESSAGE(expected.frbufsz, state.frbufsz, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(maxmsz, state.maxmsz, where);
}

// The checks come in this order: the ID, the packet, the context, and then
// whether the buffer exists. Each row also has every later failure present. A
// refused call writes nothing to the packet and changes nothing.
static void
test_tk_ref_mbf_checks_id_then_packet_then_context_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mbfid;
    BOOL null_packet;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, TRUE, E_ID},
      {"an ID above the limit", CFN_MAX_MBFID + 1, TRUE, TRUE, E_ID},
      {"ID 0 with a packet", 0, FALSE, TRUE, E_ID},
      {"a NULL packet", MISSING, TRUE, TRUE, E_PAR},
      {"a missing buffer in an ISR", MISSING, FALSE, TRUE, E_CTX},
      {"an existing buffer in an ISR", EXISTING, FALSE, TRUE, E_CTX},
      {"a deleted buffer", MISSING, FALSE, FALSE, E_NOEXS},
  };
  run_a_task();
  TEST_ASSERT_EQUAL(EXISTING, create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ));
  TEST_ASSERT_EQUAL(MISSING, create_message_buffer(TA_USERBUF | TA_TFIFO, 64,
                                                   16, s_buffers[0]));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(MISSING));
  send_ok(EXISTING, 1, 5, "a message in the existing buffer");

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    ring_snapshot_t before;
    take_ring_snapshot(&before);
    T_RMBF state = unwritten_state();

    const ER result =
        tk_ref_mbf(rows[i].mbfid, rows[i].null_packet ? NULL : &state);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    assert_ring_unchanged(&before, where);
    assert_unwritten(&state, where);
    if (rows[i].in_isr) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), where);
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

// With no task waiting: msgsz is the size of the oldest message in the ring,
// the one the next receive takes, or 0 when the ring is empty, and frbufsz is
// the bytes free, each message taking its 4-byte size and its body. The ring
// is filled to its last byte (9 + 11 + 12 bytes) and emptied again.
static void
test_tk_ref_mbf_reports_the_oldest_message_and_the_free_bytes(void) {
  run_a_task();
  ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 0, RING_BYTES}, "empty");
  send_ok(mbfid, 1, 5, "the first message");
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 5, RING_BYTES - 9},
              "one message");
  send_ok(mbfid, 2, 7, "the second message");
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 5, RING_BYTES - 20},
              "two messages");
  send_ok(mbfid, 3, RING_MAXMSZ, "the third message");
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 5, 0}, "full");

  receive_ok(mbfid, 1, 5, "the first message");
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 7, 9},
              "after the first receive");
  receive_ok(mbfid, 2, 7, "the second message");
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, RING_MAXMSZ, 20},
              "after the second receive");
  receive_ok(mbfid, 3, RING_MAXMSZ, "the third message");
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 0, RING_BYTES},
              "empty again");
  host_check_kernel_state();
}

// The size of the oldest message is read wherever it starts, also when it is
// split across the end of the ring (1|3, 2|2 and 3|1), and reading it does not
// take the message: the receive after it gets the message whole.
static void test_tk_ref_mbf_reads_the_size_at_every_start(void) {
  enum { MSGSZ = 5 };
  for (INT start = 0; start < RING_BYTES; ++start) {
    char where[32];
    snprintf(where, sizeof(where), "start %d", (int)start);
    host_reset();
    run_a_task();
    ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
    UINT keeper_seed = 0;
    INT keeper_size = 0;
    place_next_write_at(mbfid, start, &keeper_seed, &keeper_size);
    send_ok(mbfid, 7, MSGSZ, where);
    receive_ok(mbfid, keeper_seed, keeper_size, where);

    check_state(mbfid, RING_MAXMSZ,
                (mbf_state_t){0, 0, MSGSZ, RING_BYTES - HEADER_BYTES - MSGSZ},
                where);
    receive_ok(mbfid, 7, MSGSZ, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mbf(mbfid), where);
  }
  host_check_kernel_state();
}

// All 4 bytes of the size, least significant first, each a different nonzero
// value, with the size split 2|2 across the end of the ring (set up as in
// test_tk_snd_and_rcv_mbf_carry_all_four_bytes_of_the_length()).
static void test_tk_ref_mbf_reads_all_four_bytes_of_the_size(void) {
  enum { FIRST = WIDE_MSGSZ - 2, KEEPER = 1 };
  run_a_task();
  ID mbfid = create_message_buffer(TA_USERBUF | TA_TFIFO, WIDE_BYTES,
                                   WIDE_MSGSZ, s_wide_ring);
  memset(s_wide_message, 0x11, WIDE_MSGSZ);
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_wide_message, FIRST, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, send_message(mbfid, 5, KEEPER, TMO_POL));
  TEST_ASSERT_EQUAL_INT(FIRST, tk_rcv_mbf(mbfid, s_wide_received, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK,
                    tk_snd_mbf(mbfid, s_wide_message, WIDE_MSGSZ, TMO_POL));
  receive_ok(mbfid, 5, KEEPER, "the keeper");
  TEST_ASSERT_EQUAL_HEX8(0x05, s_wide_ring[WIDE_BYTES - 2]);
  TEST_ASSERT_EQUAL_HEX8(0x01, s_wide_ring[1]);

  check_state(
      mbfid, WIDE_MSGSZ,
      (mbf_state_t){0, 0, WIDE_MSGSZ, WIDE_BYTES - HEADER_BYTES - WIDE_MSGSZ},
      "a size split 2|2");
  TEST_ASSERT_EQUAL_INT(WIDE_MSGSZ,
                        tk_rcv_mbf(mbfid, s_wide_received, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  host_check_kernel_state();
}

// wtsk is the first task waiting to receive. Receivers wait in the order they
// began, under TA_TPRI too: the second, of a higher priority, is not first.
// While a receiver waits the ring is empty, so msgsz is 0.
static void test_tk_ref_mbf_reports_the_first_waiting_receiver(void) {
  static const struct {
    const char *name;
    ATR mbfatr;
    SZ bufsz;
  } rows[] = {
      {"TA_TFIFO", TA_TFIFO, RING_BYTES},
      {"TA_TPRI", TA_TPRI, RING_BYTES},
      {"a ring of size 0", TA_TFIFO, 0},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID sender = host_make_task(HOST_LOW_PRIORITY + 1);
    ID mbfid = create_ring(rows[i].mbfatr, rows[i].bufsz, RING_MAXMSZ);
    const ID first = wait_to_receive(mbfid, HOST_LOW_PRIORITY, 0, TMO_FEVR);
    const ID second = wait_to_receive(mbfid, HOST_HIGH_PRIORITY, 1, TMO_FEVR);
    host_set_current(sender);

    check_state(mbfid, RING_MAXMSZ, (mbf_state_t){first, 0, 0, rows[i].bufsz},
                where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(first), where);
    check_state(mbfid, RING_MAXMSZ, (mbf_state_t){second, 0, 0, rows[i].bufsz},
                where);
    send_ok(mbfid, 3, 2, where);
    check_received(1, 3, 2, where);
    check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 0, rows[i].bufsz},
                where);
    host_check_kernel_state();
  }
}

// stsk is the first task waiting to send. When the ring is empty, msgsz is the
// size of that sender's message: the next receive takes it straight from the
// sender, also for TMO_POL, and returns that size. That is so with a ring of
// size 0 and with a message larger than the ring. With a message in the ring,
// msgsz is the size of that message. Under TA_TPRI the first sender is the
// one of the highest priority, not the first to begin.
static void
test_tk_ref_mbf_reports_the_first_sender_and_the_message_received_next(void) {
  enum { NONE = -1, SENDER_SEED = 20 };
  typedef struct {
    INT stsk; // The place in rows[].sizes of the first sender, or NONE.
    INT msgsz;
    SZ frbufsz;
  } expected_t;
  static const struct {
    const char *name;
    ATR mbfatr;
    SZ bufsz;
    INT maxmsz;
    INT kept; // The message in the ring before the senders wait, or 0.
    PRI prios[2];
    INT sizes[2];
    expected_t before; // While both wait.
    expected_t after;  // After a TMO_POL receive.
  } rows[] = {
      {"a ring of size 0",
       TA_TFIFO,
       0,
       RING_MAXMSZ,
       0,
       {HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       {RING_MAXMSZ, 3},
       {0, RING_MAXMSZ, 0},
       {1, 3, 0}},
      // The second message fits once the first is taken: 7 of the 8 bytes.
      {"a message larger than the ring",
       TA_TFIFO,
       RING_MAXMSZ,
       LARGE_MAXMSZ,
       0,
       {HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       {LARGE_MAXMSZ, 3},
       {0, LARGE_MAXMSZ, RING_MAXMSZ},
       {NONE, 3, 1}},
      // The first sender needs 20 of the 19 bytes left. Receiving the 9-byte
      // message lets both senders go: 20 + 7 of the 32 bytes.
      {"a message in the ring",
       TA_TFIFO,
       RING_BYTES,
       LARGE_MAXMSZ,
       9,
       {HOST_HIGH_PRIORITY, HOST_HIGH_PRIORITY},
       {LARGE_MAXMSZ, 3},
       {0, 9, RING_BYTES - 13},
       {NONE, LARGE_MAXMSZ, 5}},
      {"TA_TPRI, a later sender of a higher priority",
       TA_TPRI,
       0,
       RING_MAXMSZ,
       0,
       {HOST_LOW_PRIORITY, HOST_HIGH_PRIORITY},
       {RING_MAXMSZ, 3},
       {1, 3, 0},
       {0, RING_MAXMSZ, 0}},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    char where[96];
    host_reset();
    const ID receiver = host_make_task(HOST_LOW_PRIORITY + 1);
    host_set_current(receiver);
    ID mbfid = create_ring(rows[i].mbfatr, rows[i].bufsz, rows[i].maxmsz);
    if (rows[i].kept != 0) {
      send_ok(mbfid, 1, rows[i].kept, rows[i].name);
    }
    ID sender[2];
    for (UINT p = 0; p < 2; ++p) {
      sender[p] = wait_to_send(mbfid, rows[i].prios[p], p, SENDER_SEED + p,
                               rows[i].sizes[p], TMO_FEVR);
    }
    host_set_current(receiver);

    snprintf(where, sizeof(where), "%s, while both wait", rows[i].name);
    const expected_t *b = &rows[i].before;
    check_state(mbfid, rows[i].maxmsz,
                (mbf_state_t){0, sender[b->stsk], b->msgsz, b->frbufsz}, where);
    const UINT seed =
        rows[i].kept != 0 ? 1 : SENDER_SEED + (UINT)rows[i].before.stsk;
    receive_expect(mbfid, seed, b->msgsz, TMO_POL, where);

    snprintf(where, sizeof(where), "%s, after a receive", rows[i].name);
    const expected_t *a = &rows[i].after;
    check_state(mbfid, rows[i].maxmsz,
                (mbf_state_t){0, a->stsk == NONE ? 0 : sender[a->stsk],
                              a->msgsz, a->frbufsz},
                where);
    host_check_kernel_state();
  }
}

// tk_ref_mbf() is not a wait call: the start-up code may call it before the
// first task, and a task with interrupts disabled, which stay disabled.
static void test_tk_ref_mbf_allows_no_current_task_and_task_di(void) {
  ID mbfid = create_ring(TA_TFIFO, RING_BYTES, RING_MAXMSZ);
  check_state(mbfid, RING_MAXMSZ, (mbf_state_t){0, 0, 0, RING_BYTES},
              "no current task");
  run_a_task();
  send_ok(mbfid, 1, 5, "a message");
  UINT intsts = 0;
  DI(intsts);
  T_RMBF state = unwritten_state();
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL_INT(5, state.msgsz);
  TEST_ASSERT_EQUAL(RING_BYTES - 9, state.frbufsz);
  EI(intsts);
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
  RUN_TEST(test_tk_snd_and_rcv_mbf_wrap_length_and_body_at_every_start);
  RUN_TEST(test_tk_snd_and_rcv_mbf_carry_all_four_bytes_of_the_length);
  RUN_TEST(test_tk_snd_mbf_fits_exactly_when_free_space_is_length_and_body);
  RUN_TEST(test_tk_snd_and_rcv_mbf_keep_fifo_order_across_wraps);
  RUN_TEST(test_tk_snd_and_rcv_mbf_that_cannot_finish_at_once_poll_or_wait);
  RUN_TEST(test_tk_snd_and_rcv_mbf_without_wait_succeed_for_every_limit);
  RUN_TEST(test_tk_cre_mbf_starts_a_recreated_ring_empty);
  RUN_TEST(test_tk_snd_and_rcv_mbf_report_errors_in_order_without_changes);
  RUN_TEST(test_tk_snd_mbf_copies_into_a_waiting_receiver_past_the_ring);
  RUN_TEST(test_tk_snd_mbf_serves_receivers_in_arrival_order);
  RUN_TEST(test_tk_snd_mbf_refused_leaves_a_waiting_receiver_waiting);
  RUN_TEST(test_tk_snd_mbf_after_a_receiver_left_keeps_message_in_ring);
  RUN_TEST(test_tk_del_mbf_releases_every_receiver_with_deleted_cause);
  RUN_TEST(test_tk_rcv_mbf_sends_waiting_senders_in_queue_order_while_they_fit);
  RUN_TEST(
      test_tk_snd_mbf_goes_ahead_of_waiting_senders_only_when_it_would_be_first);
  RUN_TEST(test_tk_rcv_mbf_takes_from_a_waiting_sender_past_the_ring);
  RUN_TEST(test_tk_rcv_mbf_refused_leaves_a_waiting_sender_waiting);
  RUN_TEST(test_tk_snd_mbf_first_sender_that_leaves_lets_the_senders_behind_go);
  RUN_TEST(
      test_tk_snd_mbf_late_time_out_of_first_sender_sends_before_later_limits);
  RUN_TEST(test_tk_snd_mbf_sender_that_leaves_behind_the_first_sends_nothing);
  RUN_TEST(test_tk_del_mbf_releases_every_sender_with_deleted_cause);
  RUN_TEST(test_tk_ref_mbf_checks_id_then_packet_then_context_then_existence);
  RUN_TEST(test_tk_ref_mbf_reports_the_oldest_message_and_the_free_bytes);
  RUN_TEST(test_tk_ref_mbf_reads_the_size_at_every_start);
  RUN_TEST(test_tk_ref_mbf_reads_all_four_bytes_of_the_size);
  RUN_TEST(test_tk_ref_mbf_reports_the_first_waiting_receiver);
  RUN_TEST(
      test_tk_ref_mbf_reports_the_first_sender_and_the_message_received_next);
  RUN_TEST(test_tk_ref_mbf_allows_no_current_task_and_task_di);
}
