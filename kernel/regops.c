/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "context.h"
#include "object_id.h"
#include "task.h"

// The registers that a task which is not running has saved are the frame at
// tcb->sp, the one that a trap or a task switch pushes. T_REGS is the first
// 28 words of it, in the same order.
_Static_assert(sizeof(T_REGS) ==
                   __builtin_offsetof(StashedRegisters, registers.mepc),
               "T_REGS must be the registers of the frame that precede mepc");
// The members have the names of the frame's, and each is the word of that name.
// copy_words() below depends on it, and on UW and UINT being one type.
_Static_assert(_Generic((UW)0, UINT: 1, default: 0), "UW must be UINT");
#define SAME_AS_FRAME(field)                                                   \
  _Static_assert(__builtin_offsetof(T_REGS, field) ==                          \
                     __builtin_offsetof(StashedRegisters, registers.field),    \
                 "T_REGS." #field " must be the frame word of that name")
SAME_AS_FRAME(ra);
SAME_AS_FRAME(t0);
SAME_AS_FRAME(t1);
SAME_AS_FRAME(t2);
SAME_AS_FRAME(s0);
SAME_AS_FRAME(s1);
SAME_AS_FRAME(a0);
SAME_AS_FRAME(a1);
SAME_AS_FRAME(a2);
SAME_AS_FRAME(a3);
SAME_AS_FRAME(a4);
SAME_AS_FRAME(a5);
SAME_AS_FRAME(a6);
SAME_AS_FRAME(a7);
SAME_AS_FRAME(s2);
SAME_AS_FRAME(s3);
SAME_AS_FRAME(s4);
SAME_AS_FRAME(s5);
SAME_AS_FRAME(s6);
SAME_AS_FRAME(s7);
SAME_AS_FRAME(s8);
SAME_AS_FRAME(s9);
SAME_AS_FRAME(s10);
SAME_AS_FRAME(s11);
SAME_AS_FRAME(t3);
SAME_AS_FRAME(t4);
SAME_AS_FRAME(t5);
SAME_AS_FRAME(t6);
#undef SAME_AS_FRAME

// The check order is that of the reference implementation: the context, the
// ID, then the task. TSK_SELF names the calling task, which is refused; an ISR
// has none, so for it TSK_SELF is an ID like any other that is out of range.
// The td_ calls pass isr_ok: a debugger calls them from an ISR, which they do
// not refuse with E_CTX.
static ER find_task(ID tskid, BOOL isr_ok, TCB **tcb) {
  const BOOL in_isr = tkmc_in_isr();
  if (in_isr && !isr_ok) {
    return E_CTX;
  }
  if (tskid == TSK_SELF && !in_isr && current != NULL) {
    return E_OBJ;
  }
  if (!tkmc_id_in_range(tskid, CFN_MAX_TSKID)) {
    return E_ID;
  }
  *tcb = &tkmc_tcbs[tskid - 1];
  return E_OK;
}

// Not tkmc_memcpy(): the PC unit tests build the kernel without memcpy.c. The
// words of T_REGS and of the frame are both unsigned int.
static void copy_words(UW *to, const UW *from, UW count) {
  for (UW i = 0; i < count; ++i) {
    to[i] = from[i];
  }
}

// The value of the stack pointer of a task that resumes from its frame: the
// frame is popped off the stack.
static UW resumed_sp(const TCB *tcb) {
  return (UW)tcb->sp + sizeof(StashedRegisters);
}

// Called with interrupts disabled for a task that is not the caller.
static ER state_error(const TCB *tcb) {
  if (tcb->tskstat == TTS_NOEXS) {
    return E_NOEXS;
  }
  // A dormant task has no saved registers: tk_sta_tsk() makes them.
  if (tcb->tskstat == TTS_DMT || tcb == current) {
    return E_OBJ;
  }
  return E_OK;
}

static ER get_reg(ID tskid, BOOL isr_ok, T_REGS *pk_regs, T_EIT *pk_eit,
                  T_CREGS *pk_cregs) {
  TCB *tcb = NULL;
  ER ercd = find_task(tskid, isr_ok, &tcb);
  if (ercd != E_OK) {
    return ercd;
  }

  UINT intsts = 0;
  DI(intsts);
  ercd = state_error(tcb);
  if (ercd == E_OK) {
    const StashedRegisters *frame = tcb->sp;
    if (pk_regs != NULL) {
      copy_words((UW *)pk_regs, frame->array, sizeof(*pk_regs) / sizeof(UW));
    }
    if (pk_eit != NULL) {
      pk_eit->pc = frame->registers.mepc;
    }
    if (pk_cregs != NULL) {
      pk_cregs->sp = resumed_sp(tcb);
    }
  }
  EI(intsts);
  return ercd;
}

static ER set_reg(ID tskid, BOOL isr_ok, CONST T_REGS *pk_regs,
                  CONST T_EIT *pk_eit, CONST T_CREGS *pk_cregs) {
  TCB *tcb = NULL;
  ER ercd = find_task(tskid, isr_ok, &tcb);
  if (ercd != E_OK) {
    return ercd;
  }

  UINT intsts = 0;
  DI(intsts);
  ercd = state_error(tcb);
  if (ercd == E_OK) {
    // The refusals come first, so that no packet is written when one is bad.
    // mepc has no bit 0, and a stack pointer cannot be changed: the frame is
    // saved at the stack pointer, so moving one would mean moving the other.
    if ((pk_eit != NULL && (pk_eit->pc & 1U) != 0) ||
        (pk_cregs != NULL && pk_cregs->sp != resumed_sp(tcb))) {
      ercd = E_PAR;
    } else {
      StashedRegisters *frame = tcb->sp;
      if (pk_regs != NULL) {
        copy_words(frame->array, (const UW *)pk_regs,
                   sizeof(*pk_regs) / sizeof(UW));
      }
      if (pk_eit != NULL) {
        frame->registers.mepc = pk_eit->pc;
      }
    }
  }
  EI(intsts);
  return ercd;
}

ER tk_get_reg(ID tskid, T_REGS *pk_regs, T_EIT *pk_eit, T_CREGS *pk_cregs) {
  return get_reg(tskid, FALSE, pk_regs, pk_eit, pk_cregs);
}

ER tk_set_reg(ID tskid, CONST T_REGS *pk_regs, CONST T_EIT *pk_eit,
              CONST T_CREGS *pk_cregs) {
  return set_reg(tskid, FALSE, pk_regs, pk_eit, pk_cregs);
}

ER td_get_reg(ID tskid, T_REGS *pk_regs, T_EIT *pk_eit, T_CREGS *pk_cregs) {
  return get_reg(tskid, TRUE, pk_regs, pk_eit, pk_cregs);
}

ER td_set_reg(ID tskid, CONST T_REGS *pk_regs, CONST T_EIT *pk_eit,
              CONST T_CREGS *pk_cregs) {
  return set_reg(tskid, TRUE, pk_regs, pk_eit, pk_cregs);
}

#define TKMC_SVC_WRAP_REGOPS
#include "svc_trace_wrappers.h"
