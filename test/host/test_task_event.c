/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task events: tk_sig_tev() and tk_wai_tev().

#include <limits.h>
#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

// The bit that tk_ref_tsk() reports for each event number, 1 to 8. Written out
// on purpose: a test that computed 1 << (number - 1) would pass whatever shift
// the kernel used.
static const UINT EVENT_BITS[] = {0x01, 0x02, 0x04, 0x08,
                                  0x10, 0x20, 0x40, 0x80};

// Calls tk_sig_tev() in a context, and fails the running test if the call
// changes the interrupt flag or the ISR state.
static ER send_event(ID tskid, INT tskevt, BOOL interrupts_off, BOOL in_isr) {
  const host_context_t entered = host_enter(in_isr, interrupts_off);
  const ER ercd = tk_sig_tev(tskid, tskevt);
  const BOOL enabled = host_interrupts_enabled();
  const BOOL still_in_isr = tkmc_in_isr();
  host_leave(entered);
  TEST_ASSERT_EQUAL(!interrupts_off, enabled);
  TEST_ASSERT_EQUAL(in_isr, still_in_isr);
  return ercd;
}

// The four contexts of a call: a task, a task inside DI(), an ISR, and an ISR
// that has turned interrupts on again.
static BOOL context_interrupts_off(UINT context) { return (context & 1) != 0; }
static BOOL context_in_isr(UINT context) { return (context & 2) != 0; }
enum { CONTEXT_COUNT = 4 };

static void
test_tk_sig_tev_sets_bit_of_each_event_number_for_that_task_only(void) {
  for (INT number = 1; number <= 8; ++number) {
    host_reset();
    const ID running = host_make_task(HOST_HIGH_PRIORITY);
    const ID other = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(running);
    char label[32];
    snprintf(label, sizeof(label), "event %d", (int)number);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sig_tev(other, number), label);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(EVENT_BITS[number - 1],
                                   host_refer(other).tskevent, label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_refer(running).tskevent, label);
    host_check_kernel_state();
  }
}

// The specification keeps whether an event occurred, not how many times.
static void test_tk_sig_tev_keeps_that_event_occurred_not_how_often(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(other, 3));
  }
  TEST_ASSERT_EQUAL_UINT(0x04, host_refer(other).tskevent);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(other, 1));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(other, 8));
  TEST_ASSERT_EQUAL_UINT(0x85, host_refer(other).tskevent);
  host_check_kernel_state();
}

static void test_tk_sig_tev_sends_to_caller_for_tsk_self_and_for_own_id(void) {
  const ID running = host_make_task(HOST_HIGH_PRIORITY);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(running);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(TSK_SELF, 2));
  TEST_ASSERT_EQUAL_UINT(0x02, host_refer(running).tskevent);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(running, 4));
  TEST_ASSERT_EQUAL_UINT(0x0a, host_refer(running).tskevent);
  TEST_ASSERT_EQUAL_UINT(0, host_refer(other).tskevent);
  host_check_kernel_state();
}

// A task that waits for something else, or for nothing, is not released by an
// event: tk_ref_tsk() shows the event and no other change.
static void
test_tk_sig_tev_changes_only_event_of_task_that_does_not_wait_for_events(void) {
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  static const struct {
    const char *name;
    host_target_t target;
  } TARGETS[] = {
      {"the running task", HOST_TARGET_RUNNING},
      {"a ready task", HOST_TARGET_READY},
      {"a task that sleeps", HOST_TARGET_WAITING},
  };
  for (UINT i = 0; i < HOST_COUNT(TARGETS); ++i) {
    const ID tskid = host_target_id(&scene, TARGETS[i].target, 0);
    T_RTSK expected = host_refer(tskid);
    expected.tskevent = 0x10;

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sig_tev(tskid, 5), TARGETS[i].name);

    const T_RTSK after = host_refer(tskid);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&expected, &after, sizeof(expected),
                                     TARGETS[i].name);
  }
  host_check_kernel_state();
}

