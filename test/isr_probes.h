/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The calls that a handler may make, must refuse or must serve, as one probe
// that a QEMU suite runs from a handler of its own: the timer trap of
// task_context.c (one level) and the inner handler of a nested external
// interrupt in interrupt_depth.c. The same table in both places is what lets
// the second suite say that a nested handler gets the results of a single-level
// one (docs/kernel/interrupts.md, "Calls from a handler").
//
// A case runs, in this order:
//   isr_probes_make_objects()     in task context (task_context.c also calls it
//                                 before any task exists),
//   isr_probes_prepare()          in task context, before the trap,
//   isr_probes_run_handler_calls() in the handler,
//   isr_probes_assert_effects()   in task context, after the woken tasks ran,
//   isr_probes_delete_objects().
// A step that can fail in a handler returns the reason as a string, or NULL:
// the caller decides how a failure there is reported, since a Unity assert
// cannot end a case from a handler.
//
// Each suite is its own ELF, so the state is static here and every function is
// static inline: a suite that does not call one does not warn about it.

#ifndef UUID_01A25345_2220_76B3_8F3A_726B0205655C
#define UUID_01A25345_2220_76B3_8F3A_726B0205655C

#include <tk/tkernel.h>
#include <unity.h>

#include "asm/rv32/address.h"
#include "context.h"
#include "dispatch.h"
#include "event_flag.h"
#include "mailbox.h"
#include "message_buffer.h"
#include "runner.h"
#include "semaphore.h"
#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

extern SEMCB tkmc_semcbs[CFN_MAX_SEMID];
extern FLGCB tkmc_flgcbs[CFN_MAX_FLGID];
extern MBXCB tkmc_mbxcbs[CFN_MAX_MBXID];
extern tkmc_list_head tkmc_timer_queue;

enum {
  PROBE_MSIP = TKM_BOARD_MSIP_ADDRESS,
  PROBE_SENTINEL = 0x12345678,
  // The message buffer of the wait probes has room for a message and, once a
  // task runs, holds one, so a send and a receive could succeed at once.
  PROBE_WAIT_MBF_BYTES = 32,
  PROBE_WAIT_MBF_MAX_MESSAGE = 8,
  PROBE_WAIT_MBF_MESSAGE = 3,
  // A message buffer the case creates, which the handler fails to delete.
  PROBE_MBF_BYTES = 64,
  PROBE_MBF_MAX_MESSAGE = 16,
  // The priority of the task that the handler creates and leaves dormant. It
  // outranks the case, so the start in isr_probes_assert_effects() runs it at
  // once.
  PROBE_PRIORITY = 3,
  // How long the sleeper and the waiter wait for the handler to wake them: a
  // broken wake ends as E_TMOUT or E_OK, not as a hang.
  PROBE_WAKE_MS = 1000,
  PROBE_STACD = 0x57a1,
  // The tasks that the required calls make ready: started, woken, released, and
  // the one whose flag is deleted.
  PROBE_READIED_TASKS = 4,
};

_Static_assert(PROBE_PRIORITY < TEST_CASE_PRIORITY,
               "the created task must outrank the case");

static struct {
  TCB tasks[CFN_MAX_TSKID];
  tkmc_list_head ready[CFN_MAX_PRI], timer;
  SEMCB sems[CFN_MAX_SEMID];
  FLGCB flags[CFN_MAX_FLGID];
  MBXCB mailboxes[CFN_MAX_MBXID];
  MBFCB message_buffers[CFN_MAX_MBFID];
  tkmc_list_head free_message_buffers;
  TCB *running, *scheduled;
  UINT isr;
  UW msip;
} probe_snapshot;

static ID probe_semid, probe_flgid, probe_mbxid, probe_mbfid;
static T_MSG probe_fixture_message, probe_sentinel;
static UB probe_wait_mbf_ring[PROBE_WAIT_MBF_BYTES],
    probe_wait_mbf_ring_before[PROBE_WAIT_MBF_BYTES];
