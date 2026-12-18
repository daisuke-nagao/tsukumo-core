/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The debugger's queue calls: td_sem_que() and the seven calls like it list
// the tasks that wait for an object, from the head of its wait queue, and
// td_rdy_que() lists the tasks that can run at one priority. The tests make
// tasks wait with the calls an application uses and read the queues as a
// debugger does.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum {
  MAX_LIST = 40,
  SENTINEL = 0x7777,
  WAITERS = 3,
  DECOY_PRIORITY = 8,
  BUFFERS = 3
};

// A scene makes three objects of a kind, each with its own buffer.
static _Alignas(16) unsigned char s_mbf[BUFFERS][64];
static _Alignas(16) unsigned char s_mpf[BUFFERS][64];
static _Alignas(16) unsigned char s_mpl[BUFFERS][256];
static UINT s_buffer;
static unsigned char s_text[16];
static unsigned char s_received[16];
static UINT s_flgptn;
static T_MSG *s_msg;
static void *s_block;
static void *s_held[2];

// One kind of object with a wait queue: how to make it (in the order of
// arrival or of priority), what the holder does so that the next call of a task
// has to wait, that call, the queue call, the call of the other queue of the
// object if it has two, and how many objects the table holds.
typedef struct {
  const char *name;
  INT (*que)(ID, ID[], INT);
  INT (*other_que)(ID, ID[], INT);
  ID (*create)(BOOL by_priority);
  ER (*remove)(ID);
  void (*prepare)(ID);
  void (*wait)(ID);
  ID limit;
  BOOL fifo_only; // The queue ignores TA_TPRI (the receive queue of a buffer).
} kind_t;

static ATR order(BOOL by_priority) { return by_priority ? TA_TPRI : TA_TFIFO; }
static UINT next_buffer(void) { return s_buffer++ % BUFFERS; }

static ID create_sem(BOOL by_priority) {
  return tk_cre_sem(
      &(T_CSEM){.sematr = order(by_priority), .isemcnt = 0, .maxsem = 5});
}
static ID create_flg(BOOL by_priority) {
  return tk_cre_flg(&(T_CFLG){.flgatr = TA_WMUL | order(by_priority)});
}
static ID create_mbx(BOOL by_priority) {
  return tk_cre_mbx(&(T_CMBX){.mbxatr = TA_MFIFO | order(by_priority)});
}
static ID create_mtx(BOOL by_priority) {
  return tk_cre_mtx(&(T_CMTX){.mtxatr = order(by_priority)});
}
static ID create_mbf(BOOL by_priority) {
  return tk_cre_mbf(&(T_CMBF){.mbfatr = TA_USERBUF | order(by_priority),
                              .bufsz = sizeof s_mbf[0],
                              .maxmsz = sizeof s_text,
                              .bufptr = s_mbf[next_buffer()]});
}
static ID create_mpf(BOOL by_priority) {
  return tk_cre_mpf(&(T_CMPF){.mpfatr = TA_USERBUF | order(by_priority),
                              .mpfcnt = 2,
                              .blfsz = 16,
                              .bufptr = s_mpf[next_buffer()]});
}
static ID create_mpl(BOOL by_priority) {
  return tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF | order(by_priority),
                              .mplsz = sizeof s_mpl[0],
                              .bufptr = s_mpl[next_buffer()]});
}

static void prepare_nothing(ID id) { (void)id; }
static void prepare_mtx(ID id) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_loc_mtx(id, TMO_FEVR));
}
// A buffer that holds three messages of the size the waiters send.
static void prepare_smbf(ID id) {
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_snd_mbf(id, s_text, sizeof s_text, TMO_POL));
  }
}
static void prepare_mpf(ID id) {
  for (UINT i = 0; i < HOST_COUNT(s_held); ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_get_mpf(id, &s_held[i], TMO_POL));
  }
}
static void prepare_mpl(ID id) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_mpl(id, 200, &s_held[0], TMO_POL));
}

