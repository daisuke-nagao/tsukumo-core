/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task exceptions: the handler of a task and the codes enabled for it
// (tk_def_tex(), tk_ena_tex(), tk_dis_tex(), tk_ref_tex()), and the codes
// raised for it (tk_ras_tex()) until its handler starts.

#include <stdio.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"
#include "task_exception.h"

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
// that has turned interrupts on again. A call that cares whether dispatch is
// disabled runs in the four again with tk_dis_dsp() called first: the contexts
// 4 to 7.
static BOOL context_interrupts_off(UINT context) { return (context & 1) != 0; }
static BOOL context_in_isr(UINT context) { return (context & 2) != 0; }
static BOOL context_dispatch_disabled(UINT context) {
  return (context & 4) != 0;
}
enum { CONTEXT_COUNT = 4 };

static void context_label(char *label, UINT size, UINT context,
                          const char *what) {
  snprintf(label, size, "%s, interrupts %s%s, %s",
           context_in_isr(context) ? "an ISR" : "a task",
           context_interrupts_off(context) ? "off" : "on",
           context_dispatch_disabled(context) ? ", dispatch disabled" : "",
           what);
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

// Gives the task a handler, with every code enabled.
static void give_handler(ID tskid) {
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(tskid, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(tskid, 0xffffffff));
}

// The dispatcher starts a handler by asking tkmc_resume_frame() for the frame
// that the task resumes from. The PC cannot run a task on that frame, so the
// tests call it on a stack of their own and read what it builds. The PC has 64
// bit pointers: the words of a frame hold the low 32 bits of the addresses that
// the target keeps in them.
enum { STACK_BYTES = 1024, BELOW_FILL = 0x5a, FRAME_FILL = 0xa5 };
static _Alignas(16) unsigned char s_stack[STACK_BYTES];

// Fills the stack with a pattern, so that a write outside what the kernel
// builds shows, and returns the frame that the task resumes from, at the top
// of the stack, in another pattern.
static unsigned char *prepare_stack(void) {
  memset(s_stack, BELOW_FILL, sizeof(s_stack));
  unsigned char *frame = s_stack + sizeof(s_stack) - sizeof(StashedRegisters);
  memset(frame, FRAME_FILL, sizeof(StashedRegisters));
  return frame;
}

// Whether a code raised for the task starts its handler when the task is next
// resumed. It does not while a handler that has not ended is in the way, so
// this tells whether the task has one. The task must not be the caller.
static BOOL raised_code_starts_handler(ID tskid) {
  give_handler(tskid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(tskid, 3));
  unsigned char *interrupted = prepare_stack();
  return tkmc_resume_frame(host_tcb(tskid), interrupted) != interrupted;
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
// disabled and drops the codes that were raised for the old handler.
static void
test_tk_def_tex_disables_every_code_and_drops_raised_ones_when_it_defines_replaces_or_removes_handler(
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
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ras_tex(tskid, 4), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ras_tex(tskid, 31), name);
    const T_RTEX before = refer_exceptions(tskid);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0x80000011, before.texmask, name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0x80000010, before.pendtex, name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_OK, tk_def_tex(tskid, REDEFINITIONS[i].packet), name);

    const T_RTEX after = refer_exceptions(tskid);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, after.texmask, name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, after.pendtex, name);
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
// before the context, as for the other calls that an ISR may not make. A task
// with dispatch disabled gets the same results as one with it enabled.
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
  for (UINT context = 0; context < 2 * CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      if (context_dispatch_disabled(context)) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
      }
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
// pattern is a set of codes. A refusal changes nothing. A task with dispatch
// disabled gets the same results as one with it enabled.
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
    for (UINT context = 0; context < 2 * CONTEXT_COUNT; ++context) {
      for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
        const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
        const ID tskid =
            host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
        if (CALLS[i].has_handler) {
          const ID defined = tskid == TSK_SELF ? scene.running : tskid;
          TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(defined, &HLNG_HANDLER));
        }
        if (context_dispatch_disabled(context)) {
          TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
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
// a NULL packet, then E_CTX, then E_NOEXS. A refusal writes nothing. A task
// with dispatch disabled gets the same results as one with it enabled.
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
  for (UINT context = 0; context < 2 * CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      if (context_dispatch_disabled(context)) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
      }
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
  TEST_ASSERT_EQUAL_INT(E_ID, tk_ras_tex(TSK_SELF, 1));

  host_assert_unchanged(&before, "no task runs yet");
}

// A task that ends loses its handler, its enabled codes and the codes raised
// for it. A task that waits is no exception.
static void
test_tk_ter_tsk_removes_handler_enabled_codes_and_raised_codes_of_task(void) {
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
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ras_tex(tskid, 5), name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0x20, refer_exceptions(tskid).pendtex,
                                     name);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ter_tsk(tskid), name);

    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, refer_exceptions(tskid).texmask, name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, refer_exceptions(tskid).pendtex, name);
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

