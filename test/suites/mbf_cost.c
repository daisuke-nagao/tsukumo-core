/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// How long a message buffer call keeps interrupts disabled. tk_snd_mbf() and
// tk_rcv_mbf() copy the message one byte at a time with interrupts off, so
// the section grows with the message. The kernel promises the budget
// (BUDGET_INSTRUCTIONS, as for qemu-mailbox-cost and qemu-timer-cost) for
// messages of up to PROMISED_MESSAGE bytes; a larger message keeps interrupts
// off for longer. A receive that also sends the messages of waiting senders is
// promised it under the conditions of the last case. The guest's
// retired-instruction counter gives the length: with interrupts disabled
// throughout, the count between two reads around a call is the length of the
// section.
//
// Each call is measured where the message lies in the ring in one of three
// ways: in one piece, with its 4-byte size split at the end of the ring, and
// with its body split there. One message cannot have both split. Before the
// measured send the case checks where the ring's next write is; after it,
// that the size went there; after the measured receive, the bytes. A call
// that took another path would otherwise pass for the wrong reason.

#include <tk/tkernel.h>
#include <unity.h>

#include "cost.h"
#include "message_buffer.h"
#include "runner.h"
#include "task.h"

enum {
  // The longest message the budget is promised for. See
  // docs/developer/notes/mbf-di-budget.md.
  PROMISED_MESSAGE = 256,
  RING_BYTES = 1024,
  SIZE_BYTES = 4,
  KEEPER = 1,
  // Where the measured message starts in the ring.
  START_IN_ONE_PIECE = 100,
  START_SIZE_SPLIT = RING_BYTES - 2,
  START_BODY_SPLIT = RING_BYTES - SIZE_BYTES - PROMISED_MESSAGE / 2,
};

static UB s_ring[RING_BYTES];
static UB s_message[RING_BYTES];
static UB s_received[RING_BYTES];

// The ring starts filled with 0xff, which is no byte of any size the cases
// check, so a size found in it was written by the case that looks for it.
static ID create_ring(void) {
  for (UINT i = 0; i < RING_BYTES; ++i) {
    s_ring[i] = 0xff;
  }
  ID mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                  .bufsz = RING_BYTES,
                                  .maxmsz = RING_BYTES - SIZE_BYTES,
                                  .bufptr = s_ring});
  TEST_ASSERT_GREATER_THAN(E_OK, mbfid);
  return mbfid;
}

static UB size_byte(INT size, UINT i) { return (UB)((UINT)size >> (8 * i)); }

static BOOL size_is_at(UINT position, INT size) {
  for (UINT i = 0; i < SIZE_BYTES; ++i) {
    if (s_ring[(position + i) % RING_BYTES] != size_byte(size, i)) {
      return FALSE;
    }
  }
  return TRUE;
}

// Leaves one message of KEEPER bytes in the ring, ending at start, so that the
// next message is written at start. The ring is not empty afterwards, so an
// implementation that moves its positions back to 0 when the ring empties
// ends up at the same place.
static void place_next_write_at(ID mbfid, UINT start) {
  const UINT keeper_at =
      (start + RING_BYTES - SIZE_BYTES - KEEPER) % RING_BYTES;
  const INT filler = (INT)keeper_at - SIZE_BYTES;
  if (keeper_at != 0) {
    TEST_ASSERT_GREATER_THAN_INT(0, filler);
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_message, filler, TMO_POL));
  }
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_message, KEEPER, TMO_POL));
  if (keeper_at != 0) {
    TEST_ASSERT_EQUAL_INT(filler, tk_rcv_mbf(mbfid, s_received, TMO_POL));
  }
  TEST_ASSERT_TRUE_MESSAGE(size_is_at(keeper_at, KEEPER),
                           "the keeper is not where the case put it");
}

// Waits for a tick edge, so that no tick handler runs inside the measurement
// that follows: the next tick is 10 ms, far more than any call here, away.
static void start_on_a_tick_edge(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(1));
}

typedef struct {
  UW send;
  UW receive;
} cost_t;

