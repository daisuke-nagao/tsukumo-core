/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// How much of the interrupt stack 1 to 15 nested handlers use on the Raspberry
// Pi Pico 2 W, whose Xh3irq has 15 priorities. Like the suite xh3irq it runs on
// the board and, with a model of the controller that has a stack of its own, on
// QEMU virt. It is no part of regression.uf2, because it prints a line for each
// chain, and the script that judges the log of that image takes no other lines.
//
// The handlers print nothing and call no TEST_ASSERT_ macro: both need more of
// the stack than the handler, and the count would be theirs. They note what
// they see, and the case checks the notes after the chain.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "isr_stack.h"
#include "runner.h"
#include "xh3irq_board.h"

enum { LEVELS = TKM_BOARD_XH3IRQ_MAX_PRIORITY, IRQ_COUNT = 52 };

// The source of each level, which MEIFA raises. Nothing else does: the PWM, the
// DMA and the PIO of 8 to 17 are not in use, and 46 to 51 are spare. 14 is the
// USB controller, 4 to 7 are the physical timers.
static const UB s_irqs[LEVELS] = {8,  9,  10, 11, 12, 13, 15, 16,
                                  17, 46, 47, 48, 49, 50, 51};

// The ways out of a handler: the return of a TA_HLNG handler, and the two of a
// TA_ASM handler, tk_ret_int() and TKMC_RET_INT_ASM.
typedef enum { RETURN, TK_RET_INT, DIRECT_RETURN } way_t;

typedef struct {
  const char *name;
  way_t odd_levels;
  way_t even_levels;
  BOOL hooked; // td_hok_int() has routines for the handlers.
} chain_kind_t;

// What a handler notes. s_order counts the entries and the exits together.
typedef struct {
  volatile UINT entered;
  volatile UINT left;
  volatile UW sp;
  volatile UINT preempt_at_entry;
  volatile UINT preempt_at_exit;
} level_t;
static level_t s_levels[LEVELS + 1]; // By level, from 1.
static volatile UINT s_order;
static volatile UINT s_running;
static volatile UINT s_depth;
static const chain_kind_t *s_kind;
static volatile UB s_hook_entered[IRQ_COUNT];
static volatile UB s_hook_left[IRQ_COUNT];

static way_t way_of(UINT level) {
  return level % 2 != 0 ? s_kind->odd_levels : s_kind->even_levels;
}

static void force(UINT irq) {
  __asm__ volatile("csrs 0xbe2, %0" ::"r"((1u << (16 + irq % 16)) | irq / 16)
                   : "memory");
}

static UINT preempt(void) {
  UW context;
  __asm__ volatile("csrr %0, 0xbe5" : "=r"(context)::"memory");
  return (context >> 16) & 0x1f;
}

static void wait_for(volatile UINT *flag) {
  enum { LIMIT_MS = 50 };
  const UW start = test_mtime();
  while (*flag == 0 &&
         (UW)(test_mtime() - start) < LIMIT_MS * TEST_MTIME_PER_MS) {
  }
}

// The work of every level. The level is the number of handlers that run, so
// that a handler that came at the wrong time shows in the order.
static void level_body(void) {
  const UINT depth = ++s_running;
  if (depth > s_depth) {
    ++s_order; // The case finds one handler too many.
    --s_running;
    return;
  }
  level_t *const level = &s_levels[depth];
  __asm__ volatile("mv %0, sp" : "=r"(level->sp));
  level->entered = ++s_order;
  level->preempt_at_entry = preempt();
  if (depth < s_depth) {
    force(s_irqs[depth]);
    EI(0);
    wait_for(&s_levels[depth + 1].left);
    UINT intsts;
    DI(intsts);
    (void)intsts;
  }
  level->preempt_at_exit = preempt();
  level->left = ++s_order;
  --s_running;
}

static void level_handler(UINT intno) {
  (void)intno;
  level_body();
}

// The TA_ASM handler of every level (xh3irq_entries.S) calls it, and leaves by
// the direct return if the result is not 0.
extern void xh3irq_asm_entry(void);
extern UINT xh3irq_asm_callback(UINT intno, void *frame);
UINT xh3irq_asm_callback(UINT intno, void *frame) {
  (void)intno;
  (void)frame;
  const UINT level = s_running + 1;
  level_body();
  return way_of(level) == DIRECT_RETURN;
}

static void hook_enter(UINT intno) { s_hook_entered[intno] = 1; }
static void hook_leave(UINT intno) { s_hook_left[intno] = 1; }

static void set_timer_interrupt(BOOL on) {
  enum { MTIE = 1 << 7 };
  if (on) {
    __asm__ volatile("csrs mie, %0" ::"r"(MTIE) : "memory");
  } else {
    __asm__ volatile("csrc mie, %0" ::"r"(MTIE) : "memory");
  }
}

// Runs a chain of depth levels and returns how many bytes of the interrupt
// stack it used. The timer interrupt is masked meanwhile, because it runs on
// the same stack.
static UINT run_chain(UINT depth) {
  for (UINT level = 0; level <= LEVELS; ++level) {
    s_levels[level] = (level_t){0};
  }
  s_order = s_running = 0;
  s_depth = depth;
  UINT intsts;
  set_timer_interrupt(FALSE);
  DI(intsts);
  paint_stack(_isr_stack_start, _isr_stack_end);
  force(s_irqs[0]);
  EI(intsts);
  wait_for(&s_levels[1].left);
  const UINT used = interrupt_stack_high_water();
  set_timer_interrupt(TRUE);
  return used;
}