static void wait_sem(ID id) { HOST_EXPECT_WAIT(tk_wai_sem(id, 1, TMO_FEVR)); }
static void wait_flg(ID id) {
  HOST_EXPECT_WAIT(tk_wai_flg(id, 1, TWF_ORW, &s_flgptn, TMO_FEVR));
}
static void wait_mbx(ID id) {
  HOST_EXPECT_WAIT(tk_rcv_mbx(id, &s_msg, TMO_FEVR));
}
static void wait_mtx(ID id) { HOST_EXPECT_WAIT(tk_loc_mtx(id, TMO_FEVR)); }
static void wait_smbf(ID id) {
  HOST_EXPECT_WAIT(tk_snd_mbf(id, s_text, sizeof s_text, TMO_FEVR));
}
static void wait_rmbf(ID id) {
  HOST_EXPECT_WAIT(tk_rcv_mbf(id, s_received, TMO_FEVR));
}
static void wait_mpf(ID id) {
  HOST_EXPECT_WAIT(tk_get_mpf(id, &s_block, TMO_FEVR));
}
static void wait_mpl(ID id) {
  HOST_EXPECT_WAIT(tk_get_mpl(id, 100, &s_block, TMO_FEVR));
}

static const kind_t kinds[] = {
    {"td_sem_que", td_sem_que, NULL, create_sem, tk_del_sem, prepare_nothing,
     wait_sem, CFN_MAX_SEMID, FALSE},
    {"td_flg_que", td_flg_que, NULL, create_flg, tk_del_flg, prepare_nothing,
     wait_flg, CFN_MAX_FLGID, FALSE},
    {"td_mbx_que", td_mbx_que, NULL, create_mbx, tk_del_mbx, prepare_nothing,
     wait_mbx, CFN_MAX_MBXID, FALSE},
    {"td_mtx_que", td_mtx_que, NULL, create_mtx, tk_del_mtx, prepare_mtx,
     wait_mtx, CFN_MAX_MTXID, FALSE},
    {"td_smbf_que", td_smbf_que, td_rmbf_que, create_mbf, tk_del_mbf,
     prepare_smbf, wait_smbf, CFN_MAX_MBFID, FALSE},
    {"td_rmbf_que", td_rmbf_que, td_smbf_que, create_mbf, tk_del_mbf,
     prepare_nothing, wait_rmbf, CFN_MAX_MBFID, TRUE},
    {"td_mpf_que", td_mpf_que, NULL, create_mpf, tk_del_mpf, prepare_mpf,
     wait_mpf, CFN_MAX_MPFID, FALSE},
    {"td_mpl_que", td_mpl_que, NULL, create_mpl, tk_del_mpl, prepare_mpl,
     wait_mpl, CFN_MAX_MPLID, FALSE},
};

// The priorities of the three waiters in the order they arrive: the one that
// arrives second outranks the others, so the queue of an object that orders by
// priority differs from the order of arrival.
static const PRI waiter_priority[WAITERS] = {6, 4, 5};

typedef struct {
  ID object;
  ID holder;
  ID waiter[WAITERS]; // In the order of arrival.
  ID decoy[2];        // Objects of the kind with an ID below and above object.
  ID decoy_waiter[2]; // The one task that waits for each decoy.
} scene_t;

// An object of the kind with WAITERS tasks waiting for it, two more objects of
// the kind that one task waits for each, and a task of the highest priority,
// the holder, running.
static scene_t make_scene(const kind_t *kind, BOOL by_priority) {
  host_reset();
  s_buffer = 0;
  scene_t scene;
  memset(&scene, 0, sizeof scene);
  scene.decoy[0] = kind->create(by_priority);
  scene.object = kind->create(by_priority);
  scene.decoy[1] = kind->create(by_priority);
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, scene.decoy[0], kind->name);
  TEST_ASSERT_GREATER_THAN_MESSAGE(scene.decoy[0], scene.object, kind->name);
  TEST_ASSERT_GREATER_THAN_MESSAGE(scene.object, scene.decoy[1], kind->name);
  scene.holder = host_make_task(2);
  host_set_current(scene.holder);
  kind->prepare(scene.decoy[0]);
  kind->prepare(scene.object);
  kind->prepare(scene.decoy[1]);
  for (UINT i = 0; i < WAITERS; ++i) {
    scene.waiter[i] = host_make_task(waiter_priority[i]);
    host_set_current(scene.waiter[i]);
    kind->wait(scene.object);
  }
  for (UINT d = 0; d < 2; ++d) {
    scene.decoy_waiter[d] = host_make_task(DECOY_PRIORITY);
    host_set_current(scene.decoy_waiter[d]);
    kind->wait(scene.decoy[d]);
  }
  host_set_current(scene.holder);
  return scene;
}

