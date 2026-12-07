/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of message buffers from a task: creating and deleting them (tk_cre_mbf,
// tk_del_mbf), sending and receiving without waits (tk_snd_mbf, tk_rcv_mbf),
// receive and send waits, and the state (tk_ref_mbf). The PC unit tests check
// every refusal and the queues; these cases check that the calls work on the
// target: 32-bit addresses, a ring at an odd address, and the size, bytes and
// causes a receiving or sending task sees. Calls from a real interrupt handler
// are checked by the task-context-isr suite.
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

// Receive waits. A receiver of a higher priority than the case starts at once
// and waits; whatever ends its wait lets it run before the call that ended it
// returns to the case. It records what tk_rcv_mbf() returned and leaves the
// checks to the case.
enum {
  WAITING_RECEIVER_PRIORITY = TEST_CASE_PRIORITY - 1,
  WAIT_MAX_MESSAGE = 16,
  RECEIVED_BYTES = WAIT_MAX_MESSAGE + 4,
  RECEIVE_LIMIT_MS = 30,
  NOT_RETURNED = -999,
};
_Static_assert(WAITING_RECEIVER_PRIORITY < TEST_CASE_PRIORITY,
               "the receiver must start, and resume, before the case goes on");

typedef struct {
  ID mbfid;
  volatile INT result;
  UB bytes[RECEIVED_BYTES];
} receiver_t;

static UB wait_ring[WAIT_MAX_MESSAGE];

static ID create_wait_buffer(SZ bufsz) {
  ID mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                  .bufsz = bufsz,
                                  .maxmsz = WAIT_MAX_MESSAGE,
                                  .bufptr = wait_ring});
  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  return mbfid;
}

static void waiting_receiver(void *arg) {
  receiver_t *r = arg;
  r->result = tk_rcv_mbf(r->mbfid, r->bytes, TMO_FEVR);
  test_checkpoint();
}

// Starts a receiver on mbfid, and checks that it waits.
static ID start_receiver(receiver_t *r, ID mbfid) {
  r->mbfid = mbfid;
  r->result = NOT_RETURNED;
  for (UINT i = 0; i < sizeof(r->bytes); ++i) {
    r->bytes[i] = UNWRITTEN;
  }
  ID tskid = test_spawn(waiting_receiver, WAITING_RECEIVER_PRIORITY, r);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(tskid));
  TEST_ASSERT_EQUAL_INT(NOT_RETURNED, r->result);
  return tskid;
}

// A task that waits to receive gets the message a send copies to it, whether
// the ring could hold it or not: a ring with room, a ring of size 0 (the
// receive comes first, the send hands over) and a message larger than the
// ring. tk_rcv_mbf() returns the size, and nothing past it is written. The
// send is a poll, which succeeds because the receiver waits.
static void message_buffer_waiting_receiver_gets_message_a_send_copies(void) {
  static const struct {
    SZ bufsz;
    INT msgsz;
  } rows[] = {
      {sizeof(wait_ring), 5},
      {0, WAIT_MAX_MESSAGE},
      {sizeof(wait_ring) / 2, WAIT_MAX_MESSAGE},
  };
  for (UINT row = 0; row < sizeof(rows) / sizeof(rows[0]); ++row) {
    static receiver_t r;
    ID mbfid = create_wait_buffer(rows[row].bufsz);
    start_receiver(&r, mbfid);

    UB sent[WAIT_MAX_MESSAGE];
    for (INT i = 0; i < rows[row].msgsz; ++i) {
      sent[i] = (UB)(row * 17U + (UINT)i * 5U + 2U);
    }
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, sent, rows[row].msgsz, TMO_POL));
    test_join_expect(row + 1);
    TEST_ASSERT_EQUAL_INT(rows[row].msgsz, r.result);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(sent, r.bytes, rows[row].msgsz);
    for (UINT i = (UINT)rows[row].msgsz; i < sizeof(r.bytes); ++i) {
      TEST_ASSERT_EQUAL_HEX8(UNWRITTEN, r.bytes[i]);
    }
    UB none[WAIT_MAX_MESSAGE];
    TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(mbfid, none, TMO_POL));
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  }
}

