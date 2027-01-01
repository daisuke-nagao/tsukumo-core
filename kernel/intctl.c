/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "asm/rv32/address.h"
#include "context.h"
#include "dispatch.h"
#include "intctl.h"
#include "panic.h"
#include <tk/dbgspt.h>

#if !defined(TKM_BOARD_PLIC_BASE_ADDRESS) &&                                   \
    !defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)

// A board without an interrupt controller that the kernel supports has no
// interrupt management: an application that calls one of its APIs does not
// link. td_hok_int() is here all the same, because TK_SUPPORT_DBGSPT, which is
// TRUE, promises it. No interrupt handler can be defined, so there is nothing
// to hook.
ER td_hok_int(CONST TD_HINT *hint) {
  (void)hint;
  return E_NOSPT;
}

#else

// The operations on the interrupt controller of the board.
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
#include "intctl_plic.h"
#else
#include "intctl_xh3irq.h"
#endif

typedef struct {
  FP handler;
  UINT kind;
} interrupt_handler;

// Handler table entry, default-initialized to no handler.
static interrupt_handler s_handlers[CFN_MAX_INTNO];

// The routines of td_hok_int(), set and cleared under DI. A handler that was
// taken while they were set keeps the pair it read when it started.
static volatile FP s_hook_enter;
static volatile FP s_hook_leave;

// Runs a TA_HLNG handler between the routines of td_hok_int(). The trap entry
// calls it in place of the handler, with interrupts disabled, and the handler
// runs with them disabled as well, as without the hook.
static void run_hooked_handler(UINT intno) {
  const FP enter = s_hook_enter;
  const FP leave = s_hook_leave;
  const FP handler = s_handlers[intno].handler;
  if (enter != NULL) {
    ((void (*)(UINT))enter)(intno);
  }
  if (handler != NULL) {
    ((void (*)(UINT))handler)(intno);
  }
  if (leave != NULL) {
    ((void (*)(UINT))leave)(intno);
  }
}

// Active external interrupt contexts are linked in nesting order.
tkmc_interrupt_context *volatile tkmc_active_interrupt_context;

_Static_assert((TKMC_INTERRUPT_KIND_NONE & ~TKMC_INTERRUPT_KIND_MASK) == 0 &&
                   (TKMC_INTERRUPT_KIND_HLNG & ~TKMC_INTERRUPT_KIND_MASK) ==
                       0 &&
                   (TKMC_INTERRUPT_KIND_ASM & ~TKMC_INTERRUPT_KIND_MASK) == 0,
               "interrupt kinds must fit the shared mask");
_Static_assert((TKMC_INTERRUPT_KIND_MASK & TKMC_INTERRUPT_COMPLETED) == 0 &&
                   (TKMC_INTERRUPT_COMPLETED &
                    (TKMC_INTERRUPT_COMPLETED - 1)) == 0,
               "interrupt completion flag must be a distinct single bit");

#if defined(__riscv)
_Static_assert(sizeof(tkmc_interrupt_context) == TKMC_IRQCTX_SIZE,
               "interrupt context size must match its assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, previous) ==
                   TKMC_IRQCTX_PREVIOUS,
               "previous offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, frame) ==
                   TKMC_IRQCTX_FRAME,
               "frame offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, entry_sp) ==
                   TKMC_IRQCTX_ENTRY_SP,
               "entry SP offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, handler) ==
                   TKMC_IRQCTX_HANDLER,
               "handler offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, depth) ==
                   TKMC_IRQCTX_DEPTH,
               "depth offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, intno) ==
                   TKMC_IRQCTX_INTNO,
               "interrupt number offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, saved_threshold) ==
                   TKMC_IRQCTX_SAVED_THRESHOLD,
               "threshold offset must match the assembly ABI");
_Static_assert(__builtin_offsetof(tkmc_interrupt_context, kind) ==
                   TKMC_IRQCTX_KIND,
               "kind offset must match the assembly ABI");
_Static_assert(TKMC_IRQCTX_KIND + sizeof(((tkmc_interrupt_context *)0)->kind) ==
                   TKMC_IRQCTX_SIZE,
               "kind field must end at the context ABI size");
_Static_assert(
    sizeof(StashedRegisters) == 32 * TKMC_REGBYTES,
    "the saved frame must be as large as the assembly code makes it");
_Static_assert(__builtin_offsetof(StashedRegisters, registers.mepc) ==
                   28 * TKMC_REGBYTES,
               "mepc must be where the assembly code saves it");
#endif

// Claim one external source and capture all per-nesting state before dispatch.
// ctx is allocated by the trap entry and remains live until finish/return.
void tkmc_prepare_external_interrupt(tkmc_interrupt_context *ctx, void *frame) {
  UINT intsts;
  DI(intsts);
  ctx->previous = tkmc_active_interrupt_context;
  ctx->frame = frame;
  ctx->entry_sp = ctx;
  ctx->handler = NULL;
  ctx->depth = tkmc_isr_depth;
  ctx->saved_threshold = 0;
  ctx->intno = take_interrupt(ctx);
  ctx->kind = TKMC_INTERRUPT_KIND_NONE;
  if (ctx->intno != NO_INTERRUPT) {
    if (is_intno(ctx->intno)) {
      ctx->handler = s_handlers[ctx->intno].handler;
      ctx->kind = s_handlers[ctx->intno].kind & TKMC_INTERRUPT_KIND_MASK;
      if (ctx->handler != NULL && ctx->kind == TKMC_INTERRUPT_KIND_HLNG &&
          (s_hook_enter != NULL || s_hook_leave != NULL)) {
        ctx->handler = (FP)run_hooked_handler;
      }
    }
    if (ctx->handler != NULL) {
      enter_handler(ctx);
    }
    tkmc_active_interrupt_context = ctx;
  }
  EI(intsts);
}

