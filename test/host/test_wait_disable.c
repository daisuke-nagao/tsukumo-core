/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_dis_wai() and tk_ena_wai(): the wait factors that a task may not wait for.

#include <stdio.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// Where a call is made: whether the ISR state is set and whether interrupts are
// off, as host_enter() takes them. "An ISR, interrupts on" is a handler that
// has turned them on again.
typedef struct {
  const char *name;
  BOOL in_isr;
  BOOL interrupts_off;
} context_t;

static const context_t CONTEXTS[] = {
    {"a task", FALSE, FALSE},
    {"a task inside DI()", FALSE, TRUE},
    {"an ISR", TRUE, TRUE},
    {"an ISR with interrupts on", TRUE, FALSE},
};

// A call made in a context leaves the interrupt state and the ISR state of
// that context as they were. enabled and in_isr are read before host_leave().
static void assert_context_kept(const context_t *context, BOOL enabled,
                                BOOL in_isr) {
  TEST_ASSERT_EQUAL_MESSAGE(!context->interrupts_off, enabled, context->name);
  TEST_ASSERT_EQUAL_MESSAGE(context->in_isr, in_isr, context->name);
}

// Every wait factor of the header, and TTX_SVC, which is not a wait but is one
// of the bits tk_dis_wai() takes.
static const UW FACTORS[] = {TTW_SLP, TTW_DLY,  TTW_SEM,  TTW_FLG, TTW_MBX,
                             TTW_MTX, TTW_SMBF, TTW_RMBF, TTW_MPF, TTW_MPL,
                             TTW_EV1, TTW_EV2,  TTW_EV3,  TTW_EV4, TTW_EV5,
                             TTW_EV6, TTW_EV7,  TTW_EV8,  TTX_SVC};

static UW all_factors(void) {
  UW all = 0;
  for (UINT i = 0; i < HOST_COUNT(FACTORS); ++i) {
    all |= FACTORS[i];
  }
  return all;
}

static void
test_tk_dis_wai_adds_factors_to_wait_mask_of_task_that_does_not_wait(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID ready = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(ready, TTW_SEM));
  TEST_ASSERT_EQUAL_UINT32(TTW_SEM, host_refer(ready).waitmask);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(ready, TTW_FLG | TTX_SVC));
  TEST_ASSERT_EQUAL_UINT32(TTW_SEM | TTW_FLG | TTX_SVC,
                           host_refer(ready).waitmask);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(ready, TTW_SEM));
  TEST_ASSERT_EQUAL_UINT32(TTW_SEM | TTW_FLG | TTX_SVC,
                           host_refer(ready).waitmask);
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(running).waitmask);
  host_check_kernel_state();
}

// A task that waits for another factor than the ones disabled goes on waiting,
// and the call says what it waits for.
static void
test_tk_dis_wai_sets_wait_mask_of_task_in_each_state_and_returns_its_wait(
    void) {
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  static const struct {
    const char *name;
    host_target_t target;
    UW tskwait;
  } TARGETS[] = {
      {"the running task", HOST_TARGET_RUNNING, 0},
      {"a ready task", HOST_TARGET_READY, 0},
      {"a task that sleeps", HOST_TARGET_WAITING, TTW_SLP},
      {"a dormant task", HOST_TARGET_DORMANT, 0},
  };
  for (UINT i = 0; i < HOST_COUNT(TARGETS); ++i) {
    const ID tskid = host_target_id(&scene, TARGETS[i].target, 0);
    const UINT tskstat = host_refer(tskid).tskstat;

    TEST_ASSERT_EQUAL_INT_MESSAGE(TARGETS[i].tskwait,
                                  tk_dis_wai(tskid, TTW_SEM | TTW_FLG),
                                  TARGETS[i].name);

    const T_RTSK after = host_refer(tskid);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(TTW_SEM | TTW_FLG, after.waitmask,
                                     TARGETS[i].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(tskstat, after.tskstat, TARGETS[i].name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(TARGETS[i].tskwait, after.tskwait,
                                     TARGETS[i].name);
  }
  host_check_kernel_state();
}

static void test_tk_dis_wai_accepts_each_wait_factor_and_ttx_svc(void) {
  for (UINT i = 0; i < HOST_COUNT(FACTORS); ++i) {
    host_reset();
    const ID running = host_make_task(HOST_HIGH_PRIORITY);
    const ID other = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(running);

    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(other, FACTORS[i]), "result");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(FACTORS[i], host_refer(other).waitmask,
                                     "waitmask");
  }
}

static void test_tk_dis_wai_accepts_all_factors_together_and_none(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(other, 0));
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(other).waitmask);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(other, all_factors()));
  TEST_ASSERT_EQUAL_UINT32(all_factors(), host_refer(other).waitmask);
}

static void
test_tk_dis_wai_refuses_undefined_bit_with_e_par_and_changes_nothing(void) {
  static const struct {
    const char *name;
    UW waitmask;
  } MASKS[] = {
      {"reserved TTW_CAL", 0x00000400},
      {"reserved TTW_ACP", 0x00000800},
      {"reserved TTW_RDV", 0x00001000},
      {"bit 15", 0x00008000},
      {"bit 24", 0x01000000},
      {"bit 30", 0x40000000},
      {"every bit", 0xffffffff},
      {"a defined factor and an undefined bit", TTW_SEM | 0x00008000},
  };
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(other, TTW_FLG));
  for (UINT i = 0; i < HOST_COUNT(MASKS); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, tk_dis_wai(other, MASKS[i].waitmask),
                                  MASKS[i].name);

    host_assert_unchanged(&before, MASKS[i].name);
  }
  TEST_ASSERT_EQUAL_UINT32(TTW_FLG, host_refer(other).waitmask);
}

static void test_tk_ena_wai_clears_every_disabled_factor(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  const ID bystander = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(other, TTW_SEM | TTW_MTX | TTX_SVC));
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(bystander, TTW_FLG));

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_wai(other));

  TEST_ASSERT_EQUAL_UINT32(0, host_refer(other).waitmask);
  TEST_ASSERT_EQUAL_UINT32(TTW_FLG, host_refer(bystander).waitmask);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_wai(other));
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(other).waitmask);
}

static void test_tk_dis_wai_and_tk_ena_wai_name_caller_for_tsk_self(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_DLY));
  TEST_ASSERT_EQUAL_UINT32(TTW_DLY, host_refer(running).waitmask);
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(other).waitmask);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_wai(TSK_SELF));
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(running).waitmask);
}