// The waiters in the order of the wait queue.
static void expected_order(const scene_t *scene, BOOL by_priority,
                           ID expected[WAITERS]) {
  if (by_priority) {
    expected[0] = scene->waiter[1];
    expected[1] = scene->waiter[2];
    expected[2] = scene->waiter[0];
  } else {
    memcpy(expected, scene->waiter, sizeof(ID) * WAITERS);
  }
}

// The tasks that wait are listed from the head of the queue: in the order of
// arrival for an object that orders so, and by priority for one that does. The
// receive queue of a message buffer is in the order of arrival whatever the
// attribute says.
static void
test_a_queue_lists_the_waiting_tasks_in_the_order_of_the_queue(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    for (UINT p = 0; p < 2; ++p) {
      const kind_t *kind = &kinds[k];
      char where[64];
      snprintf(where, sizeof where, "%s, %s", kind->name,
               p ? "by priority" : "by arrival");
      const scene_t scene = make_scene(kind, p != 0);
      ID expected[WAITERS];
      expected_order(&scene, p != 0 && !kind->fifo_only, expected);
      ID got[MAX_LIST];
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          WAITERS, kind->que(scene.object, got, MAX_LIST), where);
      TEST_ASSERT_EQUAL_INT_ARRAY_MESSAGE(expected, got, WAITERS, where);
      // The other queue of a message buffer is empty.
      if (kind->other_que != NULL) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            0, kind->other_que(scene.object, got, MAX_LIST), where);
      }
      // The call lists the object it is given: another object of the kind
      // has one waiter of its own.
      for (UINT d = 0; d < 2; ++d) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            1, kind->que(scene.decoy[d], got, MAX_LIST), where);
        TEST_ASSERT_EQUAL_INT_MESSAGE(scene.decoy_waiter[d], got[0], where);
      }
      host_check_kernel_state();
    }
  }
}

// An object that nobody waits for has an empty queue, and nothing is written.
static void test_a_queue_without_waiters_is_empty(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    const ID id = kind->create(FALSE);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, id, kind->name);
    ID out[4] = {SENTINEL, SENTINEL, SENTINEL, SENTINEL};
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, kind->que(id, out, 4), kind->name);
    for (UINT i = 0; i < 4; ++i) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(SENTINEL, out[i], kind->name);
    }
    host_check_kernel_state();
  }
}

// A list too short for the queue gets the first IDs, and the call returns the
// number of tasks that wait so that the caller can tell: nothing is written
// past nent, and nothing at all for a nent of 0 or less.
static void test_a_short_list_gets_the_first_tasks_and_the_full_count(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    const scene_t scene = make_scene(kind, FALSE);
    const INT nents[] = {INT_MIN, -1, 0, 1, 2, WAITERS, WAITERS + 2};
    for (UINT n = 0; n < HOST_COUNT(nents); ++n) {
      char where[96];
      snprintf(where, sizeof where, "%s, nent %d", kind->name, (int)nents[n]);
      ID out[MAX_LIST];
      for (INT i = 0; i < MAX_LIST; ++i) {
        out[i] = SENTINEL;
      }
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          WAITERS, kind->que(scene.object, out, nents[n]), where);
      const INT written =
          nents[n] < 0 ? 0 : (nents[n] < WAITERS ? nents[n] : WAITERS);
      for (INT i = 0; i < MAX_LIST; ++i) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(i < written ? scene.waiter[i] : SENTINEL,
                                      out[i], where);
      }
    }
    host_check_kernel_state();
  }
}

// A task that leaves the queue is not listed any more: another one's call
// ended its wait.
static void test_a_task_that_leaves_the_queue_is_not_listed(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    const scene_t scene = make_scene(kind, FALSE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_rel_wai(scene.waiter[1]),
                                  kind->name);
    ID got[MAX_LIST];
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, kind->que(scene.object, got, MAX_LIST),
                                  kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(scene.waiter[0], got[0], kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(scene.waiter[2], got[1], kind->name);
    host_check_kernel_state();
  }
}

static ID s_leaving_task;
static void the_task_leaves(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_rel_wai(s_leaving_task));
}
static void the_task_is_suspended(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sus_tsk(s_leaving_task));
}