// The instructions of one send and one receive of a message of size bytes
// written at start.
static cost_t measure(UINT start, INT size) {
  ID mbfid = create_ring();
  place_next_write_at(mbfid, start);
  for (INT i = 0; i < size; ++i) {
    s_message[i] = (UB)(i * 7 + 3);
  }

  start_on_a_tick_edge();
  UW before = test_instret();
  ER sent = tk_snd_mbf(mbfid, s_message, size, TMO_POL);
  cost_t cost = {.send = test_instret() - before};
  TEST_ASSERT_EQUAL(E_OK, sent);
  TEST_ASSERT_TRUE_MESSAGE(size_is_at(start, size),
                           "the measured send wrote somewhere else");

  TEST_ASSERT_EQUAL_INT(KEEPER, tk_rcv_mbf(mbfid, s_received, TMO_POL));
  for (INT i = 0; i < size; ++i) {
    s_received[i] = (UB)~s_message[i];
  }
  start_on_a_tick_edge();
  before = test_instret();
  INT received = tk_rcv_mbf(mbfid, s_received, TMO_POL);
  cost.receive = test_instret() - before;
  TEST_ASSERT_EQUAL_INT(size, received);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(s_message, s_received, size);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(mbfid));
  return cost;
}

static void report(const char *label, const char *call, UW used) {
  UnityPrint("mbf-cost: ");
  UnityPrint(label);
  UnityPrint(": ");
  UnityPrint(call);
  UnityPrint(" of ");
  UnityPrintNumberUnsigned(PROMISED_MESSAGE);
  UnityPrint(" bytes took ");
  UnityPrintNumberUnsigned(used);
  UnityPrint(" of ");
  UnityPrintNumberUnsigned(BUDGET_INSTRUCTIONS);
  UnityPrint(" budgeted instructions");
  UNITY_PRINT_EOL();
}

static void check(const char *label, UINT start) {
  cost_t cost = measure(start, PROMISED_MESSAGE);
  report(label, "tk_snd_mbf", cost.send);
  report(label, "tk_rcv_mbf", cost.receive);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, cost.send,
                                        "minstret does not count");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, cost.receive,
                                        "minstret does not count");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(BUDGET_INSTRUCTIONS, cost.send,
                                         "the send is over the budget");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(BUDGET_INSTRUCTIONS, cost.receive,
                                         "the receive is over the budget");
}

static void mbf_message_in_one_piece_stays_within_budget(void) {
  check("in one piece", START_IN_ONE_PIECE);
}

static void mbf_message_with_split_size_stays_within_budget(void) {
  check("size split", START_SIZE_SPLIT);
}

static void mbf_message_with_split_body_stays_within_budget(void) {
  check("body split", START_BODY_SPLIT);
}

// The copy is what grows: a message of one byte and one of PROMISED_MESSAGE
// bytes give the cost of a byte, which the report line shows. A copy that does
// not grow with the message did not copy it.
static void mbf_cost_grows_with_message_size(void) {
  cost_t one = measure(START_IN_ONE_PIECE, 1);
  cost_t full = measure(START_IN_ONE_PIECE, PROMISED_MESSAGE);
  TEST_ASSERT_GREATER_THAN_UINT(one.send, full.send);
  TEST_ASSERT_GREATER_THAN_UINT(one.receive, full.receive);
  UnityPrint("mbf-cost: each byte took about ");
  UnityPrintNumberUnsigned((full.send - one.send) / (PROMISED_MESSAGE - 1));
  UnityPrint(" instructions to send and ");
  UnityPrintNumberUnsigned((full.receive - one.receive) /
                           (PROMISED_MESSAGE - 1));
  UnityPrint(" to receive");
  UNITY_PRINT_EOL();
}

// A send to a task that waits to receive copies the message straight into the
// task's buffer, in a ring with room and in one of size 0 alike. The receiver
// has a lower priority than the case, so the send makes it ready without
// switching to it, and the count is the send alone. The ring is checked to be
// untouched after the send, and the receiver's size and bytes after it ran, so
// a send that went through the ring fails.
enum {
  RECEIVER_PRIORITY = TEST_CASE_PRIORITY + 1,
  RING_FILL = 0xff,
  NOT_RETURNED = -999,
};
_Static_assert(RECEIVER_PRIORITY > TEST_CASE_PRIORITY,
               "the send must not switch to the receiver");

static ID s_waiting_mbf;
static volatile INT s_waiting_result;

static void receiver(void *arg) {
  (void)arg;
  s_waiting_result = tk_rcv_mbf(s_waiting_mbf, s_received, TMO_FEVR);
  test_checkpoint();
}