// What a call returns in each context, by the order of the checks: E_ID, then
// E_PAR, then E_CTX for an ISR (the specification's context table marks the
// task-independent portion ×), then E_NOEXS.
static void
test_tk_dis_wai_and_tk_ena_wai_check_in_order_in_every_context(void) {
  enum { MISSING = 2 }; // Only task 1 exists.
  static const struct {
    const char *name;
    ID tskid;
    UW waitmask;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", -1, TTW_SEM, E_ID, E_ID},
      {"an ID above the range", CFN_MAX_TSKID + 1, TTW_SEM, E_ID, E_ID},
      {"an ID out of range and a bad mask", -1, 0x8000, E_ID, E_ID},
      {"a bad mask and a missing task", MISSING, 0x8000, E_PAR, E_PAR},
      {"a missing task", MISSING, TTW_SEM, E_NOEXS, E_CTX},
      {"a task", 1, TTW_SEM, 0, E_CTX},
      {"TSK_SELF", TSK_SELF, TTW_SEM, 0, E_ID},
  };
  for (UINT c = 0; c < HOST_COUNT(CONTEXTS); ++c) {
    const context_t *context = &CONTEXTS[c];
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      host_reset();
      host_set_current(host_make_task(HOST_HIGH_PRIORITY));
      char label[96];
      snprintf(label, sizeof(label), "%s, %s", context->name, CALLS[i].name);
      const ER expected = context->in_isr ? CALLS[i].in_isr : CALLS[i].in_task;
      host_snapshot_t before;
      host_take_snapshot(&before);

      const host_context_t entered =
          host_enter(context->in_isr, context->interrupts_off);
      const INT dis = tk_dis_wai(CALLS[i].tskid, CALLS[i].waitmask);
      const BOOL enabled = host_interrupts_enabled();
      const BOOL in_isr = tkmc_in_isr();
      host_leave(entered);

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, dis, label);
      assert_context_kept(context, enabled, in_isr);
      if (expected != 0) {
        host_assert_unchanged(&before, label);
      }
    }
  }
}

static void
test_tk_ena_wai_checks_id_and_context_and_changes_nothing_on_refusal(void) {
  enum { MISSING = 2 }; // Only task 1 exists.
  static const struct {
    const char *name;
    ID tskid;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", -1, E_ID, E_ID},
      {"an ID above the range", CFN_MAX_TSKID + 1, E_ID, E_ID},
      {"a missing task", MISSING, E_NOEXS, E_CTX},
      {"a task", 1, E_OK, E_CTX},
      {"TSK_SELF", TSK_SELF, E_OK, E_ID},
  };
  for (UINT c = 0; c < HOST_COUNT(CONTEXTS); ++c) {
    const context_t *context = &CONTEXTS[c];
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      host_reset();
      host_set_current(host_make_task(HOST_HIGH_PRIORITY));
      TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_SEM));
      char label[96];
      snprintf(label, sizeof(label), "%s, %s", context->name, CALLS[i].name);
      const ER expected = context->in_isr ? CALLS[i].in_isr : CALLS[i].in_task;
      host_snapshot_t before;
      host_take_snapshot(&before);

      const host_context_t entered =
          host_enter(context->in_isr, context->interrupts_off);
      const ER ercd = tk_ena_wai(CALLS[i].tskid);
      const BOOL enabled = host_interrupts_enabled();
      const BOOL in_isr = tkmc_in_isr();
      host_leave(entered);

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
      assert_context_kept(context, enabled, in_isr);
      if (expected != E_OK) {
        host_assert_unchanged(&before, label);
      }
    }
  }
}

// The disabled factors end with the run of the task that they were disabled
// for. tk_ext_tsk() does the same, but its switch cannot run on the PC, so the
// QEMU suite checks it.
static void test_tk_ter_tsk_clears_wait_mask_of_task_it_ends(void) {
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  static const struct {
    const char *name;
    host_target_t target;
  } TARGETS[] = {
      {"a ready task", HOST_TARGET_READY},
      {"a task that sleeps", HOST_TARGET_WAITING},
  };
  for (UINT i = 0; i < HOST_COUNT(TARGETS); ++i) {
    const ID tskid = host_target_id(&scene, TARGETS[i].target, 0);
    TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(
        0, tk_dis_wai(tskid, TTW_SEM | TTX_SVC), TARGETS[i].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ter_tsk(tskid), TARGETS[i].name);

    const T_RTSK after = host_refer(tskid);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_DMT, after.tskstat, TARGETS[i].name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, after.waitmask, TARGETS[i].name);
  }
  host_check_kernel_state();
}

// What tk_dis_wai() set for a dormant task applies when the task starts.
static void test_tk_sta_tsk_keeps_wait_mask_set_while_task_is_dormant(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID dormant = host_create_dormant_task(HOST_HIGH_PRIORITY, NULL);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(dormant, TTW_SLP | TTX_SVC));

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(dormant, 0));

  const T_RTSK started = host_refer(dormant);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, started.tskstat);
  TEST_ASSERT_EQUAL_UINT32(TTW_SLP | TTX_SVC, started.waitmask);
  host_check_kernel_queues();
}

static void idle_entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static _Alignas(16) UW s_stack[256];

// Creates dormant tasks until the kernel has no TCB left. Returns how many.
static UINT create_tasks_until_limit(ID *ids) {
  UINT count = 0;
  while (count < CFN_MAX_TSKID) {
    const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                       .tskatr = TA_HLNG | TA_USERBUF,
                                       .task = (FP)idle_entry,
                                       .itskpri = HOST_HIGH_PRIORITY,
                                       .stksz = sizeof(s_stack),
                                       .bufptr = s_stack});
    if (id < 0) {
      break;
    }
    ids[count++] = id;
  }
  return count;
}

// A task created in the TCB of a deleted task does not inherit its disabled
// factors. Every TCB is used twice, so the second round reuses each one.
static void test_tk_cre_tsk_gives_new_task_empty_wait_mask(void) {
  ID ids[CFN_MAX_TSKID];
  const UINT count = create_tasks_until_limit(ids);
  TEST_ASSERT_GREATER_THAN_UINT(0, count);
  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(ids[i], TTW_SEM | TTX_SVC),
                                  "tk_dis_wai");
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_del_tsk(ids[i]), "tk_del_tsk");
  }

  TEST_ASSERT_EQUAL_UINT(count, create_tasks_until_limit(ids));

  for (UINT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, host_refer(ids[i]).waitmask,
                                     "a new task");
  }
}

// The wait calls. A call that may enter a wait the caller disabled returns
// E_DISWAI at once, even when it could succeed without waiting, and changes
// nothing. An object made with TA_NODISWAI is exempt. What happens to a task
// that is already waiting when the factor is disabled is checked further down.

enum { UNUSED_ID = 2 }; // No object of any kind has this ID in the fixture.

