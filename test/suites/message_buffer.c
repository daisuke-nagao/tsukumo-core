/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of message buffers from a task: creating and deleting them (tk_cre_mbf,
// tk_del_mbf), and sending and receiving without waits (tk_snd_mbf,
// tk_rcv_mbf). The PC unit tests check every refusal; these cases check that
// the calls work on the target: 32-bit addresses, a ring at an odd address,
// and the size and bytes a receiving task sees. Calls from a real interrupt
// handler are checked by the task-context-isr suite.
//
// Every case deletes the buffers it creates. A case that stops at a failed
// assert leaves them behind, and the kernel has CFN_MAX_MBFID.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { BUFFER_BYTES = 64, MAX_MESSAGE_BYTES = 16 };

static UB buffers[CFN_MAX_MBFID][BUFFER_BYTES];

static ID create_buffer(UINT slot) {
  return tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                              .bufsz = sizeof(buffers[slot]),
                              .maxmsz = MAX_MESSAGE_BYTES,
                              .bufptr = buffers[slot]});
}

// Deleting an ID makes it E_NOEXS, and creation still works after it. Which
// ID a creation reuses is checked by the slot case below.
static void message_buffer_deleted_id_reports_no_object(void) {
  ID mbfid = create_buffer(0);
  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mbf(mbfid));

  ID again = create_buffer(0);
  TEST_ASSERT_GREATER_THAN(E_OK, again);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(again));
}

// Every slot can be in use at once; one more is E_LIMIT, and a deleted slot's
// ID is the one the next creation gets.
static void message_buffer_slots_run_out_and_come_back_on_delete(void) {
  ID ids[CFN_MAX_MBFID];
  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    ids[i] = create_buffer(i);
    TEST_ASSERT_GREATER_THAN(E_OK, ids[i]);
    for (UINT j = 0; j < i; ++j) {
      TEST_ASSERT_NOT_EQUAL(ids[j], ids[i]);
    }
  }
  TEST_ASSERT_EQUAL(E_LIMIT, create_buffer(0));

  enum { FREED = CFN_MAX_MBFID / 2 };
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(ids[FREED]));
  TEST_ASSERT_EQUAL(ids[FREED], create_buffer(FREED));

  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(ids[i]));
  }
}

// Only an interrupt handler is refused: a task may create and delete with
// interrupts disabled, and the calls leave them disabled.
static void
message_buffer_task_with_interrupts_disabled_creates_and_deletes(void) {
  UINT intsts;
  DI(intsts);
  ID mbfid = create_buffer(0);
  BOOL off_after_create = !test_irq_enabled();
  ER deleted = mbfid > 0 ? tk_del_mbf(mbfid) : E_SYS;
  BOOL off_after_delete = !test_irq_enabled();
  EI(intsts);

  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  TEST_ASSERT_TRUE(off_after_create);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_TRUE(off_after_delete);
}

// A ring of an odd size at an odd address, and messages of odd sizes: the
// positions travel round the ring so that the 4-byte size is split 1|3, 2|2
// and 3|1 at its end, and bodies are split too. The kernel copies bytes one at
// a time, so no access may trap on the odd address.
enum {
  RING_BYTES = 23,
  RING_MAX_MESSAGE = 7,
  RING_MESSAGES = 92,
  SIZE_BYTES = 4,
  RECEIVER_PRIORITY = 5,
  UNWRITTEN = 0xc3,
  GUARD = 0x5a,
};
_Static_assert(RECEIVER_PRIORITY > TEST_CASE_PRIORITY,
               "the receiver must run only when the case sleeps");

// A guard byte on each side of the ring.
static UB odd_ring[1 + RING_BYTES + 1] __attribute__((aligned(4)));
static UB *const ring = odd_ring + 1;

static INT message_size(UINT n) { return (INT)(2 * (n % 4) + 1); }
static UB message_byte(UINT n, INT i) { return (UB)(n * 31U + (UINT)i + 1U); }

static ID create_ring(void) {
  odd_ring[0] = GUARD;
  odd_ring[1 + RING_BYTES] = GUARD;
  ID mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                  .bufsz = RING_BYTES,
                                  .maxmsz = RING_MAX_MESSAGE,
                                  .bufptr = ring});
  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  return mbfid;
}

static ER send_numbered(ID mbfid, UINT n) {
  UB bytes[RING_MAX_MESSAGE];
  for (INT i = 0; i < message_size(n); ++i) {
    bytes[i] = message_byte(n, i);
  }
  return tk_snd_mbf(mbfid, bytes, message_size(n), TMO_POL);
}

