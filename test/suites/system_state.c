/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The calls that read or change the state of the system, as a task and an alarm
// handler see them: tk_get_tid(), tk_ref_ver(), tk_ref_sys() and tk_rot_rdq(),
// and tk_dis_dsp() and tk_ena_dsp(), which hold back every switch to another
// task. A rotation, and tk_ena_dsp(), show in which task runs before the call
// returns. Every case ends the tasks and alarms it made.
//
// The order in which the calls check their arguments, every context they may
// be called from, the queues a rotation changes and the packets a refused call
// leaves alone are checked on the PC (test/host/test_system_state.c).
//
// A case asserts nothing while it has interrupts or dispatch disabled. A failed
// assert ends the task with tk_exd_tsk(), which the kernel refuses in that
// state by stopping with a context failure, so the suite would hang instead of
// reporting the failure. The case records what it sees in the window and
// asserts after it has closed it.
//
// The suite also runs on the host clock, so a time is only waited for, never
// measured.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "task.h"

// A child with BETTER_THAN_CASE outranks the case, so it runs as soon as it is
// ready; one with BEHIND_CASE runs only while the case blocks.
enum { BETTER_THAN_CASE = 3, BEHIND_CASE = 6 };
_Static_assert(BETTER_THAN_CASE > TEST_RUNNER_PRIORITY &&
                   BETTER_THAN_CASE < TEST_CASE_PRIORITY,
               "this child outranks the case, but not the runner");
_Static_assert(BEHIND_CASE > TEST_CASE_PRIORITY,
               "this child runs only while the case blocks");

// WINDOW_MS is how long a case keeps dispatch disabled to let ticks pass: it
// covers a delay of DELAY_MS and the tick that ends it.
enum { DELAY_MS = 20, LIMIT_MS = 100, ALARM_MS = 10, WINDOW_MS = 50 };

// The ID of the running task, read from the kernel's own pointer. Where a case
// can, it takes the ID of a child from tk_cre_tsk() in test_spawn() instead,
// which the call under test has no part in.
static ID own_id(void) { return (ID)(current - tkmc_tcbs) + 1; }

static void spin(void *arg) {
  (void)arg;
  for (;;) {
  }
}

static ID create_alarm(void (*handler)(void *)) {
  const ID almid = tk_cre_alm(
      &(T_CALM){.exinf = NULL, .almatr = TA_HLNG, .almhdr = (FP)handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  return almid;
}

static volatile BOOL s_handled;

static volatile ID s_seen_tid;

static void record_tid(void *arg) {
  (void)arg;
  s_seen_tid = tk_get_tid();
}

// A child that outranks the case runs, and ends, before test_spawn() returns.
static void tk_get_tid_returns_id_of_calling_task(void) {
  TEST_ASSERT_EQUAL_INT(own_id(), tk_get_tid());

  s_seen_tid = 0;
  const ID child = test_spawn(record_tid, BETTER_THAN_CASE, NULL);
  TEST_ASSERT_EQUAL_INT(child, s_seen_tid);
  TEST_ASSERT_EQUAL_INT(own_id(), tk_get_tid());
}

static volatile ID s_handler_tid;
static volatile ER s_handler_ref_sys;
static volatile UINT s_handler_sysstat;
static volatile ID s_handler_runtskid;

static void record_state_in_handler(void *exinf) {
  (void)exinf;
  T_RSYS sys = {.sysstat = ~0u, .runtskid = -1, .schedtskid = -1};
  s_handler_ref_sys = tk_ref_sys(&sys);
  s_handler_sysstat = sys.sysstat;
  s_handler_runtskid = sys.runtskid;
  s_handler_tid = tk_get_tid();
  s_handled = TRUE;
}

// The timer calls the handler while the spinner runs, so the spinner is the
// task that the handler interrupts. The handler is a task-independent part
// that sees the interrupted task as the running one.
static void
tk_get_tid_and_tk_ref_sys_in_alarm_handler_report_task_it_interrupts(void) {
  s_handled = FALSE;
  s_handler_tid = 0;
  s_handler_ref_sys = E_SYS;
  s_handler_sysstat = ~0u;
  s_handler_runtskid = 0;
  const ID spinner = test_spawn(spin, BEHIND_CASE, NULL);
  const ID almid = create_alarm(record_state_in_handler);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, ALARM_MS));

  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(LIMIT_MS));
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL_INT(spinner, s_handler_tid);
  TEST_ASSERT_EQUAL(E_OK, s_handler_ref_sys);
  TEST_ASSERT_EQUAL_UINT(TSS_INDP, s_handler_sysstat);
  TEST_ASSERT_EQUAL_INT(spinner, s_handler_runtskid);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(spinner));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(spinner));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