static const UINT FLAG_SENTINEL = 0xdeadbeefU;

static ID s_self;
static ID s_other;
static ID s_semid;
static ID s_flgid;
static UINT s_flgptn;
static ID s_mbxid;
static T_MSG s_message;
static T_MSG s_sentinel;
static T_MSG *s_received;
static ID s_mtxid;
enum { MBF_RING_BYTES = 16, MBF_MESSAGE_BYTES = 4, MBF_SENTINEL = 0xa5 };
// One byte more than the buffer takes, for the call with a message too long.
static const UB s_mbf_message[MBF_MESSAGE_BYTES + 1] = {1, 2, 3, 4, 5};
static UB s_mbf_ring[MBF_RING_BYTES];
static UB s_mbf_received[MBF_MESSAGE_BYTES];
static ID s_mbfid;
// The one block of the pool, the least tk_cre_mpf() takes: it holds the link
// of the free list.
enum { MPF_BLOCK_BYTES = sizeof(void *) };
_Alignas(16) static UB s_mpf_pool[MPF_BLOCK_BYTES];
static UB s_unset_block;
static void *s_block;
static ID s_mpfid;
// The one block of the variable-size pool: the least tk_cre_mpl() takes is a
// header and a block of the smallest size.
enum { MPL_BLOCK_BYTES = TKMC_MPL_UNIT };
_Alignas(16) static UB s_mpl_pool[TKMC_MPL_UNIT + MPL_BLOCK_BYTES];
static ID s_mplid;

// Two tasks of one priority, the first one running: a call that wrongly yields
// would change a snapshot. Every call has what it needs to succeed at once: a
// wake-up request is queued for the running task, the semaphore has its one
// unit, bit 0 of the flag is set, the mailbox holds a message, the mutex is
// free, the message buffer holds one message and has room for another, the
// memory pools have their one block free, and task event 1 has occurred for the
// running task. The objects are made with objatr besides their own attributes.
static void fresh(ATR objatr) {
  host_reset();
  s_self = host_make_task(HOST_HIGH_PRIORITY);
  s_other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(s_self);
  tkmc_tcbs[s_self - 1].wupcnt = 1; // tk_wup_tsk() refuses a self-wakeup.
  TEST_ASSERT_EQUAL(E_OK, tk_sig_tev(s_self, 1));
  s_semid = tk_cre_sem(
      &(T_CSEM){.sematr = TA_TFIFO | objatr, .isemcnt = 1, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_semid);
  s_flgptn = FLAG_SENTINEL; // The kernel never writes it, so a write shows.
  s_flgid = tk_cre_flg(
      &(T_CFLG){.flgatr = TA_TFIFO | TA_WMUL | objatr, .iflgptn = 0x1});
  TEST_ASSERT_GREATER_THAN(0, s_flgid);
  s_received = &s_sentinel; // Likewise.
  s_mbxid = tk_cre_mbx(&(T_CMBX){.mbxatr = TA_TFIFO | TA_MFIFO | objatr});
  TEST_ASSERT_GREATER_THAN(0, s_mbxid);
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(s_mbxid, &s_message));
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO | objatr});
  TEST_ASSERT_GREATER_THAN(0, s_mtxid);
  memset(s_mbf_received, MBF_SENTINEL, sizeof(s_mbf_received)); // Likewise.
  s_mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF | objatr,
                                 .bufsz = MBF_RING_BYTES,
                                 .maxmsz = MBF_MESSAGE_BYTES,
                                 .bufptr = s_mbf_ring});
  TEST_ASSERT_GREATER_THAN(0, s_mbfid);
  TEST_ASSERT_EQUAL(
      E_OK, tk_snd_mbf(s_mbfid, s_mbf_message, MBF_MESSAGE_BYTES, TMO_POL));
  s_block = &s_unset_block; // Likewise.
  s_mpfid = tk_cre_mpf(&(T_CMPF){.mpfatr = TA_TFIFO | TA_USERBUF | objatr,
                                 .mpfcnt = 1,
                                 .blfsz = MPF_BLOCK_BYTES,
                                 .bufptr = s_mpf_pool});
  TEST_ASSERT_GREATER_THAN(0, s_mpfid);
  s_mplid = tk_cre_mpl(&(T_CMPL){.mplatr = TA_TFIFO | TA_USERBUF | objatr,
                                 .mplsz = sizeof(s_mpl_pool),
                                 .bufptr = s_mpl_pool});
  TEST_ASSERT_GREATER_THAN(0, s_mplid);
}

typedef struct {
  const char *name;
  UW factor; // What the call waits for.
  // The call, with the object of the fixture or, for missing, one that does not
  // exist (the row has an object).
  ER (*call)(BOOL missing, TMO tmo);
  BOOL has_object; // The call names an object, which TA_NODISWAI exempts.
  // tmo is a time limit: TMO_FEVR waits for ever, and a value below it is
  // E_PAR.
  BOOL checks_tmo;
  // A call with an argument error other than the time limit, or NULL.
  ER (*call_bad_argument)(TMO tmo);
  // Takes away what the call would take at once, so that it waits; the running
  // task calls it. NULL for a call that always waits, and for one that takes
  // from its caller alone (the task events), so that s_other waits.
  void (*make_unavailable)(void);
} wait_api_t;

