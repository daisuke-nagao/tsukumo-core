/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Every call in the table below that takes the ID of a task or object refuses
// an ID outside 1 to the maximum of its kind with E_ID, before it forms the
// address of an entry in the kernel's table, and changes nothing. One
// exception: from a task, 0, TSK_SELF, names the calling task. The task calls
// in the table refuse it with E_OBJ, as a request on the calling task, except
// tk_can_wup, which takes it. (tk_ref_tsk and tk_chg_pri accept it too; their
// ID checks are in test_task_ref.c and test_task_priority.c, and those of
// tk_can_wup for 0 in test_task.c.) The IDs at both ends of the range get past
// the check: with no object there they are E_NOEXS. That also catches a check
// against the maximum of another kind, except between semaphores and event
// flags, among mailboxes, message buffers and fixed-size memory pools, and
// between mutexes and variable-size memory pools, whose maxima are the same.
//
// The other arguments are valid, so the ID is the only reason for a refusal,
// and a wait call polls, so it cannot block.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

static const UINT FLAG_SENTINEL = 0xdeadbeefU;

static UINT s_flgptn;
static T_MSG s_message;
static T_MSG s_sentinel;
static T_MSG *s_received;

static ER call_sta_tsk(ID id) { return tk_sta_tsk(id, 0); }
static ER call_rel_wai(ID id) { return tk_rel_wai(id); }
static ER call_wup_tsk(ID id) { return tk_wup_tsk(id); }
static ER call_del_tsk(ID id) { return tk_del_tsk(id); }
static ER call_ter_tsk(ID id) { return tk_ter_tsk(id); }
static ER call_can_wup(ID id) { return tk_can_wup(id); }
static ER call_sus_tsk(ID id) { return tk_sus_tsk(id); }
static ER call_rsm_tsk(ID id) { return tk_rsm_tsk(id); }
static ER call_frsm_tsk(ID id) { return tk_frsm_tsk(id); }
static ER call_wai_sem(ID id) { return tk_wai_sem(id, 1, TMO_POL); }
static ER call_sig_sem(ID id) { return tk_sig_sem(id, 1); }
static ER call_del_sem(ID id) { return tk_del_sem(id); }
static ER call_wai_flg(ID id) {
  return tk_wai_flg(id, 1, TWF_ORW, &s_flgptn, TMO_POL);
}
static ER call_set_flg(ID id) { return tk_set_flg(id, 1); }
static ER call_clr_flg(ID id) { return tk_clr_flg(id, 0); }
static ER call_del_flg(ID id) { return tk_del_flg(id); }
static ER call_snd_mbx(ID id) { return tk_snd_mbx(id, &s_message); }
static ER call_rcv_mbx(ID id) { return tk_rcv_mbx(id, &s_received, TMO_POL); }
static ER call_del_mbx(ID id) { return tk_del_mbx(id); }
static ER call_del_mbf(ID id) { return tk_del_mbf(id); }
static ER call_del_mtx(ID id) { return tk_del_mtx(id); }
static ER call_loc_mtx(ID id) { return tk_loc_mtx(id, TMO_POL); }
static ER call_unl_mtx(ID id) { return tk_unl_mtx(id); }
static T_RMTX s_rmtx;
static ER call_ref_mtx(ID id) { return tk_ref_mtx(id, &s_rmtx); }
static unsigned char s_bytes[1];
static ER call_snd_mbf(ID id) { return tk_snd_mbf(id, s_bytes, 1, TMO_POL); }
static ER call_rcv_mbf(ID id) { return tk_rcv_mbf(id, s_bytes, TMO_POL); }
static T_RMBF s_rmbf;
static ER call_ref_mbf(ID id) { return tk_ref_mbf(id, &s_rmbf); }
static void *s_block;
static ER call_del_mpf(ID id) { return tk_del_mpf(id); }
static ER call_get_mpf(ID id) { return tk_get_mpf(id, &s_block, TMO_POL); }
static ER call_rel_mpf(ID id) { return tk_rel_mpf(id, s_bytes); }
static ER call_del_mpl(ID id) { return tk_del_mpl(id); }
static ER call_get_mpl(ID id) { return tk_get_mpl(id, 1, &s_block, TMO_POL); }
static ER call_rel_mpl(ID id) { return tk_rel_mpl(id, s_bytes); }
// The packet of the other tk_ref_xxx() calls in the table. check_call() fills
// it with a byte no call writes.
static union {
  T_RFLG flg;
  T_RSEM sem;
  T_RMBX mbx;
  T_RMPF mpf;
  T_RMPL mpl;
} s_packet;
enum { UNWRITTEN = 0xa5 };
static ER call_ref_flg(ID id) { return tk_ref_flg(id, &s_packet.flg); }
static ER call_ref_sem(ID id) { return tk_ref_sem(id, &s_packet.sem); }
static ER call_ref_mbx(ID id) { return tk_ref_mbx(id, &s_packet.mbx); }
static ER call_ref_mpf(ID id) { return tk_ref_mpf(id, &s_packet.mpf); }
static ER call_ref_mpl(ID id) { return tk_ref_mpl(id, &s_packet.mpl); }