// Every byte of a packet is POISON_BYTE before a call, and no field of a
// version has that value, so a field that the call leaves alone fails its
// check.
enum { POISON_BYTE = 0xA5 };

static void poison_version(T_RVER *ver) {
  unsigned char *bytes = (unsigned char *)ver;
  for (UINT i = 0; i < sizeof *ver; ++i) {
    bytes[i] = POISON_BYTE;
  }
}

static void
tk_ref_ver_reports_specification_version_3_00_reference_code_ids_and_zero_elsewhere(
    void) {
  T_RVER ver;
  poison_version(&ver);

  TEST_ASSERT_EQUAL(E_OK, tk_ref_ver(&ver));
  // Written out on purpose: a test that used TK_SPECVER would pass whatever its
  // value. 6 is the number of the specification family (uT-Kernel), 3.00 the
  // version.
  TEST_ASSERT_EQUAL_HEX16(0x6300, ver.spver);
  // This suite sets no TKM_VER_MAKER or TKM_VER_PRID, so the packet holds the
  // defaults: the maker code and product ID of the TRON Forum reference code.
  TEST_ASSERT_EQUAL_HEX16(0, ver.maker);
  TEST_ASSERT_EQUAL_HEX16(0, ver.prid);
  TEST_ASSERT_EQUAL_HEX16(0, ver.prver);
  for (UINT i = 0; i < sizeof ver.prno / sizeof ver.prno[0]; ++i) {
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, ver.prno[i], "a word of prno");
  }
  TEST_ASSERT_EQUAL(E_PAR, tk_ref_ver(NULL));
}

static volatile ER s_handler_ref_ver;
static volatile BOOL s_handler_ver_untouched;

static void ref_ver_in_handler(void *exinf) {
  (void)exinf;
  T_RVER ver, untouched;
  poison_version(&ver);
  poison_version(&untouched);
  s_handler_ref_ver = tk_ref_ver(&ver);
  s_handler_ver_untouched = test_equal_bytes(&ver, &untouched, sizeof ver);
  s_handled = TRUE;
}

// A handler that tk_sta_alm() calls at once runs on the stack of the caller,
// with the ISR state set as for any handler.
static void tk_ref_ver_refuses_alarm_handler_and_writes_nothing(void) {
  s_handled = FALSE;
  s_handler_ref_ver = E_SYS;
  s_handler_ver_untouched = FALSE;
  const ID almid = create_alarm(ref_ver_in_handler);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 0));
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL(E_CTX, s_handler_ref_ver);
  TEST_ASSERT_TRUE(s_handler_ver_untouched);

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

// The state that a task sets for itself, and what tk_ref_sys() reports in it.
static const struct {
  const char *name;
  BOOL interrupts_off;
  BOOL dispatch_off;
  UINT sysstat;
} s_task_states[] = {
    {"nothing disabled", FALSE, FALSE, TSS_TSK},
    {"interrupts disabled", TRUE, FALSE, TSS_TSK | TSS_DINT},
    {"dispatch disabled", FALSE, TRUE, TSS_TSK | TSS_DDSP},
    {"interrupts and dispatch disabled", TRUE, TRUE,
     TSS_TSK | TSS_DDSP | TSS_DINT},
};