// A receive wait that ends without a message returns why, and writes nothing:
// E_TMOUT when its limit runs out, E_RLWAI after tk_rel_wai(), E_DLT when the
// buffer is deleted.
static void message_buffer_receive_wait_ends_without_message(void) {
  UB bytes[RECEIVED_BYTES];
  for (UINT i = 0; i < sizeof(bytes); ++i) {
    bytes[i] = UNWRITTEN;
  }
  ID mbfid = create_wait_buffer(sizeof(wait_ring));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(mbfid, bytes, RECEIVE_LIMIT_MS));
  for (UINT i = 0; i < sizeof(bytes); ++i) {
    TEST_ASSERT_EQUAL_HEX8(UNWRITTEN, bytes[i]);
  }

  static receiver_t released;
  ID tskid = start_receiver(&released, mbfid);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(tskid));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_RLWAI, released.result);

  static receiver_t deleted;
  start_receiver(&deleted, mbfid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_INT(E_DLT, deleted.result);

  for (UINT i = 0; i < sizeof(bytes); ++i) {
    TEST_ASSERT_EQUAL_HEX8(UNWRITTEN, released.bytes[i]);
    TEST_ASSERT_EQUAL_HEX8(UNWRITTEN, deleted.bytes[i]);
  }
}

// Send waits. A sender of a higher priority than the case starts at once and
// waits; whatever ends its wait lets it run before the call that ended it
// returns to the case. It sends from its own buffer, which the kernel reads
// only when it passes the message on, and records what tk_snd_mbf() returned.
enum {
  WAITING_SENDER_PRIORITY = TEST_CASE_PRIORITY - 1,
  // A message that, with its size, fills wait_ring.
  FILLING_MESSAGE = sizeof(wait_ring) - 4,
  SEND_LIMIT_MS = 30,
};
_Static_assert(WAITING_SENDER_PRIORITY < TEST_CASE_PRIORITY,
               "the sender must start, and resume, before the case goes on");

typedef struct {
  ID mbfid;
  INT msgsz;
  TMO tmout;
  volatile ER result;
  UB bytes[WAIT_MAX_MESSAGE];
} sender_t;

static void waiting_sender(void *arg) {
  sender_t *s = arg;
  s->result = tk_snd_mbf(s->mbfid, s->bytes, s->msgsz, s->tmout);
  test_checkpoint();
}

static UB sent_byte(UINT seed, INT i) {
  return (UB)(seed * 29U + (UINT)i * 3U + 1U);
}

// Starts a sender of msgsz bytes of the message of seed on mbfid, with tmout,
// and checks that it waits.
static ID start_sender(sender_t *s, ID mbfid, INT msgsz, UINT seed, TMO tmout) {
  s->mbfid = mbfid;
  s->msgsz = msgsz;
  s->tmout = tmout;
  s->result = NOT_RETURNED;
  for (INT i = 0; i < msgsz; ++i) {
    s->bytes[i] = sent_byte(seed, i);
  }
  ID tskid = test_spawn(waiting_sender, WAITING_SENDER_PRIORITY, s);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(tskid));
  TEST_ASSERT_EQUAL_INT(NOT_RETURNED, s->result);
  return tskid;
}

// Receives a message with TMO_POL and checks that it is msgsz bytes of the
// message of seed.
static void receive_message_of(ID mbfid, UINT seed, INT msgsz) {
  UB got[RECEIVED_BYTES];
  TEST_ASSERT_EQUAL_INT(msgsz, tk_rcv_mbf(mbfid, got, TMO_POL));
  for (INT i = 0; i < msgsz; ++i) {
    TEST_ASSERT_EQUAL_HEX8(sent_byte(seed, i), got[i]);
  }
}

// A task that waits to send returns E_OK once a receive takes its message:
// into a full ring, which a receive frees; and straight from the sender, in a
// ring of size 0 (the send comes first, the receive takes it over) and for a
// message larger than the ring. The receives are polls, which succeed because
// the sender waits, and the message arrives whole.
static void
message_buffer_waiting_sender_returns_once_its_message_is_taken(void) {
  static const struct {
    SZ bufsz;
    BOOL full; // The ring holds a message of FILLING_MESSAGE bytes first.
    INT msgsz;
  } rows[] = {
      {sizeof(wait_ring), TRUE, 5},
      {0, FALSE, WAIT_MAX_MESSAGE},
      {sizeof(wait_ring) / 2, FALSE, WAIT_MAX_MESSAGE},
  };
  for (UINT row = 0; row < sizeof(rows) / sizeof(rows[0]); ++row) {
    static sender_t s;
    ID mbfid = create_wait_buffer(rows[row].bufsz);
    if (rows[row].full) {
      UB filling[FILLING_MESSAGE];
      for (INT i = 0; i < FILLING_MESSAGE; ++i) {
        filling[i] = sent_byte(0, i);
      }
      TEST_ASSERT_EQUAL(E_OK,
                        tk_snd_mbf(mbfid, filling, FILLING_MESSAGE, TMO_POL));
    }
    start_sender(&s, mbfid, rows[row].msgsz, row + 1, TMO_FEVR);

    if (rows[row].full) {
      receive_message_of(mbfid, 0, FILLING_MESSAGE);
      test_join_expect(row + 1);
      TEST_ASSERT_EQUAL_INT(E_OK, s.result);
      receive_message_of(mbfid, row + 1, rows[row].msgsz);
    } else {
      receive_message_of(mbfid, row + 1, rows[row].msgsz);
      test_join_expect(row + 1);
      TEST_ASSERT_EQUAL_INT(E_OK, s.result);
    }
    UB none[WAIT_MAX_MESSAGE];
    TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(mbfid, none, TMO_POL));
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  }
}

