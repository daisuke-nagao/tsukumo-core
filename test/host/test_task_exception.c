/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task exceptions: the handler of a task and the codes enabled for it
// (tk_def_tex(), tk_ena_tex(), tk_dis_tex(), tk_ref_tex()).

#include <stdio.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

static void handler(INT texcd) { (void)texcd; }

static const T_DTEX HLNG_HANDLER = {.texatr = TA_HLNG, .texhdr = (FP)handler};
static const T_DTEX ASM_HANDLER = {.texatr = TA_ASM, .texhdr = (FP)handler};
// The system attributes are TA_ASM and TA_HLNG. The others are refused: bit 1
// is no attribute, and the bits above 15 are for the implementation, which
// defines none.
static const T_DTEX RESERVED_BIT = {.texatr = 0x2, .texhdr = (FP)handler};
static const T_DTEX IMPLEMENTATION_BIT = {.texatr = 0x10000UL | TA_HLNG,
                                          .texhdr = (FP)handler};
static const T_DTEX NO_HANDLER = {.texatr = TA_HLNG, .texhdr = NULL};
static const T_DTEX RESERVED_BIT_AND_NO_HANDLER = {.texatr = 0x2,
                                                   .texhdr = NULL};

// The tasks a test uses are made with a protection level that tk_def_tex()
// accepts, except in the test of that rule.
static host_scene_t fresh_scene(host_caller_t caller) {
  host_reset();
  host_use_ring(TA_RNG1);
  return host_build_scene(caller);
}

// The states of the task that a call acts on.
static const struct {
  const char *name;
  host_target_t target;
} STATES[] = {
    {"the running task", HOST_TARGET_RUNNING},
    {"a ready task", HOST_TARGET_READY},
    {"a task that sleeps", HOST_TARGET_WAITING},
    {"a dormant task", HOST_TARGET_DORMANT},
};

// The four contexts of a call: a task, a task inside DI(), an ISR, and an ISR
// that has turned interrupts on again.
static BOOL context_interrupts_off(UINT context) { return (context & 1) != 0; }
static BOOL context_in_isr(UINT context) { return (context & 2) != 0; }
enum { CONTEXT_COUNT = 4 };

static void context_label(char *label, UINT size, UINT context,
                          const char *what) {
  snprintf(label, size, "%s, interrupts %s, %s",
           context_in_isr(context) ? "an ISR" : "a task",
           context_interrupts_off(context) ? "off" : "on", what);
}

// Evaluates call in a context, stores the result in ercd, and fails the running
// test if the call changes the interrupt flag or the ISR state.
#define CALL_IN_CONTEXT(ercd, interrupts_off, in_isr, call)                    \
  do {                                                                         \
    const host_context_t entered = host_enter((in_isr), (interrupts_off));     \
    (ercd) = (call);                                                           \
    const BOOL enabled = host_interrupts_enabled();                            \
    const BOOL still_in_isr = tkmc_in_isr();                                   \
    host_leave(entered);                                                       \
    TEST_ASSERT_EQUAL(!(interrupts_off), enabled);                             \
    TEST_ASSERT_EQUAL((in_isr), still_in_isr);                                 \
  } while (0)

// What tk_ref_tex() writes for a task that exists; fails the running test if it
// refuses.
static T_RTEX refer_exceptions(ID tskid) {
  T_RTEX rtex = {0xdeadbeef, 0xdeadbeef};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_tex(tskid, &rtex));
  return rtex;
}

// A task has no handler until tk_def_tex() defines one, and tk_ena_tex() and
// tk_dis_tex() have no code to act on without one.
static void
test_tk_ena_tex_and_tk_dis_tex_refuse_task_without_handler_until_one_is_defined(
    void) {
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  for (UINT i = 0; i < HOST_COUNT(STATES); ++i) {
    const ID tskid = host_target_id(&scene, STATES[i].target, 0);
    const char *name = STATES[i].name;
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_ena_tex(tskid, 1), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_dis_tex(tskid, 1), name);
    host_assert_unchanged(&before, name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, &HLNG_HANDLER), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(tskid, 1), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_tex(tskid, 1), name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, NULL), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_ena_tex(tskid, 1), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_dis_tex(tskid, 1), name);
    // Removing what is not there is no error.
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, NULL), name);
  }
  host_check_kernel_state();
}