static void tk_ref_sys_reports_dispatch_and_interrupt_state_of_task(void) {
  for (UINT i = 0; i < sizeof s_task_states / sizeof s_task_states[0]; ++i) {
    const char *name = s_task_states[i].name;
    T_RSYS sys = {.sysstat = ~0u, .runtskid = -1, .schedtskid = -1};
    UINT intsts = 0;

    const ER disabled = s_task_states[i].dispatch_off ? tk_dis_dsp() : E_OK;
    if (s_task_states[i].interrupts_off) {
      DI(intsts);
    }
    const ER referred = tk_ref_sys(&sys);
    if (s_task_states[i].interrupts_off) {
      EI(intsts);
    }
    const ER enabled = tk_ena_dsp();

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, disabled, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, referred, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, enabled, name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(s_task_states[i].sysstat, sys.sysstat, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(own_id(), sys.runtskid, name);
    if (!s_task_states[i].dispatch_off) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(own_id(), sys.schedtskid, name);
    }
  }
}

static volatile UINT s_runs;

static void count_run(void *arg) {
  (void)arg;
  ++s_runs;
}

static const struct {
  const char *name;
  PRI tskpri;
} s_rotations[] = {
    {"TPRI_RUN", TPRI_RUN},
    {"the priority of the case", TEST_CASE_PRIORITY},
};

// The peer has the priority of the case and waits behind it, so it runs only if
// the rotation puts it first. The checks follow the call with no wait between
// them, so the tick of the runner, which makes a switch every time, has no time
// to hide a switch that the call left out.
static void
tk_rot_rdq_of_running_priority_runs_next_task_before_it_returns(void) {
  for (UINT i = 0; i < sizeof s_rotations / sizeof s_rotations[0]; ++i) {
    const char *name = s_rotations[i].name;
    s_runs = 0;
    test_spawn(count_run, TEST_CASE_PRIORITY, NULL);
    const UINT runs_before = s_runs;

    const ER rotated = tk_rot_rdq(s_rotations[i].tskpri);
    const UINT runs_after = s_runs;

    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, runs_before, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, rotated, name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, runs_after, name);
    test_join();
  }
}

static volatile UINT s_order_count;
static volatile ID s_order[2];

static void note_order(void *arg) {
  (void)arg;
  if (s_order_count < sizeof s_order / sizeof s_order[0]) {
    s_order[s_order_count] = tk_get_tid();
  }
  ++s_order_count;
}

// The rotated queue is not the case's, so nothing switches: the two children
// run when the case blocks, and the one that was second runs first.
static void tk_rot_rdq_of_lower_priority_reorders_queue_without_switch(void) {
  s_order_count = 0;
  const ID first = test_spawn(note_order, BEHIND_CASE, NULL);
  const ID second = test_spawn(note_order, BEHIND_CASE, NULL);

  const ER rotated = tk_rot_rdq(BEHIND_CASE);
  const UINT runs_after_call = s_order_count;
  const ER slept = tk_dly_tsk(LIMIT_MS);

  TEST_ASSERT_EQUAL(E_OK, rotated);
  TEST_ASSERT_EQUAL_UINT(0, runs_after_call);
  TEST_ASSERT_EQUAL(E_OK, slept);
  TEST_ASSERT_EQUAL_UINT(2, s_order_count);
  TEST_ASSERT_EQUAL_INT(second, s_order[0]);
  TEST_ASSERT_EQUAL_INT(first, s_order[1]);
}

static volatile ER s_handler_rotation;

static void rotate_in_handler(void *exinf) {
  (void)exinf;
  s_handler_rotation = tk_rot_rdq(TPRI_RUN);
  s_handled = TRUE;
}