// The specification marks every context ○. An ISR has interrupted the running
// task, which it may send to like any other.
static void test_tk_sig_tev_sets_event_in_every_context(void) {
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    host_reset();
    const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
    char label[48];
    snprintf(label, sizeof(label), "%s, interrupts %s",
             context_in_isr(context) ? "an ISR" : "a task",
             context_interrupts_off(context) ? "off" : "on");

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK,
                                  send_event(scene.ready, 2,
                                             context_interrupts_off(context),
                                             context_in_isr(context)),
                                  label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK,
                                  send_event(scene.running, 3,
                                             context_interrupts_off(context),
                                             context_in_isr(context)),
                                  label);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x02, host_refer(scene.ready).tskevent,
                                   label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x04, host_refer(scene.running).tskevent,
                                   label);
    host_check_kernel_state();
  }
}

// What a call returns, by the order of the checks: E_ID, then E_PAR, then
// E_NOEXS, then E_OBJ. A refusal changes nothing. An ISR has no task of its
// own, so TSK_SELF is E_ID there.
static void
test_tk_sig_tev_checks_id_number_existence_and_state_in_order_in_every_context(
    void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    INT tskevt;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, 1, E_ID, E_ID},
      {"an ID above the range", HOST_TARGET_LITERAL, CFN_MAX_TSKID + 1, 1, E_ID,
       E_ID},
      {"an ID out of range and a bad number", HOST_TARGET_LITERAL, -1, 0, E_ID,
       E_ID},
      {"number 0", HOST_TARGET_READY, 0, 0, E_PAR, E_PAR},
      {"number 9", HOST_TARGET_READY, 0, 9, E_PAR, E_PAR},
      {"a negative number", HOST_TARGET_READY, 0, -1, E_PAR, E_PAR},
      {"a bad number and a missing task", HOST_TARGET_MISSING, 0, 0, E_PAR,
       E_PAR},
      {"a bad number and a dormant task", HOST_TARGET_DORMANT, 0, 9, E_PAR,
       E_PAR},
      {"a missing task", HOST_TARGET_MISSING, 0, 1, E_NOEXS, E_NOEXS},
      {"a dormant task", HOST_TARGET_DORMANT, 0, 1, E_OBJ, E_OBJ},
      {"a ready task", HOST_TARGET_READY, 0, 8, E_OK, E_OK},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, 1, E_OK, E_ID},
  };
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      host_reset();
      const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      char label[96];
      snprintf(label, sizeof(label), "%s, interrupts %s, %s",
               context_in_isr(context) ? "an ISR" : "a task",
               context_interrupts_off(context) ? "off" : "on", CALLS[i].name);
      const ER expected =
          context_in_isr(context) ? CALLS[i].in_isr : CALLS[i].in_task;
      host_snapshot_t before;
      host_take_snapshot(&before);

      const ER ercd =
          send_event(tskid, CALLS[i].tskevt, context_interrupts_off(context),
                     context_in_isr(context));

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
      if (expected != E_OK) {
        host_assert_unchanged(&before, label);
      }
    }
  }
}

// The code before the first task has no task of its own either.
static void test_tk_sig_tev_refuses_tsk_self_before_first_task(void) {
  host_snapshot_t before;
  host_take_snapshot(&before);

  TEST_ASSERT_EQUAL_INT(E_ID, tk_sig_tev(TSK_SELF, 1));

  host_assert_unchanged(&before, "no task runs yet");
}

// A task that ends loses its events: tk_ref_tsk() reports none for a dormant
// task, and the one that starts again has none.
static void test_tk_sta_tsk_starts_task_without_events_of_its_last_run(void) {
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  const ID target = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(caller);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(target, 1));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(target, 8));
  TEST_ASSERT_EQUAL_UINT(0x81, host_refer(target).tskevent);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(target));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_refer(target).tskevent, "dormant");

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(target, 0));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, host_refer(target).tskevent, "started");
  host_check_kernel_state();
}

// Sends each event in events to a task with tk_sig_tev().
static void send_events(ID tskid, UINT events) {
  for (INT number = 1; number <= 8; ++number) {
    if ((events & EVENT_BITS[number - 1]) != 0) {
      TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(tskid, number));
    }
  }
}

// Two tasks of one priority, the first one running with the events in pending
// (sent with tk_sig_tev()): a call that wrongly yields would change a snapshot.
typedef struct {
  ID self;
  ID peer;
} pair_t;