static UW measure_send_to_receiver(SZ bufsz) {
  for (UINT i = 0; i < RING_BYTES; ++i) {
    s_ring[i] = RING_FILL;
  }
  s_waiting_mbf = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                       .bufsz = bufsz,
                                       .maxmsz = RING_BYTES - SIZE_BYTES,
                                       .bufptr = s_ring});
  TEST_ASSERT_GREATER_THAN(E_OK, s_waiting_mbf);
  for (INT i = 0; i < PROMISED_MESSAGE; ++i) {
    s_message[i] = (UB)(i * 7 + 3);
    s_received[i] = (UB)~s_message[i];
  }
  s_waiting_result = NOT_RETURNED;
  ID tskid = test_spawn(receiver, RECEIVER_PRIORITY, NULL);

  start_on_a_tick_edge();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, test_task_state(tskid),
                                 "the receiver does not wait");
  UW before = test_instret();
  ER sent = tk_snd_mbf(s_waiting_mbf, s_message, PROMISED_MESSAGE, TMO_POL);
  UW used = test_instret() - before;
  TEST_ASSERT_EQUAL(E_OK, sent);
  for (UINT i = 0; i < RING_BYTES; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(RING_FILL, s_ring[i],
                                   "the measured send wrote to the ring");
  }

  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(PROMISED_MESSAGE, s_waiting_result);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(s_message, s_received, PROMISED_MESSAGE);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(s_waiting_mbf));
  return used;
}

static void check_send_to_receiver(const char *label, SZ bufsz) {
  UW used = measure_send_to_receiver(bufsz);
  report(label, "tk_snd_mbf", used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, used, "minstret does not count");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(BUDGET_INSTRUCTIONS, used,
                                         "the send is over the budget");
}

static void mbf_send_to_waiting_receiver_stays_within_budget(void) {
  check_send_to_receiver("to a waiting receiver", RING_BYTES);
}

static void mbf_handover_in_buffer_of_size_0_stays_within_budget(void) {
  check_send_to_receiver("to a waiting receiver, size 0", 0);
}

// A receive from a buffer whose ring is empty while a task waits to send takes
// the message straight from the sender: in a ring too small for the message,
// and in one of size 0, where the send came first. The sender has a lower
// priority than the case and waits before the measurement; the receive makes
// it ready without switching to it. The ring is checked to be untouched, and
// the sender's result after it ran.
enum {
  SENDER_PRIORITY = TEST_CASE_PRIORITY + 1,
  SMALL_RING_BYTES = 16,
};
_Static_assert(SENDER_PRIORITY > TEST_CASE_PRIORITY,
               "the receive must not switch to a sender");
_Static_assert(PROMISED_MESSAGE > SMALL_RING_BYTES - SIZE_BYTES,
               "the message must not fit the small ring");

static void sender(void *arg) {
  (void)arg;
  s_waiting_result =
      tk_snd_mbf(s_waiting_mbf, s_message, PROMISED_MESSAGE, TMO_FEVR);
  test_checkpoint();
}

static UW measure_receive_from_sender(SZ bufsz) {
  for (UINT i = 0; i < RING_BYTES; ++i) {
    s_ring[i] = RING_FILL;
  }
  s_waiting_mbf = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                       .bufsz = bufsz,
                                       .maxmsz = RING_BYTES - SIZE_BYTES,
                                       .bufptr = s_ring});
  TEST_ASSERT_GREATER_THAN(E_OK, s_waiting_mbf);
  for (INT i = 0; i < PROMISED_MESSAGE; ++i) {
    s_message[i] = (UB)(i * 7 + 3);
    s_received[i] = (UB)~s_message[i];
  }
  s_waiting_result = NOT_RETURNED;
  ID tskid = test_spawn(sender, SENDER_PRIORITY, NULL);

  start_on_a_tick_edge();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, test_task_state(tskid),
                                 "the sender does not wait");
  UW before = test_instret();
  INT received = tk_rcv_mbf(s_waiting_mbf, s_received, TMO_POL);
  UW used = test_instret() - before;
  TEST_ASSERT_EQUAL_INT(PROMISED_MESSAGE, received);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(s_message, s_received, PROMISED_MESSAGE);
  for (UINT i = 0; i < RING_BYTES; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(
        RING_FILL, s_ring[i], "the measured receive went through the ring");
  }

  test_join_expect(1);
  TEST_ASSERT_EQUAL_INT(E_OK, s_waiting_result);
  TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(s_waiting_mbf, s_received, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(s_waiting_mbf));
  return used;
}