// A task that is deleted may have had a handler, enabled codes, raised codes
// and a handler that had not ended. Its table entry still holds them, and every
// call refuses the entry as a task that does not exist. The task that
// tk_cre_tsk() makes in the entry starts with none of them.
static void
test_tk_cre_tsk_reuses_entry_of_deleted_task_without_its_handler_codes_and_handler_that_has_not_ended(
    void) {
  TEST_ASSERT_EQUAL_UINT(
      CFN_MAX_TSKID,
      host_count_creatable_objects(create_dormant_or_error, CFN_MAX_TSKID));
  const ID doomed = CFN_MAX_TSKID / 2;
  // tk_ras_tex() needs a caller: the first task runs.
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(1, 0));
  host_set_current(1);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(doomed, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(doomed, 0x5));
  // tk_exd_tsk() deletes a task that may hold raised codes and a handler that
  // has not ended; no call that a PC test makes leaves a dormant task with
  // either.
  host_tcb(doomed)->pendtex = 0x5;
  host_tcb(doomed)->texrun = 5;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(doomed));

  T_RTEX rtex = {0xdeadbeef, 0xdeadbeef};
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_tex(doomed, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ena_tex(doomed, 0x1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_dis_tex(doomed, 0x1));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ras_tex(doomed, 0));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ref_tex(doomed, &rtex));
  TEST_ASSERT_EQUAL_UINT32(0xdeadbeef, rtex.pendtex);
  TEST_ASSERT_EQUAL_UINT32(0xdeadbeef, rtex.texmask);

  TEST_ASSERT_EQUAL_INT(doomed, create_dormant_or_error());

  TEST_ASSERT_EQUAL_UINT32(0, refer_exceptions(doomed).pendtex);
  TEST_ASSERT_EQUAL_UINT32(0, refer_exceptions(doomed).texmask);
  TEST_ASSERT_EQUAL_UINT32(0, host_refer(doomed).texmask);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_ena_tex(doomed, 0x1));
  host_check_kernel_state();

  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(doomed, 0));
  TEST_ASSERT_TRUE(raised_code_starts_handler(doomed));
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

// tk_ras_tex() keeps a code that the task has enabled, until its handler
// starts. A second raise of the code is the same request. A code that is not
// enabled is ignored: nothing is kept, and the call is no error. The raise
// leaves a task that waits waiting, and touches no other task.
static void test_tk_ras_tex_pends_enabled_code_and_ignores_disabled_code(void) {
  static const UINT ENABLED = 0x80000005; // Codes 0, 2 and 31.
  static const struct {
    INT texcd;
    UINT pendtex; // What tk_ref_tex() shows after the raise.
  } RAISES[] = {
      {2, 0x00000004}, {2, 0x00000004}, {31, 0x80000004},
      {0, 0x80000005}, {1, 0x80000005}, {30, 0x80000005},
  };
  static const struct {
    const char *name;
    host_target_t target;
  } TARGETS[] = {
      {"the running task", HOST_TARGET_RUNNING},
      {"a ready task", HOST_TARGET_READY},
      {"a task that sleeps", HOST_TARGET_WAITING},
  };
  for (UINT i = 0; i < HOST_COUNT(TARGETS); ++i) {
    const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
    const ID tskid = host_target_id(&scene, TARGETS[i].target, 0);
    const char *name = TARGETS[i].name;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, &HLNG_HANDLER), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(tskid, ENABLED), name);
    // A task that a raise on tskid must not reach.
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_OK, tk_def_tex(scene.dormant, &HLNG_HANDLER), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(scene.dormant, 0xffffffff),
                                  name);
    const T_RTSK before = host_refer(tskid);

    for (UINT r = 0; r < HOST_COUNT(RAISES); ++r) {
      char label[64];
      snprintf(label, sizeof(label), "%s, raise %u: code %d", name, r + 1,
               (int)RAISES[r].texcd);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ras_tex(tskid, RAISES[r].texcd),
                                    label);
      const T_RTEX rtex = refer_exceptions(tskid);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(RAISES[r].pendtex, rtex.pendtex, label);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(ENABLED, rtex.texmask, label);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(
          0, refer_exceptions(scene.dormant).pendtex, label);
    }

    const T_RTSK after = host_refer(tskid);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before.tskstat, after.tskstat, name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(before.tskwait, after.tskwait, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(before.wid, after.wid, name);
    host_check_kernel_state();
  }
}

