/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Mailboxes: the attributes tk_cre_mbx() accepts, the order of the tasks that
// wait for a message, and the time limit of a wait that ends early.
//
// TA_DSNAME belongs to a feature the kernel does not have (TK_SUPPORT_DSNAME
// is FALSE); like the other objects, a mailbox refuses it with E_RSATR.
// tk_cre_mbx() used to accept and ignore it. TA_NODISWAI is accepted (see
// test_wait_disable.c).
//
// tk_ref_mbx() reports the extended information, the first waiter and the
// message tk_rcv_mbx() takes next. It refuses an ID outside the table, a NULL
// packet and a missing mailbox, in that order, and a refusal writes nothing.

#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static void test_tk_cre_mbx_refuses_attribute_of_feature_kernel_lacks(void) {
  static const ATR refused[] = {TA_TFIFO | TA_DSNAME,
                                TA_TPRI | TA_MPRI | TA_DSNAME};
  for (UINT i = 0; i < HOST_COUNT(refused); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL(E_RSATR,
                      tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = refused[i]}));
    TEST_ASSERT_TRUE(host_interrupts_enabled());
    host_assert_unchanged(&before, "a refused tk_cre_mbx()");
  }
}

// Three receivers wait on a TA_TPRI mailbox, the one of higher priority in the
// middle. Three messages then go out in the order high, first low, second low.
static void
test_tk_rcv_mbx_serves_priority_queue_receivers_by_priority_then_arrival(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TPRI | TA_MFIFO});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  T_MSG *out[3] = {0};
  const PRI prios[] = {HOST_LOW_PRIORITY, HOST_HIGH_PRIORITY,
                       HOST_LOW_PRIORITY};
  ID receiver[3];
  for (UINT i = 0; i < 3; ++i) {
    receiver[i] = host_make_task(prios[i]);
    host_set_current(receiver[i]);
    HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &out[i], TMO_FEVR));
  }
  host_set_current(host_make_task(HOST_LOW_PRIORITY + 1));

  static T_MSG messages[3];
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(mbxid, &messages[i]));
  }
  const ID expected[] = {receiver[1], receiver[0], receiver[2]};
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(expected[i])->tskstat);
    TEST_ASSERT_EQUAL_PTR(&messages[i],
                          host_tcb(expected[i])->winfo.mailbox.msg);
  }
  host_check_kernel_queues();
}

// The order of the messages of a TA_MPRI mailbox: ascending msgpri (1 is the
// highest priority), and in the order they were sent among equal msgpri. A
// message that goes at the tail takes a shortcut of its own, so the sequences
// mix runs of repeated and rising priorities, which take it, with random ones,
// which go between queued messages.
enum { MAX_MESSAGES = 40, PRIORITIES = 5, SEQUENCES = 300 };

static void
test_tk_snd_mbx_priority_mailbox_delivers_by_priority_then_arrival(void) {
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  static T_MSG_PRI messages[MAX_MESSAGES];

  for (UINT seed = 1; seed <= SEQUENCES; ++seed) {
    char where[32];
    snprintf(where, sizeof(where), "seed %u", seed);
    UINT state = seed;
    ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO | TA_MPRI});
    TEST_ASSERT_GREATER_THAN(0, mbxid);

    UINT length = host_next_random(&state) % (MAX_MESSAGES + 1);
    PRI previous = 1;
    for (UINT i = 0; i < length; ++i) {
      PRI priority = (PRI)(host_next_random(&state) % PRIORITIES + 1);
      if (host_next_random(&state) % 2 != 0) {
        priority = previous + (PRI)(host_next_random(&state) % 2);
        priority = priority > PRIORITIES ? PRIORITIES : priority;
      }
      messages[i].msgpri = priority;
      previous = priority;
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_snd_mbx(mbxid, &messages[i].msgque),
                                where);
    }

    // The model: stable by priority.
    for (PRI priority = 1; priority <= PRIORITIES; ++priority) {
      for (UINT i = 0; i < length; ++i) {
        if (messages[i].msgpri != priority) {
          continue;
        }
        T_MSG *received = NULL;
        TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rcv_mbx(mbxid, &received, TMO_POL),
                                  where);
        TEST_ASSERT_EQUAL_PTR_MESSAGE(&messages[i].msgque, received, where);
      }
    }
    T_MSG *none = NULL;
    TEST_ASSERT_EQUAL_MESSAGE(E_TMOUT, tk_rcv_mbx(mbxid, &none, TMO_POL),
                              where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mbx(mbxid), where);
  }
}