typedef struct {
  const char *name;
  ER (*call)(ID id);
  ID max;
  // Wait calls need a current task before looking up an object.
  BOOL from_a_task;
  // A future API that takes a task ID needs this mark.
  BOOL takes_task_id;
  // A task call that takes TSK_SELF from a task as the calling task.
  BOOL accepts_tsk_self;
} api_t;

static const api_t s_apis[] = {
    {"tk_sta_tsk", call_sta_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_rel_wai", call_rel_wai, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_wup_tsk", call_wup_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_del_tsk", call_del_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_ter_tsk", call_ter_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_can_wup", call_can_wup, CFN_MAX_TSKID, FALSE, TRUE,
     .accepts_tsk_self = TRUE},
    {"tk_sus_tsk", call_sus_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_rsm_tsk", call_rsm_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_frsm_tsk", call_frsm_tsk, CFN_MAX_TSKID, FALSE, TRUE},
    {"tk_wai_sem", call_wai_sem, CFN_MAX_SEMID, TRUE, FALSE},
    {"tk_sig_sem", call_sig_sem, CFN_MAX_SEMID, FALSE, FALSE},
    {"tk_del_sem", call_del_sem, CFN_MAX_SEMID, FALSE, FALSE},
    {"tk_ref_sem", call_ref_sem, CFN_MAX_SEMID, FALSE, FALSE},
    {"tk_wai_flg", call_wai_flg, CFN_MAX_FLGID, TRUE, FALSE},
    {"tk_set_flg", call_set_flg, CFN_MAX_FLGID, FALSE, FALSE},
    {"tk_clr_flg", call_clr_flg, CFN_MAX_FLGID, FALSE, FALSE},
    {"tk_del_flg", call_del_flg, CFN_MAX_FLGID, FALSE, FALSE},
    {"tk_ref_flg", call_ref_flg, CFN_MAX_FLGID, FALSE, FALSE},
    {"tk_snd_mbx", call_snd_mbx, CFN_MAX_MBXID, FALSE, FALSE},
    {"tk_rcv_mbx", call_rcv_mbx, CFN_MAX_MBXID, TRUE, FALSE},
    {"tk_del_mbx", call_del_mbx, CFN_MAX_MBXID, FALSE, FALSE},
    {"tk_ref_mbx", call_ref_mbx, CFN_MAX_MBXID, FALSE, FALSE},
    {"tk_del_mtx", call_del_mtx, CFN_MAX_MTXID, FALSE, FALSE},
    {"tk_loc_mtx", call_loc_mtx, CFN_MAX_MTXID, TRUE, FALSE},
    {"tk_unl_mtx", call_unl_mtx, CFN_MAX_MTXID, FALSE, FALSE},
    {"tk_ref_mtx", call_ref_mtx, CFN_MAX_MTXID, FALSE, FALSE},
    {"tk_del_mbf", call_del_mbf, CFN_MAX_MBFID, FALSE, FALSE},
    {"tk_snd_mbf", call_snd_mbf, CFN_MAX_MBFID, TRUE, FALSE},
    {"tk_rcv_mbf", call_rcv_mbf, CFN_MAX_MBFID, TRUE, FALSE},
    {"tk_ref_mbf", call_ref_mbf, CFN_MAX_MBFID, FALSE, FALSE},
    {"tk_del_mpf", call_del_mpf, CFN_MAX_MPFID, FALSE, FALSE},
    {"tk_get_mpf", call_get_mpf, CFN_MAX_MPFID, TRUE, FALSE},
    {"tk_rel_mpf", call_rel_mpf, CFN_MAX_MPFID, FALSE, FALSE},
    {"tk_ref_mpf", call_ref_mpf, CFN_MAX_MPFID, FALSE, FALSE},
    {"tk_del_mpl", call_del_mpl, CFN_MAX_MPLID, FALSE, FALSE},
    {"tk_get_mpl", call_get_mpl, CFN_MAX_MPLID, TRUE, FALSE},
    {"tk_rel_mpl", call_rel_mpl, CFN_MAX_MPLID, FALSE, FALSE},
    {"tk_ref_mpl", call_ref_mpl, CFN_MAX_MPLID, FALSE, FALSE},
};

