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
// tcb->sp, the one that a trap or a task switch pushes. T_REGS holds the
// frame's general registers under the same names.
//
// Each register is copied by name: T_REGS is a struct, so reading it as an
// array of words is undefined. A struct copy is out too, because it may call
// memcpy(), which the PC unit tests build without.
#define REG_FIELDS(X)                                                          \
  X(ra)                                                                        \
  X(t0)                                                                        \
  X(t1)                                                                        \
  X(t2)                                                                        \
  X(s0)                                                                        \
  X(s1)                                                                        \
  X(a0)                                                                        \
  X(a1)                                                                        \
  X(a2)                                                                        \
  X(a3)                                                                        \
  X(a4)                                                                        \
  X(a5)                                                                        \
  X(a6)                                                                        \
  X(a7)                                                                        \
  X(s2)                                                                        \
  X(s3)                                                                        \
  X(s4)                                                                        \
  X(s5)                                                                        \
  X(s6)                                                                        \
  X(s7)                                                                        \
  X(s8)                                                                        \
  X(s9)                                                                        \
  X(s10)                                                                       \
  X(s11)                                                                       \
  X(t3)                                                                        \
  X(t4)                                                                        \
  X(t5)                                                                        \
  X(t6)

#define COUNT_FIELD(field) +1
_Static_assert(sizeof(T_REGS) == (0 REG_FIELDS(COUNT_FIELD)) * sizeof(UW),
               "REG_FIELDS must name every member of T_REGS, and only those");
#undef COUNT_FIELD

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
#define GET_FIELD(field) pk_regs->field = frame->registers.field;
      REG_FIELDS(GET_FIELD)
#undef GET_FIELD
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
#define SET_FIELD(field) frame->registers.field = pk_regs->field;
        REG_FIELDS(SET_FIELD)
#undef SET_FIELD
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