void tkmc_finish_external_interrupt(tkmc_interrupt_context *ctx) {
  if (ctx->intno == NO_INTERRUPT) {
    return;
  }

  UINT intsts;
  DI(intsts);
  if (tkmc_active_interrupt_context != ctx || ctx->depth != tkmc_isr_depth) {
    tkmc_invalid_ret_int();
  }
  leave_interrupt(ctx);
  tkmc_active_interrupt_context = ctx->previous;
  EI(intsts);
}

void tkmc_init_intctl(void) {
  tkmc_active_interrupt_context = NULL;
  s_hook_enter = NULL;
  s_hook_leave = NULL;
  for (UINT intno = 0; intno < CFN_MAX_INTNO; ++intno) {
    s_handlers[intno] =
        (interrupt_handler){.handler = NULL, .kind = TKMC_INTERRUPT_KIND_NONE};
  }
  init_controller();
  tkmc_enable_external_interrupt();
}

// Not done: E_NOMEM. The table is static, so no definition can run out of
// memory.
//
// E_CTX with interrupts disabled is this kernel's choice, not the
// specification's, which lists only the call from the task-independent portion.
// It keeps the call to the context the wait calls need too, and a caller in a
// critical section is not surprised by a handler that changes under it.
ER tk_def_int(UINT intno, CONST T_DINT *pk_dint) {
  UINT intsts;
  DI(intsts);
  ER ercd = E_OK;
  if (isDI(intsts) || tkmc_in_isr()) {
    ercd = E_CTX;
  } else if (!is_intno(intno)) {
    ercd = E_PAR;
  } else if (pk_dint == NULL) {
    s_handlers[intno] =
        (interrupt_handler){.handler = NULL, .kind = TKMC_INTERRUPT_KIND_NONE};
  } else if (pk_dint->intatr != TA_HLNG && pk_dint->intatr != TA_ASM) {
    ercd = E_RSATR;
  } else if (pk_dint->inthdr == NULL) {
    ercd = E_PAR;
  } else {
    s_handlers[intno].handler = pk_dint->inthdr;
    s_handlers[intno].kind = pk_dint->intatr == TA_ASM
                                 ? TKMC_INTERRUPT_KIND_ASM
                                 : TKMC_INTERRUPT_KIND_HLNG;
  }
  EI(intsts);
  return ercd;
}

// The specification has no error code for a bad number or level and does not
// say what happens, so nothing is written: the registers of a source the table
// does not hold, or a priority that is none, are not this call's to set.
void EnableInt(UINT intno, INT level) {
  if (!is_intno(intno) || level < 1 || level > MAX_LEVEL) {
    return;
  }
  UINT intsts;
  DI(intsts);
  enable_at_level(intno, level);
  EI(intsts);
}

void DisableInt(UINT intno) {
  if (!is_intno(intno)) {
    return;
  }
  UINT intsts;
  DI(intsts);
  set_enabled(intno, FALSE);
  EI(intsts);
}

__attribute__((__noreturn__)) void tkmc_invalid_ret_int(void) {
  tkmc_fatal_context(TKMC_CONTEXT_RET_INT);
}

__attribute__((__noreturn__)) void tkmc_ret_int_from_sp(void *entry_sp) {
  UINT intsts;
  DI(intsts);
  tkmc_interrupt_context *ctx = tkmc_active_interrupt_context;
  if (!isDI(intsts) || ctx == NULL ||
      (ctx->kind & TKMC_INTERRUPT_KIND_MASK) != TKMC_INTERRUPT_KIND_ASM ||
      ctx->depth != tkmc_isr_depth || ctx->entry_sp != entry_sp ||
      ctx->intno == NO_INTERRUPT || ctx->frame == NULL || current == NULL) {
    tkmc_invalid_ret_int();
  }

  void *resume_frame = ctx->frame;
  UW saved_mie_bits = 0;
  if (ctx->depth == 1) {
    saved_mie_bits = (UW)((tkm_ureg *)ctx->frame)[29] & ((1u << 3) | (1u << 7));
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

// Sets the routines that run before and after every TA_HLNG interrupt handler
// that starts afterwards, or clears them with NULL. A TA_ASM handler is not
// hooked. See docs/kernel/behavior.md#debugger-support.
ER td_hok_int(CONST TD_HINT *hint) {
  UINT intsts = 0;
  DI(intsts);
  s_hook_enter = hint != NULL ? hint->enter : NULL;
  s_hook_leave = hint != NULL ? hint->leave : NULL;
  EI(intsts);
  return E_OK;
}

#define TKMC_SVC_WRAP_INTCTL
#include "svc_trace_wrappers.h"

#endif /* TKM_BOARD_PLIC_BASE_ADDRESS || TKM_BOARD_XH3IRQ_SOURCE_COUNT */