// A TA_MPRI mailbox refuses a message of msgpri 0 (msgpri starts at 1) with
// E_PAR, even when a receiver is waiting: the check comes before the message
// is handed over, so nothing changes and the receiver keeps waiting.
static void
test_tk_snd_mbx_refuses_msgpri_0_on_priority_mailbox_before_receiver(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO | TA_MPRI});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  ID receiver = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(receiver);
  T_MSG *out = NULL;
  HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &out, TMO_FEVR));
  host_set_current(host_make_task(HOST_LOW_PRIORITY));

  static T_MSG_PRI message = {.msgpri = 0};
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_PAR, tk_snd_mbx(mbxid, (T_MSG *)&message));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a refused tk_snd_mbx()");
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(receiver)->tskstat);
  host_check_kernel_state();
}

// Receivers of a TA_TFIFO mailbox get the messages in the order they began to
// wait, not by priority: they arrive here from the lowest priority to the
// highest, which a priority queue would reverse.
static void test_tk_rcv_mbx_serves_fifo_mailbox_receivers_by_arrival(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO | TA_MFIFO});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  T_MSG *out[3] = {0};
  const PRI prios[] = {HOST_LOW_PRIORITY + 1, HOST_LOW_PRIORITY,
                       HOST_HIGH_PRIORITY};
  ID receiver[3];
  for (UINT i = 0; i < 3; ++i) {
    receiver[i] = host_make_task(prios[i]);
    host_set_current(receiver[i]);
    HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &out[i], TMO_FEVR));
  }
  host_set_current(host_make_task(HOST_LOW_PRIORITY + 2));

  static T_MSG messages[3];
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(mbxid, &messages[i]));
    TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(receiver[i])->tskstat);
    TEST_ASSERT_EQUAL_PTR(&messages[i],
                          host_tcb(receiver[i])->winfo.mailbox.msg);
  }
  host_check_kernel_queues();
}

// Each call that ends a receiver's wait before its time limit takes the limit
// away too: the task is neither on the timer queue nor counting ticks, and it
// keeps the cause of the call that ended the wait. The mailbox relies on the
// code that ends every wait for this; it keeps no copy of its own.
typedef struct {
  const char *name;
  ER (*wake)(ID mbxid, ID tskid); // Ends the receiver's wait.
  ER cause; // The wake-up cause the receiver is left with.
} mailbox_wake_t;

static T_MSG s_wake_message;
static ER wake_by_send(ID mbxid, ID tskid) {
  (void)tskid;
  return tk_snd_mbx(mbxid, &s_wake_message);
}
static ER wake_by_delete(ID mbxid, ID tskid) {
  (void)tskid;
  return tk_del_mbx(mbxid);
}
static ER wake_by_release(ID mbxid, ID tskid) {
  (void)mbxid;
  return tk_rel_wai(tskid);
}