// A code that tk_dis_tex() disables is dropped from the raised codes, and
// tk_ena_tex() does not bring it back.
static void test_tk_dis_tex_drops_raised_codes_it_disables_for_good(void) {
  static const struct {
    BOOL enable;
    UINT texptn;
    UINT texmask; // What tk_ref_tex() shows after the call.
    UINT pendtex;
  } STEPS[] = {
      {FALSE, 0x00000005, 0x80000002, 0x80000002},
      {TRUE, 0x00000005, 0x80000007, 0x80000002},
      {FALSE, 0x00000000, 0x80000007, 0x80000002},
      {FALSE, 0xffffffff, 0x00000000, 0x00000000},
  };
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  const ID tskid = scene.ready;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(tskid, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(tskid, 0x80000007));
  static const INT CODES[] = {0, 1, 2, 31};
  for (UINT c = 0; c < HOST_COUNT(CODES); ++c) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(tskid, CODES[c]));
  }
  TEST_ASSERT_EQUAL_UINT32(0x80000007, refer_exceptions(tskid).pendtex);

  for (UINT s = 0; s < HOST_COUNT(STEPS); ++s) {
    char label[64];
    snprintf(label, sizeof(label), "%s 0x%08x",
             STEPS[s].enable ? "tk_ena_tex" : "tk_dis_tex", STEPS[s].texptn);
    const ER ercd = STEPS[s].enable ? tk_ena_tex(tskid, STEPS[s].texptn)
                                    : tk_dis_tex(tskid, STEPS[s].texptn);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, label);
    const T_RTEX rtex = refer_exceptions(tskid);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(STEPS[s].texmask, rtex.texmask, label);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(STEPS[s].pendtex, rtex.pendtex, label);
  }
  host_check_kernel_state();
}

// What tk_ras_tex() returns, by the order of the checks: E_ID, then E_PAR for a
// code outside 0 to 31, then E_CTX, then E_NOEXS for a task that does not
// exist, then E_OBJ for a dormant task, then E_NOEXS for a task without a
// handler. A refusal changes nothing. The call needs the context of a wait
// call: a task with interrupts enabled and dispatch enabled. An ISR has no task
// of its own, so TSK_SELF is E_ID there.
static void
test_tk_ras_tex_checks_id_code_context_and_task_in_order_in_every_context(
    void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    INT texcd;
    BOOL has_handler; // With every code enabled.
    ER in_task;       // A task with interrupts and dispatch enabled.
    ER blocked;       // A task with interrupts off or dispatch disabled.
    ER in_isr;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, 1, FALSE, E_ID, E_ID,
       E_ID},
      {"an ID above the range", HOST_TARGET_LITERAL, CFN_MAX_TSKID + 1, 1,
       FALSE, E_ID, E_ID, E_ID},
      {"an ID out of range and a bad code", HOST_TARGET_LITERAL, -1, 32, FALSE,
       E_ID, E_ID, E_ID},
      {"a code below 0", HOST_TARGET_READY, 0, -1, TRUE, E_PAR, E_PAR, E_PAR},
      {"a code above 31", HOST_TARGET_READY, 0, 32, TRUE, E_PAR, E_PAR, E_PAR},
      {"the greatest code", HOST_TARGET_READY, 0, 0x7fffffff, TRUE, E_PAR,
       E_PAR, E_PAR},
      {"the least code", HOST_TARGET_READY, 0, (INT)0x80000000, TRUE, E_PAR,
       E_PAR, E_PAR},
      {"a bad code and a missing task", HOST_TARGET_MISSING, 0, 32, FALSE,
       E_PAR, E_PAR, E_PAR},
      {"a bad code and TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, 32, TRUE,
       E_PAR, E_PAR, E_ID},
      {"a missing task", HOST_TARGET_MISSING, 0, 1, FALSE, E_NOEXS, E_CTX,
       E_CTX},
      {"a ready task without a handler", HOST_TARGET_READY, 0, 1, FALSE,
       E_NOEXS, E_CTX, E_CTX},
      {"a dormant task without a handler", HOST_TARGET_DORMANT, 0, 1, FALSE,
       E_OBJ, E_CTX, E_CTX},
      {"a dormant task with a handler", HOST_TARGET_DORMANT, 0, 1, TRUE, E_OBJ,
       E_CTX, E_CTX},
      {"a ready task", HOST_TARGET_READY, 0, 1, TRUE, E_OK, E_CTX, E_CTX},
      {"a task that sleeps", HOST_TARGET_WAITING, 0, 2, TRUE, E_OK, E_CTX,
       E_CTX},
      {"the running task", HOST_TARGET_RUNNING, 0, 3, TRUE, E_OK, E_CTX, E_CTX},
      {"code 0", HOST_TARGET_READY, 0, 0, TRUE, E_OK, E_CTX, E_CTX},
      {"code 31", HOST_TARGET_READY, 0, 31, TRUE, E_OK, E_CTX, E_CTX},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, 4, TRUE, E_OK, E_CTX, E_ID},
      {"TSK_SELF without a handler", HOST_TARGET_LITERAL, TSK_SELF, 4, FALSE,
       E_NOEXS, E_CTX, E_ID},
  };
  for (UINT context = 0; context < 2 * CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
      const ID tskid =
          host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
      const ID defined = tskid == TSK_SELF ? scene.running : tskid;
      if (CALLS[i].has_handler) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(defined, &HLNG_HANDLER));
        TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(defined, 0xffffffff));
      }
      if (context_dispatch_disabled(context)) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
      }
      char label[128];
      context_label(label, sizeof(label), context, CALLS[i].name);
      ER expected = CALLS[i].in_task;
      if (context_in_isr(context)) {
        expected = CALLS[i].in_isr;
      } else if (context_interrupts_off(context) ||
                 context_dispatch_disabled(context)) {
        expected = CALLS[i].blocked;
      }
      host_snapshot_t before;
      host_take_snapshot(&before);

      ER ercd;
      CALL_IN_CONTEXT(ercd, context_interrupts_off(context),
                      context_in_isr(context),
                      tk_ras_tex(tskid, CALLS[i].texcd));

      TEST_ASSERT_EQUAL_INT_MESSAGE(expected, ercd, label);
      if (expected == E_OK) {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(
            1U << CALLS[i].texcd, refer_exceptions(defined).pendtex, label);
      } else {
        host_assert_unchanged(&before, label);
      }
    }
  }
}