// The queue is read with interrupts disabled: a task that leaves it just before
// the call disables them is not listed, and the count agrees with the list.
static void test_a_queue_is_read_after_the_interrupts_are_disabled(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    const scene_t scene = make_scene(kind, FALSE);
    s_leaving_task = scene.waiter[1];
    host_run_before_next_di(the_task_leaves);
    ID got[MAX_LIST];
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, kind->que(scene.object, got, MAX_LIST),
                                  kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(scene.waiter[0], got[0], kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(scene.waiter[2], got[1], kind->name);
    host_check_kernel_state();
  }
}

// The checks run in the order ID, list, object, and a refusal writes nothing
// and changes nothing: an ID out of range is E_ID, a NULL list with room for
// entries is E_PAR, and an object that does not exist, one that is deleted
// included, is E_NOEXS.
static void test_a_bad_call_is_refused_in_order_and_changes_nothing(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    scene_t scene = make_scene(kind, FALSE);
    const ID bad_ids[] = {INT_MIN, -1, 0, kind->limit + 1, INT_MAX};
    const ID absent = scene.object == kind->limit ? 1 : kind->limit;
    host_snapshot_t before;
    host_take_snapshot(&before);
    for (UINT c = 0; c < 4; ++c) {
      const BOOL in_isr = (c & 1U) != 0;
      const BOOL off = (c & 2U) != 0;
      char where[96];
      snprintf(where, sizeof where, "%s, %s, interrupts %s", kind->name,
               in_isr ? "an ISR" : "a task", off ? "off" : "on");
      const host_context_t entered = host_enter(in_isr, off);
      for (UINT i = 0; i < HOST_COUNT(bad_ids); ++i) {
        ID out[2] = {SENTINEL, SENTINEL};
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, kind->que(bad_ids[i], out, 2),
                                      where);
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, kind->que(bad_ids[i], NULL, 2),
                                      where);
        TEST_ASSERT_EQUAL_INT_MESSAGE(SENTINEL, out[0], where);
      }
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, kind->que(scene.object, NULL, 1),
                                    where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          E_PAR, kind->que(scene.object, NULL, INT_MAX), where);
      // A NULL list with no room is not a refusal, as for td_lst_tsk().
      TEST_ASSERT_EQUAL_INT_MESSAGE(WAITERS, kind->que(scene.object, NULL, 0),
                                    where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          WAITERS, kind->que(scene.object, NULL, INT_MIN), where);
      ID out[2] = {SENTINEL, SENTINEL};
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, kind->que(absent, out, 2), where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, kind->que(absent, NULL, 1), where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(SENTINEL, out[0], where);
      host_leave(entered);
    }
    host_assert_unchanged(&before, kind->name);

    // The tasks that wait are released by the deletion, and the object is gone.
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, kind->remove(scene.object), kind->name);
    ID out[2] = {SENTINEL, SENTINEL};
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, kind->que(scene.object, out, 2),
                                  kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SENTINEL, out[0], kind->name);
    host_check_kernel_state();
  }
}

// A debugger calls them from a task, from an ISR and with interrupts disabled:
// they give the same list, change nothing and leave the interrupt state as they
// found it.
static void
test_a_queue_is_the_same_from_every_context_and_changes_nothing(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    const scene_t scene = make_scene(kind, FALSE);
    for (UINT c = 0; c < 4; ++c) {
      const BOOL in_isr = (c & 1U) != 0;
      const BOOL off = (c & 2U) != 0;
      char where[96];
      snprintf(where, sizeof where, "%s, %s, interrupts %s", kind->name,
               in_isr ? "an ISR" : "a task", off ? "off" : "on");
      host_snapshot_t before;
      host_take_snapshot(&before);
      ID out[MAX_LIST];
      memset(out, 0, sizeof out);

      const host_context_t entered = host_enter(in_isr, off);
      const INT count = kind->que(scene.object, out, MAX_LIST);
      const BOOL enabled = host_interrupts_enabled();
      const BOOL still_in_isr = tkmc_in_isr();
      host_leave(entered);

      TEST_ASSERT_EQUAL_MESSAGE(!off, enabled, where);
      TEST_ASSERT_EQUAL_MESSAGE(in_isr, still_in_isr, where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(WAITERS, count, where);
      TEST_ASSERT_EQUAL_INT_ARRAY_MESSAGE(scene.waiter, out, WAITERS, where);
      host_assert_unchanged(&before, where);
    }
    host_check_kernel_state();
  }
}