static ER call_slp(BOOL missing, TMO tmo) {
  (void)missing;
  return tk_slp_tsk(tmo);
}
static ER call_dly(BOOL missing, TMO tmo) {
  (void)missing;
  return tk_dly_tsk((RELTIM)tmo);
}
static ER call_sem(BOOL missing, TMO tmo) {
  return tk_wai_sem(missing ? UNUSED_ID : s_semid, 1, tmo);
}
// More units than the maximum of the semaphore, which is 1.
static ER call_sem_too_many(TMO tmo) { return tk_wai_sem(s_semid, 2, tmo); }
static ER call_flg(BOOL missing, TMO tmo) {
  return tk_wai_flg(missing ? UNUSED_ID : s_flgid, 0x1, TWF_ORW, &s_flgptn,
                    tmo);
}
static ER call_flg_without_pattern(TMO tmo) {
  return tk_wai_flg(s_flgid, 0, TWF_ORW, &s_flgptn, tmo);
}
static ER call_mbx(BOOL missing, TMO tmo) {
  return tk_rcv_mbx(missing ? UNUSED_ID : s_mbxid, &s_received, tmo);
}
static ER call_mbx_without_output(TMO tmo) {
  return tk_rcv_mbx(s_mbxid, NULL, tmo);
}
static ER call_mtx(BOOL missing, TMO tmo) {
  return tk_loc_mtx(missing ? UNUSED_ID : s_mtxid, tmo);
}
static ER call_smbf(BOOL missing, TMO tmo) {
  return tk_snd_mbf(missing ? UNUSED_ID : s_mbfid, s_mbf_message,
                    MBF_MESSAGE_BYTES, tmo);
}
// A message above the maximum size of the buffer.
static ER call_smbf_too_long(TMO tmo) {
  return tk_snd_mbf(s_mbfid, s_mbf_message, MBF_MESSAGE_BYTES + 1, tmo);
}
// tk_rcv_mbf() returns the size of the message: E_OK stands for the size the
// fixture holds.
static ER call_rmbf(BOOL missing, TMO tmo) {
  const INT size =
      tk_rcv_mbf(missing ? UNUSED_ID : s_mbfid, s_mbf_received, tmo);
  return size == MBF_MESSAGE_BYTES ? E_OK : (size < 0 ? size : E_SYS);
}
static ER call_rmbf_without_buffer(TMO tmo) {
  return tk_rcv_mbf(s_mbfid, NULL, tmo);
}
static ER call_mpf(BOOL missing, TMO tmo) {
  return tk_get_mpf(missing ? UNUSED_ID : s_mpfid, &s_block, tmo);
}
static ER call_mpf_without_block_pointer(TMO tmo) {
  return tk_get_mpf(s_mpfid, NULL, tmo);
}
static ER call_mpl(BOOL missing, TMO tmo) {
  return tk_get_mpl(missing ? UNUSED_ID : s_mplid, MPL_BLOCK_BYTES, &s_block,
                    tmo);
}
// A block that no wait could ever give: more than the pool holds.
static ER call_mpl_too_large(TMO tmo) {
  return tk_get_mpl(s_mplid, MPL_BLOCK_BYTES + 1, &s_block, tmo);
}
// tk_wai_tev() returns the events that had occurred: E_OK stands for event 1,
// which the fixture gives the running task.
static ER call_tev(BOOL missing, TMO tmo) {
  (void)missing;
  const INT events = tk_wai_tev(0x1, tmo);
  return events == 0x1 ? E_OK : (events < 0 ? events : E_SYS);
}
static ER call_tev_without_event(TMO tmo) { return tk_wai_tev(0, tmo); }

static void use_up_semaphore(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(s_semid, 1, TMO_POL));
}
static void clear_flag(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_clr_flg(s_flgid, 0));
}
static void take_message(void) {
  T_MSG *msg;
  TEST_ASSERT_EQUAL(E_OK, tk_rcv_mbx(s_mbxid, &msg, TMO_POL));
}
static void lock_mutex(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
}
static void fill_message_buffer(void) {
  TEST_ASSERT_EQUAL(
      E_OK, tk_snd_mbf(s_mbfid, s_mbf_message, MBF_MESSAGE_BYTES, TMO_POL));
}
static void empty_message_buffer(void) {
  UB message[MBF_MESSAGE_BYTES];
  TEST_ASSERT_EQUAL(MBF_MESSAGE_BYTES, tk_rcv_mbf(s_mbfid, message, TMO_POL));
}
static void take_block(void) {
  void *block;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(s_mpfid, &block, TMO_POL));
}
static void take_variable_block(void) {
  void *block;
  TEST_ASSERT_EQUAL(E_OK,
                    tk_get_mpl(s_mplid, MPL_BLOCK_BYTES, &block, TMO_POL));
}

static const wait_api_t APIS[] = {
    {"tk_slp_tsk", TTW_SLP, call_slp, FALSE, TRUE, NULL, NULL},
    {"tk_dly_tsk", TTW_DLY, call_dly, FALSE, FALSE, NULL, NULL},
    {"tk_wai_sem", TTW_SEM, call_sem, TRUE, TRUE, call_sem_too_many,
     use_up_semaphore},
    {"tk_wai_flg", TTW_FLG, call_flg, TRUE, TRUE, call_flg_without_pattern,
     clear_flag},
    {"tk_rcv_mbx", TTW_MBX, call_mbx, TRUE, TRUE, call_mbx_without_output,
     take_message},
    {"tk_loc_mtx", TTW_MTX, call_mtx, TRUE, TRUE, NULL, lock_mutex},
    {"tk_snd_mbf", TTW_SMBF, call_smbf, TRUE, TRUE, call_smbf_too_long,
     fill_message_buffer},
    {"tk_rcv_mbf", TTW_RMBF, call_rmbf, TRUE, TRUE, call_rmbf_without_buffer,
     empty_message_buffer},
    {"tk_get_mpf", TTW_MPF, call_mpf, TRUE, TRUE,
     call_mpf_without_block_pointer, take_block},
    {"tk_get_mpl", TTW_MPL, call_mpl, TRUE, TRUE, call_mpl_too_large,
     take_variable_block},
    {"tk_wai_tev", TTW_EV1, call_tev, FALSE, TRUE, call_tev_without_event,
     NULL},
};

// The time limits to try: a poll, which never waits, and one that may.
static const TMO LIMITS[] = {TMO_POL, HOST_WAIT_MS};

static void
test_wait_calls_return_e_diswai_for_disabled_factor_even_if_they_could_succeed(
    void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    for (UINT l = 0; l < HOST_COUNT(LIMITS); ++l) {
      char label[64];
      snprintf(label, sizeof(label), "%s, time limit %d", APIS[a].name,
               (int)LIMITS[l]);
      fresh(0);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, APIS[a].factor),
                                    label);
      host_snapshot_t before;
      host_take_snapshot(&before);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_DISWAI, APIS[a].call(FALSE, LIMITS[l]),
                                    label);

      host_assert_unchanged(&before, label);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(FLAG_SENTINEL, s_flgptn, label);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_sentinel, s_received, label);
      TEST_ASSERT_EACH_EQUAL_HEX8_MESSAGE(MBF_SENTINEL, s_mbf_received,
                                          MBF_MESSAGE_BYTES, label);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unset_block, s_block, label);
      host_check_kernel_state();
    }
  }
}

// Every factor but its own, and TTX_SVC, is disabled: the call goes on as if
// nothing were.
static void test_wait_calls_succeed_when_only_other_factors_are_disabled(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    fresh(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        0, tk_dis_wai(TSK_SELF, all_factors() & ~APIS[a].factor), APIS[a].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, APIS[a].call(FALSE, TMO_POL),
                                  APIS[a].name);
    host_check_kernel_state();
  }
}

static void test_wait_calls_ignore_wait_mask_of_other_tasks(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    fresh(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(s_other, all_factors()),
                                  APIS[a].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, APIS[a].call(FALSE, TMO_POL),
                                  APIS[a].name);
    host_check_kernel_state();
  }
}

