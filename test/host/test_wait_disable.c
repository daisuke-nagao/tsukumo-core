/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_dis_wai() and tk_ena_wai(): the wait factors that a task may not wait for.

#include <stdio.h>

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
// nothing. What happens to a task that is already waiting when the factor is
// disabled is checked further down.

static ID s_self;
static ID s_other;

// Two tasks of one priority, the first one running: a call that wrongly yields
// would change a snapshot. A wake-up request is queued for the running task, so
// that tk_slp_tsk() could succeed at once.
static void fresh(void) {
  host_reset();
  s_self = host_make_task(HOST_HIGH_PRIORITY);
  s_other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(s_self);
  tkmc_tcbs[s_self - 1].wupcnt = 1; // tk_wup_tsk() refuses a self-wakeup.
}

typedef struct {
  const char *name;
  UW factor; // What the call waits for.
  ER (*call)(TMO tmo);
  BOOL checks_tmo; // E_PAR for a time limit below TMO_FEVR.
} wait_api_t;

static ER call_slp(TMO tmo) { return tk_slp_tsk(tmo); }
static ER call_dly(TMO tmo) { return tk_dly_tsk((RELTIM)tmo); }

static const wait_api_t APIS[] = {
    {"tk_slp_tsk", TTW_SLP, call_slp, TRUE},
    {"tk_dly_tsk", TTW_DLY, call_dly, FALSE},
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
      fresh();
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, APIS[a].factor),
                                    label);
      host_snapshot_t before;
      host_take_snapshot(&before);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_DISWAI, APIS[a].call(LIMITS[l]), label);

      host_assert_unchanged(&before, label);
      host_check_kernel_state();
    }
  }
}

// Every factor but its own, and TTX_SVC, is disabled: the call goes on as if
// nothing were.
static void test_wait_calls_succeed_when_only_other_factors_are_disabled(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    fresh();
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        0, tk_dis_wai(TSK_SELF, all_factors() & ~APIS[a].factor), APIS[a].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, APIS[a].call(TMO_POL), APIS[a].name);
  }
}

static void test_wait_calls_ignore_wait_mask_of_other_tasks(void) {
  for (UINT a = 0; a < HOST_COUNT(APIS); ++a) {
    fresh();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(s_other, all_factors()),
                                  APIS[a].name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, APIS[a].call(TMO_POL), APIS[a].name);
  }
}

// The checks of the context and of the arguments come before the wait mask.
static void test_wait_calls_check_context_and_arguments_before_wait_mask(void) {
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
      fresh();
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, APIS[a].factor),
                                    label);
      if (CALLERS[c].dispatch_disabled) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_dsp(), label);
      }
      const host_context_t entered =
          host_enter(CALLERS[c].in_isr, CALLERS[c].interrupts_off);

      const ER ercd = APIS[a].call(HOST_WAIT_MS);

      host_leave(entered);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, ercd, label);
    }
    if (APIS[a].checks_tmo) {
      fresh();
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_dis_wai(TSK_SELF, APIS[a].factor),
                                    APIS[a].name);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, APIS[a].call(TMO_FEVR - 1),
                                    APIS[a].name);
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
  RUN_TEST(test_wait_calls_check_context_and_arguments_before_wait_mask);
}