// tk_ena_tex() adds the codes of its pattern to the codes that are enabled, and
// tk_dis_tex() takes them away. A pattern of 0 changes nothing, and so does one
// that holds only codes that are not enabled. tk_ref_tex() and tk_ref_tsk()
// show the result, bit n for code n.
static void test_tk_ena_tex_adds_codes_and_tk_dis_tex_removes_them(void) {
  static const struct {
    UINT enable;
    UINT disable;
    UINT enable_again;
    UINT expected;
  } ROWS[] = {
      {0x00000005, 0x00000000, 0x00000000, 0x00000005},
      {0x00000005, 0x00000001, 0x00000000, 0x00000004},
      {0x00000001, 0x00000000, 0x00000080, 0x00000081},
      {0xffffffff, 0x80000000, 0x00000000, 0x7fffffff},
      {0x80000001, 0x7ffffffe, 0x00000000, 0x80000001},
      {0x0000000f, 0xffffffff, 0x00000000, 0x00000000},
      {0x00000000, 0x00000003, 0x0000000c, 0x0000000c},
  };
  for (UINT r = 0; r < HOST_COUNT(ROWS); ++r) {
    host_reset();
    host_use_ring(TA_RNG1);
    // other takes the first table entry, which TSK_SELF must not resolve to.
    const ID other = host_make_task(HOST_HIGH_PRIORITY);
    const ID self = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(self);
    char label[64];
    snprintf(label, sizeof(label),
             "enable 0x%08x, disable 0x%08x, enable 0x%08x", ROWS[r].enable,
             ROWS[r].disable, ROWS[r].enable_again);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(TSK_SELF, &HLNG_HANDLER),
                                  label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(other, &HLNG_HANDLER),
                                  label);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(self, ROWS[r].enable),
                                  label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_dis_tex(TSK_SELF, ROWS[r].disable),
                                  label);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_OK, tk_ena_tex(TSK_SELF, ROWS[r].enable_again), label);

    TEST_ASSERT_EQUAL_UINT32_MESSAGE(ROWS[r].expected,
                                     refer_exceptions(TSK_SELF).texmask, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(ROWS[r].expected,
                                     refer_exceptions(self).texmask, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(ROWS[r].expected, host_refer(self).texmask,
                                     label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, refer_exceptions(other).texmask, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, host_refer(other).texmask, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, refer_exceptions(self).pendtex, label);
    host_check_kernel_state();
  }
}

// The call that defines a handler, replaces it or removes it leaves every code
// disabled.
static void
test_tk_def_tex_disables_every_code_when_it_defines_replaces_or_removes_handler(
    void) {
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  static const struct {
    const char *name;
    const T_DTEX *packet;
  } REDEFINITIONS[] = {
      {"the same packet", &HLNG_HANDLER},
      {"a packet with TA_ASM", &ASM_HANDLER},
      {"no packet", NULL},
  };
  const ID tskid = scene.ready;
  for (UINT i = 0; i < HOST_COUNT(REDEFINITIONS); ++i) {
    const char *name = REDEFINITIONS[i].name;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, &HLNG_HANDLER), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(tskid, 0x80000011), name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0x80000011,
                                     refer_exceptions(tskid).texmask, name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_OK, tk_def_tex(tskid, REDEFINITIONS[i].packet), name);

    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, refer_exceptions(tskid).texmask, name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, host_refer(tskid).texmask, name);
  }
  host_check_kernel_state();
}