// An object made with TA_NODISWAI refuses the disabling: the wait on it is not
// forbidden, so the call goes on whatever the caller disabled.
static void
test_wait_calls_on_object_made_with_ta_nodiswai_ignore_wait_mask(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    if (!APIS[a].has_object) {
      continue;
    }
    for (UINT l = 0; l < HOST_COUNT(LIMITS); ++l) {
      char label[64];
      snprintf(label, sizeof(label), "%s, time limit %d", APIS[a].name,
               (int)LIMITS[l]);
      fresh(TA_NODISWAI);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, all_factors()),
                                    label);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, APIS[a].call(FALSE, LIMITS[l]),
                                    label);
      host_check_kernel_state();
    }
  }
}

// The checks of the context, of the arguments and of the object come before
// the wait mask.
static void
test_wait_calls_check_context_arguments_and_object_before_wait_mask(void) {
  static const struct {
    const char *name;
    BOOL in_isr;
    BOOL interrupts_off;
    BOOL dispatch_disabled;
  } CALLERS[] = {
      {"a task inside DI()", FALSE, TRUE, FALSE},
      {"an ISR", TRUE, TRUE, FALSE},
      {"a task with dispatch disabled", FALSE, FALSE, TRUE},
  };
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    for (UINT c = 0; c < HOST_COUNT(CALLERS); ++c) {
      char label[96];
      snprintf(label, sizeof(label), "%s in %s", APIS[a].name, CALLERS[c].name);
      fresh(0);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, APIS[a].factor),
                                    label);
      if (CALLERS[c].dispatch_disabled) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_dsp(), label);
      }
      host_snapshot_t before;
      host_take_snapshot(&before);
      const host_context_t entered =
          host_enter(CALLERS[c].in_isr, CALLERS[c].interrupts_off);

      const ER ercd = APIS[a].call(FALSE, HOST_WAIT_MS);

      host_leave(entered);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, ercd, label);
      host_assert_unchanged(&before, label);
    }
    fresh(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, APIS[a].factor),
                                  APIS[a].name);
    host_snapshot_t before;
    host_take_snapshot(&before);
    if (APIS[a].checks_tmo) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, APIS[a].call(FALSE, TMO_FEVR - 1),
                                    APIS[a].name);
      host_assert_unchanged(&before, APIS[a].name);
    }
    if (APIS[a].call_bad_argument != NULL) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, APIS[a].call_bad_argument(TMO_POL),
                                    APIS[a].name);
      host_assert_unchanged(&before, APIS[a].name);
    }
    if (APIS[a].has_object) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, APIS[a].call(TRUE, HOST_WAIT_MS),
                                    APIS[a].name);
      host_assert_unchanged(&before, APIS[a].name);
    }
    host_check_kernel_state();
  }
}

// A flag that allows one waiter (TA_WSGL) refuses a second task with E_OBJ. The
// wait mask comes before that check: with TTW_FLG disabled, the second task
// is told E_DISWAI.
static void
test_tk_wai_flg_returns_e_diswai_before_e_obj_of_flag_with_a_waiter(void) {
  fresh(0);
  const ID flgid =
      tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WSGL, .iflgptn = 0});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  UINT waiter_ptn = FLAG_SENTINEL;
  host_set_current(s_other);
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 0x2, TWF_ORW, &waiter_ptn, TMO_FEVR));
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  UINT ptn = FLAG_SENTINEL;
  TEST_ASSERT_EQUAL_INT(E_OBJ, tk_wai_flg(flgid, 0x1, TWF_ORW, &ptn, TMO_POL));
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_FLG));
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_DISWAI,
                        tk_wai_flg(flgid, 0x1, TWF_ORW, &ptn, TMO_POL));

  host_assert_unchanged(&before, "a second waiter, TTW_FLG disabled");
  TEST_ASSERT_EQUAL_HEX32(FLAG_SENTINEL, ptn);
  host_check_kernel_state();
}

// tk_loc_mtx() refuses with E_ILUSE a task that holds the mutex already and a
// task whose base priority is above the ceiling of the mutex. The wait mask
// comes before those checks: with TTW_MTX disabled, the same calls are told
// E_DISWAI.
static void
test_tk_loc_mtx_returns_e_diswai_before_e_iluse_for_held_mutex_and_low_ceiling(
    void) {
  fresh(0);
  const ID ceiling =
      tk_cre_mtx(&(T_CMTX){.mtxatr = TA_CEILING, .ceilpri = HOST_LOW_PRIORITY});
  TEST_ASSERT_GREATER_THAN(0, ceiling);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_ILUSE, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_ILUSE, tk_loc_mtx(ceiling, TMO_POL));
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_MTX));
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_DISWAI, tk_loc_mtx(s_mtxid, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_DISWAI, tk_loc_mtx(ceiling, TMO_POL));

  host_assert_unchanged(&before, "a held mutex and a ceiling below the caller");
  host_check_kernel_state();
}

// A message buffer without a ring passes a message only from a sender to a
// receiver. A send that a waiting receiver would take at once and a receive
// that a waiting sender would serve at once are refused too, and that task goes
// on waiting.
static void
test_tk_snd_mbf_and_tk_rcv_mbf_return_e_diswai_even_if_waiting_task_could_be_served(
    void) {
  static const T_CMBF RINGLESS = {
      .mbfatr = TA_TFIFO | TA_USERBUF, .bufsz = 0, .maxmsz = MBF_MESSAGE_BYTES};
  UB received[MBF_MESSAGE_BYTES];

  fresh(0);
  ID mbfid = tk_cre_mbf(&RINGLESS);
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  host_set_current(s_other);
  HOST_EXPECT_WAIT(tk_rcv_mbf(mbfid, received, TMO_FEVR));
  host_set_current(s_self);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_SMBF));
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(
      E_DISWAI, tk_snd_mbf(mbfid, s_mbf_message, MBF_MESSAGE_BYTES, TMO_POL));

  host_assert_unchanged(&before, "a send to a waiting receiver");
  host_check_kernel_state();

  fresh(0);
  mbfid = tk_cre_mbf(&RINGLESS);
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  host_set_current(s_other);
  HOST_EXPECT_WAIT(
      tk_snd_mbf(mbfid, s_mbf_message, MBF_MESSAGE_BYTES, TMO_FEVR));
  host_set_current(s_self);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_RMBF));
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_DISWAI, tk_rcv_mbf(mbfid, s_mbf_received, TMO_POL));

  host_assert_unchanged(&before, "a receive from a waiting sender");
  TEST_ASSERT_EACH_EQUAL_HEX8(MBF_SENTINEL, s_mbf_received, MBF_MESSAGE_BYTES);
  host_check_kernel_state();
}