// A handler that tk_sta_alm() calls at once interrupts the case, so TPRI_RUN is
// the priority of the case. The switch that the rotation asks for is made when
// the handler ends, before tk_sta_alm() returns.
static void tk_rot_rdq_in_alarm_handler_switches_after_handler_ends(void) {
  s_handled = FALSE;
  s_handler_rotation = E_SYS;
  s_runs = 0;
  test_spawn(count_run, TEST_CASE_PRIORITY, NULL);
  const ID almid = create_alarm(rotate_in_handler);

  const ER started = tk_sta_alm(almid, 0);
  const UINT runs_after_call = s_runs;

  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL(E_OK, s_handler_rotation);
  TEST_ASSERT_EQUAL_UINT(1, runs_after_call);

  test_join();
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

// Both ends of the range are priorities of the kernel, which tk_rot_rdq()
// accepts even when no task has them.
static void
tk_rot_rdq_refuses_priority_out_of_range_and_accepts_both_ends(void) {
  TEST_ASSERT_EQUAL(E_PAR, tk_rot_rdq(TPRI_RUN - 1));
  TEST_ASSERT_EQUAL(E_PAR, tk_rot_rdq(CFN_MAX_PRI + 1));
  TEST_ASSERT_EQUAL(E_OK, tk_rot_rdq(1));
  TEST_ASSERT_EQUAL(E_OK, tk_rot_rdq(CFN_MAX_PRI));
}

static void spin_for(UINT ms) {
  const UW start = test_mtime();
  while ((UW)(test_mtime() - start) < (UW)ms * TEST_MTIME_PER_MS) {
  }
}

static volatile BOOL s_woke;

static void sleep_for_delay(void *arg) {
  (void)arg;
  tk_dly_tsk(DELAY_MS);
  s_woke = TRUE;
}

static void sleep_until_woken(void *arg) {
  (void)arg;
  tk_slp_tsk(TMO_FEVR);
  s_woke = TRUE;
}

// The child outranks the case, so it would run as soon as test_spawn() makes it
// ready. While dispatch is disabled it does not, not even after ticks have
// passed, and tk_ref_sys() shows that a task that outranks the case waits.
// tk_ena_dsp() runs it before it returns.
static void tk_dis_dsp_holds_back_better_task_until_tk_ena_dsp(void) {
  s_runs = 0;
  T_RSYS sys = {.sysstat = ~0u, .runtskid = -1, .schedtskid = -1};

  const ER disabled = tk_dis_dsp();
  const ID child = test_spawn(count_run, BETTER_THAN_CASE, NULL);
  const UINT runs_after_spawn = s_runs;
  const UINT state_after_spawn = test_task_state(child);
  const ER referred = tk_ref_sys(&sys);
  spin_for(WINDOW_MS);
  const UINT runs_after_ticks = s_runs;
  const ER enabled = tk_ena_dsp();
  const UINT runs_after_enable = s_runs;

  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL_UINT(0, runs_after_spawn);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, state_after_spawn);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_UINT(TSS_TSK | TSS_DDSP, sys.sysstat);
  TEST_ASSERT_EQUAL_INT(own_id(), sys.runtskid);
  TEST_ASSERT_GREATER_THAN_INT(0, sys.schedtskid);
  TEST_ASSERT_NOT_EQUAL_INT(own_id(), sys.schedtskid);
  TEST_ASSERT_EQUAL_UINT(0, runs_after_ticks);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_EQUAL_UINT(1, runs_after_enable);
}

// The delay of the child ends in the window. The timer makes the child ready,
// and it stays ready until tk_ena_dsp().
static void
tk_dis_dsp_holds_back_task_that_timer_makes_ready_until_tk_ena_dsp(void) {
  s_woke = FALSE;
  const ID sleeper = test_spawn(sleep_for_delay, BETTER_THAN_CASE, NULL);
  const UINT state_asleep = test_task_state(sleeper);

  const ER disabled = tk_dis_dsp();
  spin_for(WINDOW_MS);
  const UINT state_after_delay = test_task_state(sleeper);
  const BOOL woke_in_window = s_woke;
  const ER enabled = tk_ena_dsp();
  const BOOL woke_after_enable = s_woke;

  TEST_ASSERT_EQUAL_UINT(TTS_WAI, state_asleep);
  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, state_after_delay);
  TEST_ASSERT_FALSE(woke_in_window);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_TRUE(woke_after_enable);
}

static volatile ID s_sleeper;
static volatile ER s_handler_wakeup;

static void wake_sleeper_in_handler(void *exinf) {
  (void)exinf;
  s_handler_wakeup = tk_wup_tsk(s_sleeper);
  s_handled = TRUE;
}