// The specification refuses a task made with TA_RNG0 (E_OBJ). The kernel runs
// every protection level alike, and accepts the other three.
static void
test_tk_def_tex_refuses_task_made_with_ta_rng0_and_accepts_the_others(void) {
  static const struct {
    const char *name;
    ATR ring;
    ER expected;
  } RINGS[] = {
      {"TA_RNG0", TA_RNG0, E_OBJ},
      {"TA_RNG1", TA_RNG1, E_OK},
      {"TA_RNG2", TA_RNG2, E_OK},
      {"TA_RNG3", TA_RNG3, E_OK},
  };
  for (UINT r = 0; r < HOST_COUNT(RINGS); ++r) {
    for (UINT i = 0; i < HOST_COUNT(STATES); ++i) {
      host_reset();
      host_use_ring(RINGS[r].ring);
      const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
      const ID tskid = host_target_id(&scene, STATES[i].target, 0);
      char label[64];
      snprintf(label, sizeof(label), "%s, %s", RINGS[r].name, STATES[i].name);
      host_snapshot_t before;
      host_take_snapshot(&before);

      TEST_ASSERT_EQUAL_INT_MESSAGE(RINGS[r].expected,
                                    tk_def_tex(tskid, &HLNG_HANDLER), label);

      if (RINGS[r].expected != E_OK) {
        host_assert_unchanged(&before, label);
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_ena_tex(tskid, 1), label);
      } else {
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(tskid, 1), label);
      }
      // The call that removes the handler is refused in the same way.
      TEST_ASSERT_EQUAL_INT_MESSAGE(RINGS[r].expected, tk_def_tex(tskid, NULL),
                                    label);
    }
  }
}

// What tk_def_tex() returns, by the order of the checks: E_ID, then E_RSATR,
// then E_PAR, then E_CTX, then E_NOEXS. A refusal changes nothing. An ISR has
// no task of its own, so TSK_SELF is E_ID there. The arguments are checked
// before the context, as for the other calls that an ISR may not make.
static void
test_tk_def_tex_checks_id_attribute_handler_context_and_task_in_order_in_every_context(
    void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    const T_DTEX *packet;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, &HLNG_HANDLER, E_ID,
       E_ID},
      {"an ID above the range", HOST_TARGET_LITERAL, CFN_MAX_TSKID + 1,
       &HLNG_HANDLER, E_ID, E_ID},
      {"an ID out of range and a bad attribute", HOST_TARGET_LITERAL, -1,
       &RESERVED_BIT, E_ID, E_ID},
      {"a reserved attribute", HOST_TARGET_READY, 0, &RESERVED_BIT, E_RSATR,
       E_RSATR},
      {"an attribute of the implementation", HOST_TARGET_READY, 0,
       &IMPLEMENTATION_BIT, E_RSATR, E_RSATR},
      {"a bad attribute and no handler", HOST_TARGET_READY, 0,
       &RESERVED_BIT_AND_NO_HANDLER, E_RSATR, E_RSATR},
      {"a bad attribute and a missing task", HOST_TARGET_MISSING, 0,
       &RESERVED_BIT, E_RSATR, E_RSATR},
      {"no handler in the packet", HOST_TARGET_READY, 0, &NO_HANDLER, E_PAR,
       E_PAR},
      {"no handler and a missing task", HOST_TARGET_MISSING, 0, &NO_HANDLER,
       E_PAR, E_PAR},
      {"a missing task", HOST_TARGET_MISSING, 0, &HLNG_HANDLER, E_NOEXS, E_CTX},
      {"a ready task", HOST_TARGET_READY, 0, &HLNG_HANDLER, E_OK, E_CTX},
      {"a ready task and TA_ASM", HOST_TARGET_READY, 0, &ASM_HANDLER, E_OK,
       E_CTX},
      {"the running task", HOST_TARGET_RUNNING, 0, &HLNG_HANDLER, E_OK, E_CTX},
      {"removing the handler of a ready task", HOST_TARGET_READY, 0, NULL, E_OK,
       E_CTX},
      {"removing the handler of a missing task", HOST_TARGET_MISSING, 0, NULL,
       E_NOEXS, E_CTX},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, &HLNG_HANDLER, E_OK, E_ID},
  };
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      char label[96];
      context_label(label, sizeof(label), context, CALLS[i].name);
      const ER expected =
          context_in_isr(context) ? CALLS[i].in_isr : CALLS[i].in_task;
      host_snapshot_t before;
      host_take_snapshot(&before);

      ER ercd;
      CALL_IN_CONTEXT(ercd, context_interrupts_off(context),
                      context_in_isr(context),
                      tk_def_tex(tskid, CALLS[i].packet));

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
      if (expected != E_OK) {
        host_assert_unchanged(&before, label);
      }
    }
  }
}