// Tasks that wait. s_other waits in a call of the table, which s_self, the
// running task, has made unable to go on at once.

// A wait that ends by itself, and one that does not. A delay is always finite.
static const TMO WAIT_LIMITS[] = {TMO_FEVR, HOST_WAIT_MS};

static BOOL limit_applies(const wait_api_t *api, TMO tmo) {
  return tmo != TMO_FEVR || api->checks_tmo;
}

// s_other waits in the call of api, and s_self runs again.
static void other_task_waits(const wait_api_t *api, TMO tmo) {
  if (api->make_unavailable != NULL) {
    api->make_unavailable();
  }
  host_set_current(s_other);
  HOST_EXPECT_WAIT((void)api->call(FALSE, tmo));
  host_set_current(s_self);
  host_check_kernel_state();
}

// tk_ref_tsk() adds TTS_NODISWAI to the state of a task that waits for an
// object made with TA_NODISWAI, and to no other.
static void
test_tk_ref_tsk_reports_nodiswai_of_task_waiting_for_object_made_with_ta_nodiswai(
    void) {
  static const ATR OBJECT_ATTRIBUTES[] = {0, TA_NODISWAI};
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    for (UINT o = 0; o < HOST_COUNT(OBJECT_ATTRIBUTES); ++o) {
      for (UINT l = 0; l < HOST_COUNT(WAIT_LIMITS); ++l) {
        const ATR objatr = OBJECT_ATTRIBUTES[o];
        if ((objatr != 0 && !APIS[a].has_object) ||
            !limit_applies(&APIS[a], WAIT_LIMITS[l])) {
          continue;
        }
        char label[96];
        snprintf(label, sizeof(label), "%s, object attributes 0x%x, limit %d",
                 APIS[a].name, (unsigned)objatr, (int)WAIT_LIMITS[l]);
        fresh(objatr);
        other_task_waits(&APIS[a], WAIT_LIMITS[l]);

        const T_RTSK state = host_refer(s_other);

        TEST_ASSERT_EQUAL_HEX_MESSAGE(
            TTS_WAI | (objatr != 0 ? TTS_NODISWAI : 0), state.tskstat, label);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(APIS[a].factor, state.tskwait, label);
      }
    }
  }
}

// TTS_NODISWAI goes with TTS_WAI and TTS_WAS, and with no other state.
static void test_tk_ref_tsk_reports_nodiswai_only_while_task_waits(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    if (!APIS[a].has_object) {
      continue;
    }
    fresh(TA_NODISWAI);
    other_task_waits(&APIS[a], HOST_WAIT_MS);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sus_tsk(s_other), APIS[a].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAS | TTS_NODISWAI,
                                  host_refer(s_other).tskstat, APIS[a].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_rel_wai(s_other), APIS[a].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_SUS, host_refer(s_other).tskstat,
                                  APIS[a].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_rsm_tsk(s_other), APIS[a].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(s_other).tskstat,
                                  APIS[a].name);
    host_check_kernel_state();
  }
}

// A wait does not keep what an earlier wait of the task left: after a wait for
// an object made with TA_NODISWAI, any other wait is reported without the flag.
static void test_tk_ref_tsk_does_not_keep_nodiswai_of_earlier_wait(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    for (UINT l = 0; l < HOST_COUNT(WAIT_LIMITS); ++l) {
      if (!limit_applies(&APIS[a], WAIT_LIMITS[l])) {
        continue;
      }
      char label[64];
      snprintf(label, sizeof(label), "%s, limit %d", APIS[a].name,
               (int)WAIT_LIMITS[l]);
      fresh(0);
      const ID exempt = tk_cre_sem(&(T_CSEM){
          .sematr = TA_TFIFO | TA_NODISWAI, .isemcnt = 0, .maxsem = 1});
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, exempt, label);
      host_set_current(s_other);
      HOST_EXPECT_WAIT(tk_wai_sem(exempt, 1, TMO_FEVR));
      host_set_current(s_self);
      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI | TTS_NODISWAI,
                                    host_refer(s_other).tskstat, label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_rel_wai(s_other), label);

      other_task_waits(&APIS[a], WAIT_LIMITS[l]);

      TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, host_refer(s_other).tskstat,
                                    label);
    }
  }
}

// What tk_dis_wai() does to a task that already waits. A task that waits for a
// factor in the mask leaves the wait as after tk_rel_wai(), but with E_DISWAI:
// it is ready (suspended, if it was waiting and suspended) and the call that it
// waits in returns E_DISWAI. tk_dis_wai() returns what the task waits for
// after that, so 0.

// The mask has the factor of the wait, alone and among all the others: more
// bits than the wait has still end it. The released task has the priority of
// the caller, so it does not take the processor.
static void
test_tk_dis_wai_ends_wait_of_task_waiting_for_disabled_factor_with_e_diswai(
    void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    const UW masks[] = {APIS[a].factor, all_factors()};
    for (UINT m = 0; m < HOST_COUNT(masks); ++m) {
      for (UINT l = 0; l < HOST_COUNT(WAIT_LIMITS); ++l) {
        if (!limit_applies(&APIS[a], WAIT_LIMITS[l])) {
          continue;
        }
        char label[96];
        snprintf(label, sizeof(label), "%s, mask 0x%x, limit %d", APIS[a].name,
                 (unsigned)masks[m], (int)WAIT_LIMITS[l]);
        fresh(0);
        other_task_waits(&APIS[a], WAIT_LIMITS[l]);
        // No wait gives this cause, so a task that is not told shows.
        host_tcb(s_other)->wupcause = E_SYS;
        const UINT requests = host_write_count(HOST_MSIP);

        TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(s_other, masks[m]), label);

        const T_RTSK state = host_refer(s_other);
        TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, state.tskstat, label);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(0, state.tskwait, label);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(masks[m], state.waitmask, label);
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_DISWAI, host_tcb(s_other)->wupcause,
                                      label);
        TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(s_self), next, label);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                       label);
        host_check_kernel_state();
      }
    }
  }
}

