/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of intctl.c that is about the PLIC: the operations that intctl.c
// calls, and the APIs that a PLIC does in its own way or that only a PLIC
// provides. It defines functions, so intctl.c alone includes it. It is not a
// source file of its own, because the interrupt management must stay one object
// file: start.S has weak defaults of its functions, and an archive member is
// linked only for a symbol that is undefined.

#ifndef UUID_01A2BAF3_C716_7A20_AAF8_0BBCDE282E8F
#define UUID_01A2BAF3_C716_7A20_AAF8_0BBCDE282E8F

#include "asm/rv32/address.h"
#include "context.h"
#include "dispatch.h"
#include "intctl.h"
#include <tk/tkernel.h>

#define PLIC_PRIORITY(src)                                                     \
  (PLIC_BASE_ADDRESS + PLIC_PRIORITY_OFFSET + 4 * (src))
#define PLIC_ENABLE(src)                                                       \
  (PLIC_BASE_ADDRESS + PLIC_ENABLE_OFFSET + 4 * ((src) / 32))
#define PLIC_PENDING(src)                                                      \
  (PLIC_BASE_ADDRESS + PLIC_PENDING_OFFSET + 4 * ((src) / 32))
#define PLIC_THRESHOLD (PLIC_BASE_ADDRESS + PLIC_THRESHOLD_OFFSET)
#define PLIC_CLAIM (PLIC_BASE_ADDRESS + PLIC_CLAIM_OFFSET)

_Static_assert(CFN_MAX_INTNO <= PLIC_SOURCE_COUNT,
               "CFN_MAX_INTNO must not exceed the PLIC sources of the board");
_Static_assert(TKMC_PLIC_ENABLE_OFFSET == PLIC_ENABLE_OFFSET,
               "public ASM PLIC enable offset must match the RV32 port");
_Static_assert(TKMC_PLIC_THRESHOLD_OFFSET == PLIC_THRESHOLD_OFFSET,
               "public ASM PLIC threshold offset must match the RV32 port");
_Static_assert(TKMC_PLIC_CLAIM_OFFSET == PLIC_CLAIM_OFFSET,
               "public ASM PLIC claim offset must match the RV32 port");

// The number that take_interrupt() returns when no source is pending.
#define NO_INTERRUPT 0

// The highest level of EnableInt().
#define MAX_LEVEL PLIC_MAX_PRIORITY

// Whether tk_def_int() takes a TA_ASM handler.
#define HAS_ASM_HANDLERS 1

static BOOL is_intno(UINT intno) { return intno >= 1 && intno < CFN_MAX_INTNO; }

static BOOL is_enabled(UINT src) {
  return (in_w(PLIC_ENABLE(src)) >> (src % 32)) & 1u;
}

// Sets or clears the enable bit of one source. The caller keeps interrupts off
// across this read, modify and write: the bits of 32 sources share a word.
static void set_enabled(UINT src, BOOL on) {
  UW word = in_w(PLIC_ENABLE(src));
  UW bit = 1u << (src % 32);
  out_w(PLIC_ENABLE(src), on ? word | bit : word & ~bit);
}

// Claims the pending source of the highest priority. A source that is claimed
// raises no interrupt until it is completed.
static UINT take_interrupt(tkmc_interrupt_context *ctx) {
  (void)ctx;
  return in_w(PLIC_CLAIM);
}

// Keeps the sources that must not nest in the handler of ctx out while it runs.
static void enter_handler(tkmc_interrupt_context *ctx) {
  ctx->saved_threshold = in_w(PLIC_THRESHOLD);
  // The threshold only rises here. A claim that returns a source below a
  // level that SetCtrlIntLevel() raised just before the trap was taken,
  // while the PLIC still asserted the interrupt, must not let the sources
  // between the two in.
  const UW priority = in_w(PLIC_PRIORITY(ctx->intno));
  if (priority > ctx->saved_threshold) {
    out_w(PLIC_THRESHOLD, priority);
  }
}