static void print_result(UINT depth, UINT used, UINT size) {
  UnityPrint("STACK kind=");
  UnityPrint(s_kind->name);
  UnityPrint(" depth=");
  UnityPrintNumberUnsigned(depth);
  UnityPrint(" used=");
  UnityPrintNumberUnsigned(used);
  UnityPrint(" size=");
  UnityPrintNumberUnsigned(size);
  UNITY_PRINT_EOL();
}

static void check_levels(UINT depth) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(2 * depth, s_order, "handlers");
  for (UINT i = 1; i <= depth; ++i) {
    const level_t *const level = &s_levels[i];
    TEST_ASSERT_EQUAL_UINT_MESSAGE(i, level->entered, "order of the entries");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2 * depth + 1 - i, level->left,
                                   "order of the exits");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(i + 1, level->preempt_at_entry,
                                   "PREEMPT at the entry");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(i + 1, level->preempt_at_exit,
                                   "PREEMPT after the nested handler");
    TEST_ASSERT_TRUE_MESSAGE(on_the_interrupt_stack(level->sp), "sp");
  }
}

extern unsigned char _isr_stack_guard[];
extern unsigned char _stack_start[];
extern unsigned char _stack_end[];

static BOOL is_painted(const unsigned char *start, const unsigned char *end) {
  const volatile UW *word = (const volatile UW *)start;
  while (word < (const volatile UW *)end && *word == STACK_PAINT) {
    ++word;
  }
  return word >= (const volatile UW *)end;
}

// The boot stack is below the guard of the interrupt stack and not in use after
// the start. The guard keeps what _start has put there.
static void check_every_depth(const chain_kind_t *kind) {
  enum { GUARD_WORDS = 4 };
  const volatile UW *const guard = (const volatile UW *)_isr_stack_guard;
  const UINT size = (UINT)(_isr_stack_end - _isr_stack_start);
  s_kind = kind;
  for (UINT i = 0; i < IRQ_COUNT; ++i) {
    s_hook_entered[i] = s_hook_left[i] = 0;
  }
  SetCtrlIntLevel(INTLEVEL_EI);
  TEST_ASSERT_EQUAL(E_OK, td_hok_int(kind->hooked
                                         ? &(TD_HINT){.enter = (FP)hook_enter,
                                                      .leave = (FP)hook_leave}
                                         : NULL));
  for (UINT level = 1; level <= LEVELS; ++level) {
    const BOOL in_c = way_of(level) == RETURN;
    T_DINT definition = {.intatr = in_c ? TA_HLNG : TA_ASM,
                         .inthdr =
                             in_c ? (FP)level_handler : (FP)xh3irq_asm_entry};
    TEST_ASSERT_EQUAL(E_OK, tk_def_int(s_irqs[level - 1], &definition));
    EnableInt(s_irqs[level - 1], (INT)level);
  }
  UW guard_before[GUARD_WORDS];
  for (UINT i = 0; i < GUARD_WORDS; ++i) {
    guard_before[i] = guard[i];
  }
  paint_stack(_stack_start, _stack_end);

  UINT used_before = 0;
  for (UINT depth = 1; depth <= LEVELS; ++depth) {
    const UINT used = run_chain(depth);
    print_result(depth, used, size);
    check_levels(depth);
    TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(used_before, used, "stack use");
    for (UINT i = 0; i < GUARD_WORDS; ++i) {
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(guard_before[i], guard[i], "guard");
    }
    TEST_ASSERT_TRUE_MESSAGE(is_painted(_stack_start, _stack_end),
                             "the boot stack changed");
    used_before = used;
  }
  for (UINT i = 0; i < LEVELS; ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE(kind->hooked, s_hook_entered[s_irqs[i]],
                                   "enter()");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(kind->hooked, s_hook_left[s_irqs[i]],
                                   "leave()");
  }
  // The stack has to be 1.25 times as large as the largest use, so that a
  // handler can use more than the ones of this suite.
  TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(size * 4 / 5, used_before,
                                         "more than 80% of the stack");
}

static void c_handlers(void) {
  check_every_depth(&(chain_kind_t){"c", RETURN, RETURN, FALSE});
}

static void c_handlers_with_a_hook(void) {
  check_every_depth(&(chain_kind_t){"c_hook", RETURN, RETURN, TRUE});
}

static void asm_handlers_that_leave_through_tk_ret_int(void) {
  check_every_depth(
      &(chain_kind_t){"asm_ret_int", TK_RET_INT, TK_RET_INT, FALSE});
}

static void asm_handlers_that_return_directly(void) {
  check_every_depth(
      &(chain_kind_t){"asm_direct", DIRECT_RETURN, DIRECT_RETURN, FALSE});
}

static void c_and_asm_handlers_in_turn(void) {
  check_every_depth(&(chain_kind_t){"mixed", RETURN, TK_RET_INT, FALSE});
}

static const test_case_t cases[] = {
    CASE(c_handlers),
    CASE(c_handlers_with_a_hook),
    CASE(asm_handlers_that_leave_through_tk_ret_int),
    CASE(asm_handlers_that_return_directly),
    CASE(c_and_asm_handlers_in_turn),
};

// Not TEST_SUITE_MAIN(): on the board mtime stands still until
// xh3irq_board_init(), and the runner measures its limits on it.
void usermain(INT stacd) {
  enum { LIMIT_MS = 10000 };
  (void)stacd;
  xh3irq_board_init();
  test_start_runner("xh3irq_depth", cases, sizeof(cases) / sizeof(cases[0]),
                    LIMIT_MS);
}