// A task that waits for another factor than the ones disabled, or for an object
// made with TA_NODISWAI, goes on waiting, and the call says what it waits for.
static void
test_tk_dis_wai_does_not_end_wait_for_other_factor_or_exempt_object(void) {
  static const struct {
    const char *name;
    ATR objatr;
    BOOL all_but_own; // Disables every factor but the one the task waits for.
  } CASES[] = {
      {"another factor", 0, TRUE},
      {"an object made with TA_NODISWAI", TA_NODISWAI, FALSE},
  };
  for (UINT c = 0; c < HOST_COUNT(CASES); ++c) {
    for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
      for (UINT l = 0; l < HOST_COUNT(WAIT_LIMITS); ++l) {
        if ((CASES[c].objatr != 0 && !APIS[a].has_object) ||
            !limit_applies(&APIS[a], WAIT_LIMITS[l])) {
          continue;
        }
        char label[128];
        snprintf(label, sizeof(label), "%s, %s, limit %d", APIS[a].name,
                 CASES[c].name, (int)WAIT_LIMITS[l]);
        fresh(CASES[c].objatr);
        other_task_waits(&APIS[a], WAIT_LIMITS[l]);
        host_tcb(s_other)->wupcause = E_SYS;
        const UW mask = CASES[c].all_but_own ? all_factors() & ~APIS[a].factor
                                             : APIS[a].factor;

        TEST_ASSERT_EQUAL_INT_MESSAGE(APIS[a].factor, tk_dis_wai(s_other, mask),
                                      label);

        const T_RTSK state = host_refer(s_other);
        TEST_ASSERT_EQUAL_HEX_MESSAGE(
            TTS_WAI | (CASES[c].objatr != 0 ? TTS_NODISWAI : 0), state.tskstat,
            label);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(APIS[a].factor, state.tskwait, label);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(mask, state.waitmask, label);
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_SYS, host_tcb(s_other)->wupcause,
                                      label);
        host_check_kernel_state();
      }
    }
  }
}

// A task that waits and is suspended, and waits for a factor that is not
// disabled, goes on waiting and stays suspended. The call returns the factor.
static void
test_tk_dis_wai_returns_factor_of_suspended_task_that_keeps_waiting(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    fresh(0);
    other_task_waits(&APIS[a], HOST_WAIT_MS);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sus_tsk(s_other), APIS[a].name);
    host_tcb(s_other)->wupcause = E_SYS;

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        APIS[a].factor, tk_dis_wai(s_other, all_factors() & ~APIS[a].factor),
        APIS[a].name);

    const T_RTSK state = host_refer(s_other);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAS, state.tskstat, APIS[a].name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(APIS[a].factor, state.tskwait,
                                    APIS[a].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_SYS, host_tcb(s_other)->wupcause,
                                  APIS[a].name);
    host_check_kernel_state();
  }
}

// A task that waits and is suspended is suspended after the release, and ready
// once it is resumed.
static void test_tk_dis_wai_leaves_released_task_suspended_if_it_was(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    fresh(0);
    other_task_waits(&APIS[a], HOST_WAIT_MS);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sus_tsk(s_other), APIS[a].name);
    host_tcb(s_other)->wupcause = E_SYS;

    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(s_other, APIS[a].factor),
                                  APIS[a].name);

    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_SUS, host_refer(s_other).tskstat,
                                  APIS[a].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_DISWAI, host_tcb(s_other)->wupcause,
                                  APIS[a].name);
    host_check_kernel_state();
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_rsm_tsk(s_other), APIS[a].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_RDY, host_refer(s_other).tskstat,
                                  APIS[a].name);
    host_check_kernel_state();
  }
}

// A released task that outranks the caller takes the processor.
static void
test_tk_dis_wai_requests_switch_to_released_task_that_outranks_caller(void) {
  fresh(0);
  const ID urgent = host_make_task(HOST_HIGH_PRIORITY - 1);
  host_set_current(urgent);
  HOST_EXPECT_WAIT(tk_slp_tsk(TMO_FEVR));
  host_set_current(s_self);
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(urgent, TTW_SLP));

  TEST_ASSERT_EQUAL_PTR(host_tcb(urgent), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

// A task that leaves a wait without what it waited for may have held others
// back. The wait that tk_dis_wai() ends is such a leave, as one that
// tk_rel_wai() ends or a time limit is. The first waiter of a semaphore makes
// the others wait even when the units would serve them.
static void
test_tk_dis_wai_serves_semaphore_waiters_held_back_by_released_task(void) {
  fresh(0);
  const ID semid =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 1, .maxsem = 2});
  TEST_ASSERT_GREATER_THAN(0, semid);
  const ID behind = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(s_other);
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 2, TMO_FEVR));
  host_set_current(behind);
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 1, TMO_FEVR));
  host_set_current(s_self);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, host_refer(behind).tskstat);
  host_tcb(behind)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(s_other, TTW_SEM));

  TEST_ASSERT_EQUAL_HEX(TTS_RDY, host_refer(behind).tskstat);
  TEST_ASSERT_EQUAL_INT(E_OK, host_tcb(behind)->wupcause);
  T_RSEM sem;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_sem(semid, &sem));
  TEST_ASSERT_EQUAL_INT(0, sem.semcnt);
  host_check_kernel_state();
}

// The first sender of a message buffer makes the others wait even when their
// messages would fit.
static void
test_tk_dis_wai_sends_messages_of_senders_held_back_by_released_sender(void) {
  enum { RING_BYTES = 12, HEADER_BYTES = 4, LONG_BYTES = 4, SHORT_BYTES = 1 };
  static UB ring[RING_BYTES];
  static const UB long_message[LONG_BYTES] = {1, 2, 3, 4};
  static const UB short_message[SHORT_BYTES] = {5};
  fresh(0);
  // A message takes its size, HEADER_BYTES, besides its own bytes: with one
  // short message in the ring, 7 bytes are free, which hold another short
  // message (5 bytes) and not a long one (8 bytes).
  const ID mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                        .bufsz = RING_BYTES,
                                        .maxmsz = LONG_BYTES,
                                        .bufptr = ring});
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  TEST_ASSERT_EQUAL_INT(E_OK,
                        tk_snd_mbf(mbfid, short_message, SHORT_BYTES, TMO_POL));
  const ID behind = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(s_other);
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, long_message, LONG_BYTES, TMO_FEVR));
  host_set_current(behind);
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, short_message, SHORT_BYTES, TMO_FEVR));
  host_set_current(s_self);
  TEST_ASSERT_EQUAL_HEX(TTS_WAI, host_refer(behind).tskstat);
  host_tcb(behind)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(s_other, TTW_SMBF));

  TEST_ASSERT_EQUAL_HEX(TTS_RDY, host_refer(behind).tskstat);
  TEST_ASSERT_EQUAL_INT(E_OK, host_tcb(behind)->wupcause);
  T_RMBF mbf;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_mbf(mbfid, &mbf));
  TEST_ASSERT_EQUAL_INT(0, mbf.stsk);
  TEST_ASSERT_EQUAL_INT(RING_BYTES - 2 * (HEADER_BYTES + SHORT_BYTES),
                        mbf.frbufsz);
  host_check_kernel_state();
}