// Before the first task there is no caller that can wait for the raise to take
// effect, so a call that names a task is E_CTX once its ID and code are right,
// even for a task that has a handler.
static void test_tk_ras_tex_refuses_every_call_before_first_task(void) {
  static const struct {
    const char *name;
    host_target_t target;
    ID literal;
    INT texcd;
    ER expected;
  } CALLS[] = {
      {"an ID out of range", HOST_TARGET_LITERAL, -1, 1, E_ID},
      {"TSK_SELF", HOST_TARGET_LITERAL, TSK_SELF, 1, E_ID},
      {"a code above 31", HOST_TARGET_READY, 0, 32, E_PAR},
      {"a ready task with a handler", HOST_TARGET_READY, 0, 1, E_CTX},
      {"a missing task", HOST_TARGET_MISSING, 0, 1, E_CTX},
  };
  host_reset();
  host_use_ring(TA_RNG1);
  const host_scene_t scene = host_build_scene(HOST_CALLER_NONE);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(scene.ready, &HLNG_HANDLER));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(scene.ready, 0xffffffff));
  for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
    const ID tskid = host_target_id(&scene, CALLS[i].target, CALLS[i].literal);
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        CALLS[i].expected, tk_ras_tex(tskid, CALLS[i].texcd), CALLS[i].name);

    host_assert_unchanged(&before, CALLS[i].name);
  }
}

// A handler starts in a task for a code that was raised for it, the lowest code
// first. It does not start while a handler that has not ended goes on, even one
// that returned: only code 0 starts over it. (Code 0 is never raised for the
// handler of code 0; tk_ras_tex() ignores that.)
static void
test_tkmc_resume_frame_starts_handler_of_lowest_raised_code_that_running_handler_lets_in(
    void) {
  static const struct {
    const char *name;
    BOOL has_handler;
    UINT raised; // The codes raised, bit n for code n.
    INT texrun;  // The code of the handler that has not ended, or -1.
    INT started; // The code whose handler starts, or -1 for none.
  } ROWS[] = {
      {"a task without a handler", FALSE, 0, -1, -1},
      {"no code raised", TRUE, 0, -1, -1},
      {"code 2 raised", TRUE, 1U << 2, -1, 2},
      {"code 31 raised", TRUE, 1U << 31, -1, 31},
      {"codes 31, 12 and 7 raised", TRUE, (1U << 31) | (1U << 12) | (1U << 7),
       -1, 7},
      {"codes 2 and 0 raised", TRUE, (1U << 2) | 1U, -1, 0},
      {"code 2 raised, the handler of code 3 has not ended", TRUE, 1U << 2, 3,
       -1},
      {"code 5 raised, the handler of code 3 has not ended", TRUE, 1U << 5, 3,
       -1},
      {"code 3 raised, the handler of code 3 has not ended", TRUE, 1U << 3, 3,
       -1},
      {"code 31 raised, the handler of code 30 has not ended", TRUE, 1U << 31,
       30, -1},
      {"code 0 raised, the handler of code 3 has not ended", TRUE, 1U, 3, 0},
      {"codes 5 and 0 raised, the handler of code 3 has not ended", TRUE,
       (1U << 5) | 1U, 3, 0},
      {"code 2 raised, the handler of code 0 has not ended", TRUE, 1U << 2, 0,
       -1},
      {"codes 2 and 31 raised, the handler of code 0 has not ended", TRUE,
       (1U << 2) | (1U << 31), 0, -1},
  };
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    const char *name = ROWS[i].name;
    const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
    const ID tskid = scene.ready;
    if (ROWS[i].has_handler) {
      give_handler(tskid);
    }
    for (INT code = 0; code < 32; ++code) {
      if ((ROWS[i].raised & (1U << code)) != 0) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ras_tex(tskid, code), name);
      }
    }
    TCB *tcb = host_tcb(tskid);
    tcb->texrun = ROWS[i].texrun;
    unsigned char *interrupted = prepare_stack();
    host_snapshot_t before;
    host_take_snapshot(&before);

    const StashedRegisters *resumed = tkmc_resume_frame(tcb, interrupted);

    if (ROWS[i].started < 0) {
      TEST_ASSERT_EQUAL_PTR_MESSAGE(interrupted, resumed, name);
      host_assert_unchanged(&before, name);
    } else {
      TEST_ASSERT_TRUE_MESSAGE((const void *)resumed != (void *)interrupted,
                               name);
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(ROWS[i].started, resumed->registers.a0,
                                       name);
      TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].started, tcb->texrun, name);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(ROWS[i].raised & ~(1U << ROWS[i].started),
                                      tcb->pendtex, name);
    }
  }
}