static UB probe_wait_mbf_message[PROBE_WAIT_MBF_MAX_MESSAGE];
static UB probe_wait_mbf_received[PROBE_WAIT_MBF_MAX_MESSAGE];
static volatile ID probe_task, probe_sem, probe_flag, probe_deleted_flag,
    probe_mbx, probe_deleted_mbx;
// What the handler's tk_ref_xxx() calls reported. Each packet starts with
// values the kernel never reports, so a call that writes nothing is seen.
static int probe_unwritten;
static T_RFLG probe_flag_state;
static T_RSEM probe_sem_state;
static T_RMBX probe_mbx_state;
static ID probe_mbf;
static UB probe_mbf_buffer[PROBE_MBF_BYTES],
    probe_next_mbf_buffer[PROBE_MBF_BYTES];
static T_MSG probe_message;
// The tasks that the handler wakes or starts, and what they saw once they ran.
static ID probe_start_task, probe_sleeper, probe_waiter, probe_flag_waiter;
static volatile ER probe_sleeper_result, probe_waiter_result,
    probe_flag_waiter_result;
// The flag that probe_flag_waiter waits on for ever, and the handler deletes.
static ID probe_waited_flag;
static volatile INT probe_started_stacd;
static volatile UINT probe_woken_ran;

static inline void isr_probes_capture(void) {
  test_copy_bytes(probe_snapshot.tasks, tkmc_tcbs,
                  sizeof(probe_snapshot.tasks));
  test_copy_bytes(probe_snapshot.ready, tkmc_ready_queue,
                  sizeof(probe_snapshot.ready));
  test_copy_bytes(&probe_snapshot.timer, &tkmc_timer_queue,
                  sizeof(probe_snapshot.timer));
  test_copy_bytes(probe_snapshot.sems, tkmc_semcbs,
                  sizeof(probe_snapshot.sems));
  test_copy_bytes(probe_snapshot.flags, tkmc_flgcbs,
                  sizeof(probe_snapshot.flags));
  test_copy_bytes(probe_snapshot.mailboxes, tkmc_mbxcbs,
                  sizeof(probe_snapshot.mailboxes));
  test_copy_bytes(probe_snapshot.message_buffers, tkmc_mbfcbs,
                  sizeof(probe_snapshot.message_buffers));
  test_copy_bytes(&probe_snapshot.free_message_buffers, &tkmc_free_mbfcb,
                  sizeof(probe_snapshot.free_message_buffers));
  probe_snapshot.running = current;
  probe_snapshot.scheduled = next;
  probe_snapshot.isr = tkmc_isr_depth;
  probe_snapshot.msip = in_w(PROBE_MSIP);
}

static inline BOOL isr_probes_unchanged(void) {
  return test_equal_bytes(probe_snapshot.tasks, tkmc_tcbs,
                          sizeof(probe_snapshot.tasks)) &&
         test_equal_bytes(probe_snapshot.ready, tkmc_ready_queue,
                          sizeof(probe_snapshot.ready)) &&
         test_equal_bytes(&probe_snapshot.timer, &tkmc_timer_queue,
                          sizeof(probe_snapshot.timer)) &&
         test_equal_bytes(probe_snapshot.sems, tkmc_semcbs,
                          sizeof(probe_snapshot.sems)) &&
         test_equal_bytes(probe_snapshot.flags, tkmc_flgcbs,
                          sizeof(probe_snapshot.flags)) &&
         test_equal_bytes(probe_snapshot.mailboxes, tkmc_mbxcbs,
                          sizeof(probe_snapshot.mailboxes)) &&
         test_equal_bytes(probe_snapshot.message_buffers, tkmc_mbfcbs,
                          sizeof(probe_snapshot.message_buffers)) &&
         test_equal_bytes(&probe_snapshot.free_message_buffers,
                          &tkmc_free_mbfcb,
                          sizeof(probe_snapshot.free_message_buffers)) &&
         probe_snapshot.running == current &&
         probe_snapshot.scheduled == next &&
         probe_snapshot.isr == tkmc_isr_depth &&
         probe_snapshot.msip == in_w(PROBE_MSIP);
}