// A send wait that ends without the message sent returns why, and the message
// never reaches the ring: E_TMOUT when its limit runs out, E_RLWAI after
// tk_rel_wai(), E_DLT when the buffer is deleted.
static void message_buffer_send_wait_ends_without_sending(void) {
  UB filling[FILLING_MESSAGE];
  for (INT i = 0; i < FILLING_MESSAGE; ++i) {
    filling[i] = sent_byte(0, i);
  }
  ID mbfid = create_wait_buffer(sizeof(wait_ring));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, filling, FILLING_MESSAGE, TMO_POL));
  UB late = sent_byte(9, 0);
  TEST_ASSERT_EQUAL(E_TMOUT, tk_snd_mbf(mbfid, &late, 1, SEND_LIMIT_MS));

  static sender_t released;
  ID tskid = start_sender(&released, mbfid, 1, 1, TMO_FEVR);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(tskid));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_RLWAI, released.result);

  receive_message_of(mbfid, 0, FILLING_MESSAGE);
  UB none[WAIT_MAX_MESSAGE];
  TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(mbfid, none, TMO_POL));

  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, filling, FILLING_MESSAGE, TMO_POL));
  static sender_t deleted;
  start_sender(&deleted, mbfid, 1, 2, TMO_FEVR);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  test_join_expect(2);
  TEST_ASSERT_EQUAL_INT(E_DLT, deleted.result);
}

// A sender behind a first one that leaves without its message sent returns
// E_OK with no receive, as soon as its message fits: the first one's time
// limit runs out, or tk_rel_wai() ends its wait. The ring has 8 bytes left
// after a message of 4: too few for the first sender's 8, enough for the 2 of
// the sender behind it.
static void
message_buffer_sender_behind_a_first_that_leaves_sends_at_once(void) {
  enum { KEPT_MESSAGE = 4, FIRST_MESSAGE = 8, BEHIND_MESSAGE = 2 };
  _Static_assert(SIZE_BYTES + FIRST_MESSAGE >
                     sizeof(wait_ring) - (SIZE_BYTES + KEPT_MESSAGE),
                 "the first sender's message must not fit beside the kept one");
  _Static_assert(SIZE_BYTES + BEHIND_MESSAGE <=
                     sizeof(wait_ring) - (SIZE_BYTES + KEPT_MESSAGE),
                 "the message behind must fit beside the kept one");
  static const BOOL time_out[] = {TRUE, FALSE};
  for (UINT row = 0; row < sizeof(time_out) / sizeof(time_out[0]); ++row) {
    UB kept[KEPT_MESSAGE];
    for (INT i = 0; i < KEPT_MESSAGE; ++i) {
      kept[i] = sent_byte(0, i);
    }
    ID mbfid = create_wait_buffer(sizeof(wait_ring));
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, kept, KEPT_MESSAGE, TMO_POL));
    static sender_t first;
    static sender_t behind;
    ID first_id = start_sender(&first, mbfid, FIRST_MESSAGE, 1,
                               time_out[row] ? SEND_LIMIT_MS : TMO_FEVR);
    start_sender(&behind, mbfid, BEHIND_MESSAGE, 2, TMO_FEVR);

    if (!time_out[row]) {
      // Both senders outrank the case, so both have run before tk_rel_wai()
      // returns to it.
      TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(first_id));
      TEST_ASSERT_EQUAL_INT(E_OK, behind.result);
    }
    test_join_expect(2 * (row + 1));
    TEST_ASSERT_EQUAL_INT(time_out[row] ? E_TMOUT : E_RLWAI, first.result);
    TEST_ASSERT_EQUAL_INT(E_OK, behind.result);

    receive_message_of(mbfid, 0, KEPT_MESSAGE);
    receive_message_of(mbfid, 2, BEHIND_MESSAGE);
    UB none[WAIT_MAX_MESSAGE];
    TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(mbfid, none, TMO_POL));
    TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  }
}