// The handler starts below the frame that the task resumes from. From the top
// down: that frame, which stays as it is; a record of the wake-up cause and
// the wait information of the task, which the handler may overwrite and has to
// give back; and the frame that the trap exit pops to enter tkmc_tex_run(),
// with the code, the handler and the record in a0 to a2. Nothing below them is
// written.
static void
test_tkmc_resume_frame_builds_record_and_entry_frame_below_interrupted_frame(
    void) {
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  const ID tskid = scene.ready;
  give_handler(tskid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(tskid, 3));
  TCB *tcb = host_tcb(tskid);
  tcb->wupcause = E_RLWAI;
  tcb->winfo.by_priority = TRUE;
  tcb->winfo.event_flag.waiptn = 0x11;
  tcb->winfo.event_flag.wfmode = 0x22;
  tcb->winfo.event_flag.flgptn = 0x33;
  unsigned char *interrupted = prepare_stack();

  StashedRegisters *frame = tkmc_resume_frame(tcb, interrupted);

  TexSavedWait *saved = (TexSavedWait *)(interrupted - sizeof(TexSavedWait));
  TEST_ASSERT_EQUAL_PTR((unsigned char *)saved - sizeof(StashedRegisters),
                        frame);
  TEST_ASSERT_EQUAL_HEX32((UINT)tkmc_tex_run, frame->registers.mepc);
  TEST_ASSERT_EQUAL_UINT32(3, frame->registers.a0);
  TEST_ASSERT_EQUAL_HEX32((UINT)handler, frame->registers.a1);
  TEST_ASSERT_EQUAL_HEX32((UINT)saved, frame->registers.a2);
  StashedRegisters rest = *frame;
  rest.registers.mepc = 0;
  rest.registers.a0 = 0;
  rest.registers.a1 = 0;
  rest.registers.a2 = 0;
  for (UINT i = 0; i < HOST_COUNT(rest.array); ++i) {
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0, rest.array[i], "a word of the frame");
  }
  TEST_ASSERT_EQUAL_INT(E_RLWAI, saved->wupcause);
  TEST_ASSERT_EQUAL_MEMORY(&tcb->winfo, &saved->winfo, sizeof(WaitInfo));
  TEST_ASSERT_EACH_EQUAL_HEX8(FRAME_FILL, interrupted,
                              sizeof(StashedRegisters));
  TEST_ASSERT_EACH_EQUAL_HEX8(BELOW_FILL, s_stack,
                              (unsigned char *)frame - s_stack);
}

// When the handler returns, the task gets back the wake-up cause and the wait
// information that the handler may have overwritten with waits of its own, and
// resumes from the frame it was interrupted at.
static void
test_tkmc_tex_restore_gives_back_wait_result_and_returns_to_interrupted_frame(
    void) {
  const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
  const ID tskid = scene.running;
  give_handler(tskid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(tskid, 3));
  TCB *tcb = host_tcb(tskid);
  tcb->wupcause = E_TMOUT;
  tcb->winfo.event_flag.flgptn = 0x33;
  const WaitInfo winfo = tcb->winfo;
  unsigned char *interrupted = prepare_stack();
  tkmc_resume_frame(tcb, interrupted);
  TexSavedWait *saved = (TexSavedWait *)(interrupted - sizeof(TexSavedWait));
  // What the waits of a handler leave behind.
  tcb->wupcause = E_OK;
  memset(&tcb->winfo, 0xcc, sizeof(tcb->winfo));
  tcb->sp = NULL;

  tkmc_tex_restore(saved);

  TEST_ASSERT_EQUAL_INT(E_TMOUT, tcb->wupcause);
  TEST_ASSERT_EQUAL_MEMORY(&winfo, &tcb->winfo, sizeof(WaitInfo));
  TEST_ASSERT_EQUAL_PTR(interrupted, tcb->sp);
}