static pair_t tasks_with_events(UINT pending) {
  const pair_t tasks = {host_make_task(HOST_HIGH_PRIORITY),
                        host_make_task(HOST_HIGH_PRIORITY)};
  host_set_current(tasks.self);
  send_events(tasks.self, pending);
  TEST_ASSERT_EQUAL_UINT(pending, host_refer(tasks.self).tskevent);
  return tasks;
}

// The time limits to try: a poll, one that may run out, and none.
static const TMO LIMITS[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};

// The time limits of a call that waits.
static const TMO WAITS[] = {TMO_FEVR, HOST_WAIT_MS};

// The second task of a pair waits for the events in waiptn, after the events in
// pending were sent to it, and the first task runs again. The cause of the
// wake-up of the second task is E_SYS, which no wait gives, so that a task that
// is not told shows.
static pair_t peer_waits_for_events(UINT pending, UINT waiptn, TMO tmout) {
  const pair_t tasks = tasks_with_events(0x00);
  send_events(tasks.peer, pending);
  host_set_current(tasks.peer);
  HOST_EXPECT_WAIT(tk_wai_tev(waiptn, tmout));
  host_set_current(tasks.self);
  host_tcb(tasks.peer)->wupcause = E_SYS;
  return tasks;
}

// An awaited event that occurred already ends the call at once, whatever the
// time limit: the call returns the events as they were, and clears the ones it
// waited for and no others.
static void
test_tk_wai_tev_returns_events_and_clears_those_waited_for_when_one_occurred(
    void) {
  static const struct {
    UINT pending;
    UINT waiptn;
    UINT remaining; // The events that occurred and were not waited for.
  } ROWS[] = {
      {0x05, 0x01, 0x04}, {0x0a, 0x03, 0x08}, {0xff, 0xff, 0x00},
      {0x80, 0x80, 0x00}, {0x01, 0x81, 0x00},
  };
  for (UINT l = 0; l < HOST_COUNT(LIMITS); ++l) {
    for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
      host_reset();
      const ID self = tasks_with_events(ROWS[r].pending).self;
      const UINT requests = host_write_count(HOST_MSIP);
      char label[64];
      snprintf(label, sizeof(label), "events 0x%02x, wait for 0x%02x, limit %d",
               ROWS[r].pending, ROWS[r].waiptn, (int)LIMITS[l]);

      TEST_ASSERT_EQUAL_INT_MESSAGE(
          (INT)ROWS[r].pending, tk_wai_tev(ROWS[r].waiptn, LIMITS[l]), label);

      const T_RTSK after = host_refer(self);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(ROWS[r].remaining, after.tskevent, label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RUN, after.tskstat, label);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, after.tskwait, label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                     label);
      host_check_kernel_state();
    }
  }
}

// A poll finds no awaited event: it fails with E_TMOUT and changes nothing, the
// events that occurred included.
static void
test_tk_wai_tev_poll_fails_with_e_tmout_when_no_awaited_event_occurred(void) {
  static const struct {
    UINT pending;
    UINT waiptn;
  } ROWS[] = {{0x00, 0x01}, {0x04, 0x01}, {0xfe, 0x01}, {0x7f, 0x80}};
  for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
    host_reset();
    tasks_with_events(ROWS[r].pending);
    char label[48];
    snprintf(label, sizeof(label), "events 0x%02x, wait for 0x%02x",
             ROWS[r].pending, ROWS[r].waiptn);
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_TMOUT, tk_wai_tev(ROWS[r].waiptn, TMO_POL),
                                  label);

    host_assert_unchanged(&before, label);
    host_check_kernel_state();
  }
}

// The events that occurred are all there, so a call that wrongly takes a bit
// that is not an event, or the first bit it finds, would show.
static void
test_tk_wai_tev_refuses_invalid_arguments_with_e_par_and_changes_nothing(void) {
  static const struct {
    const char *name;
    UINT waiptn;
    TMO tmout;
  } ROWS[] = {
      {"no event", 0x00, HOST_WAIT_MS},
      {"a bit above event 8", 0x100, HOST_WAIT_MS},
      {"an event and a bit above event 8", 0x101, TMO_POL},
      {"the top bit", 0x80000000U, TMO_FEVR},
      {"every bit", 0xffffffffU, HOST_WAIT_MS},
      {"a time limit below TMO_FEVR", 0x01, TMO_FEVR - 1},
      {"the lowest time limit", 0x01, INT_MIN},
  };
  for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
    host_reset();
    tasks_with_events(0xff);
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_PAR, tk_wai_tev(ROWS[r].waiptn, ROWS[r].tmout), ROWS[r].name);

    host_assert_unchanged(&before, ROWS[r].name);
    host_check_kernel_state();
  }
}

