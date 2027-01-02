/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Which task the kernel chooses to run next, after calls that fill, empty and
// reorder the ready queues.

#include <stdio.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static void assert_chosen(ID expected) {
  TEST_ASSERT_EQUAL_PTR(host_tcb(expected), tkmc_get_highest_priority_task());
  host_check_kernel_state();
}

static ID make_running(PRI prio) {
  const ID tskid = host_make_task(prio);
  host_set_current(tskid);
  return tskid;
}

static void test_ready_queue_every_priority_alone_is_chosen(void) {
  for (PRI prio = 1; prio <= CFN_MAX_PRI; ++prio) {
    host_reset();
    assert_chosen(host_make_task(prio));
  }
}

static void test_ready_queue_rotation_moves_the_choice_to_the_next_peer(void) {
  const ID a = make_running(CFN_MAX_PRI);
  const ID b = host_make_task(CFN_MAX_PRI);
  const ID c = host_make_task(CFN_MAX_PRI);
  const ID expected[] = {b, c, a};
  for (UINT i = 0; i < HOST_COUNT(expected); ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_rot_rdq(CFN_MAX_PRI));
    assert_chosen(expected[i]);
  }
}

static void
test_ready_queue_an_emptied_level_hands_the_choice_down_and_back(void) {
  const ID a = make_running(CFN_MAX_PRI);
  const ID b = host_make_task(3);
  const ID c = host_make_task(8);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(b));
  assert_chosen(c);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(c));
  assert_chosen(a);
  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(b));
  assert_chosen(b);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(b));
  assert_chosen(a);
  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(c));
  assert_chosen(c);
}

static void test_ready_queue_a_level_with_a_peer_left_stays_chosen(void) {
  make_running(CFN_MAX_PRI);
  const ID b = host_make_task(3);
  const ID d = host_make_task(3);
  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(b));
  assert_chosen(d);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(d, 9));
  assert_chosen(d);
}

// The expected priority comes from the states that tk_ref_tsk() reports, not
// from the ready queues.
static void
test_ready_queue_the_choice_is_right_after_any_sequence_of_calls(void) {
  enum { SUSPEND, RESUME, CHANGE_PRIORITY, ROTATE, RESTART, CALLS };
  static const char *const names[] = {"tk_sus_tsk", "tk_frsm_tsk", "tk_chg_pri",
                                      "tk_rot_rdq", "tk_ter_tsk, tk_sta_tsk"};
  ID tasks[9] = {make_running(CFN_MAX_PRI)};
  for (UINT i = 1; i < HOST_COUNT(tasks); ++i) {
    tasks[i] = host_make_task((PRI)(1 + i * 5 % CFN_MAX_PRI));
  }

  UINT state = 1;
  for (UINT step = 0; step < 2000; ++step) {
    const UINT call = host_next_random(&state) % CALLS;
    const ID target =
        tasks[1 + host_next_random(&state) % (HOST_COUNT(tasks) - 1)];
    const PRI prio = (PRI)(1 + host_next_random(&state) % CFN_MAX_PRI);
    char what[64];
    snprintf(what, sizeof(what), "step %u: %s", step, names[call]);

    // The fake machine fails a test that fills its access log.
    host_log_count = 0;

    ER ercd = E_SYS;
    switch (call) {
    case SUSPEND:
      ercd = tk_sus_tsk(target);
      break;
    case RESUME:
      ercd = tk_frsm_tsk(target);
      break;
    case CHANGE_PRIORITY:
      ercd = tk_chg_pri(target, prio);
      break;
    case ROTATE:
      ercd = tk_rot_rdq(prio);
      break;
    case RESTART:
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ter_tsk(target), what);
      ercd = tk_sta_tsk(target, 0);
      break;
    }
    TEST_ASSERT_TRUE_MESSAGE(ercd == E_OK || ercd == E_OBJ || ercd == E_QOVR,
                             what);

    PRI highest = CFN_MAX_PRI;
    for (UINT i = 1; i < HOST_COUNT(tasks); ++i) {
      const T_RTSK packet = host_refer(tasks[i]);
      if (packet.tskstat == TTS_RDY && packet.tskpri < highest) {
        highest = packet.tskpri;
      }
    }
    const TCB *const chosen = tkmc_get_highest_priority_task();
    TEST_ASSERT_NOT_NULL_MESSAGE(chosen, what);
    TEST_ASSERT_EQUAL_MESSAGE(highest, chosen->tskpri, what);
    host_check_kernel_state();
  }
}

void run_ready_queue_tests(void);
void run_ready_queue_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_ready_queue_every_priority_alone_is_chosen);
  RUN_TEST(test_ready_queue_rotation_moves_the_choice_to_the_next_peer);
  RUN_TEST(test_ready_queue_an_emptied_level_hands_the_choice_down_and_back);
  RUN_TEST(test_ready_queue_a_level_with_a_peer_left_stays_chosen);
  RUN_TEST(test_ready_queue_the_choice_is_right_after_any_sequence_of_calls);
}