// Code 0 is ignored while the handler of code 0 has not ended: the task ends in
// that handler, and nothing is to start over it. Every other raise is kept,
// whatever handler has not ended, until it starts or the codes are disabled.
static void
test_tk_ras_tex_ignores_code_0_while_handler_of_code_0_has_not_ended(void) {
  static const struct {
    const char *name;
    INT texrun; // The code of the handler that has not ended, or -1.
    INT texcd;
    UINT pendtex; // What tk_ref_tex() shows afterwards.
  } ROWS[] = {
      {"code 0, no handler has started", -1, 0, 1U},
      {"code 2, no handler has started", -1, 2, 1U << 2},
      {"code 0, the handler of code 1 has not ended", 1, 0, 1U},
      {"code 2, the handler of code 1 has not ended", 1, 2, 1U << 2},
      {"code 0, the handler of code 0 has not ended", 0, 0, 0},
      {"code 2, the handler of code 0 has not ended", 0, 2, 1U << 2},
      {"code 31, the handler of code 0 has not ended", 0, 31, 1U << 31},
  };
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    const char *name = ROWS[i].name;
    const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
    const ID tskid = scene.ready;
    give_handler(tskid);
    host_tcb(tskid)->texrun = ROWS[i].texrun;

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ras_tex(tskid, ROWS[i].texcd), name);

    TEST_ASSERT_EQUAL_HEX32_MESSAGE(ROWS[i].pendtex,
                                    refer_exceptions(tskid).pendtex, name);
  }
}

// A task that raises a code on itself has its handler start before the call
// returns, so the kernel asks for the dispatch trap that starts it. It asks for
// nothing when the handler cannot start: the code is not enabled (ignored), or
// a handler that has not ended is in the way (the code is kept until that
// handler ends). Code 0 differs on both counts: it starts over the handler of
// another code, and it is ignored during the handler of code 0, which ends the
// task. A raise on another task asks for nothing: that task starts its handler
// when it next runs.
static void
test_tk_ras_tex_on_calling_task_asks_for_handler_to_start_when_it_can(void) {
  static const UINT ENABLED = 0x80000007; // Codes 0, 1, 2 and 31.
  static const struct {
    const char *name;
    BOOL on_self;
    BOOL by_tsk_self; // Names the calling task by TSK_SELF, not by its ID.
    INT texrun;       // The code of the handler that has not ended, or -1.
    INT texcd;
    UINT pendtex;  // What tk_ref_tex() shows afterwards.
    UINT requests; // The dispatch requests the call makes.
  } ROWS[] = {
      {"code 2 on the calling task", TRUE, FALSE, -1, 2, 1U << 2, 1},
      {"code 31 on the calling task", TRUE, FALSE, -1, 31, 1U << 31, 1},
      {"code 2 on TSK_SELF", TRUE, TRUE, -1, 2, 1U << 2, 1},
      {"a code that is not enabled", TRUE, FALSE, -1, 3, 0, 0},
      {"code 2, the handler of code 1 has not ended", TRUE, FALSE, 1, 2,
       1U << 2, 0},
      {"code 1, the handler of code 1 has not ended", TRUE, FALSE, 1, 1,
       1U << 1, 0},
      {"code 0, the handler of code 1 has not ended", TRUE, FALSE, 1, 0, 1U, 1},
      {"code 2, the handler of code 0 has not ended", TRUE, FALSE, 0, 2,
       1U << 2, 0},
      {"code 0, the handler of code 0 has not ended", TRUE, FALSE, 0, 0, 0, 0},
      {"code 2 on another task", FALSE, FALSE, -1, 2, 1U << 2, 0},
      {"code 0 on another task, a handler has not ended", FALSE, FALSE, 1, 0,
       1U, 0},
      {"code 2 on another task, the handler of code 0 has not ended", FALSE,
       FALSE, 0, 2, 1U << 2, 0},
      {"code 0 on another task, the handler of code 0 has not ended", FALSE,
       FALSE, 0, 0, 0, 0},
  };
  for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
    const char *name = ROWS[i].name;
    const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
    const ID tskid = ROWS[i].on_self ? scene.running : scene.ready;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_def_tex(tskid, &HLNG_HANDLER), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ena_tex(tskid, ENABLED), name);
    host_tcb(tskid)->texrun = ROWS[i].texrun;
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_OK, tk_ras_tex(ROWS[i].by_tsk_self ? TSK_SELF : tskid, ROWS[i].texcd),
        name);

    host_snapshot_t after;
    host_take_snapshot(&after);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(
        ROWS[i].requests, after.switch_requests - before.switch_requests, name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(ROWS[i].pendtex,
                                    refer_exceptions(tskid).pendtex, name);
  }
}