// ---- The ready queue --------------------------------------------------------

enum { READY_PRIORITY = 7, OTHER_PRIORITY = 8 };

static INT ready_list(PRI pri, ID out[MAX_LIST]) {
  const INT count = td_rdy_que(pri, out, MAX_LIST);
  TEST_ASSERT_GREATER_OR_EQUAL(0, count);
  TEST_ASSERT_LESS_OR_EQUAL(MAX_LIST, count);
  return count;
}

// The tasks that can run at a priority are listed from the first of the queue,
// the running task among them, and a task that waits, is suspended or is
// dormant is not: nor is a task of another priority.
static void test_td_rdy_que_lists_the_tasks_that_can_run_at_one_priority(void) {
  host_reset();
  const ID first = host_make_task(READY_PRIORITY);
  const ID second = host_make_task(READY_PRIORITY);
  const ID third = host_make_task(READY_PRIORITY);
  const ID other = host_make_task(OTHER_PRIORITY);
  const ID dormant = host_create_dormant_task(READY_PRIORITY, NULL);
  const ID suspended = host_make_task(READY_PRIORITY);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sus_tsk(suspended));
  host_set_current(first);
  const ID sleeper = host_make_task(READY_PRIORITY);
  host_set_current(sleeper);
  HOST_EXPECT_WAIT(tk_slp_tsk(TMO_FEVR));
  host_set_current(first);
  (void)other;
  (void)dormant;

  ID got[MAX_LIST];
  TEST_ASSERT_EQUAL_INT(3, ready_list(READY_PRIORITY, got));
  TEST_ASSERT_EQUAL_INT(first, got[0]);
  TEST_ASSERT_EQUAL_INT(second, got[1]);
  TEST_ASSERT_EQUAL_INT(third, got[2]);
  TEST_ASSERT_EQUAL_INT(1, ready_list(OTHER_PRIORITY, got));
  TEST_ASSERT_EQUAL_INT(other, got[0]);
  TEST_ASSERT_EQUAL_INT(0, ready_list(1, got));
  TEST_ASSERT_EQUAL_INT(0, ready_list(CFN_MAX_PRI, got));
  host_check_kernel_state();
}

// The first task of the queue goes to the end when the queue is rotated, so the
// order of the list is the order in which the tasks run.
static void test_td_rdy_que_follows_the_rotation_of_the_queue(void) {
  host_reset();
  const ID a = host_make_task(READY_PRIORITY);
  const ID b = host_make_task(READY_PRIORITY);
  const ID c = host_make_task(READY_PRIORITY);
  host_set_current(a);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_rot_rdq(READY_PRIORITY));
  ID got[MAX_LIST];
  TEST_ASSERT_EQUAL_INT(3, ready_list(READY_PRIORITY, got));
  TEST_ASSERT_EQUAL_INT(b, got[0]);
  TEST_ASSERT_EQUAL_INT(c, got[1]);
  TEST_ASSERT_EQUAL_INT(a, got[2]);
  host_check_kernel_state();
}

// A priority out of range is E_PAR, TPRI_RUN (0) included, since the call does
// not accept it; a NULL list with room is E_PAR and one without is not; a short
// list gets the first tasks and the call gives the count.
static void
test_td_rdy_que_refuses_a_bad_priority_and_counts_for_a_short_list(void) {
  host_reset();
  const ID a = host_make_task(READY_PRIORITY);
  host_make_task(READY_PRIORITY);
  host_make_task(READY_PRIORITY);
  host_set_current(a);
  host_snapshot_t before;
  host_take_snapshot(&before);

  const PRI bad[] = {INT_MIN, -1, TPRI_RUN, CFN_MAX_PRI + 1, INT_MAX};
  for (UINT i = 0; i < HOST_COUNT(bad); ++i) {
    ID out[2] = {SENTINEL, SENTINEL};
    TEST_ASSERT_EQUAL_INT(E_PAR, td_rdy_que(bad[i], out, 2));
    TEST_ASSERT_EQUAL_INT(E_PAR, td_rdy_que(bad[i], NULL, 0));
    TEST_ASSERT_EQUAL_INT(SENTINEL, out[0]);
  }
  TEST_ASSERT_EQUAL_INT(E_PAR, td_rdy_que(READY_PRIORITY, NULL, 1));
  TEST_ASSERT_EQUAL_INT(3, td_rdy_que(READY_PRIORITY, NULL, 0));
  TEST_ASSERT_EQUAL_INT(3, td_rdy_que(READY_PRIORITY, NULL, INT_MIN));

  const INT nents[] = {INT_MIN, -1, 0, 1, 2, 3, 5};
  for (UINT n = 0; n < HOST_COUNT(nents); ++n) {
    ID all[MAX_LIST];
    TEST_ASSERT_EQUAL_INT(3, ready_list(READY_PRIORITY, all));
    ID out[MAX_LIST];
    for (INT i = 0; i < MAX_LIST; ++i) {
      out[i] = SENTINEL;
    }
    TEST_ASSERT_EQUAL_INT(3, td_rdy_que(READY_PRIORITY, out, nents[n]));
    const INT written = nents[n] < 0 ? 0 : (nents[n] < 3 ? nents[n] : 3);
    for (INT i = 0; i < MAX_LIST; ++i) {
      TEST_ASSERT_EQUAL_INT(i < written ? all[i] : SENTINEL, out[i]);
    }
  }
  host_assert_unchanged(&before, "td_rdy_que");
  host_check_kernel_state();
}