// Receives with a poll and checks that message n came back whole, and that
// nothing past its size was written.
static void receive_numbered(ID mbfid, UINT n) {
  UB bytes[RING_MAX_MESSAGE + 1];
  for (UINT i = 0; i < sizeof(bytes); ++i) {
    bytes[i] = UNWRITTEN;
  }
  TEST_ASSERT_EQUAL_INT(message_size(n), tk_rcv_mbf(mbfid, bytes, TMO_POL));
  for (INT i = 0; i < message_size(n); ++i) {
    TEST_ASSERT_EQUAL_HEX8(message_byte(n, i), bytes[i]);
  }
  for (UINT i = (UINT)message_size(n); i < sizeof(bytes); ++i) {
    TEST_ASSERT_EQUAL_HEX8(UNWRITTEN, bytes[i]);
  }
}

// One task sends message n and then receives message n - 1, so the ring is
// never empty and the positions follow from the sizes alone. After each send
// the size must be in the ring where the model says, least significant byte
// first, and the case counts where the end of the ring fell.
static void message_buffer_ring_splits_sizes_and_bodies_at_its_end(void) {
  ID mbfid = create_ring();
  UINT split_size[SIZE_BYTES] = {0};
  UINT split_body = 0;
  UINT write = 0;
  for (UINT n = 0; n < RING_MESSAGES; ++n) {
    TEST_ASSERT_EQUAL(E_OK, send_numbered(mbfid, n));
    const UINT before_end = RING_BYTES - write;
    if (before_end < SIZE_BYTES) {
      ++split_size[before_end];
    } else if (before_end > SIZE_BYTES &&
               before_end < SIZE_BYTES + (UINT)message_size(n)) {
      ++split_body;
    }
    for (UINT i = 0; i < SIZE_BYTES; ++i) {
      TEST_ASSERT_EQUAL_HEX8((UB)((UINT)message_size(n) >> (8 * i)),
                             ring[(write + i) % RING_BYTES]);
    }
    for (INT i = 0; i < message_size(n); ++i) {
      TEST_ASSERT_EQUAL_HEX8(message_byte(n, i),
                             ring[(write + SIZE_BYTES + (UINT)i) % RING_BYTES]);
    }
    write = (write + SIZE_BYTES + (UINT)message_size(n)) % RING_BYTES;
    if (n > 0) {
      receive_numbered(mbfid, n - 1);
    }
  }
  receive_numbered(mbfid, RING_MESSAGES - 1);
  UB unused[RING_MAX_MESSAGE];
  TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(mbfid, unused, TMO_POL));
  TEST_ASSERT_EQUAL_HEX8(GUARD, odd_ring[0]);
  TEST_ASSERT_EQUAL_HEX8(GUARD, odd_ring[1 + RING_BYTES]);
  for (UINT k = 1; k < SIZE_BYTES; ++k) {
    TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, split_size[k],
                                          "a split of the size never happened");
  }
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, split_body,
                                        "a split of a body never happened");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
}

static volatile ID s_shared_mbf;

// Receives the numbered messages in order, polling and sleeping a tick while
// the ring is empty.
static void receiver(void *arg) {
  (void)arg;
  for (UINT n = 0; n < RING_MESSAGES; ++n) {
    UB bytes[RING_MAX_MESSAGE + 1];
    INT got;
    while ((got = tk_rcv_mbf(s_shared_mbf, bytes, TMO_POL)) == E_TMOUT) {
      TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
    }
    TEST_ASSERT_EQUAL_INT(message_size(n), got);
    for (INT i = 0; i < got; ++i) {
      TEST_ASSERT_EQUAL_HEX8(message_byte(n, i), bytes[i]);
    }
  }
  test_checkpoint();
}

// Two tasks: the case sends, sleeping a tick while the ring is full, and a
// lower-priority task receives. The receiver sees every message in order,
// with its size. The ring empties between rounds, so whether messages cross its
// end here depends on the kernel; the single-task case above proves the splits.
static void message_buffer_passes_messages_of_odd_sizes_between_tasks(void) {
  s_shared_mbf = create_ring();
  test_spawn(receiver, RECEIVER_PRIORITY, NULL);
  for (UINT n = 0; n < RING_MESSAGES; ++n) {
    ER ercd;
    while ((ercd = send_numbered(s_shared_mbf, n)) == E_TMOUT) {
      TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
    }
    TEST_ASSERT_EQUAL(E_OK, ercd);
  }
  test_join_expect(1);
  TEST_ASSERT_EQUAL_HEX8(GUARD, odd_ring[0]);
  TEST_ASSERT_EQUAL_HEX8(GUARD, odd_ring[1 + RING_BYTES]);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(s_shared_mbf));
}

static const test_case_t cases[] = {
    CASE(message_buffer_deleted_id_reports_no_object),
    CASE(message_buffer_slots_run_out_and_come_back_on_delete),
    CASE(message_buffer_task_with_interrupts_disabled_creates_and_deletes),
    CASE(message_buffer_ring_splits_sizes_and_bodies_at_its_end),
    CASE(message_buffer_passes_messages_of_odd_sizes_between_tasks),
};
TEST_SUITE_MAIN("message-buffer", cases, 5000)