// A handler that has started and has not ended belongs to the run of the task
// that started it: tk_ter_tsk() ends it with the task, and the task that starts
// again has its codes handled.
static void
test_tk_ter_tsk_ends_handler_that_has_not_ended_with_the_task(void) {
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
    give_handler(tskid);
    host_tcb(tskid)->texrun = 5;
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ter_tsk(tskid), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_sta_tsk(tskid, 0), name);

    TEST_ASSERT_TRUE_MESSAGE(raised_code_starts_handler(tskid), name);
  }
}

// tk_end_tex() acts on the handler that runs in the calling task. It refuses
// (E_CTX) in an ISR, in a task where no handler has started or the last one has
// ended, and in the handler of code 0, which only tk_ext_tsk() and tk_exd_tsk()
// end. A refusal changes nothing: the codes that are pending stay pending.
static void
test_tk_end_tex_refuses_isr_task_without_running_handler_and_handler_of_code_0_in_every_context(
    void) {
  static const struct {
    const char *name;
    INT texrun;  // The code of the handler that has not ended, or -1.
    UINT raised; // The codes pending, bit n for code n.
    BOOL refused_in_task;
  } CALLS[] = {
      {"no handler has started", -1, 0, TRUE},
      {"no handler has started, code 3 pending", -1, 1U << 3, TRUE},
      {"the handler of code 0", 0, 0, TRUE},
      {"the handler of code 0, code 3 pending", 0, 1U << 3, TRUE},
      {"the handler of code 3", 3, 0, FALSE},
      {"the handler of code 3, code 5 pending", 3, 1U << 5, FALSE},
  };
  for (UINT context = 0; context < 2 * CONTEXT_COUNT; ++context) {
    for (UINT i = 0; i < HOST_COUNT(CALLS); ++i) {
      for (BOOL enatex = FALSE; enatex <= TRUE; ++enatex) {
        const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
        const ID tskid = scene.running;
        give_handler(tskid);
        for (INT code = 0; code < 32; ++code) {
          if ((CALLS[i].raised & (1U << code)) != 0) {
            TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(tskid, code));
          }
        }
        host_tcb(tskid)->texrun = CALLS[i].texrun;
        if (context_dispatch_disabled(context)) {
          TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
        }
        char label[128];
        context_label(label, sizeof(label), context, CALLS[i].name);
        const BOOL refused =
            context_in_isr(context) || CALLS[i].refused_in_task;
        host_snapshot_t before;
        host_take_snapshot(&before);

        ER ercd;
        CALL_IN_CONTEXT(ercd, context_interrupts_off(context),
                        context_in_isr(context), tk_end_tex(enatex));

        if (refused) {
          TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, ercd, label);
          host_assert_unchanged(&before, label);
        } else {
          TEST_ASSERT_TRUE_MESSAGE(ercd >= 0, label);
        }
      }
    }
  }
}

// Before the first task there is no handler that runs, so the call is refused
// and nothing is read from the task that does not exist.
static void test_tk_end_tex_refuses_every_call_before_first_task(void) {
  host_reset();
  host_use_ring(TA_RNG1);
  (void)host_build_scene(HOST_CALLER_NONE);
  for (BOOL enatex = FALSE; enatex <= TRUE; ++enatex) {
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, tk_end_tex(enatex),
                                  enatex ? "TRUE" : "FALSE");

    host_assert_unchanged(&before, enatex ? "TRUE" : "FALSE");
  }
}

