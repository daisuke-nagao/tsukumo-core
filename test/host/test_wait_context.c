/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// A wait call made with interrupts off: from an interrupt handler (the trap
// clears MIE) or from a task inside DI(). Such a call can never be switched
// out, because the switch is taken when interrupts come back on. The kernel
// refuses it with E_CTX before it touches anything; it used to put the caller
// on a wait queue, return E_OK and leave a running task in the waiting state.
// A task with dispatch disabled cannot wait either: no other task may take the
// processor from it. The additional context matrix checks absent current,
// disabled dispatch and independent ISR state, including MIE on.
//
// A refusal is checked to change nothing the kernel keeps: every task, ready
// queue, timer queue, semaphore, event flag, mailbox and message buffer as
// bytes, the ring of the message buffer, the current
// and next task, and the context switch requests (the writes to the software
// interrupt register; its level is no use, setup may have left it set).
// host_check_kernel_queues() is not enough for this: it accepts a task that is
// waiting without being on any queue.
//
// Errors in the arguments come first (except the E_PAR of tk_wai_sem() for a
// count above the maximum, which needs the semaphore and comes after E_NOEXS,
// and that of tk_snd_mbf() for a size above the maximum, for the same reason),
// and the check comes before the object checks (E_NOEXS, E_OBJ), the immediate
// success and the poll.

#include <stdio.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

static const UINT FLAG_SENTINEL = 0xdeadbeefU;

enum { UNUSED_ID = 2 }; // No object of any kind has this ID in the fixture.

typedef enum {
  API_DLY,
  API_SLP,
  API_SEM,
  API_FLG,
  API_MBX,
  API_SND_MBF,
  API_RCV_MBF,
  API_TEV,
  API_COUNT
} api_t;

static const char *const api_name[API_COUNT] = {
    "tk_dly_tsk", "tk_slp_tsk", "tk_wai_sem", "tk_wai_flg",
    "tk_rcv_mbx", "tk_snd_mbf", "tk_rcv_mbf", "tk_wai_tev"};

enum {
  MBF_BYTES = 32,
  MBF_MAXMSZ = 8,
  MBF_SENTINEL = 0xc3,
  MBF_RING_FILL = 0xe7,
  MBF_MESSAGE_FILL = 0x96
};

static ID s_self;
static ID s_other;
static host_objects_t s_obj;
static T_MSG s_message;
static T_MSG s_sentinel;
static ID s_mbfid;
static unsigned char s_ring[MBF_BYTES];
static unsigned char s_mbf_message[MBF_MAXMSZ];
static unsigned char s_mbf_received[MBF_MAXMSZ];

// Two tasks of one priority (the first one runs) and one object of each kind.
// The priorities must be equal: a refusal that wrongly yielded would change
// nothing visible when the running task is alone at its priority.
// With ready set every call that could succeed at once has what it needs: a
// wake-up request is queued for the running task, the semaphore has a unit, the
// flag is set, the mailbox holds a message, the message buffer holds one with
// room for another and task event 1 has occurred. Otherwise the message buffer
// has a ring of size 0, so both a send and a receive would wait.
static void fresh(BOOL ready) {
  s_self = host_make_task(HOST_HIGH_PRIORITY);
  s_other = host_make_task(HOST_HIGH_PRIORITY);
  s_obj = host_make_objects();
  // Values the kernel never writes, so a write before the refusal shows.
  memset(s_ring, MBF_RING_FILL, sizeof(s_ring));
  memset(s_mbf_message, MBF_MESSAGE_FILL, sizeof(s_mbf_message));
  const T_CMBF pk_cmbf = {.mbfatr = TA_USERBUF | TA_TFIFO,
                          .bufsz = ready ? MBF_BYTES : 0,
                          .maxmsz = MBF_MAXMSZ,
                          .bufptr = s_ring};
  s_mbfid = tk_cre_mbf(&pk_cmbf);
  TEST_ASSERT_GREATER_THAN(0, s_mbfid);
  host_set_current(s_self);
  if (ready) {
    tkmc_tcbs[s_self - 1].wupcnt = 1; // tk_wup_tsk() refuses a self-wakeup.
    TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(s_obj.semid, 1));
    TEST_ASSERT_EQUAL(E_OK, tk_set_flg(s_obj.flgid, 0x1));
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(s_obj.mbxid, &s_message));
    TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(s_mbfid, s_mbf_message, 1, TMO_POL));
    TEST_ASSERT_EQUAL(E_OK, tk_sig_tev(s_self, 1));
  }
}

