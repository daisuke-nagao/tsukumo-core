/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "regops.h"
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
_Static_assert(sizeof(T_REGS) == (0 REG_FIELDS(COUNT_FIELD)) * sizeof(tkm_ureg),
               "REG_FIELDS must name every member of T_REGS, and only those");
#undef COUNT_FIELD

// The value of the stack pointer of a task that resumes from its frame: the
// frame is popped off the stack.
static tkm_ureg resumed_sp(const TCB *tcb) {
  return (tkm_ureg)tcb->sp + sizeof(StashedRegisters);
}

static ER get_reg(ID tskid, BOOL isr_ok, T_REGS *pk_regs, T_EIT *pk_eit,
                  T_CREGS *pk_cregs) {
  TCB *tcb = NULL;
  ER ercd = tkmc_regops_find_task(tskid, isr_ok, &tcb);
  if (ercd != E_OK) {
    return ercd;
  }

  UINT intsts = 0;
  DI(intsts);
  ercd = tkmc_regops_state_error(tcb);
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
  ER ercd = tkmc_regops_find_task(tskid, isr_ok, &tcb);
  if (ercd != E_OK) {
    return ercd;
  }

  UINT intsts = 0;
  DI(intsts);
  ercd = tkmc_regops_state_error(tcb);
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