// A task that waits for events has one wait factor for each event it awaits:
// TTW_EV1 to TTW_EV8 are the bits of waiptn, moved up, and there is no object.
// The events that occurred are the ones it does not await.
static void test_tk_wai_tev_waits_with_wait_factor_of_each_event_awaited(void) {
  static const struct {
    UINT waiptn;
    UW tskwait;
  } ROWS[] = {
      {0x01, TTW_EV1},
      {0x02, TTW_EV2},
      {0x04, TTW_EV3},
      {0x08, TTW_EV4},
      {0x10, TTW_EV5},
      {0x20, TTW_EV6},
      {0x40, TTW_EV7},
      {0x80, TTW_EV8},
      {0x05, TTW_EV1 | TTW_EV3},
      {0xff, TTW_EV1 | TTW_EV2 | TTW_EV3 | TTW_EV4 | TTW_EV5 | TTW_EV6 |
                 TTW_EV7 | TTW_EV8},
  };
  for (UINT l = 0; l < HOST_COUNT(WAITS); ++l) {
    for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
      host_reset();
      const UINT pending = 0xff & ~ROWS[r].waiptn;
      const ID self = tasks_with_events(pending).self;
      char label[64];
      snprintf(label, sizeof(label), "wait for 0x%02x, limit %d",
               ROWS[r].waiptn, (int)WAITS[l]);

      HOST_EXPECT_WAIT(tk_wai_tev(ROWS[r].waiptn, WAITS[l]));

      const T_RTSK waiting = host_refer(self);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, waiting.tskstat, label);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(ROWS[r].tskwait, waiting.tskwait, label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, waiting.wid, label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(pending, waiting.tskevent, label);
      host_check_kernel_queues();
    }
  }
}

// The time limit ends the wait as it ends every wait: the task is ready, with
// E_TMOUT as the cause of its wake-up, and its events are as they were.
static void
test_tk_wai_tev_ends_with_e_tmout_after_time_limit_and_keeps_events(void) {
  const ID self = tasks_with_events(0x08).self;
  TCB *tcb = host_tcb(self);

  // 50 ms is 5 ticks, plus one because the first tick comes at any time.
  HOST_EXPECT_WAIT(tk_wai_tev(0x01, 50));
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_timer_queue, &tcb->head));

  host_tick(5);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, tcb->tskstat);
  host_tick(1);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, tcb->tskstat);
  TEST_ASSERT_EQUAL(E_TMOUT, tcb->wupcause);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_timer_queue));
  TEST_ASSERT_EQUAL_UINT(0x08, host_refer(self).tskevent);
  host_check_kernel_state();
}

// tk_rel_wai() ends the wait with E_RLWAI, and the events stay.
static void test_tk_rel_wai_ends_wait_for_events_and_keeps_events(void) {
  const pair_t tasks = tasks_with_events(0x08);
  TCB *tcb = host_tcb(tasks.self);
  HOST_EXPECT_WAIT(tk_wai_tev(0x01, TMO_FEVR));

  host_set_current(tasks.peer);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_rel_wai(tasks.self));

  TEST_ASSERT_EQUAL_UINT(TTS_RDY, tcb->tskstat);
  TEST_ASSERT_EQUAL(E_RLWAI, tcb->wupcause);
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(tasks.self).tskwait);
  TEST_ASSERT_EQUAL_UINT(0x08, host_refer(tasks.self).tskevent);
  host_check_kernel_state();
}