static void check_receive_from_sender(const char *label, SZ bufsz) {
  UW used = measure_receive_from_sender(bufsz);
  report(label, "tk_rcv_mbf", used);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, used, "minstret does not count");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(BUDGET_INSTRUCTIONS, used,
                                         "the receive is over the budget");
}

static void mbf_receive_from_waiting_sender_stays_within_budget(void) {
  check_receive_from_sender("from a waiting sender", SMALL_RING_BYTES);
}

static void
mbf_handover_from_sender_in_buffer_of_size_0_stays_within_budget(void) {
  check_receive_from_sender("from a waiting sender, size 0", 0);
}

// A receive that frees room in the ring then sends the messages of the waiting
// senders into it, as many as fit, so its section grows with the number of
// senders it sends. The budget is promised for this case: a receive of
// PROMISED_MESSAGE bytes from a ring of CHAIN_RING_BYTES (maxmsz
// CHAIN_MAXMSZ) that holds only that message, while CHAIN_SENDERS tasks wait
// to send CHAIN_MESSAGE bytes each. None fits beside the long message, and all
// of them fit the ring the receive empties: CHAIN_MESSAGE is the longest
// message for which they do. See docs/developer/notes/mbf-di-budget.md.
//
// The kernel lets CFN_MAX_TSKID - 2 tasks wait to send while a task receives:
// all but the idle task and the receiver. CHAIN_SENDERS is one fewer, as the
// runner of this suite takes a task too; the per-sender count that the case
// reports gives the cost of the one more.
//
// Each sender costs the same: the case measures the receive with 1 sender,
// with 2 and with CHAIN_SENDERS, and requires the senders after the second to
// cost on average no more than the second did and SLACK_PER_SENDER, so that a
// walk over the queue for each sender (a cost that grows with the square of
// the senders) fails. One case takes 1 + 2 + CHAIN_SENDERS tasks, as many as
// the runner keeps for a case.
enum {
  CHAIN_SENDERS = CFN_MAX_TSKID - 3,
  CHAIN_MESSAGE = 5,
  CHAIN_RING_BYTES = CHAIN_SENDERS * (SIZE_BYTES + CHAIN_MESSAGE),
  CHAIN_MAXMSZ = PROMISED_MESSAGE,
  // A sender that wraps at the end of the ring costs a few instructions more.
  SLACK_PER_SENDER = 8,
  NOT_WOKEN = 0xffffffffu,
};
_Static_assert(CHAIN_RING_BYTES >= SIZE_BYTES + PROMISED_MESSAGE,
               "the ring must hold the long message");
_Static_assert(CHAIN_RING_BYTES - (SIZE_BYTES + PROMISED_MESSAGE) <
                   SIZE_BYTES + CHAIN_MESSAGE,
               "no sender may fit beside the long message");
// Senders of one byte more would need more than the largest ring in which none
// of them fits beside the long message.
_Static_assert(CHAIN_SENDERS *(SIZE_BYTES + CHAIN_MESSAGE + 1) >
                   2 * SIZE_BYTES + PROMISED_MESSAGE + CHAIN_MESSAGE,
               "CHAIN_MESSAGE must be the longest message all senders send");

typedef struct {
  UB bytes[CHAIN_MESSAGE];
  volatile ER result;
  volatile UINT woke_as;
} chain_sender_t;

static UB s_chain_ring[CHAIN_RING_BYTES];
static chain_sender_t s_chain[CHAIN_SENDERS];
static volatile UINT s_woken;

static void chain_sender(void *arg) {
  chain_sender_t *s = arg;
  s->result = tk_snd_mbf(s_waiting_mbf, s->bytes, CHAIN_MESSAGE, TMO_FEVR);
  s->woke_as = s_woken++;
  test_checkpoint();
}