// What tk_ena_tex() and tk_dis_tex() return, by the order of the checks: E_ID,
// then E_CTX, then E_NOEXS. They have no argument to check but the ID: every
// pattern is a set of codes. A refusal changes nothing.
static void
test_tk_ena_tex_and_tk_dis_tex_check_id_context_and_handler_in_order_in_every_context(
    void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    BOOL has_handler;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, FALSE, E_ID, E_ID},
      {"an ID above the range", HOST_TARGET_LITERAL, CFN_MAX_TSKID + 1, FALSE,
       E_ID, E_ID},
      {"a missing task", HOST_TARGET_MISSING, 0, FALSE, E_NOEXS, E_CTX},
      {"a ready task without a handler", HOST_TARGET_READY, 0, FALSE, E_NOEXS,
       E_CTX},
      {"a ready task", HOST_TARGET_READY, 0, TRUE, E_OK, E_CTX},
      {"the running task", HOST_TARGET_RUNNING, 0, TRUE, E_OK, E_CTX},
      {"a dormant task", HOST_TARGET_DORMANT, 0, TRUE, E_OK, E_CTX},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, TRUE, E_OK, E_ID},
      {"TSK_SELF without a handler", HOST_TARGET_LITERAL, TSK_SELF, FALSE,
       E_NOEXS, E_ID},
  };
  for (UINT enable = 0; enable < 2; ++enable) {
    for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
      for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
        const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
        const ID tskid =
            host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
        if (CALLS[i].has_handler) {
          const ID defined = tskid == TSK_SELF ? scene.running : tskid;
          TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(defined, &HLNG_HANDLER));
        }
        char what[64];
        snprintf(what, sizeof(what), "%s, %s",
                 enable ? "tk_ena_tex" : "tk_dis_tex", CALLS[i].name);
        char label[128];
        context_label(label, sizeof(label), context, what);
        const ER expected =
            context_in_isr(context) ? CALLS[i].in_isr : CALLS[i].in_task;
        host_snapshot_t before;
        host_take_snapshot(&before);

        ER ercd;
        if (enable) {
          CALL_IN_CONTEXT(ercd, context_interrupts_off(context),
                          context_in_isr(context), tk_ena_tex(tskid, 0x6));
        } else {
          CALL_IN_CONTEXT(ercd, context_interrupts_off(context),
                          context_in_isr(context), tk_dis_tex(tskid, 0x6));
        }

        TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
        if (expected != E_OK) {
          host_assert_unchanged(&before, label);
        }
      }
    }
  }
}