// One call of a wait API. The ID and the arguments that matter to the checks
// are in the row; USE_FIXTURE_ID takes the ID of the object in the fixture,
// and USE_DELETED_MBF_ID that of a message buffer made and deleted for the
// row.
enum { USE_FIXTURE_ID = -1000, USE_DELETED_MBF_ID = -1001 };

typedef struct {
  const char *label;
  api_t api;
  ID id;
  INT cnt; // tk_wai_sem(): the count; tk_snd_mbf(): the message size.
  TMO tmo;
  UINT waiptn;
  UINT wfmode;
  // tk_wai_flg(), tk_rcv_mbx(), tk_rcv_mbf(): no place for the output;
  // tk_snd_mbf(): no message.
  BOOL null_output;
  ER expected;
} row_t;

static ER call_row(const row_t *row, UINT *flgptn, T_MSG **message) {
  switch (row->api) {
  case API_DLY:
    return tk_dly_tsk(row->tmo);
  case API_SLP:
    return tk_slp_tsk(row->tmo);
  case API_SEM:
    return tk_wai_sem(row->id == USE_FIXTURE_ID ? s_obj.semid : row->id,
                      row->cnt, row->tmo);
  case API_FLG:
    return tk_wai_flg(row->id == USE_FIXTURE_ID ? s_obj.flgid : row->id,
                      row->waiptn, row->wfmode,
                      row->null_output ? NULL : flgptn, row->tmo);
  case API_MBX:
    return tk_rcv_mbx(row->id == USE_FIXTURE_ID ? s_obj.mbxid : row->id,
                      row->null_output ? NULL : message, row->tmo);
  case API_SND_MBF:
    return tk_snd_mbf(row->id == USE_FIXTURE_ID ? s_mbfid : row->id,
                      row->null_output ? NULL : s_mbf_message, row->cnt,
                      row->tmo);
  case API_RCV_MBF:
    return tk_rcv_mbf(row->id == USE_FIXTURE_ID ? s_mbfid : row->id,
                      row->null_output ? NULL : s_mbf_received, row->tmo);
  case API_TEV:
    return tk_wai_tev(row->waiptn, row->tmo);
  case API_COUNT:
    break;
  }
  TEST_FAIL_MESSAGE("no such API");
  return E_SYS;
}

static row_t valid_row(api_t api, TMO tmo) {
  return (row_t){.label = api_name[api],
                 .api = api,
                 .id = USE_FIXTURE_ID,
                 .cnt = 1,
                 .tmo = tmo,
                 .waiptn = 0x1,
                 .wfmode = TWF_ORW,
                 .null_output = FALSE,
                 .expected = E_CTX};
}

// Where a call is made: whether a task is current, the ISR depth (the number
// of traps the RV32 entries have taken), whether interrupts are off and whether
// dispatch is disabled (tk_dis_dsp() was called before the snapshot).
typedef struct {
  const char *name;
  BOOL no_task;
  UINT isr_depth;
  BOOL interrupts_off;
  BOOL dispatch_disabled;
} context_t;

static const context_t TASK_IN_DI = {"a task inside DI()", FALSE, 0, TRUE};

// Makes the call of the row in the context, in the fixture as it stands, and
// checks the result, that the interrupt flag and the ISR state are as the call
// found them, that the outputs were not written and that nothing the kernel
// keeps has changed.
static void check_call_in(const context_t *context, const row_t *row) {
  char label[128];
  snprintf(label, sizeof(label), "%s, in %s", row->label, context->name);
  UINT flgptn = FLAG_SENTINEL;
  T_MSG *message = &s_sentinel;
  if (context->dispatch_disabled) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_dsp(), label);
  }
  if (context->no_task) {
    current = NULL;
  }
  host_snapshot_t before;
  host_take_snapshot(&before);
  unsigned char ring[sizeof(s_ring)];
  memcpy(ring, s_ring, sizeof(ring));
  memset(s_mbf_received, MBF_SENTINEL, sizeof(s_mbf_received));

  const host_context_t entered = host_enter(FALSE, context->interrupts_off);
  tkmc_isr_depth = context->isr_depth;
  ER ercd = call_row(row, &flgptn, &message);
  TEST_ASSERT_EQUAL_MESSAGE(!context->interrupts_off, host_interrupts_enabled(),
                            label);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(context->isr_depth, tkmc_isr_depth, label);
  host_leave(entered);

  TEST_ASSERT_EQUAL_INT_MESSAGE(row->expected, ercd, label);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(FLAG_SENTINEL, flgptn, label);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_sentinel, message, label);
  for (UINT i = 0; i < sizeof(s_mbf_received); ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(MBF_SENTINEL, s_mbf_received[i], label);
  }
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ring, s_ring, sizeof(ring), label);
  host_assert_unchanged(&before, label);
  host_check_kernel_queues();
}