// The handler that tk_sta_alm() calls at once makes the sleeper ready. The
// switch to it, which would be made when the handler ends, waits for
// tk_ena_dsp().
static void
tk_dis_dsp_holds_back_task_that_alarm_handler_makes_ready_until_tk_ena_dsp(
    void) {
  s_woke = FALSE;
  s_handled = FALSE;
  s_handler_wakeup = E_SYS;
  s_sleeper = test_spawn(sleep_until_woken, BETTER_THAN_CASE, NULL);
  const UINT state_asleep = test_task_state(s_sleeper);
  const ID almid = create_alarm(wake_sleeper_in_handler);

  const ER disabled = tk_dis_dsp();
  const ER started = tk_sta_alm(almid, 0);
  const UINT state_after_handler = test_task_state(s_sleeper);
  const BOOL woke_in_window = s_woke;
  const ER enabled = tk_ena_dsp();
  const BOOL woke_after_enable = s_woke;

  TEST_ASSERT_EQUAL_UINT(TTS_WAI, state_asleep);
  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL(E_OK, s_handler_wakeup);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, state_after_handler);
  TEST_ASSERT_FALSE(woke_in_window);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_TRUE(woke_after_enable);

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

// A call made with interrupts disabled asks for a switch, and the trap that
// makes it comes when interrupts are enabled again. Here tk_dis_dsp() runs in
// between, so dispatch is disabled when the trap comes, and the switch is not
// made: the case goes on until tk_ena_dsp().
static void tk_dis_dsp_holds_back_switch_asked_for_before_it(void) {
  s_woke = FALSE;
  const ID sleeper = test_spawn(sleep_until_woken, BETTER_THAN_CASE, NULL);
  const UINT state_asleep = test_task_state(sleeper);
  UINT intsts;

  DI(intsts);
  const ER woken = tk_wup_tsk(sleeper);
  const ER disabled = tk_dis_dsp();
  EI(intsts);
  const BOOL woke_in_window = s_woke;
  const UINT state_in_window = test_task_state(sleeper);
  const ER enabled = tk_ena_dsp();
  const BOOL woke_after_enable = s_woke;

  TEST_ASSERT_EQUAL_UINT(TTS_WAI, state_asleep);
  TEST_ASSERT_EQUAL(E_OK, woken);
  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_FALSE(woke_in_window);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, state_in_window);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_TRUE(woke_after_enable);
}

// The peer waits behind the case at its priority. The rotation puts the case
// behind the peer, and the switch to the peer waits for tk_ena_dsp().
static void tk_rot_rdq_holds_back_switch_until_tk_ena_dsp(void) {
  s_runs = 0;
  test_spawn(count_run, TEST_CASE_PRIORITY, NULL);

  const ER disabled = tk_dis_dsp();
  const ER rotated = tk_rot_rdq(TPRI_RUN);
  const UINT runs_after_rotation = s_runs;
  const ER enabled = tk_ena_dsp();
  const UINT runs_after_enable = s_runs;

  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL(E_OK, rotated);
  TEST_ASSERT_EQUAL_UINT(0, runs_after_rotation);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_EQUAL_UINT(1, runs_after_enable);
}

// A task that cannot be switched out cannot wait: each wait call returns E_CTX,
// and works as before once dispatch is enabled. The PC unit tests call every
// wait call and check that none of them changes anything.
static void tk_dis_dsp_makes_wait_calls_return_e_ctx_until_tk_ena_dsp(void) {
  const ER disabled = tk_dis_dsp();
  const ER delayed = tk_dly_tsk(DELAY_MS);
  const ER slept = tk_slp_tsk(LIMIT_MS);
  const ER enabled = tk_ena_dsp();

  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL(E_CTX, delayed);
  TEST_ASSERT_EQUAL(E_CTX, slept);
  TEST_ASSERT_EQUAL(E_OK, enabled);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(DELAY_MS));
}

static volatile ID s_victim;
static volatile ER s_suspend_result;

static void suspend_victim_in_handler(void *exinf) {
  (void)exinf;
  s_suspend_result = tk_sus_tsk(s_victim);
  s_handled = TRUE;
}

