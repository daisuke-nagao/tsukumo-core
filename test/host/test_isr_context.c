/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// A task that outranks the one at HOST_HIGH_PRIORITY.
enum { HIGHER_PRIORITY = HOST_HIGH_PRIORITY - 1 };

static ID s_self;
static host_objects_t s_obj;
static T_MSG s_message;
static UW s_task_stack[256] __attribute__((aligned(16)));

static void never_run(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static void fresh(void) {
  s_self = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(s_self);
  s_obj = host_make_objects();
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(s_obj.flgid, 5));
  s_message = (T_MSG){0};
}

static ER create_task(void) {
  return tk_cre_tsk(&(T_CTSK){.exinf = 0,
                              .tskatr = TA_HLNG | TA_USERBUF,
                              .task = (FP)never_run,
                              .itskpri = HOST_HIGH_PRIORITY,
                              .stksz = sizeof(s_task_stack),
                              .bufptr = s_task_stack});
}
static ER create_sem(void) {
  return tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
}
static ER create_flag(void) {
  return tk_cre_flg(&(T_CFLG){.exinf = 0, .flgatr = TA_WSGL, .iflgptn = 1});
}
static ER create_mailbox(void) {
  return tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO});
}
static ER delete_sem(void) { return tk_del_sem(s_obj.semid); }
static T_RSEM s_rsem;
static ER refer_sem(void) {
  s_rsem = (T_RSEM){.exinf = &s_rsem, .wtsk = -1, .semcnt = -1};
  return tk_ref_sem(s_obj.semid, &s_rsem);
}
static ER delete_mailbox(void) { return tk_del_mbx(s_obj.mbxid); }
static T_RMBX s_rmbx;
static ER refer_mailbox(void) {
  s_rmbx = (T_RMBX){.exinf = &s_rmbx, .wtsk = -1, .pk_msg = &s_message};
  return tk_ref_mbx(s_obj.mbxid, &s_rmbx);
}
static ER clear_flag(void) { return tk_clr_flg(s_obj.flgid, 0); }
static ER delete_flag(void) { return tk_del_flg(s_obj.flgid); }
static T_RFLG s_rflg;
static ER refer_flag(void) {
  s_rflg = (T_RFLG){.exinf = &s_rflg, .wtsk = -1, .flgptn = 0};
  return tk_ref_flg(s_obj.flgid, &s_rflg);
}
static ER send_mailbox(void) { return tk_snd_mbx(s_obj.mbxid, &s_message); }

// What each call left behind, checked after the ISR has been left.
static void check_task_created(ER tskid) {
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, tkmc_tcbs[tskid - 1].tskstat);
}
static void check_sem_created(ER semid) {
  TEST_ASSERT_EQUAL_UINT(semid, tkmc_semcbs[semid - 1].semid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_sem(semid));
}
static void check_flag_created(ER flgid) {
  TEST_ASSERT_EQUAL_UINT(flgid, tkmc_flgcbs[flgid - 1].flgid);
}
static void check_mailbox_created(ER mbxid) {
  TEST_ASSERT_EQUAL_UINT(mbxid, tkmc_mbxcbs[mbxid - 1].mbxid);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbx(mbxid));
}
static void check_sem_deleted(ER result) {
  (void)result;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_sig_sem(s_obj.semid, 1));
}
// host_make_objects() creates the semaphore with no extended information and no
// units.
static void check_sem_referred(ER result) {
  (void)result;
  TEST_ASSERT_NULL(s_rsem.exinf);
  TEST_ASSERT_EQUAL(0, s_rsem.wtsk);
  TEST_ASSERT_EQUAL(0, s_rsem.semcnt);
}
static void check_mailbox_deleted(ER result) {
  (void)result;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_snd_mbx(s_obj.mbxid, &s_message));
}
// host_make_objects() creates the mailbox with no extended information, and
// nothing is queued or waiting.
static void check_mailbox_referred(ER result) {
  (void)result;
  TEST_ASSERT_NULL(s_rmbx.exinf);
  TEST_ASSERT_EQUAL(0, s_rmbx.wtsk);
  TEST_ASSERT_NULL(s_rmbx.pk_msg);
}
static void check_flag_cleared(ER result) {
  (void)result;
  TEST_ASSERT_EQUAL_UINT(0, tkmc_flgcbs[s_obj.flgid - 1].flgptn);
}
static void check_flag_deleted(ER result) {
  (void)result;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_set_flg(s_obj.flgid, 1));
}
// fresh() creates the flag with no extended information and sets bits 0 and 2.
static void check_flag_referred(ER result) {
  (void)result;
  TEST_ASSERT_NULL(s_rflg.exinf);
  TEST_ASSERT_EQUAL(0, s_rflg.wtsk);
  TEST_ASSERT_EQUAL_HEX32(5, s_rflg.flgptn);
}
static void check_message_sent(ER result) {
  (void)result;
  T_MSG *received = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_rcv_mbx(s_obj.mbxid, &received, TMO_POL));
  TEST_ASSERT_EQUAL_PTR(&s_message, received);
}

typedef struct {
  const char *name;
  ER (*call)(void);
  BOOL creates;
  void (*check)(ER result);
} api_case_t;