static inline const char *isr_probes_make_objects(void) {
  probe_semid = tk_cre_sem(&(T_CSEM){.maxsem = 1, .isemcnt = 1});
  probe_flgid = tk_cre_flg(&(T_CFLG){.flgatr = TA_WSGL, .iflgptn = 1});
  probe_mbxid = tk_cre_mbx(&(T_CMBX){.mbxatr = TA_TFIFO});
  probe_mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                     .bufsz = PROBE_WAIT_MBF_BYTES,
                                     .maxmsz = PROBE_WAIT_MBF_MAX_MESSAGE,
                                     .bufptr = probe_wait_mbf_ring});
  for (UINT i = 0; i < PROBE_WAIT_MBF_MAX_MESSAGE; ++i) {
    probe_wait_mbf_message[i] = (UB)(0xa0 + i);
  }
  if (probe_semid <= 0 || probe_flgid <= 0 || probe_mbxid <= 0 ||
      probe_mbfid <= 0 ||
      tk_snd_mbx(probe_mbxid, &probe_fixture_message) != E_OK) {
    return "object setup";
  }
  // Before the first task runs tk_snd_mbf() refuses every call, so there the
  // ring stays empty and only the send could succeed at once.
  if (current != NULL && tk_snd_mbf(probe_mbfid, probe_wait_mbf_message,
                                    PROBE_WAIT_MBF_MESSAGE, TMO_POL) != E_OK) {
    return "message buffer setup";
  }
  return NULL;
}

static inline const char *isr_probes_delete_objects(void) {
  ER sem_deleted = tk_del_sem(probe_semid);
  ER flg_deleted = tk_del_flg(probe_flgid);
  ER mbx_deleted = tk_del_mbx(probe_mbxid);
  ER mbf_deleted = tk_del_mbf(probe_mbfid);
  if (mbf_deleted != E_OK) {
    return "could not delete the fixture message buffer";
  }
  if (sem_deleted != E_OK) {
    return "could not delete the fixture semaphore";
  }
  if (flg_deleted != E_OK) {
    return "could not delete the fixture event flag";
  }
  if (mbx_deleted != E_OK) {
    return "could not delete the fixture mailbox";
  }
  return NULL;
}

// Sources are masked before probing with MIE on; this never nests a trap.
static inline const char *isr_probes_waits(void) {
  UINT saved_sources;
  __asm__ volatile("csrrw %0, mie, zero" : "=r"(saved_sources)::"memory");
  static const TMO limits[] = {TMO_POL, 50, TMO_FEVR};
  const char *failure = NULL;
  for (UINT irq = 0; irq < 2 && !failure; ++irq) {
    if (irq) {
      EI(0);
    }
    for (UINT limit = 0; limit < 3 && !failure; ++limit) {
      for (UINT api = 0; api < 7 && !failure; ++api) {
        UINT pattern = PROBE_SENTINEL;
        T_MSG *received = &probe_sentinel;
        for (UINT i = 0; i < PROBE_WAIT_MBF_MAX_MESSAGE; ++i) {
          probe_wait_mbf_received[i] = (UB)PROBE_SENTINEL;
        }
        test_copy_bytes(probe_wait_mbf_ring_before, probe_wait_mbf_ring,
                        sizeof(probe_wait_mbf_ring));
        isr_probes_capture();
        ER result;
        switch (api) {
        case 0:
          result = tk_dly_tsk((RELTIM)limits[limit]);
          break;
        case 1:
          result = tk_slp_tsk(limits[limit]);
          break;
        case 2:
          result = tk_wai_sem(probe_semid, 1, limits[limit]);
          break;
        case 3:
          result = tk_wai_flg(probe_flgid, 1, TWF_ORW | TWF_CLR, &pattern,
                              limits[limit]);
          break;
        case 4:
          result = tk_rcv_mbx(probe_mbxid, &received, limits[limit]);
          break;
        case 5:
          result = tk_snd_mbf(probe_mbfid, probe_wait_mbf_message,
                              PROBE_WAIT_MBF_MESSAGE, limits[limit]);
          break;
        default:
          result =
              tk_rcv_mbf(probe_mbfid, probe_wait_mbf_received, limits[limit]);
          break;
        }
        BOOL received_untouched = TRUE;
        for (UINT i = 0; i < PROBE_WAIT_MBF_MAX_MESSAGE; ++i) {
          received_untouched &=
              probe_wait_mbf_received[i] == (UB)PROBE_SENTINEL;
        }
        if (result != E_CTX || test_irq_enabled() != (BOOL)irq ||
            pattern != PROBE_SENTINEL || received != &probe_sentinel ||
            !received_untouched ||
            !test_equal_bytes(probe_wait_mbf_ring_before, probe_wait_mbf_ring,
                              sizeof(probe_wait_mbf_ring)) ||
            !isr_probes_unchanged()) {
          failure = "wait refusal changed state, output or interrupt status";
        }
      }
    }
    UINT ignored;
    DI(ignored);
  }
  __asm__ volatile("csrw mie, %0" ::"r"(saved_sources) : "memory");
  return failure;
}