// What tk_ref_tex() returns, by the order of the checks: E_ID, then E_PAR for
// a NULL packet, then E_CTX, then E_NOEXS. A refusal writes nothing.
static void
test_tk_ref_tex_checks_id_packet_context_and_task_in_order_in_every_context(
    void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    BOOL null_packet;
    ER in_task;
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, FALSE, E_ID, E_ID},
      {"an ID above the range", HOST_TARGET_LITERAL, CFN_MAX_TSKID + 1, FALSE,
       E_ID, E_ID},
      {"an ID out of range and a NULL packet", HOST_TARGET_LITERAL, -1, TRUE,
       E_ID, E_ID},
      {"a NULL packet", HOST_TARGET_READY, 0, TRUE, E_PAR, E_PAR},
      {"a NULL packet and a missing task", HOST_TARGET_MISSING, 0, TRUE, E_PAR,
       E_PAR},
      {"a missing task", HOST_TARGET_MISSING, 0, FALSE, E_NOEXS, E_CTX},
      {"a ready task", HOST_TARGET_READY, 0, FALSE, E_OK, E_CTX},
      {"a dormant task", HOST_TARGET_DORMANT, 0, FALSE, E_OK, E_CTX},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, FALSE, E_OK, E_ID},
  };
  for (UINT context = 0; context < CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      char label[96];
      context_label(label, sizeof(label), context, CALLS[i].name);
      const ER expected =
          context_in_isr(context) ? CALLS[i].in_isr : CALLS[i].in_task;
      host_snapshot_t before;
      host_take_snapshot(&before);
      T_RTEX rtex = {0xdeadbeef, 0xdeadbeef};

      ER ercd;
      CALL_IN_CONTEXT(ercd, context_interrupts_off(context),
                      context_in_isr(context),
                      tk_ref_tex(tskid, CALLS[i].null_packet ? NULL : &rtex));

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
      host_assert_unchanged(&before, label);
      if (expected == E_OK) {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, rtex.pendtex, label);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, rtex.texmask, label);
      } else {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0xdeadbeef, rtex.pendtex, label);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0xdeadbeef, rtex.texmask, label);
      }
    }
  }
}

// TSK_SELF names a task, and before the first task there is none: every call
// that takes one is E_ID.
static void test_task_exception_calls_refuse_tsk_self_before_first_task(void) {
  host_reset();
  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RTEX rtex;

  TEST_ASSERT_EQUAL_INT(E_ID, tk_def_tex(TSK_SELF, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_ena_tex(TSK_SELF, 1));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_dis_tex(TSK_SELF, 1));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_ref_tex(TSK_SELF, &rtex));

  host_assert_unchanged(&before, "no task runs yet");
}

// A task that ends loses its handler and its enabled codes. A task that waits
// is no exception.
static void test_tk_ter_tsk_removes_handler_and_enabled_codes_of_task(void) {
  static const struct {
    const char *name;
    host_target_t target;
  } TARGETS[] = {
      {"a ready task", HOST_TARGET_READY},
      {"a task that sleeps", HOST_TARGET_WAITING},
  };
  for (UINT i = 0; i < HOST_COUNT(TARGETS); ++i) {
    const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
    const ID tskid = host_target_id(&scene, TARGETS[i].target, 0);
    const char *name = TARGETS[i].name;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, &HLNG_HANDLER), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(tskid, 0x21), name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ter_tsk(tskid), name);

    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, refer_exceptions(tskid).texmask, name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, host_refer(tskid).texmask, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_ena_tex(tskid, 1), name);
    host_check_kernel_state();
  }
}

// A task that never starts, so that the tasks of a full table can share one
// stack.
static void never_run(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static ID create_dormant_or_error(void) {
  static _Alignas(16) UINT stack[256];
  return tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                              .tskatr = TA_HLNG | TA_USERBUF | TA_RNG1,
                              .task = (FP)never_run,
                              .itskpri = HOST_LOW_PRIORITY,
                              .stksz = sizeof(stack),
                              .bufptr = stack});
}