// The first waiter of a TA_INHERIT mutex gives its priority to the holder. The
// holder goes back to the next one when that waiter leaves, as it does when the
// time limit of the waiter runs out or tk_rel_wai() ends the wait.
static void
test_tk_dis_wai_ends_priority_inheritance_of_released_mutex_waiter(void) {
  host_reset();
  const ID waiter = host_make_task(HOST_HIGH_PRIORITY - 1);
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  const ID holder = host_make_task(HOST_LOW_PRIORITY);
  const ID mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_INHERIT});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  host_set_current(holder);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_loc_mtx(mtxid, TMO_POL));
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_loc_mtx(mtxid, TMO_FEVR));
  host_set_current(caller);
  TEST_ASSERT_EQUAL_INT(HOST_HIGH_PRIORITY - 1, host_refer(holder).tskpri);

  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(waiter, TTW_MTX));

  TEST_ASSERT_EQUAL_INT(HOST_LOW_PRIORITY, host_refer(holder).tskpri);
  TEST_ASSERT_EQUAL_INT(HOST_LOW_PRIORITY, host_refer(holder).tskbpri);
  host_check_kernel_state();
}

static ID create_semaphore(ATR attributes) {
  return tk_cre_sem(&(T_CSEM){.sematr = attributes, .isemcnt = 0, .maxsem = 1});
}
static ID create_flag(ATR attributes) {
  return tk_cre_flg(&(T_CFLG){.flgatr = attributes, .iflgptn = 0});
}
static ID create_mailbox(ATR attributes) {
  return tk_cre_mbx(&(T_CMBX){.mbxatr = attributes});
}
static ID create_mutex(ATR attributes) {
  return tk_cre_mtx(&(T_CMTX){.mtxatr = attributes});
}
static ID create_message_buffer(ATR attributes) {
  return tk_cre_mbf(
      &(T_CMBF){.mbfatr = TA_USERBUF | attributes, .bufsz = 0, .maxmsz = 1});
}

static const struct {
  const char *name;
  ID (*create)(ATR attributes);
} CREATORS[] = {
    {"tk_cre_sem", create_semaphore},      {"tk_cre_flg", create_flag},
    {"tk_cre_mbx", create_mailbox},        {"tk_cre_mtx", create_mutex},
    {"tk_cre_mbf", create_message_buffer},
};

// TA_NODISWAI is one of the attributes of an object, with the others.
static void
test_object_creation_accepts_ta_nodiswai_with_other_attributes(void) {
  static const ATR ATTRIBUTES[] = {TA_NODISWAI, TA_TPRI | TA_NODISWAI};
  for (UINT c = 0; c < HOST_COUNT(CREATORS); ++c) {
    for (UINT i = 0; i < HOST_COUNT(ATTRIBUTES); ++i) {
      char label[64];
      snprintf(label, sizeof(label), "%s, attributes 0x%x", CREATORS[c].name,
               (unsigned)ATTRIBUTES[i]);
      host_reset();

      TEST_ASSERT_GREATER_THAN_MESSAGE(0, CREATORS[c].create(ATTRIBUTES[i]),
                                       label);
    }
  }
}

void run_wait_disable_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(
      test_tk_dis_wai_adds_factors_to_wait_mask_of_task_that_does_not_wait);
  RUN_TEST(
      test_tk_dis_wai_sets_wait_mask_of_task_in_each_state_and_returns_its_wait);
  RUN_TEST(test_tk_dis_wai_accepts_each_wait_factor_and_ttx_svc);
  RUN_TEST(test_tk_dis_wai_accepts_all_factors_together_and_none);
  RUN_TEST(
      test_tk_dis_wai_refuses_undefined_bit_with_e_par_and_changes_nothing);
  RUN_TEST(test_tk_ena_wai_clears_every_disabled_factor);
  RUN_TEST(test_tk_dis_wai_and_tk_ena_wai_name_caller_for_tsk_self);
  RUN_TEST(test_tk_dis_wai_and_tk_ena_wai_check_in_order_in_every_context);
  RUN_TEST(
      test_tk_ena_wai_checks_id_and_context_and_changes_nothing_on_refusal);
  RUN_TEST(test_tk_ter_tsk_clears_wait_mask_of_task_it_ends);
  RUN_TEST(test_tk_sta_tsk_keeps_wait_mask_set_while_task_is_dormant);
  RUN_TEST(test_tk_cre_tsk_gives_new_task_empty_wait_mask);
  RUN_TEST(
      test_wait_calls_return_e_diswai_for_disabled_factor_even_if_they_could_succeed);
  RUN_TEST(test_wait_calls_succeed_when_only_other_factors_are_disabled);
  RUN_TEST(test_wait_calls_ignore_wait_mask_of_other_tasks);
  RUN_TEST(test_wait_calls_on_object_made_with_ta_nodiswai_ignore_wait_mask);
  RUN_TEST(test_wait_calls_check_context_arguments_and_object_before_wait_mask);
  RUN_TEST(test_tk_wai_flg_returns_e_diswai_before_e_obj_of_flag_with_a_waiter);
  RUN_TEST(
      test_tk_loc_mtx_returns_e_diswai_before_e_iluse_for_held_mutex_and_low_ceiling);
  RUN_TEST(
      test_tk_snd_mbf_and_tk_rcv_mbf_return_e_diswai_even_if_waiting_task_could_be_served);
  RUN_TEST(
      test_tk_ref_tsk_reports_nodiswai_of_task_waiting_for_object_made_with_ta_nodiswai);
  RUN_TEST(test_tk_ref_tsk_reports_nodiswai_only_while_task_waits);
  RUN_TEST(test_tk_ref_tsk_does_not_keep_nodiswai_of_earlier_wait);
  RUN_TEST(
      test_tk_dis_wai_ends_wait_of_task_waiting_for_disabled_factor_with_e_diswai);
  RUN_TEST(test_tk_dis_wai_does_not_end_wait_for_other_factor_or_exempt_object);
  RUN_TEST(test_tk_dis_wai_returns_factor_of_suspended_task_that_keeps_waiting);
  RUN_TEST(test_tk_dis_wai_leaves_released_task_suspended_if_it_was);
  RUN_TEST(
      test_tk_dis_wai_requests_switch_to_released_task_that_outranks_caller);
  RUN_TEST(test_tk_dis_wai_serves_semaphore_waiters_held_back_by_released_task);
  RUN_TEST(
      test_tk_dis_wai_sends_messages_of_senders_held_back_by_released_sender);
  RUN_TEST(test_tk_dis_wai_ends_priority_inheritance_of_released_mutex_waiter);
  RUN_TEST(test_object_creation_accepts_ta_nodiswai_with_other_attributes);
}