// Refers to the state of mbfid and checks every field of it; maxmsz is that of
// create_wait_buffer().
static void expect_state(ID mbfid, void *exinf, ID wtsk, ID stsk, INT msgsz,
                         SZ frbufsz) {
  T_RMBF state = {.exinf = NULL,
                  .wtsk = -1,
                  .stsk = -1,
                  .msgsz = -1,
                  .frbufsz = -1,
                  .maxmsz = -1};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_PTR(exinf, state.exinf);
  TEST_ASSERT_EQUAL(wtsk, state.wtsk);
  TEST_ASSERT_EQUAL(stsk, state.stsk);
  TEST_ASSERT_EQUAL_INT(msgsz, state.msgsz);
  TEST_ASSERT_EQUAL(frbufsz, state.frbufsz);
  TEST_ASSERT_EQUAL_INT(WAIT_MAX_MESSAGE, state.maxmsz);
}

// tk_ref_mbf() as a task sees it on the target: the exinf of the creation,
// the size of the next message, in the ring or that of the waiting sender,
// whose message is larger than the ring, the ID of a waiting receiver or
// sender, and the free bytes of the ring.
static void
message_buffer_state_names_the_waiting_task_and_the_next_message(void) {
  // The sender's message is larger than the ring, and of a size none of the
  // other fields has.
  enum { RING_MESSAGE = 5, HANDED_MESSAGE = 2, SENDER_MESSAGE = 13 };
  static int extended_info;
  ID mbfid = tk_cre_mbf(&(T_CMBF){.exinf = &extended_info,
                                  .mbfatr = TA_TFIFO | TA_USERBUF,
                                  .bufsz = sizeof(wait_ring),
                                  .maxmsz = WAIT_MAX_MESSAGE,
                                  .bufptr = wait_ring});
  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  expect_state(mbfid, &extended_info, 0, 0, 0, sizeof(wait_ring));

  UB message[WAIT_MAX_MESSAGE];
  for (INT i = 0; i < RING_MESSAGE; ++i) {
    message[i] = sent_byte(3, i);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, message, RING_MESSAGE, TMO_POL));
  expect_state(mbfid, &extended_info, 0, 0, RING_MESSAGE,
               sizeof(wait_ring) - (SIZE_BYTES + RING_MESSAGE));
  receive_message_of(mbfid, 3, RING_MESSAGE);

  static receiver_t r;
  ID receiver_id = start_receiver(&r, mbfid);
  expect_state(mbfid, &extended_info, receiver_id, 0, 0, sizeof(wait_ring));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, message, HANDED_MESSAGE, TMO_POL));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(HANDED_MESSAGE, r.result);

  static sender_t s;
  _Static_assert(SIZE_BYTES + SENDER_MESSAGE > sizeof(wait_ring) &&
                     SENDER_MESSAGE <= WAIT_MAX_MESSAGE,
                 "the sender's message must be larger than the ring");
  ID sender_id = start_sender(&s, mbfid, SENDER_MESSAGE, 4, TMO_FEVR);
  expect_state(mbfid, &extended_info, 0, sender_id, SENDER_MESSAGE,
               sizeof(wait_ring));
  receive_message_of(mbfid, 4, SENDER_MESSAGE);
  test_join_expect(2);
  TEST_ASSERT_EQUAL_INT(E_OK, s.result);
  expect_state(mbfid, &extended_info, 0, 0, 0, sizeof(wait_ring));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
}

static const test_case_t cases[] = {
    CASE(message_buffer_deleted_id_reports_no_object),
    CASE(message_buffer_slots_run_out_and_come_back_on_delete),
    CASE(message_buffer_task_with_interrupts_disabled_creates_and_deletes),
    CASE(message_buffer_ring_splits_sizes_and_bodies_at_its_end),
    CASE(message_buffer_passes_messages_of_odd_sizes_between_tasks),
    CASE(message_buffer_waiting_receiver_gets_message_a_send_copies),
    CASE(message_buffer_receive_wait_ends_without_message),
    CASE(message_buffer_waiting_sender_returns_once_its_message_is_taken),
    CASE(message_buffer_send_wait_ends_without_sending),
    CASE(message_buffer_sender_behind_a_first_that_leaves_sends_at_once),
    CASE(message_buffer_state_names_the_waiting_task_and_the_next_message),
};
TEST_SUITE_MAIN("message-buffer", cases, 5000)