// Where the call is made from. in_isr and interrupts_off are passed to
// host_enter().
typedef struct {
  const char *name;
  BOOL current_task;
  BOOL in_isr;
  BOOL interrupts_off;
} call_context_t;

static const call_context_t NO_TASK = {"", FALSE, FALSE, FALSE};

// Calls the API with id on a fresh kernel, in context, and checks that it
// returns expected and changes nothing, output arguments included. A current
// task exists when the API needs one or the context has one.
static void check_call(const api_t *api, ID id, ER expected,
                       const call_context_t *context) {
  char label[96];
  snprintf(label, sizeof(label), "%s(%d)%s", api->name, (int)id, context->name);

  host_reset();
  if (api->from_a_task || context->current_task) {
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  }
  const host_context_t entered =
      host_enter(context->in_isr, context->interrupts_off);
  s_flgptn = FLAG_SENTINEL;
  s_received = &s_sentinel;
  s_rmbf.msgsz = -1;
  s_block = &s_sentinel;
  memset(&s_packet, UNWRITTEN, sizeof(s_packet));
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT_MESSAGE(expected, api->call(id), label);
  TEST_ASSERT_EQUAL_MESSAGE(!context->interrupts_off, host_interrupts_enabled(),
                            label);
  TEST_ASSERT_EQUAL_HEX_MESSAGE(FLAG_SENTINEL, s_flgptn, label);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_sentinel, s_received, label);
  TEST_ASSERT_EQUAL_INT_MESSAGE(-1, s_rmbf.msgsz, label);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_sentinel, s_block, label);
  for (UINT i = 0; i < sizeof(s_packet); ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(
        UNWRITTEN, ((const unsigned char *)&s_packet)[i], label);
  }
  host_assert_unchanged(&before, label);
  host_leave(entered);
}

static const call_context_t FROM_A_TASK = {" from a task", TRUE, FALSE, FALSE};

// The task calls also from a task, where 0 alone is E_OBJ (see below).
static void test_object_id_out_of_range_is_refused_and_changes_nothing(void) {
  for (UINT i = 0; i < HOST_COUNT(s_apis); ++i) {
    const ID out_of_range[] = {0, -1, INT_MIN, s_apis[i].max + 1};
    for (UINT j = 0; j < HOST_COUNT(out_of_range); ++j) {
      check_call(&s_apis[i], out_of_range[j], E_ID, &NO_TASK);
      if (s_apis[i].takes_task_id && out_of_range[j] != TSK_SELF) {
        check_call(&s_apis[i], out_of_range[j], E_ID, &FROM_A_TASK);
      }
    }
  }
}

static void test_object_id_at_both_ends_of_range_passes_id_check(void) {
  for (UINT i = 0; i < HOST_COUNT(s_apis); ++i) {
    check_call(&s_apis[i], 1, E_NOEXS, &NO_TASK);
    check_call(&s_apis[i], s_apis[i].max, E_NOEXS, &NO_TASK);
  }
}

// None of the task calls in the table but tk_can_wup accepts TSK_SELF. From a
// task, with interrupts on or off, 0 names the calling task, which none of them
// may act on: E_OBJ, as the reference implementation returns. An ISR and the
// code before the first task have no task of their own, so there 0 is an
// invalid ID: E_ID.
static void
test_object_id_tsk_self_is_e_obj_from_task_and_e_id_from_isr_or_before_first_task(
    void) {
  static const struct {
    call_context_t context;
    ER expected;
  } rows[] = {
      {{" from a task", TRUE, FALSE, FALSE}, E_OBJ},
      {{" from a task with interrupts off", TRUE, FALSE, TRUE}, E_OBJ},
      {{" from an ISR", TRUE, TRUE, TRUE}, E_ID},
      {{" from an ISR with interrupts on", TRUE, TRUE, FALSE}, E_ID},
      {{" before the first task", FALSE, FALSE, FALSE}, E_ID},
  };
  for (UINT i = 0; i < HOST_COUNT(s_apis); ++i) {
    if (!s_apis[i].takes_task_id || s_apis[i].accepts_tsk_self) {
      continue;
    }
    for (UINT j = 0; j < HOST_COUNT(rows); ++j) {
      check_call(&s_apis[i], TSK_SELF, rows[j].expected, &rows[j].context);
    }
  }
}

void run_object_id_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_object_id_out_of_range_is_refused_and_changes_nothing);
  RUN_TEST(test_object_id_at_both_ends_of_range_passes_id_check);
  RUN_TEST(
      test_object_id_tsk_self_is_e_obj_from_task_and_e_id_from_isr_or_before_first_task);
}