// The handler that tk_sta_alm() calls at once interrupts the case, which is the
// running task. A running task cannot be suspended while dispatch is disabled,
// because the switch away from it cannot be made.
static void
tk_sus_tsk_in_alarm_handler_refuses_running_task_while_dispatch_is_disabled(
    void) {
  s_handled = FALSE;
  s_suspend_result = E_SYS;
  s_victim = own_id();
  const ID almid = create_alarm(suspend_victim_in_handler);
  T_RTSK state;

  const ER disabled = tk_dis_dsp();
  const ER started = tk_sta_alm(almid, 0);
  const ER referred = tk_ref_tsk(TSK_SELF, &state);
  const ER enabled = tk_ena_dsp();

  TEST_ASSERT_EQUAL(E_OK, disabled);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL(E_CTX, s_suspend_result);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, state.tskstat);
  TEST_ASSERT_EQUAL_INT(0, state.suscnt);
  TEST_ASSERT_EQUAL(E_OK, enabled);

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static volatile ER s_handler_disable;
static volatile ER s_handler_enable;

static void switch_dispatch_in_handler(void *exinf) {
  (void)exinf;
  s_handler_disable = tk_dis_dsp();
  s_handler_enable = tk_ena_dsp();
  s_handled = TRUE;
}

static const struct {
  const char *name;
  BOOL dispatch_off;
  UINT sysstat;
} s_dispatch_states[] = {
    {"dispatch enabled", FALSE, TSS_TSK},
    {"dispatch disabled", TRUE, TSS_TSK | TSS_DDSP},
};

// Only a task switches dispatch. A handler gets E_CTX from both calls, and the
// state that the task set stays as it was.
static void
tk_dis_dsp_and_tk_ena_dsp_refuse_alarm_handler_and_keep_dispatch_state(void) {
  const ID almid = create_alarm(switch_dispatch_in_handler);
  for (UINT i = 0; i < sizeof s_dispatch_states / sizeof s_dispatch_states[0];
       ++i) {
    const char *name = s_dispatch_states[i].name;
    T_RSYS sys = {.sysstat = ~0u, .runtskid = -1, .schedtskid = -1};
    s_handled = FALSE;
    s_handler_disable = E_SYS;
    s_handler_enable = E_SYS;

    const ER disabled = s_dispatch_states[i].dispatch_off ? tk_dis_dsp() : E_OK;
    const ER started = tk_sta_alm(almid, 0);
    const ER referred = tk_ref_sys(&sys);
    const ER enabled = tk_ena_dsp();

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, disabled, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, started, name);
    TEST_ASSERT_TRUE_MESSAGE(s_handled, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, s_handler_disable, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, s_handler_enable, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, referred, name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(s_dispatch_states[i].sysstat, sys.sysstat,
                                   name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, enabled, name);
  }

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static const test_case_t s_cases[] = {
    CASE(tk_get_tid_returns_id_of_calling_task),
    CASE(tk_get_tid_and_tk_ref_sys_in_alarm_handler_report_task_it_interrupts),
    CASE(
        tk_ref_ver_reports_specification_version_3_00_reference_code_ids_and_zero_elsewhere),
    CASE(tk_ref_ver_refuses_alarm_handler_and_writes_nothing),
    CASE(tk_ref_sys_reports_dispatch_and_interrupt_state_of_task),
    CASE(tk_rot_rdq_of_running_priority_runs_next_task_before_it_returns),
    CASE(tk_rot_rdq_of_lower_priority_reorders_queue_without_switch),
    CASE(tk_rot_rdq_in_alarm_handler_switches_after_handler_ends),
    CASE(tk_rot_rdq_refuses_priority_out_of_range_and_accepts_both_ends),
    CASE(tk_dis_dsp_holds_back_better_task_until_tk_ena_dsp),
    CASE(tk_dis_dsp_holds_back_task_that_timer_makes_ready_until_tk_ena_dsp),
    CASE(
        tk_dis_dsp_holds_back_task_that_alarm_handler_makes_ready_until_tk_ena_dsp),
    CASE(tk_dis_dsp_holds_back_switch_asked_for_before_it),
    CASE(tk_rot_rdq_holds_back_switch_until_tk_ena_dsp),
    CASE(tk_dis_dsp_makes_wait_calls_return_e_ctx_until_tk_ena_dsp),
    CASE(
        tk_sus_tsk_in_alarm_handler_refuses_running_task_while_dispatch_is_disabled),
    CASE(
        tk_dis_dsp_and_tk_ena_dsp_refuse_alarm_handler_and_keep_dispatch_state),
};

TEST_SUITE_MAIN("system-state", s_cases, 5000)