static const api_case_t s_calls[] = {
    {"tk_cre_tsk", create_task, TRUE, check_task_created},
    {"tk_cre_sem", create_sem, TRUE, check_sem_created},
    {"tk_cre_flg", create_flag, TRUE, check_flag_created},
    {"tk_cre_mbx", create_mailbox, TRUE, check_mailbox_created},
    {"tk_del_sem", delete_sem, FALSE, check_sem_deleted},
    {"tk_ref_sem", refer_sem, FALSE, check_sem_referred},
    {"tk_del_mbx", delete_mailbox, FALSE, check_mailbox_deleted},
    {"tk_ref_mbx", refer_mailbox, FALSE, check_mailbox_referred},
    {"tk_clr_flg", clear_flag, FALSE, check_flag_cleared},
    {"tk_del_flg", delete_flag, FALSE, check_flag_deleted},
    {"tk_ref_flg", refer_flag, FALSE, check_flag_referred},
    {"tk_snd_mbx", send_mailbox, FALSE, check_message_sent},
};

static void
test_isr_context_optional_calls_succeed_and_restore_interrupt_state(void) {
  for (UINT api = 0; api < HOST_COUNT(s_calls); ++api) {
    for (UINT irq = 0; irq < 2; ++irq) {
      host_reset();
      fresh();
      const host_context_t entered = host_enter(TRUE, !irq);
      ER result = s_calls[api].call();
      TEST_ASSERT_TRUE_MESSAGE(tkmc_in_isr(), s_calls[api].name);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(irq, host_interrupts_enabled(),
                                     s_calls[api].name);
      TEST_ASSERT_TRUE_MESSAGE(s_calls[api].creates ? result > E_OK
                                                    : result == E_OK,
                               s_calls[api].name);
      host_leave(entered);
      s_calls[api].check(result);
      host_check_kernel_queues();
    }
  }
}

static void test_tk_snd_mbx_in_isr_keeps_fifo_and_priority_order(void) {
  s_self = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(s_self);
  ID fifo = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO});
  ID priority = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO | TA_MPRI});
  TEST_ASSERT_GREATER_THAN(0, fifo);
  TEST_ASSERT_GREATER_THAN(0, priority);

  static T_MSG fifo_messages[2];
  static T_MSG_PRI priority_messages[4];
  static const PRI priorities[] = {3, 1, 2, 1};
  for (UINT i = 0; i < 4; ++i) {
    priority_messages[i].msgpri = priorities[i];
  }

  tkmc_isr_depth = 1;
  for (UINT i = 0; i < 2; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(fifo, &fifo_messages[i]));
    TEST_ASSERT_TRUE(host_interrupts_enabled());
  }
  for (UINT i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(priority, &priority_messages[i].msgque));
    TEST_ASSERT_TRUE(host_interrupts_enabled());
  }
  TEST_ASSERT_TRUE(tkmc_in_isr());
  tkmc_isr_depth = 0;

  T_MSG *received = NULL;
  for (UINT i = 0; i < 2; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rcv_mbx(fifo, &received, TMO_POL));
    TEST_ASSERT_EQUAL_PTR(&fifo_messages[i], received);
  }
  const UINT order[] = {1, 3, 2, 0};
  for (UINT i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rcv_mbx(priority, &received, TMO_POL));
    TEST_ASSERT_EQUAL_PTR(&priority_messages[order[i]].msgque, received);
  }
  host_check_kernel_queues();
}

static void test_tk_snd_mbx_in_isr_wakes_waiter_and_defers_its_switch(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO});
  ID receiver = host_make_task(HIGHER_PRIORITY);
  host_set_current(receiver);
  T_MSG *received = NULL;
  HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &received, TMO_FEVR));

  ID sender = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(sender);
  static T_MSG message;
  // A value no wake writes, so a wake that skips the cause fails below.
  tkmc_tcbs[receiver - 1].wupcause = E_SYS;
  host_snapshot_t before;
  host_take_snapshot(&before);
  tkmc_isr_depth = 1;
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(mbxid, &message));
  TEST_ASSERT_TRUE(tkmc_in_isr());
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL_PTR(&tkmc_tcbs[sender - 1], current);
  TEST_ASSERT_EQUAL_PTR(&tkmc_tcbs[receiver - 1], next);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, tkmc_tcbs[receiver - 1].tskstat);
  TEST_ASSERT_EQUAL(E_OK, tkmc_tcbs[receiver - 1].wupcause);
  TEST_ASSERT_EQUAL_PTR(&message, tkmc_tcbs[receiver - 1].winfo.mailbox.msg);
  host_snapshot_t after;
  host_take_snapshot(&after);
  TEST_ASSERT_EQUAL_UINT(before.switch_requests + 1, after.switch_requests);
  tkmc_isr_depth = 0;
  TEST_ASSERT_FALSE(tkmc_in_isr());
  TEST_ASSERT_EQUAL_PTR(&tkmc_tcbs[receiver - 1], next);
  host_check_kernel_queues();
}

void run_isr_context_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_isr_context_optional_calls_succeed_and_restore_interrupt_state);
  RUN_TEST(test_tk_snd_mbx_in_isr_keeps_fifo_and_priority_order);
  RUN_TEST(test_tk_snd_mbx_in_isr_wakes_waiter_and_defers_its_switch);
}