// The task that the handler creates and must leave dormant. The case starts it
// afterwards, so that it frees its TCB.
static inline void isr_probes_created(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  tk_exd_tsk();
}

static inline BOOL isr_probes_call_ok(ER result, BOOL returns_id) {
  return !((returns_id ? result <= E_OK : result != E_OK) ||
           test_irq_enabled());
}

static inline const char *isr_probes_compatible_calls(void) {
  static UW probe_stack[256 * TEST_STACK_SCALE] __attribute__((aligned(16)));
  probe_task = tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF,
                                    .task = (FP)isr_probes_created,
                                    .itskpri = PROBE_PRIORITY,
                                    .stksz = sizeof(probe_stack),
                                    .bufptr = probe_stack});
  if (!isr_probes_call_ok(probe_task, TRUE)) {
    return "tk_cre_tsk failed or changed IRQ state";
  }

  probe_sem = tk_cre_sem(&(T_CSEM){.maxsem = 1});
  if (!isr_probes_call_ok(probe_sem, TRUE)) {
    return "tk_cre_sem failed or changed IRQ state";
  }

  probe_flag = tk_cre_flg(&(T_CFLG){.flgatr = TA_WSGL, .iflgptn = 1});
  if (!isr_probes_call_ok(probe_flag, TRUE)) {
    return "tk_cre_flg failed or changed IRQ state";
  }

  probe_deleted_flag = tk_cre_flg(&(T_CFLG){.flgatr = TA_WSGL, .iflgptn = 1});
  if (!isr_probes_call_ok(probe_deleted_flag, TRUE)) {
    return "second tk_cre_flg failed or changed IRQ state";
  }

  probe_mbx = tk_cre_mbx(&(T_CMBX){.mbxatr = TA_TFIFO});
  if (!isr_probes_call_ok(probe_mbx, TRUE)) {
    return "tk_cre_mbx failed or changed IRQ state";
  }

  probe_deleted_mbx = tk_cre_mbx(&(T_CMBX){.mbxatr = TA_TFIFO});
  if (!isr_probes_call_ok(probe_deleted_mbx, TRUE)) {
    return "second tk_cre_mbx failed or changed IRQ state";
  }

  if (!isr_probes_call_ok(tk_clr_flg(probe_flag, 0), FALSE)) {
    return "tk_clr_flg failed or changed IRQ state";
  }

  // After tk_clr_flg(): the pattern that the call reports is the cleared one.
  probe_flag_state =
      (T_RFLG){.exinf = &probe_unwritten, .wtsk = -1, .flgptn = PROBE_SENTINEL};
  if (!isr_probes_call_ok(tk_ref_flg(probe_flag, &probe_flag_state), FALSE)) {
    return "tk_ref_flg failed or changed IRQ state";
  }

  if (!isr_probes_call_ok(tk_del_flg(probe_deleted_flag), FALSE)) {
    return "tk_del_flg failed or changed IRQ state";
  }

  probe_sem_state =
      (T_RSEM){.exinf = &probe_unwritten, .wtsk = -1, .semcnt = -1};
  if (!isr_probes_call_ok(tk_ref_sem(probe_sem, &probe_sem_state), FALSE)) {
    return "tk_ref_sem failed or changed IRQ state";
  }

  if (!isr_probes_call_ok(tk_del_sem(probe_sem), FALSE)) {
    return "tk_del_sem failed or changed IRQ state";
  }

  if (!isr_probes_call_ok(tk_del_mbx(probe_deleted_mbx), FALSE)) {
    return "tk_del_mbx failed or changed IRQ state";
  }

  if (!isr_probes_call_ok(tk_snd_mbx(probe_mbx, &probe_message), FALSE)) {
    return "tk_snd_mbx failed or changed IRQ state";
  }

  // After tk_snd_mbx(): the message that the call queued is the next one.
  probe_mbx_state = (T_RMBX){
      .exinf = &probe_unwritten, .wtsk = -1, .pk_msg = &probe_sentinel};
  if (!isr_probes_call_ok(tk_ref_mbx(probe_mbx, &probe_mbx_state), FALSE)) {
    return "tk_ref_mbx failed or changed IRQ state";
  }
  return NULL;
}

