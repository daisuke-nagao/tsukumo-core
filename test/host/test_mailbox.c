/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Mailboxes: the attributes tk_cre_mbx() accepts, the order of the tasks that
// wait for a message, and the time limit of a wait that ends early.
//
// TA_DSNAME and TA_NODISWAI belong to features the kernel does not have
// (TK_SUPPORT_DSNAME and TK_SUPPORT_DISWAI are FALSE); like the other objects,
// a mailbox refuses them with E_RSATR. tk_cre_mbx() used to accept and ignore
// them.

#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static void test_tk_cre_mbx_refuses_attributes_of_features_kernel_lacks(void) {
  static const ATR refused[] = {TA_TFIFO | TA_DSNAME, TA_TFIFO | TA_NODISWAI};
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

void run_mailbox_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mbx_refuses_attributes_of_features_kernel_lacks);
  RUN_TEST(
      test_tk_rcv_mbx_serves_priority_queue_receivers_by_priority_then_arrival);
  RUN_TEST(test_tk_snd_mbx_priority_mailbox_delivers_by_priority_then_arrival);
  RUN_TEST(
      test_tk_snd_mbx_refuses_msgpri_0_on_priority_mailbox_before_receiver);
  RUN_TEST(test_tk_rcv_mbx_serves_fifo_mailbox_receivers_by_arrival);
  RUN_TEST(test_tk_rcv_mbx_wait_ended_early_leaves_no_time_limit);
}