// A task that disabled the wait factor of any event it awaits is refused with
// E_DISWAI, even when an awaited event occurred and the call could end at once,
// and when the call is a poll that would fail. Nothing changes.
static void
test_tk_wai_tev_returns_e_diswai_when_any_awaited_event_is_disabled(void) {
  static const struct {
    UINT waiptn;
    UW disabled;
  } ROWS[] = {
      {0x01, TTW_EV1}, {0x80, TTW_EV8}, {0x03, TTW_EV1},
      {0x03, TTW_EV2}, {0xff, TTW_EV5},
  };
  static const UINT PENDING[] = {0x00, 0xff};
  for (UINT p = 0; p < HOST_COUNT(PENDING); ++p) {
    for (UINT l = 0; l < HOST_COUNT(LIMITS); ++l) {
      for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
        host_reset();
        tasks_with_events(PENDING[p]);
        TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, ROWS[r].disabled));
        char label[96];
        snprintf(label, sizeof(label),
                 "events 0x%02x, wait for 0x%02x, disabled 0x%x, limit %d",
                 PENDING[p], ROWS[r].waiptn, (unsigned)ROWS[r].disabled,
                 (int)LIMITS[l]);
        host_snapshot_t before;
        host_take_snapshot(&before);

        TEST_ASSERT_EQUAL_INT_MESSAGE(
            E_DISWAI, tk_wai_tev(ROWS[r].waiptn, LIMITS[l]), label);

        host_assert_unchanged(&before, label);
        host_check_kernel_state();
      }
    }
  }
}

// The task disabled the factors of events it does not await, and of other
// waits: the call ends at once when an awaited event occurred, and waits when
// none did.
static void
test_tk_wai_tev_ignores_disabled_factors_that_are_not_awaited_events(void) {
  static const struct {
    UINT waiptn;
    UW disabled;
  } ROWS[] = {
      {0x01,
       TTW_EV2 | TTW_EV3 | TTW_EV4 | TTW_EV5 | TTW_EV6 | TTW_EV7 | TTW_EV8},
      {0x80,
       TTW_EV1 | TTW_EV2 | TTW_EV3 | TTW_EV4 | TTW_EV5 | TTW_EV6 | TTW_EV7},
      {0x05, TTW_EV2 | TTW_EV4 | TTW_SLP | TTW_SEM | TTX_SVC},
  };
  for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
    for (UINT l = 0; l < HOST_COUNT(LIMITS); ++l) {
      host_reset();
      const ID self = tasks_with_events(0xff).self;
      TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, ROWS[r].disabled));
      char label[64];
      snprintf(label, sizeof(label), "wait for 0x%02x, limit %d",
               ROWS[r].waiptn, (int)LIMITS[l]);

      TEST_ASSERT_EQUAL_INT_MESSAGE(0xff, tk_wai_tev(ROWS[r].waiptn, LIMITS[l]),
                                    label);

      TEST_ASSERT_EQUAL_UINT_MESSAGE(0xff & ~ROWS[r].waiptn,
                                     host_refer(self).tskevent, label);
      host_check_kernel_state();
    }

    host_reset();
    const ID self = tasks_with_events(0x00).self;
    TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, ROWS[r].disabled));

    HOST_EXPECT_WAIT(tk_wai_tev(ROWS[r].waiptn, TMO_FEVR));

    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_refer(self).tskstat,
                                   "waits when no event occurred");
    host_check_kernel_queues();
  }
}

// tk_dis_wai() ends the wait of a task that waits for events when it disables
// the factor of any one of them, and leaves it waiting when it disables only
// the factor of an event that the task does not await. The events stay.
static void
test_tk_dis_wai_ends_wait_for_events_if_it_disables_one_of_the_events_awaited(
    void) {
  static const struct {
    const char *name;
    UW disabled;
    BOOL released;
  } ROWS[] = {
      {"an awaited event", TTW_EV1, TRUE},
      {"the other awaited event", TTW_EV3, TRUE},
      {"an event that is not awaited", TTW_EV2, FALSE},
      {"awaited events and another one", TTW_EV1 | TTW_EV2 | TTW_EV3, TRUE},
  };
  for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
    host_reset();
    const pair_t tasks = peer_waits_for_events(0x02, 0x05, TMO_FEVR);

    const INT waits_for = tk_dis_wai(tasks.peer, ROWS[r].disabled);

    const T_RTSK after = host_refer(tasks.peer);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[r].released ? 0
                                                   : (INT)(TTW_EV1 | TTW_EV3),
                                  waits_for, ROWS[r].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(ROWS[r].released ? TTS_RDY : TTS_WAI,
                                   after.tskstat, ROWS[r].name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(ROWS[r].released ? 0 : (TTW_EV1 | TTW_EV3),
                                     after.tskwait, ROWS[r].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[r].released ? E_DISWAI : E_SYS,
                                  host_tcb(tasks.peer)->wupcause, ROWS[r].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x02, after.tskevent, ROWS[r].name);
    host_check_kernel_state();
  }
}