static inline T_CMBF isr_probes_mbf_packet(UB *buffer) {
  return (T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                  .bufsz = PROBE_MBF_BYTES,
                  .maxmsz = PROBE_MBF_MAX_MESSAGE,
                  .bufptr = buffer};
}

// A handler may neither create nor delete a message buffer, nor refer to its
// state, even with valid arguments (docs/kernel/interrupts.md).
static inline const char *isr_probes_message_buffer_refusals(void) {
  isr_probes_capture();
  // No field of the packet may be written: each starts with a value the kernel
  // never reports.
  static int unwritten;
  static T_RMBF state;
  state = (T_RMBF){.exinf = &unwritten,
                   .wtsk = -1,
                   .stsk = -1,
                   .msgsz = -1,
                   .frbufsz = -1,
                   .maxmsz = -1};
  ER referred = tk_ref_mbf(probe_mbf, &state);
  if (referred != E_CTX || test_irq_enabled() || !isr_probes_unchanged() ||
      state.exinf != &unwritten || state.wtsk != -1 || state.stsk != -1 ||
      state.msgsz != -1 || state.frbufsz != -1 || state.maxmsz != -1) {
    return "tk_ref_mbf in an ISR was not refused without changes";
  }
  isr_probes_capture();
  T_CMBF packet = isr_probes_mbf_packet(probe_next_mbf_buffer);
  ER created = tk_cre_mbf(&packet);
  if (created != E_CTX || test_irq_enabled() || !isr_probes_unchanged()) {
    return "tk_cre_mbf in an ISR was not refused without changes";
  }
  isr_probes_capture();
  ER deleted = tk_del_mbf(probe_mbf);
  if (deleted != E_CTX || test_irq_enabled() || !isr_probes_unchanged()) {
    return "tk_del_mbf in an ISR was not refused without changes";
  }
  return NULL;
}

// Whether a dispatch was requested (MSIP set), clearing the request, so that
// the next call is seen to make one of its own or none.
static inline BOOL isr_probes_take_dispatch_request(void) {
  BOOL requested = in_w(PROBE_MSIP) != 0;
  out_w(PROBE_MSIP, 0);
  return requested;
}

// The required calls that make a task ready or end its wait. Each must request
// a dispatch, as the task it makes ready outranks the interrupted one, and none
// of the tasks may run before the handler returns.
static inline const char *isr_probes_required_calls(void) {
  ER result = tk_sta_tsk(probe_start_task, PROBE_STACD);
  if (!isr_probes_call_ok(result, FALSE) ||
      !isr_probes_take_dispatch_request()) {
    return "tk_sta_tsk failed, changed IRQ state or requested no dispatch";
  }
  result = tk_wup_tsk(probe_sleeper);
  if (!isr_probes_call_ok(result, FALSE) ||
      !isr_probes_take_dispatch_request()) {
    return "tk_wup_tsk failed, changed IRQ state or requested no dispatch";
  }
  result = tk_rel_wai(probe_waiter);
  if (!isr_probes_call_ok(result, FALSE) ||
      !isr_probes_take_dispatch_request()) {
    return "tk_rel_wai failed, changed IRQ state or requested no dispatch";
  }
  // The waiter of the flag leaves with E_DLT, as it outranks the interrupted
  // task.
  result = tk_del_flg(probe_waited_flag);
  if (!isr_probes_call_ok(result, FALSE) ||
      !isr_probes_take_dispatch_request()) {
    return "tk_del_flg failed, changed IRQ state or requested no dispatch";
  }
  // No task waits on the flag: this call makes no task ready.
  if (!isr_probes_call_ok(tk_set_flg(probe_flgid, 2), FALSE)) {
    return "tk_set_flg failed or changed IRQ state";
  }
  if (probe_woken_ran != 0) {
    return "a task made ready by the handler ran before it returned";
  }
  return NULL;
}