// The queue is read with interrupts disabled: a task that is suspended just
// before the call disables them is not listed.
static void test_td_rdy_que_reads_the_queue_after_disabling_interrupts(void) {
  host_reset();
  const ID a = host_make_task(READY_PRIORITY);
  const ID b = host_make_task(READY_PRIORITY);
  const ID c = host_make_task(READY_PRIORITY);
  host_set_current(a);
  s_leaving_task = b;
  host_run_before_next_di(the_task_is_suspended);
  ID got[MAX_LIST];
  TEST_ASSERT_EQUAL_INT(2, ready_list(READY_PRIORITY, got));
  TEST_ASSERT_EQUAL_INT(a, got[0]);
  TEST_ASSERT_EQUAL_INT(c, got[1]);
  host_check_kernel_state();
}

// The same list from a task, from an ISR and with interrupts disabled.
static void test_td_rdy_que_is_the_same_from_every_context(void) {
  host_reset();
  const ID a = host_make_task(READY_PRIORITY);
  host_make_task(READY_PRIORITY);
  host_set_current(a);
  ID all[MAX_LIST];
  TEST_ASSERT_EQUAL_INT(2, ready_list(READY_PRIORITY, all));
  for (UINT c = 0; c < 4; ++c) {
    const BOOL in_isr = (c & 1U) != 0;
    const BOOL off = (c & 2U) != 0;
    host_snapshot_t before;
    host_take_snapshot(&before);
    ID out[MAX_LIST];
    memset(out, 0, sizeof out);
    const host_context_t entered = host_enter(in_isr, off);
    const INT count = td_rdy_que(READY_PRIORITY, out, MAX_LIST);
    const BOOL enabled = host_interrupts_enabled();
    host_leave(entered);
    TEST_ASSERT_EQUAL(!off, enabled);
    TEST_ASSERT_EQUAL_INT(2, count);
    TEST_ASSERT_EQUAL_INT_ARRAY(all, out, 2);
    host_assert_unchanged(&before, "td_rdy_que");
  }
  host_check_kernel_state();
}

void run_dbgspt_que_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_queue_lists_the_waiting_tasks_in_the_order_of_the_queue);
  RUN_TEST(test_a_queue_without_waiters_is_empty);
  RUN_TEST(test_a_short_list_gets_the_first_tasks_and_the_full_count);
  RUN_TEST(test_a_task_that_leaves_the_queue_is_not_listed);
  RUN_TEST(test_a_queue_is_read_after_the_interrupts_are_disabled);
  RUN_TEST(test_a_bad_call_is_refused_in_order_and_changes_nothing);
  RUN_TEST(test_a_queue_is_the_same_from_every_context_and_changes_nothing);
  RUN_TEST(test_td_rdy_que_lists_the_tasks_that_can_run_at_one_priority);
  RUN_TEST(test_td_rdy_que_follows_the_rotation_of_the_queue);
  RUN_TEST(test_td_rdy_que_refuses_a_bad_priority_and_counts_for_a_short_list);
  RUN_TEST(test_td_rdy_que_reads_the_queue_after_disabling_interrupts);
  RUN_TEST(test_td_rdy_que_is_the_same_from_every_context);
}