// An awaited event that arrives ends the wait: the task is ready, the cause of
// its wake-up is E_OK, its time limit is gone, and the events it awaited are
// cleared while the others stay. What the call returns to the task is checked
// on QEMU, where the task runs again.
static void
test_tk_sig_tev_ends_wait_of_task_waiting_for_event_and_clears_awaited_events(
    void) {
  static const struct {
    UINT pending; // Occurred before the wait began; none of them awaited.
    UINT waiptn;
    INT sent;
    UINT remaining;
  } ROWS[] = {
      {0x00, 0x01, 1, 0x00}, {0x00, 0x05, 3, 0x00}, {0x00, 0xff, 8, 0x00},
      {0x02, 0x05, 3, 0x02}, {0xfa, 0x05, 3, 0xfa}, {0x7f, 0x80, 8, 0x7f},
  };
  for (UINT l = 0; l < HOST_COUNT(WAITS); ++l) {
    for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
      host_reset();
      const pair_t tasks =
          peer_waits_for_events(ROWS[r].pending, ROWS[r].waiptn, WAITS[l]);
      const UINT requests = host_write_count(HOST_MSIP);
      char label[96];
      snprintf(label, sizeof(label),
               "events 0x%02x, wait for 0x%02x, event %d sent, limit %d",
               ROWS[r].pending, ROWS[r].waiptn, (int)ROWS[r].sent,
               (int)WAITS[l]);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sig_tev(tasks.peer, ROWS[r].sent),
                                    label);

      const T_RTSK after = host_refer(tasks.peer);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, after.tskstat, label);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, after.tskwait, label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(ROWS[r].remaining, after.tskevent, label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, host_tcb(tasks.peer)->wupcause,
                                    label);
      TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&tkmc_timer_queue), label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                     label);
      host_check_kernel_state();
    }
  }
}

// An event that the task does not await changes its events and nothing else:
// the task goes on waiting, with its time limit.
static void test_tk_sig_tev_keeps_task_waiting_when_event_is_not_awaited(void) {
  for (UINT l = 0; l < HOST_COUNT(WAITS); ++l) {
    host_reset();
    const pair_t tasks = peer_waits_for_events(0x00, 0x05, WAITS[l]);
    const UINT requests = host_write_count(HOST_MSIP);
    char label[32];
    snprintf(label, sizeof(label), "limit %d", (int)WAITS[l]);

    for (INT number = 1; number <= 8; ++number) {
      if (number != 1 && number != 3) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sig_tev(tasks.peer, number),
                                      label);
      }
    }

    const T_RTSK after = host_refer(tasks.peer);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, after.tskstat, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(TTW_EV1 | TTW_EV3, after.tskwait, label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0xfa, after.tskevent, label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_SYS, host_tcb(tasks.peer)->wupcause, label);
    TEST_ASSERT_EQUAL_MESSAGE(
        WAITS[l] != TMO_FEVR,
        host_in_queue(&tkmc_timer_queue, &host_tcb(tasks.peer)->head), label);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   label);
    host_check_kernel_state();
  }
}