/// Everything a handler is probed with, with the first failure's reason.
/// A dispatch request already pending, from a call the handler made earlier,
/// is taken off MSIP before the refused calls and the required ones, so that a
/// refused call that requests a dispatch changes the snapshot and each required
/// call is seen to request its own. The requests go back on return, so the
/// handler's exit dispatches as it would have.
static inline const char *isr_probes_run_handler_calls(void) {
  BOOL requested = isr_probes_take_dispatch_request();
  const char *failure = isr_probes_waits();
  if (!failure) {
    failure = isr_probes_compatible_calls();
    // A compatible call may request a dispatch for a task already ready.
    requested |= isr_probes_take_dispatch_request();
  }
  if (!failure) {
    failure = isr_probes_message_buffer_refusals();
  }
  if (!failure) {
    // Also after a failure: the calls before it made tasks ready, and a spare
    // request only makes the exit schedule the same task again.
    failure = isr_probes_required_calls();
    requested = TRUE;
  }
  if (requested) {
    out_w(PROBE_MSIP, 1);
  }
  return failure;
}

/// How many of the tasks that the handler made ready have run.
static inline UINT isr_probes_woken_ran(void) { return probe_woken_ran; }

static inline void isr_probes_sleeper(void *arg) {
  (void)arg;
  probe_sleeper_result = tk_slp_tsk(PROBE_WAKE_MS);
  ++probe_woken_ran;
}

static inline void isr_probes_waiter(void *arg) {
  (void)arg;
  probe_waiter_result = tk_dly_tsk(PROBE_WAKE_MS);
  ++probe_woken_ran;
}

static inline void isr_probes_flag_waiter(void *arg) {
  (void)arg;
  UINT pattern = PROBE_SENTINEL;
  probe_flag_waiter_result =
      tk_wai_flg(probe_waited_flag, 1, TWF_ORW, &pattern, TMO_FEVR);
  ++probe_woken_ran;
}

static inline void isr_probes_started(INT stacd, void *exinf) {
  (void)exinf;
  probe_started_stacd = stacd;
  ++probe_woken_ran;
  // A task that returns ends with tk_ext_tsk(), which keeps the TCB.
  tk_exd_tsk();
}

/// Makes what the handler calls need: a message buffer for it to fail to
/// delete, a pending wake-up for the task that the trap interrupts, a task for
/// it to start, one asleep and one in a delay for it to wake, and one that
/// waits for ever on a flag for it to delete. The tasks take priority, which
/// must be above the case's, so that they wait before this returns.
static inline const char *isr_probes_prepare(PRI priority) {
  T_CMBF packet = isr_probes_mbf_packet(probe_mbf_buffer);
  probe_mbf = tk_cre_mbf(&packet);
  if (probe_mbf <= 0) {
    return "could not create the message buffer the handler fails to delete";
  }
  // A kernel that lets a handler consume the wake-up count would show it here.
  current->wupcnt = 1;
  static UW start_stack[256 * TEST_STACK_SCALE] __attribute__((aligned(16)));
  probe_start_task = tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF,
                                          .task = (FP)isr_probes_started,
                                          .itskpri = priority,
                                          .stksz = sizeof(start_stack),
                                          .bufptr = start_stack});
  // Seeded with values the kernel never writes, so that a task that never ran
  // or never woke up fails the checks.
  probe_sleeper_result = E_SYS;
  probe_waiter_result = E_SYS;
  probe_flag_waiter_result = E_SYS;
  probe_started_stacd = 0;
  probe_woken_ran = 0;
  probe_waited_flag = tk_cre_flg(&(T_CFLG){.flgatr = TA_WSGL, .iflgptn = 0});
  probe_sleeper = test_spawn(isr_probes_sleeper, priority, NULL);
  probe_waiter = test_spawn(isr_probes_waiter, priority, NULL);
  probe_flag_waiter = test_spawn(isr_probes_flag_waiter, priority, NULL);
  if (probe_start_task <= 0 || probe_waited_flag <= 0 || probe_sleeper <= 0 ||
      probe_waiter <= 0 || probe_flag_waiter <= 0 ||
      test_task_state(probe_sleeper) != TTS_WAI ||
      test_task_state(probe_waiter) != TTS_WAI ||
      test_task_state(probe_flag_waiter) != TTS_WAI) {
    return "the tasks the handler wakes are not waiting";
  }
  return NULL;
}