// Lets senders wait behind the long message, checks that they wait in the
// order they began, measures the receive, and then checks that it sent every
// sender's message, in that order, and woke them in it. The case reached
// checkpoints before this call.
static UW measure_receive_sending(UINT senders, UINT checkpoints) {
  s_waiting_mbf = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                       .bufsz = CHAIN_RING_BYTES,
                                       .maxmsz = CHAIN_MAXMSZ,
                                       .bufptr = s_chain_ring});
  TEST_ASSERT_GREATER_THAN(E_OK, s_waiting_mbf);
  for (INT i = 0; i < PROMISED_MESSAGE; ++i) {
    s_message[i] = (UB)(i * 7 + 3);
    s_received[i] = (UB)~s_message[i];
  }
  TEST_ASSERT_EQUAL(
      E_OK, tk_snd_mbf(s_waiting_mbf, s_message, PROMISED_MESSAGE, TMO_POL));
  s_woken = 0;
  ID ids[CHAIN_SENDERS];
  for (UINT i = 0; i < senders; ++i) {
    for (UINT b = 0; b < CHAIN_MESSAGE; ++b) {
      s_chain[i].bytes[b] = (UB)(i * 13U + b + 1U);
    }
    s_chain[i].result = NOT_RETURNED;
    s_chain[i].woke_as = NOT_WOKEN;
    ids[i] = test_spawn(chain_sender, SENDER_PRIORITY, &s_chain[i]);
  }

  // The senders run while the case sleeps, and wait.
  start_on_a_tick_edge();
  tkmc_list_head *queue = &tkmc_mbfcbs[s_waiting_mbf - 1].send_queue;
  tkmc_list_head *pos = queue->next;
  for (UINT i = 0; i < senders; ++i, pos = pos->next) {
    TEST_ASSERT_TRUE_MESSAGE(pos != queue, "a sender does not wait");
    TEST_ASSERT_EQUAL_MESSAGE(
        ids[i], tkmc_list_entry(pos, TCB, winfo.wait_queue)->tskid,
        "the senders wait out of order");
  }
  TEST_ASSERT_TRUE_MESSAGE(pos == queue, "a task the case did not make waits");

  UW before = test_instret();
  INT received = tk_rcv_mbf(s_waiting_mbf, s_received, TMO_POL);
  UW used = test_instret() - before;
  TEST_ASSERT_EQUAL_INT(PROMISED_MESSAGE, received);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(s_message, s_received, PROMISED_MESSAGE);

  test_join_expect(checkpoints + senders);
  for (UINT i = 0; i < senders; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, s_chain[i].result);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(i, s_chain[i].woke_as,
                                   "the senders woke out of order");
    TEST_ASSERT_EQUAL_INT(CHAIN_MESSAGE,
                          tk_rcv_mbf(s_waiting_mbf, s_received, TMO_POL));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(s_chain[i].bytes, s_received, CHAIN_MESSAGE);
  }
  TEST_ASSERT_EQUAL(E_TMOUT, tk_rcv_mbf(s_waiting_mbf, s_received, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(s_waiting_mbf));
  return used;
}

static void report_per_sender(const char *which, UW used) {
  UnityPrint("mbf-cost: ");
  UnityPrint(which);
  UnityPrint(" took about ");
  UnityPrintNumberUnsigned(used);
  UnityPrint(" instructions");
  UNITY_PRINT_EOL();
}

static void mbf_receive_sending_most_waiting_senders_stays_within_budget(void) {
  UW one = measure_receive_sending(1, 0);
  UW two = measure_receive_sending(2, 1);
  UW most = measure_receive_sending(CHAIN_SENDERS, 1 + 2);
  report("to 1 waiting sender", "tk_rcv_mbf", one);
  report("to the most waiting senders", "tk_rcv_mbf", most);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(one, two, "a sender costs nothing");
  const UW second = two - one;
  report_per_sender("the second sender", second);
  report_per_sender("each later sender", (most - two) / (CHAIN_SENDERS - 2));
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
      (CHAIN_SENDERS - 2) * (second + SLACK_PER_SENDER), most - two,
      "a sender costs more the more senders wait");
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(BUDGET_INSTRUCTIONS, most,
                                         "the receive is over the budget");
}

static const test_case_t s_cases[] = {
    CASE(mbf_message_in_one_piece_stays_within_budget),
    CASE(mbf_message_with_split_size_stays_within_budget),
    CASE(mbf_message_with_split_body_stays_within_budget),
    CASE(mbf_cost_grows_with_message_size),
    CASE(mbf_send_to_waiting_receiver_stays_within_budget),
    CASE(mbf_handover_in_buffer_of_size_0_stays_within_budget),
    CASE(mbf_receive_from_waiting_sender_stays_within_budget),
    CASE(mbf_handover_from_sender_in_buffer_of_size_0_stays_within_budget),
    CASE(mbf_receive_sending_most_waiting_senders_stays_within_budget),
};

TEST_SUITE_MAIN("mbf-cost", s_cases, 20000)