// A dormant task that is deleted may have had a handler and enabled codes. Its
// table entry still holds them, and every call refuses the entry as a task that
// does not exist. The task that tk_cre_tsk() makes in the entry starts with
// neither.
static void
test_tk_cre_tsk_reuses_entry_of_deleted_task_without_its_handler_and_codes(
    void) {
  TEST_ASSERT_EQUAL_UINT(
      CFN_MAX_TSKID,
      host_count_creatable_objects(create_dormant_or_error, CFN_MAX_TSKID));
  const ID doomed = CFN_MAX_TSKID / 2;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(doomed, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(doomed, 0x5));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(doomed));

  T_RTEX rtex = {0xdeadbeef, 0xdeadbeef};
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_tex(doomed, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ena_tex(doomed, 0x1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_dis_tex(doomed, 0x1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ref_tex(doomed, &rtex));
  TEST_ASSERT_EQUAL_UINT32(0xdeadbeef, rtex.pendtex);
  TEST_ASSERT_EQUAL_UINT32(0xdeadbeef, rtex.texmask);

  TEST_ASSERT_EQUAL_INT(doomed, create_dormant_or_error());

  TEST_ASSERT_EQUAL_UINT32(0, refer_exceptions(doomed).pendtex);
  TEST_ASSERT_EQUAL_UINT32(0, refer_exceptions(doomed).texmask);
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(doomed).texmask);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ena_tex(doomed, 0x1));
  host_check_kernel_state();
}

// A task that is dormant can have a handler and enabled codes, and tk_sta_tsk()
// leaves them: the specification lets the program set up a task before it
// starts it.
static void
test_tk_def_tex_and_tk_ena_tex_apply_to_dormant_task_and_survive_tk_sta_tsk(
    void) {
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  const ID tskid = scene.dormant;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(tskid, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(tskid, 0x9));
  TEST_ASSERT_EQUAL_UINT32(0x9, refer_exceptions(tskid).texmask);
  TEST_ASSERT_EQUAL_UINT32(0x9, host_refer(tskid).texmask);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(tskid, 0));

  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_refer(tskid).tskstat);
  TEST_ASSERT_EQUAL_UINT32(0x9, refer_exceptions(tskid).texmask);
  TEST_ASSERT_EQUAL_UINT32(0x9, host_refer(tskid).texmask);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_tex(tskid, 0x1));
  TEST_ASSERT_EQUAL_UINT32(0x8, refer_exceptions(tskid).texmask);
  host_check_kernel_state();
}

// A task without a handler has no code enabled and none raised, in any state.
static void test_tk_ref_tex_reports_nothing_for_task_without_handler(void) {
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  for (UINT i = 0; i < HOST_COUNT(STATES); ++i) {
    const ID tskid = host_target_id(&scene, STATES[i].target, 0);
    const T_RTEX rtex = refer_exceptions(tskid);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, rtex.pendtex, STATES[i].name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, rtex.texmask, STATES[i].name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, host_refer(tskid).texmask,
                                     STATES[i].name);
  }
  host_check_kernel_state();
}

void run_task_exception_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(
      test_tk_ena_tex_and_tk_dis_tex_refuse_task_without_handler_until_one_is_defined);
  RUN_TEST(test_tk_ena_tex_adds_codes_and_tk_dis_tex_removes_them);
  RUN_TEST(
      test_tk_def_tex_disables_every_code_when_it_defines_replaces_or_removes_handler);
  RUN_TEST(
      test_tk_def_tex_refuses_task_made_with_ta_rng0_and_accepts_the_others);
  RUN_TEST(
      test_tk_def_tex_checks_id_attribute_handler_context_and_task_in_order_in_every_context);
  RUN_TEST(
      test_tk_ena_tex_and_tk_dis_tex_check_id_context_and_handler_in_order_in_every_context);
  RUN_TEST(
      test_tk_ref_tex_checks_id_packet_context_and_task_in_order_in_every_context);
  RUN_TEST(test_task_exception_calls_refuse_tsk_self_before_first_task);
  RUN_TEST(test_tk_ter_tsk_removes_handler_and_enabled_codes_of_task);
  RUN_TEST(
      test_tk_cre_tsk_reuses_entry_of_deleted_task_without_its_handler_and_codes);
  RUN_TEST(
      test_tk_def_tex_and_tk_ena_tex_apply_to_dormant_task_and_survive_tk_sta_tsk);
  RUN_TEST(test_tk_ref_tex_reports_nothing_for_task_without_handler);
}