/// What the handler's calls left behind, once the tasks they made ready ran.
/// Deletes the message buffers that prepare() and the probes made, the event
/// flag the probes made, and ends the task the probes created.
static inline void isr_probes_assert_effects(void) {
  // The handler checked the result of each call where it made it; this checks
  // what the calls left behind.
  TEST_ASSERT_EQUAL(E_NOEXS, tk_sig_sem(probe_sem, 1));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_set_flg(probe_deleted_flag, 1));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_snd_mbx(probe_deleted_mbx, &probe_message));
  UINT pattern = 1;
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(probe_flag, 1, TWF_ORW, &pattern, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_del_flg(probe_flag));

  // What the three tk_ref_xxx() calls reported: the cleared pattern of the
  // flag, the semaphore with no unit, and the message that the handler sent.
  TEST_ASSERT_NULL(probe_flag_state.exinf);
  TEST_ASSERT_EQUAL(0, probe_flag_state.wtsk);
  TEST_ASSERT_EQUAL_HEX32(0, probe_flag_state.flgptn);
  TEST_ASSERT_NULL(probe_sem_state.exinf);
  TEST_ASSERT_EQUAL(0, probe_sem_state.wtsk);
  TEST_ASSERT_EQUAL(0, probe_sem_state.semcnt);
  TEST_ASSERT_NULL(probe_mbx_state.exinf);
  TEST_ASSERT_EQUAL(0, probe_mbx_state.wtsk);
  TEST_ASSERT_EQUAL_PTR(&probe_message, probe_mbx_state.pk_msg);
  T_MSG *received = NULL;
  TEST_ASSERT_EQUAL(E_OK, tk_rcv_mbx(probe_mbx, &received, TMO_POL));
  TEST_ASSERT_EQUAL_PTR(&probe_message, received);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbx(probe_mbx));
  // The ID the handler failed to delete is still there, and a task can still
  // create one. A slot the handler took would show only in
  // isr_probes_unchanged().
  T_CMBF next_packet = isr_probes_mbf_packet(probe_next_mbf_buffer);
  ID next_mbf = tk_cre_mbf(&next_packet);
  TEST_ASSERT_GREATER_THAN(0, next_mbf);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(next_mbf));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(probe_mbf));

  TEST_ASSERT_EQUAL_UINT_MESSAGE(PROBE_READIED_TASKS, probe_woken_ran,
                                 "a task the handler made ready did not run");
  TEST_ASSERT_EQUAL_INT(PROBE_STACD, probe_started_stacd);
  TEST_ASSERT_EQUAL(E_OK, probe_sleeper_result);
  TEST_ASSERT_EQUAL(E_RLWAI, probe_waiter_result);
  TEST_ASSERT_EQUAL(E_DLT, probe_flag_waiter_result);
  TEST_ASSERT_EQUAL(E_NOEXS, tk_set_flg(probe_waited_flag, 1));
  TEST_ASSERT_EQUAL_UINT(1, current->wupcnt);
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_POL));
  // The handler left the task it created dormant; started, it frees its TCB.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(probe_task, 0));
  TEST_ASSERT_EQUAL_UINT(TTS_NOEXS, test_task_state(probe_task));
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A25345_2220_76B3_8F3A_726B0205655C */