static void test_tk_rcv_mbx_wait_ended_early_leaves_no_time_limit(void) {
  static const mailbox_wake_t wakes[] = {
      {"tk_snd_mbx", wake_by_send, E_OK},
      {"tk_del_mbx", wake_by_delete, E_DLT},
      {"tk_rel_wai", wake_by_release, E_RLWAI},
  };
  for (UINT i = 0; i < HOST_COUNT(wakes); ++i) {
    host_reset();
    ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO});
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mbxid, wakes[i].name);
    ID receiver = host_make_task(HOST_HIGH_PRIORITY);
    ID other = host_make_task(HOST_LOW_PRIORITY);
    TCB *tcb = host_tcb(receiver);
    T_MSG *out = NULL;
    host_set_current(receiver);
    HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &out, 50));
    host_set_current(other);
    // A cause no row expects, so a wake that never writes one fails the row.
    tcb->wupcause = E_SYS;

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, wakes[i].wake(mbxid, receiver),
                              wakes[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, tcb->tskstat, wakes[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, tcb->delay_ticks, wakes[i].name);
    TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&tkmc_timer_queue), wakes[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(wakes[i].cause, tcb->wupcause, wakes[i].name);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// Referring to a mailbox.

static int s_extended_info;
static int s_unwritten;
static T_MSG s_unwritten_message;

static ID create_referred_mailbox(ATR mbxatr) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = &s_extended_info, .mbxatr = mbxatr});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  return mbxid;
}

static T_RMBX unwritten_packet(void) {
  return (T_RMBX){
      .exinf = &s_unwritten, .wtsk = -1, .pk_msg = &s_unwritten_message};
}

// Refers to the mailbox and checks the three fields, and that the call
// changed nothing.
static void check_reference(ID mbxid, ID wtsk, const T_MSG *pk_msg,
                            const char *where) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RMBX state = unwritten_packet();
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mbx(mbxid, &state), where);
  host_assert_unchanged(&before, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_extended_info, state.exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(wtsk, state.wtsk, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(pk_msg, state.pk_msg, where);
}

// The checks come in this order: the ID, the packet, and then whether the
// mailbox exists. Each row also has every later failure present. A refused
// call writes nothing to the packet and changes nothing.
static void test_tk_ref_mbx_checks_id_then_packet_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mbxid;
    BOOL null_packet;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, E_ID},
      {"an ID past the table", CFN_MAX_MBXID + 1, TRUE, E_ID},
      {"ID 0 with a packet", 0, FALSE, E_ID},
      {"a NULL packet and a deleted mailbox", MISSING, TRUE, E_PAR},
      {"a NULL packet and an existing mailbox", EXISTING, TRUE, E_PAR},
      {"a deleted mailbox", MISSING, FALSE, E_NOEXS},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(EXISTING, create_referred_mailbox(TA_TFIFO));
  TEST_ASSERT_EQUAL(MISSING, create_referred_mailbox(TA_TFIFO));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbx(MISSING));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    T_RMBX state = unwritten_packet();

    const ER result =
        tk_ref_mbx(rows[i].mbxid, rows[i].null_packet ? NULL : &state);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, rows[i].name);
    host_assert_unchanged(&before, rows[i].name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, state.exinf, rows[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(-1, state.wtsk, rows[i].name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten_message, state.pk_msg,
                                  rows[i].name);
  }
  host_check_kernel_state();
}