// The caller keeps interrupts off while completion and the per-claim flag are
// updated, so nested handlers cannot observe or complete the same claim.
static void tkmc_complete_external_interrupt(tkmc_interrupt_context *ctx) {
  if (ctx->kind & TKMC_INTERRUPT_COMPLETED) {
    return;
  }

  BOOL stays_on = is_enabled(ctx->intno);
  set_enabled(ctx->intno, TRUE);
  out_w(PLIC_CLAIM, ctx->intno);
  ctx->kind |= TKMC_INTERRUPT_COMPLETED;
  if (!stays_on) {
    set_enabled(ctx->intno, FALSE);
  }
}

// Undoes enter_handler() and completes the claim. The threshold precedes
// completion so the next PLIC claim sees the priority of the enclosing handler.
static void leave_interrupt(tkmc_interrupt_context *ctx) {
  if (ctx->handler != NULL) {
    out_w(PLIC_THRESHOLD, ctx->saved_threshold);
  }
  tkmc_complete_external_interrupt(ctx);
  if (ctx->handler == NULL) {
    // A default unhandled source remains disabled so an asserting device does
    // not keep interrupting without a handler.
    set_enabled(ctx->intno, FALSE);
  }
}

// The caller keeps interrupts off.
static void enable_at_level(UINT intno, INT level) {
  out_w(PLIC_PRIORITY(intno), (UW)level);
  set_enabled(intno, TRUE);
  // The tested QEMU 9.2.50 custom build does not raise a source that was
  // already pending when its enable bit is set, which the specification
  // requires of EnableInt() ("an interrupt is generated"): the PLIC looks for
  // a source to raise only when a line or the threshold changes. Writing the
  // threshold makes it look. The value it has is written, not 0: a handler
  // that has interrupts on runs with the threshold at its source priority (see
  // below), and a call from it must not let lower-priority sources in.
  out_w(PLIC_THRESHOLD, in_w(PLIC_THRESHOLD));
}

static void init_controller(void) {
  for (UINT src = 1; src < PLIC_SOURCE_COUNT; ++src) {
    out_w(PLIC_PRIORITY(src), 0);
  }
  for (UINT word = 0; word < (PLIC_SOURCE_COUNT + 31) / 32; ++word) {
    out_w(PLIC_ENABLE(32 * word), 0);
  }
  out_w(PLIC_THRESHOLD, 0);
}

void EndOfInt(UINT intno) {
  if (!is_intno(intno)) {
    return;
  }

  UINT intsts;
  DI(intsts);
  for (tkmc_interrupt_context *ctx = tkmc_active_interrupt_context; ctx != NULL;
       ctx = ctx->previous) {
    if (ctx->intno == intno) {
      tkmc_complete_external_interrupt(ctx);
      break;
    }
  }
  EI(intsts);
}

BOOL CheckInt(UINT intno) {
  return is_intno(intno) &&
         (in_w(PLIC_PENDING(intno)) & (1u << (intno % 32))) != 0;
}

void ClearInt(UINT intno) {
  if (!is_intno(intno)) {
    return;
  }

  UINT intsts;
  DI(intsts);

  UW saved_enable[(PLIC_SOURCE_COUNT + 31) / 32];
  for (UINT word = 0; word < (PLIC_SOURCE_COUNT + 31) / 32; ++word) {
    saved_enable[word] = in_w(PLIC_ENABLE(32 * word));
  }
  UW priority = in_w(PLIC_PRIORITY(intno));
  UW threshold = in_w(PLIC_THRESHOLD);

  // Isolate every source so the claim cannot consume another pending IRQ.
  for (UINT word = 0; word < (PLIC_SOURCE_COUNT + 31) / 32; ++word) {
    out_w(PLIC_ENABLE(32 * word), 0);
  }
  if (priority == 0) {
    out_w(PLIC_PRIORITY(intno), 1);
  }
  out_w(PLIC_ENABLE(intno), 1u << (intno % 32));

  // The tested QEMU build filters claims by threshold, so expose the target.
  out_w(PLIC_THRESHOLD, 0);
  UINT claimed = in_w(PLIC_CLAIM);
  if (claimed == intno) {
    out_w(PLIC_CLAIM, claimed);
  }

  if (priority == 0) {
    out_w(PLIC_PRIORITY(intno), priority);
  }
  for (UINT word = 0; word < (PLIC_SOURCE_COUNT + 31) / 32; ++word) {
    out_w(PLIC_ENABLE(32 * word), saved_enable[word]);
  }
  // Restoring the threshold also refreshes QEMU's pending-source delivery.
  out_w(PLIC_THRESHOLD, threshold);
  EI(intsts);
}