// The specification marks every context ○, so an ISR ends the wait too. The
// released task takes the processor only if it outranks the running task, and
// the call asks for the switch then.
static void
test_tk_sig_tev_ends_wait_in_every_context_and_switches_only_to_task_that_outranks_running_one(
    void) {
  static const struct {
    const char *name;
    PRI priority;
    BOOL takes_processor;
  } ROWS[] = {
      {"a higher priority", HOST_HIGH_PRIORITY - 1, TRUE},
      {"the same priority", HOST_HIGH_PRIORITY, FALSE},
      {"a lower priority", HOST_LOW_PRIORITY, FALSE},
  };
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
      host_reset();
      const ID running = host_make_task(HOST_HIGH_PRIORITY);
      const ID waiter = host_make_task(ROWS[r].priority);
      host_set_current(waiter);
      HOST_EXPECT_WAIT(tk_wai_tev(0x01, TMO_FEVR));
      host_set_current(running);
      host_tcb(waiter)->wupcause = E_SYS;
      const UINT requests = host_write_count(HOST_MSIP);
      char label[96];
      snprintf(label, sizeof(label), "%s, interrupts %s, a waiter of %s",
               context_in_isr(context) ? "an ISR" : "a task",
               context_interrupts_off(context) ? "off" : "on", ROWS[r].name);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK,
                                    send_event(waiter, 1,
                                               context_interrupts_off(context),
                                               context_in_isr(context)),
                                    label);

      TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_refer(waiter).tskstat,
                                     label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, host_tcb(waiter)->wupcause, label);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          host_tcb(ROWS[r].takes_processor ? waiter : running), next, label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(requests +
                                         (ROWS[r].takes_processor ? 1 : 0),
                                     host_write_count(HOST_MSIP), label);
      host_check_kernel_state();
    }
  }
}

// A task that waits for events and is suspended is suspended after the wait
// ends, and ready once it is resumed.
static void test_tk_sig_tev_leaves_released_task_suspended_if_it_was(void) {
  const pair_t tasks = peer_waits_for_events(0x00, 0x01, TMO_FEVR);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sus_tsk(tasks.peer));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, host_refer(tasks.peer).tskstat);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_tev(tasks.peer, 1));

  const T_RTSK released = host_refer(tasks.peer);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, released.tskstat);
  TEST_ASSERT_EQUAL_UINT32(0, released.tskwait);
  TEST_ASSERT_EQUAL_UINT(0, released.tskevent);
  TEST_ASSERT_EQUAL_INT(E_OK, host_tcb(tasks.peer)->wupcause);
  host_check_kernel_state();

  TEST_ASSERT_EQUAL_INT(E_OK, tk_rsm_tsk(tasks.peer));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_refer(tasks.peer).tskstat);
  host_check_kernel_state();
}

void run_task_event_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_sig_tev_sets_bit_of_each_event_number_for_that_task_only);
  RUN_TEST(test_tk_sig_tev_keeps_that_event_occurred_not_how_often);
  RUN_TEST(test_tk_sig_tev_sends_to_caller_for_tsk_self_and_for_own_id);
  RUN_TEST(
      test_tk_sig_tev_changes_only_event_of_task_that_does_not_wait_for_events);
  RUN_TEST(test_tk_sig_tev_sets_event_in_every_context);
  RUN_TEST(
      test_tk_sig_tev_checks_id_number_existence_and_state_in_order_in_every_context);
  RUN_TEST(test_tk_sig_tev_refuses_tsk_self_before_first_task);
  RUN_TEST(test_tk_sta_tsk_starts_task_without_events_of_its_last_run);
  RUN_TEST(
      test_tk_wai_tev_returns_events_and_clears_those_waited_for_when_one_occurred);
  RUN_TEST(
      test_tk_wai_tev_poll_fails_with_e_tmout_when_no_awaited_event_occurred);
  RUN_TEST(
      test_tk_wai_tev_refuses_invalid_arguments_with_e_par_and_changes_nothing);
  RUN_TEST(test_tk_wai_tev_waits_with_wait_factor_of_each_event_awaited);
  RUN_TEST(test_tk_wai_tev_ends_with_e_tmout_after_time_limit_and_keeps_events);
  RUN_TEST(test_tk_rel_wai_ends_wait_for_events_and_keeps_events);
  RUN_TEST(test_tk_wai_tev_returns_e_diswai_when_any_awaited_event_is_disabled);
  RUN_TEST(
      test_tk_wai_tev_ignores_disabled_factors_that_are_not_awaited_events);
  RUN_TEST(
      test_tk_dis_wai_ends_wait_for_events_if_it_disables_one_of_the_events_awaited);
  RUN_TEST(
      test_tk_sig_tev_ends_wait_of_task_waiting_for_event_and_clears_awaited_events);
  RUN_TEST(test_tk_sig_tev_keeps_task_waiting_when_event_is_not_awaited);
  RUN_TEST(
      test_tk_sig_tev_ends_wait_in_every_context_and_switches_only_to_task_that_outranks_running_one);
  RUN_TEST(test_tk_sig_tev_leaves_released_task_suspended_if_it_was);
}