// pk_msg is the message tk_rcv_mbx() takes next, whatever the order of the
// queue (send order under TA_MFIFO, message priority under TA_MPRI), and NULL
// once the queue is empty. Each reference is compared with the message the next
// tk_rcv_mbx() then returns. exinf is as created. Start-up code may refer to a
// mailbox before the first task exists, with or without messages queued.
static void test_tk_ref_mbx_reports_the_message_tk_rcv_mbx_takes_next(void) {
  enum { MESSAGES = 4 };
  static const PRI priorities[MESSAGES] = {3, 1, 2, 1};
  static const struct {
    const char *name;
    ATR mbxatr;
    UINT order[MESSAGES]; // Indexes of the messages, in the order they leave.
  } rows[] = {
      {"TA_MFIFO", TA_TFIFO | TA_MFIFO, {0, 1, 2, 3}},
      {"TA_MPRI", TA_TFIFO | TA_MPRI, {1, 3, 2, 0}},
  };
  static T_MSG_PRI messages[MESSAGES];
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mbxid = create_referred_mailbox(rows[i].mbxatr);
    check_reference(mbxid, 0, NULL, where);

    for (UINT m = 0; m < MESSAGES; ++m) {
      messages[m].msgpri = priorities[m];
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_snd_mbx(mbxid, &messages[m].msgque),
                                where);
    }
    check_reference(mbxid, 0, &messages[rows[i].order[0]].msgque, where);

    host_set_current(host_make_task(HOST_LOW_PRIORITY));
    for (UINT step = 0; step < MESSAGES; ++step) {
      T_MSG *const next = &messages[rows[i].order[step]].msgque;
      check_reference(mbxid, 0, next, where);
      T_MSG *received = NULL;
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rcv_mbx(mbxid, &received, TMO_POL),
                                where);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(next, received, where);
    }
    check_reference(mbxid, 0, NULL, where);
    host_check_kernel_state();
  }
}

// wtsk is the task at the head of the wait queue: the first to arrive under
// TA_TFIFO, the one of the highest priority under TA_TPRI. It moves on when
// that task is served or leaves, and is 0 once no task waits. Whenever a task
// waits the queue holds no message, so pk_msg is NULL; a message sent to a
// waiting task goes to it and is not queued, and one sent to a mailbox without
// a waiting task is the one pk_msg reports.
static void
test_tk_ref_mbx_reports_first_waiter_and_no_message_while_tasks_wait(void) {
  static const struct {
    const char *name;
    ATR mbxatr;
    UINT first; // Which of the two receivers (0 or 1) is at the head.
  } rows[] = {
      {"TA_TFIFO", TA_TFIFO | TA_MFIFO, 0},
      {"TA_TPRI", TA_TPRI | TA_MFIFO, 1},
  };
  static T_MSG messages[2];
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mbxid = create_referred_mailbox(rows[i].mbxatr);
    T_MSG *out[2] = {NULL, NULL};

    const ID low = host_make_task(HOST_LOW_PRIORITY);
    host_set_current(low);
    HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &out[0], TMO_FEVR));
    check_reference(mbxid, low, NULL, where);
    const ID high = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(high);
    HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &out[1], TMO_FEVR));
    const ID waiters[] = {low, high};
    const ID first = waiters[rows[i].first];
    const ID second = waiters[1 - rows[i].first];
    check_reference(mbxid, first, NULL, where);

    host_set_current(host_make_task(HOST_LOW_PRIORITY + 1));
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_snd_mbx(mbxid, &messages[0]), where);
    check_reference(mbxid, second, NULL, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(second), where);
    check_reference(mbxid, 0, NULL, where);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_snd_mbx(mbxid, &messages[1]), where);
    check_reference(mbxid, 0, &messages[1], where);
    host_check_kernel_state();
  }
}

void run_mailbox_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mbx_refuses_attribute_of_feature_kernel_lacks);
  RUN_TEST(
      test_tk_rcv_mbx_serves_priority_queue_receivers_by_priority_then_arrival);
  RUN_TEST(test_tk_snd_mbx_priority_mailbox_delivers_by_priority_then_arrival);
  RUN_TEST(
      test_tk_snd_mbx_refuses_msgpri_0_on_priority_mailbox_before_receiver);
  RUN_TEST(test_tk_rcv_mbx_serves_fifo_mailbox_receivers_by_arrival);
  RUN_TEST(test_tk_rcv_mbx_wait_ended_early_leaves_no_time_limit);
  RUN_TEST(test_tk_ref_mbx_checks_id_then_packet_then_existence);
  RUN_TEST(test_tk_ref_mbx_reports_the_message_tk_rcv_mbx_takes_next);
  RUN_TEST(
      test_tk_ref_mbx_reports_first_waiter_and_no_message_while_tasks_wait);
}