// What tk_end_tex() returns and does in the handler of a code other than 0. It
// returns the pending code with the highest priority, the lowest code, or 0 if
// none is pending. With enatex FALSE a pending code is taken in: its request is
// gone, and the handler that runs is the one of that code. With nothing pending
// the handler has ended. With enatex TRUE the handler has ended and the pending
// codes stay, so the call asks for the dispatch trap that starts a handler for
// them. The call works in a task with interrupts off and with dispatch
// disabled, and leaves both as they were.
static void
test_tk_end_tex_returns_lowest_pending_code_and_ends_handler_or_takes_pending_code(
    void) {
  static const struct {
    const char *name;
    BOOL enatex;
    UINT raised;  // The codes pending, bit n for code n.
    INT returned; // The lowest of them, or 0.
    UINT pendtex; // What tk_ref_tex() shows afterwards.
    INT texrun; // The code of the handler that has not ended afterwards, or -1.
    UINT requests; // The dispatch requests the call makes.
  } ROWS[] = {
      {"FALSE, nothing pending", FALSE, 0, 0, 0, -1, 0},
      {"FALSE, code 5 pending", FALSE, 1U << 5, 5, 0, 5, 0},
      {"FALSE, codes 31, 7 and 5 pending", FALSE,
       (1U << 31) | (1U << 7) | (1U << 5), 5, (1U << 31) | (1U << 7), 5, 0},
      {"FALSE, code 0 pending", FALSE, 1U, 0, 0, 0, 0},
      {"FALSE, codes 5 and 0 pending", FALSE, (1U << 5) | 1U, 0, 1U << 5, 0, 0},
      {"TRUE, nothing pending", TRUE, 0, 0, 0, -1, 0},
      {"TRUE, code 5 pending", TRUE, 1U << 5, 5, 1U << 5, -1, 1},
      {"TRUE, codes 31, 7 and 5 pending", TRUE,
       (1U << 31) | (1U << 7) | (1U << 5), 5,
       (1U << 31) | (1U << 7) | (1U << 5), -1, 1},
      {"TRUE, code 0 pending", TRUE, 1U, 0, 1U, -1, 1},
  };
  for (UINT context = 0; context < 2 * CONTEXT_COUNT; ++context) {
    if (context_in_isr(context)) {
      continue;
    }
    for (UINT i = 0; i < HOST_COUNT(ROWS); ++i) {
      const host_scene_t scene = fresh_scene(HOST_CALLER_TASK);
      const ID tskid = scene.running;
      give_handler(tskid);
      for (INT code = 0; code < 32; ++code) {
        if ((ROWS[i].raised & (1U << code)) != 0) {
          TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(tskid, code));
        }
      }
      host_tcb(tskid)->texrun = 3;
      if (context_dispatch_disabled(context)) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_dis_dsp());
      }
      char label[128];
      context_label(label, sizeof(label), context, ROWS[i].name);
      host_snapshot_t before;
      host_take_snapshot(&before);

      ER ercd;
      CALL_IN_CONTEXT(ercd, context_interrupts_off(context), FALSE,
                      tk_end_tex(ROWS[i].enatex));

      host_snapshot_t after;
      host_take_snapshot(&after);
      TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].returned, ercd, label);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(ROWS[i].pendtex,
                                      refer_exceptions(tskid).pendtex, label);
      TEST_ASSERT_EQUAL_INT_MESSAGE(ROWS[i].texrun, host_tcb(tskid)->texrun,
                                    label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(
          ROWS[i].requests, after.switch_requests - before.switch_requests,
          label);
    }
  }
}

void run_task_exception_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(
      test_tk_ena_tex_and_tk_dis_tex_refuse_task_without_handler_until_one_is_defined);
  RUN_TEST(test_tk_ena_tex_adds_codes_and_tk_dis_tex_removes_them);
  RUN_TEST(
      test_tk_def_tex_disables_every_code_and_drops_raised_ones_when_it_defines_replaces_or_removes_handler);
  RUN_TEST(
      test_tk_def_tex_refuses_task_made_with_ta_rng0_and_accepts_the_others);
  RUN_TEST(
      test_tk_def_tex_checks_id_attribute_handler_context_and_task_in_order_in_every_context);
  RUN_TEST(
      test_tk_ena_tex_and_tk_dis_tex_check_id_context_and_handler_in_order_in_every_context);
  RUN_TEST(
      test_tk_ref_tex_checks_id_packet_context_and_task_in_order_in_every_context);
  RUN_TEST(test_task_exception_calls_refuse_tsk_self_before_first_task);
  RUN_TEST(
      test_tk_ter_tsk_removes_handler_enabled_codes_and_raised_codes_of_task);
  RUN_TEST(
      test_tk_cre_tsk_reuses_entry_of_deleted_task_without_its_handler_codes_and_handler_that_has_not_ended);
  RUN_TEST(
      test_tk_def_tex_and_tk_ena_tex_apply_to_dormant_task_and_survive_tk_sta_tsk);
  RUN_TEST(test_tk_ref_tex_reports_nothing_for_task_without_handler);
  RUN_TEST(test_tk_ras_tex_pends_enabled_code_and_ignores_disabled_code);
  RUN_TEST(test_tk_dis_tex_drops_raised_codes_it_disables_for_good);
  RUN_TEST(
      test_tk_ras_tex_checks_id_code_context_and_task_in_order_in_every_context);
  RUN_TEST(test_tk_ras_tex_refuses_every_call_before_first_task);
  RUN_TEST(
      test_tkmc_resume_frame_starts_handler_of_lowest_raised_code_that_running_handler_lets_in);
  RUN_TEST(
      test_tkmc_resume_frame_builds_record_and_entry_frame_below_interrupted_frame);
  RUN_TEST(
      test_tkmc_tex_restore_gives_back_wait_result_and_returns_to_interrupted_frame);
  RUN_TEST(
      test_tk_ras_tex_ignores_code_0_while_handler_of_code_0_has_not_ended);
  RUN_TEST(
      test_tk_ras_tex_on_calling_task_asks_for_handler_to_start_when_it_can);
  RUN_TEST(test_tk_ter_tsk_ends_handler_that_has_not_ended_with_the_task);
  RUN_TEST(
      test_tk_end_tex_refuses_isr_task_without_running_handler_and_handler_of_code_0_in_every_context);
  RUN_TEST(test_tk_end_tex_refuses_every_call_before_first_task);
  RUN_TEST(
      test_tk_end_tex_returns_lowest_pending_code_and_ends_handler_or_takes_pending_code);
}