_Static_assert(INTLEVEL_EI == 1 && INTLEVEL_DI == PLIC_MAX_PRIORITY + 1,
               "the mask levels are the PLIC priorities plus the level above "
               "them that lets none through");

// The level is the lowest priority that gets through, and the PLIC lets
// through a priority above its threshold, so the threshold is one below the
// level. A level outside INTLEVEL_EI to INTLEVEL_DI is cut to the nearest one:
// the threshold register takes no value above the highest priority.
//
// The write is one store and needs no DI(): a trap that comes before or after
// it sees the old or the new threshold. The mask level does not touch the
// interrupt flag of the CPU, which DI() and EI() own. A handler runs with the
// threshold at the priority of its source and the kernel puts the threshold it
// found back when the handler returns, so a level set in a handler lasts until
// the handler returns.
//
// A handler cannot lower the threshold below the priority of its own source:
// only a source of a higher priority may nest in it, which bounds the nesting
// at the number of priorities, and the interrupt stack is sized for that. The
// floor is the priority that the source has now: a handler that lowers its own
// source's priority with EnableInt() lowers the floor with it.
static UW threshold_floor_of_active_handler(void) {
  for (const tkmc_interrupt_context *ctx = tkmc_active_interrupt_context;
       ctx != NULL; ctx = ctx->previous) {
    if (ctx->handler != NULL) {
      return in_w(PLIC_PRIORITY(ctx->intno));
    }
  }
  return 0;
}

void SetCtrlIntLevel(INT level) {
  if (level < INTLEVEL_EI) {
    level = INTLEVEL_EI;
  } else if (level > INTLEVEL_DI) {
    level = INTLEVEL_DI;
  }
  UW threshold = (UW)(level - 1);
  const UW floor = threshold_floor_of_active_handler();
  if (threshold < floor) {
    threshold = floor;
  }
  out_w(PLIC_THRESHOLD, threshold);
}

INT GetCtrlIntLevel(void) { return (INT)in_w(PLIC_THRESHOLD) + 1; }

__attribute__((__noreturn__)) void tkmc_ret_int_from_sp(void *entry_sp) {
  UINT intsts;
  DI(intsts);
  tkmc_interrupt_context *ctx = tkmc_active_interrupt_context;
  if (!isDI(intsts) || ctx == NULL ||
      (ctx->kind & TKMC_INTERRUPT_KIND_MASK) != TKMC_INTERRUPT_KIND_ASM ||
      ctx->depth != tkmc_isr_depth || ctx->entry_sp != entry_sp ||
      ctx->intno == 0 || ctx->frame == NULL || current == NULL) {
    tkmc_invalid_ret_int();
  }

  void *resume_frame = ctx->frame;
  UW saved_mie_bits = 0;
  if (ctx->depth == 1) {
    saved_mie_bits = ((UW *)ctx->frame)[29] & ((1u << 3) | (1u << 7));
  }
  UINT depth = ctx->depth;
  tkmc_finish_external_interrupt(ctx);
  if (depth == 1 && (in_w(TKM_BOARD_MSIP_ADDRESS) & 1u) != 0) {
    out_w(TKM_BOARD_MSIP_ADDRESS, TKM_BOARD_MSIP_CLEAR);
    resume_frame = schedule(resume_frame);
  }
  tkmc_isr_depth = tkmc_isr_depth - 1;
  tkmc_restore_external_interrupt_frame(resume_frame, saved_mie_bits);
}

#endif /* UUID_01A2BAF3_C716_7A20_AAF8_0BBCDE282E8F */