// Errors in the arguments are reported as they always were; only a call whose
// arguments are right is refused for the context.
static void test_wait_context_argument_errors_come_before_context_check(void) {
  const row_t rows[] = {
      {"tk_wai_sem: ID 0", API_SEM, 0, 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE,
       E_ID},
      {"tk_wai_sem: ID too large", API_SEM, CFN_MAX_SEMID + 1, 1, HOST_WAIT_MS,
       1, TWF_ORW, FALSE, E_ID},
      {"tk_wai_flg: ID 0", API_FLG, 0, 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE,
       E_ID},
      {"tk_wai_flg: ID -1", API_FLG, -1, 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE,
       E_ID},
      {"tk_wai_flg: ID too large", API_FLG, CFN_MAX_FLGID + 1, 1, HOST_WAIT_MS,
       1, TWF_ORW, FALSE, E_ID},
      {"tk_rcv_mbx: ID 0", API_MBX, 0, 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE,
       E_ID},
      {"tk_rcv_mbx: ID too large", API_MBX, CFN_MAX_MBXID + 1, 1, HOST_WAIT_MS,
       1, TWF_ORW, FALSE, E_ID},
      {"tk_slp_tsk: time below for ever", API_SLP, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
      {"tk_wai_sem: count 0", API_SEM, USE_FIXTURE_ID, 0, HOST_WAIT_MS, 1,
       TWF_ORW, FALSE, E_PAR},
      {"tk_wai_sem: time below for ever", API_SEM, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
      {"tk_wai_flg: empty pattern", API_FLG, USE_FIXTURE_ID, 1, HOST_WAIT_MS, 0,
       TWF_ORW, FALSE, E_PAR},
      {"tk_wai_flg: unknown mode bits", API_FLG, USE_FIXTURE_ID, 1,
       HOST_WAIT_MS, 1, ~0U, FALSE, E_PAR},
      {"tk_wai_flg: time below for ever", API_FLG, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
      {"tk_rcv_mbx: no place for the message", API_MBX, USE_FIXTURE_ID, 1,
       HOST_WAIT_MS, 1, TWF_ORW, TRUE, E_PAR},
      {"tk_rcv_mbx: time below for ever", API_MBX, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
      {"tk_snd_mbf: ID 0", API_SND_MBF, 0, 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE,
       E_ID},
      {"tk_snd_mbf: ID too large", API_SND_MBF, CFN_MAX_MBFID + 1, 1,
       HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_ID},
      {"tk_snd_mbf: size 0", API_SND_MBF, USE_FIXTURE_ID, 0, HOST_WAIT_MS, 1,
       TWF_ORW, FALSE, E_PAR},
      {"tk_snd_mbf: no message", API_SND_MBF, USE_FIXTURE_ID, 1, HOST_WAIT_MS,
       1, TWF_ORW, TRUE, E_PAR},
      {"tk_snd_mbf: time below for ever", API_SND_MBF, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
      {"tk_rcv_mbf: ID 0", API_RCV_MBF, 0, 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE,
       E_ID},
      {"tk_rcv_mbf: ID too large", API_RCV_MBF, CFN_MAX_MBFID + 1, 1,
       HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_ID},
      {"tk_rcv_mbf: no place for the message", API_RCV_MBF, USE_FIXTURE_ID, 1,
       HOST_WAIT_MS, 1, TWF_ORW, TRUE, E_PAR},
      {"tk_rcv_mbf: time below for ever", API_RCV_MBF, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
      {"tk_wai_tev: no event", API_TEV, USE_FIXTURE_ID, 1, HOST_WAIT_MS, 0,
       TWF_ORW, FALSE, E_PAR},
      {"tk_wai_tev: bit above event 8", API_TEV, USE_FIXTURE_ID, 1,
       HOST_WAIT_MS, 0x100, TWF_ORW, FALSE, E_PAR},
      {"tk_wai_tev: time below for ever", API_TEV, USE_FIXTURE_ID, 1,
       TMO_FEVR - 1, 1, TWF_ORW, FALSE, E_PAR},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    fresh(FALSE);
    check_call_in(&TASK_IN_DI, &rows[i]);
  }
}

// An object that does not exist is not reported ahead of the context: the
// check comes before the object is looked at. Nor is a message size above the
// maximum of the buffer, which needs the buffer.
static void test_wait_context_check_comes_before_object_checks(void) {
  const row_t rows[] = {
      {"tk_snd_mbf: no such message buffer", API_SND_MBF, UNUSED_ID, 1,
       HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_CTX},
      {"tk_snd_mbf: size above the maximum", API_SND_MBF, USE_FIXTURE_ID,
       MBF_MAXMSZ + 1, HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_CTX},
      {"tk_rcv_mbf: no such message buffer", API_RCV_MBF, UNUSED_ID, 1,
       HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_CTX},
      {"tk_snd_mbf: deleted message buffer", API_SND_MBF, USE_DELETED_MBF_ID, 1,
       HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_CTX},
      {"tk_snd_mbf: deleted message buffer, size above its maximum",
       API_SND_MBF, USE_DELETED_MBF_ID, MBF_MAXMSZ + 1, HOST_WAIT_MS, 1,
       TWF_ORW, FALSE, E_CTX},
      {"tk_rcv_mbf: deleted message buffer", API_RCV_MBF, USE_DELETED_MBF_ID, 1,
       HOST_WAIT_MS, 1, TWF_ORW, FALSE, E_CTX},
      {"tk_wai_sem: no such semaphore", API_SEM, UNUSED_ID, 1, HOST_WAIT_MS, 1,
       TWF_ORW, FALSE, E_CTX},
      {"tk_wai_flg: no such flag", API_FLG, UNUSED_ID, 1, HOST_WAIT_MS, 1,
       TWF_ORW, FALSE, E_CTX},
      {"tk_rcv_mbx: no such mailbox", API_MBX, UNUSED_ID, 1, HOST_WAIT_MS, 1,
       TWF_ORW, FALSE, E_CTX},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    fresh(FALSE);
    row_t row = rows[i];
    if (row.id == USE_DELETED_MBF_ID) {
      static unsigned char ring[MBF_BYTES];
      const T_CMBF pk_cmbf = {.mbfatr = TA_USERBUF | TA_TFIFO,
                              .bufsz = sizeof(ring),
                              .maxmsz = MBF_MAXMSZ,
                              .bufptr = ring};
      row.id = tk_cre_mbf(&pk_cmbf);
      TEST_ASSERT_GREATER_THAN(0, row.id);
      TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(row.id));
    }
    check_call_in(&TASK_IN_DI, &row);
  }
}

// A flag that allows one waiter answers a second waiter with E_OBJ, and the
// context check comes before that too.
static void
test_wait_context_check_comes_before_one_waiter_check_of_flag(void) {
  fresh(FALSE);
  UINT pattern = 0;
  host_set_current(s_other);
  HOST_EXPECT_WAIT(tk_wai_flg(s_obj.flgid, 0x1, TWF_ORW, &pattern, TMO_FEVR));
  host_set_current(s_self);

  const row_t row = valid_row(API_FLG, TMO_FEVR);
  check_call_in(&TASK_IN_DI, &row);
}

// tk_dly_tsk(0) is the one wait that does not block: with interrupts on it
// returns E_OK at once and changes nothing, as the reference implementation
// waits only for a positive delay. It does not give the processor to a task of
// the same priority either, which the peer here would show: the order of the
// ready queue, the next task and the switch requests stay as they were.
static void
test_tk_dly_tsk_zero_with_interrupts_on_changes_nothing_and_leaves_them_on(
    void) {
  ID self = host_make_task(HOST_HIGH_PRIORITY);
  ID peer = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(self);
  // The peer is ready behind the running task: a yield would show.
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, tkmc_tcbs[peer - 1].tskstat);
  TEST_ASSERT_EQUAL_PTR(&tkmc_tcbs[self - 1], next);
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(0));

  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a delay of zero changed the kernel");
}

// A task inside DI() or with dispatch disabled, no task, or an ISR cannot wait:
// every way to call a wait API is refused with E_CTX and changes nothing. That
// holds for ever, with a time limit and as a poll (tk_dly_tsk(0) is its poll:
// it returns at once, and for tk_dly_tsk(), whose delay is unsigned, TMO_FEVR
// is the longest delay), when the call would block and when it could succeed at
// once: the refusal still comes first, and the unit, the pattern, the message
// and the wake-up request are not used up. An ISR or no task is refused
// whatever the interrupt flag says.
static const context_t NO_WAIT_CONTEXTS[] = {
    {"a task inside DI()", FALSE, 0, TRUE},
    {"a task with dispatch disabled", FALSE, 0, FALSE, TRUE},
    {"no current task, interrupts off", TRUE, 0, TRUE},
    {"no current task, interrupts on", TRUE, 0, FALSE},
    {"an ISR, interrupts off", FALSE, 1, TRUE},
    {"an ISR, interrupts on", FALSE, 1, FALSE},
};

static void
test_wait_context_di_disabled_dispatch_isr_and_absent_current_refuse_every_wait_without_changes(
    void) {
  static const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  for (UINT c = 0; c < HOST_COUNT(NO_WAIT_CONTEXTS); ++c) {
    for (UINT ready = 0; ready < 2; ++ready) {
      for (api_t api = API_DLY; api < API_COUNT; ++api) {
        for (UINT limit = 0; limit < HOST_COUNT(limits); ++limit) {
          host_reset();
          fresh(ready);
          row_t row = valid_row(api, limits[limit]);
          char label[64];
          snprintf(label, sizeof(label), "%s, limit %d, %s", api_name[api],
                   (int)limits[limit],
                   ready ? "can succeed at once" : "would wait");
          row.label = label;
          check_call_in(&NO_WAIT_CONTEXTS[c], &row);
        }
      }
    }
  }
  tkmc_isr_depth = 1;
  host_reset();
  TEST_ASSERT_FALSE(tkmc_in_isr());
}

// The depth counts traps, and a trap taken inside a trap makes it 2: that is
// still the ISR state, so every wait is refused as at depth 1. Kept apart from
// the table above, whose rows are kinds of context, not depths.
static void
test_wait_context_nested_trap_still_counts_as_isr_state_for_every_wait(void) {
  static const context_t nested = {"a trap inside a trap", FALSE, 2, FALSE};
  for (api_t api = API_DLY; api < API_COUNT; ++api) {
    host_reset();
    fresh(TRUE);
    const row_t row = valid_row(api, TMO_FEVR);
    check_call_in(&nested, &row);
  }
}

// In an ISR, or with no task, errors in the arguments still come first, and
// the context check comes before the object checks.
static void
test_wait_context_isr_and_absent_current_keep_argument_error_priority(void) {
  static const context_t contexts[] = {
      {"no current task", TRUE, 0, FALSE},
      {"an ISR", FALSE, 1, FALSE},
  };
  const row_t rows[] = {
      {"tk_slp_tsk: time -2", API_SLP, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW, FALSE,
       E_PAR},
      {"tk_wai_sem: time -2", API_SEM, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW, FALSE,
       E_PAR},
      {"tk_wai_sem: ID 0", API_SEM, 0, 1, TMO_POL, 1, TWF_ORW, FALSE, E_ID},
      {"tk_wai_sem: no such semaphore", API_SEM, UNUSED_ID, 1, TMO_POL, 1,
       TWF_ORW, FALSE, E_CTX},
      {"tk_wai_sem: count 0", API_SEM, USE_FIXTURE_ID, 0, TMO_POL, 1, TWF_ORW,
       FALSE, E_PAR},
      // Above the maximum of the semaphore: that needs the semaphore, so the
      // context check comes first.
      {"tk_wai_sem: count 2", API_SEM, USE_FIXTURE_ID, 2, TMO_POL, 1, TWF_ORW,
       FALSE, E_CTX},
      {"tk_wai_flg: time -2", API_FLG, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW, FALSE,
       E_PAR},
      {"tk_wai_flg: ID 0", API_FLG, 0, 1, TMO_POL, 1, TWF_ORW, FALSE, E_ID},
      {"tk_wai_flg: no such flag", API_FLG, UNUSED_ID, 1, TMO_POL, 1, TWF_ORW,
       FALSE, E_CTX},
      {"tk_wai_flg: no place for the pattern", API_FLG, USE_FIXTURE_ID, 1,
       TMO_POL, 1, TWF_ORW, TRUE, E_PAR},
      {"tk_wai_flg: empty pattern", API_FLG, USE_FIXTURE_ID, 1, TMO_POL, 0,
       TWF_ORW, FALSE, E_PAR},
      {"tk_rcv_mbx: time -2", API_MBX, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW, FALSE,
       E_PAR},
      {"tk_rcv_mbx: ID 0", API_MBX, 0, 1, TMO_POL, 1, TWF_ORW, FALSE, E_ID},
      {"tk_rcv_mbx: no such mailbox", API_MBX, UNUSED_ID, 1, TMO_POL, 1,
       TWF_ORW, FALSE, E_CTX},
      {"tk_rcv_mbx: no place for the message", API_MBX, USE_FIXTURE_ID, 1,
       TMO_POL, 1, TWF_ORW, TRUE, E_PAR},
      {"tk_snd_mbf: time -2", API_SND_MBF, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW,
       FALSE, E_PAR},
      {"tk_snd_mbf: ID 0", API_SND_MBF, 0, 1, TMO_POL, 1, TWF_ORW, FALSE, E_ID},
      {"tk_snd_mbf: no such message buffer", API_SND_MBF, UNUSED_ID, 1, TMO_POL,
       1, TWF_ORW, FALSE, E_CTX},
      {"tk_snd_mbf: size 0", API_SND_MBF, USE_FIXTURE_ID, 0, TMO_POL, 1,
       TWF_ORW, FALSE, E_PAR},
      {"tk_snd_mbf: no message", API_SND_MBF, USE_FIXTURE_ID, 1, TMO_POL, 1,
       TWF_ORW, TRUE, E_PAR},
      // Above the maximum of the buffer: that needs the buffer, so the context
      // check comes first.
      {"tk_snd_mbf: size above the maximum", API_SND_MBF, USE_FIXTURE_ID,
       MBF_MAXMSZ + 1, TMO_POL, 1, TWF_ORW, FALSE, E_CTX},
      {"tk_rcv_mbf: time -2", API_RCV_MBF, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW,
       FALSE, E_PAR},
      {"tk_rcv_mbf: ID 0", API_RCV_MBF, 0, 1, TMO_POL, 1, TWF_ORW, FALSE, E_ID},
      {"tk_rcv_mbf: no such message buffer", API_RCV_MBF, UNUSED_ID, 1, TMO_POL,
       1, TWF_ORW, FALSE, E_CTX},
      {"tk_rcv_mbf: no place for the message", API_RCV_MBF, USE_FIXTURE_ID, 1,
       TMO_POL, 1, TWF_ORW, TRUE, E_PAR},
      {"tk_wai_tev: time -2", API_TEV, USE_FIXTURE_ID, 1, -2, 1, TWF_ORW, FALSE,
       E_PAR},
      {"tk_wai_tev: no event", API_TEV, USE_FIXTURE_ID, 1, TMO_POL, 0, TWF_ORW,
       FALSE, E_PAR},
      {"tk_wai_tev: bit above event 8", API_TEV, USE_FIXTURE_ID, 1, TMO_POL,
       0x100, TWF_ORW, FALSE, E_PAR},
  };
  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
      host_reset();
      fresh(TRUE);
      check_call_in(&contexts[c], &rows[i]);
    }
  }
}

void run_wait_context_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(
      test_wait_context_di_disabled_dispatch_isr_and_absent_current_refuse_every_wait_without_changes);
  RUN_TEST(
      test_wait_context_nested_trap_still_counts_as_isr_state_for_every_wait);
  RUN_TEST(
      test_wait_context_isr_and_absent_current_keep_argument_error_priority);
  RUN_TEST(test_wait_context_argument_errors_come_before_context_check);
  RUN_TEST(test_wait_context_check_comes_before_object_checks);
  RUN_TEST(test_wait_context_check_comes_before_one_waiter_check_of_flag);
  RUN_TEST(
      test_tk_dly_tsk_zero_with_interrupts_on_changes_nothing_and_leaves_them_on);
}
