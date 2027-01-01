/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "xh3irq_model.h"

xh3irq_model xh3irq;

static BOOL is_pending(UINT irq) {
  return xh3irq.line[irq] || xh3irq.forced[irq];
}

// The source of the highest priority, the lowest number first, or XH3IRQ_COUNT.
static UINT next_irq(UINT least_priority) {
  UINT next = XH3IRQ_COUNT;
  for (UINT irq = 0; irq < XH3IRQ_COUNT; ++irq) {
    if (is_pending(irq) && xh3irq.enabled[irq] &&
        xh3irq.priority[irq] >= least_priority &&
        (next == XH3IRQ_COUNT ||
         xh3irq.priority[irq] > xh3irq.priority[next])) {
      next = irq;
    }
  }
  return next;
}

// The fields of MEICONTEXT. PREEMPT has one bit more than the priorities below
// it: 16 lets no source in.
enum {
  MRETEIRQ = 1 << 0,
  NOIRQ = 1 << 15,
  PREEMPT_SHIFT = 16,
  PPREEMPT_SHIFT = 24,
  PPPREEMPT_SHIFT = 28,
  PREEMPT_ALL = 16,
};

static UINT preempt(void) { return (xh3irq.context >> PREEMPT_SHIFT) & 0x1f; }
static UINT ppreempt(void) { return (xh3irq.context >> PPREEMPT_SHIFT) & 0xf; }
static UINT pppreempt(void) { return xh3irq.context >> PPPREEMPT_SHIFT; }

static void set_priorities(UINT preempt, UINT ppreempt, UINT pppreempt) {
  xh3irq.context = (xh3irq.context & 0xffff) | (UW)preempt << PREEMPT_SHIFT |
                   (UW)(ppreempt & 0xf) << PPREEMPT_SHIFT |
                   (UW)(pppreempt & 0xf) << PPPREEMPT_SHIFT;
}

// PREEMPT while the source is served: only a higher priority gets in.
static UINT preempt_above(UINT irq) {
  return irq == XH3IRQ_COUNT ? PREEMPT_ALL : xh3irq.priority[irq] + 1;
}

BOOL xh3irq_raises(void) { return next_irq(preempt()) != XH3IRQ_COUNT; }

// The value of a register after one of the three CSR instructions.
static UW changed(UW old, csr_op_t op, UW operand) {
  switch (op) {
  case CSR_SET:
    return old | operand;
  case CSR_CLEAR:
    return old & ~operand;
  default:
    return operand;
  }
}

// An access to an array CSR: the low 5 bits of the operand select a window of
// 16 bits, and the high 16 bits are the operand for it. The value read has the
// window in the high 16 bits. An element of the array is width bits. A window
// beyond the sources does nothing and reads as 0.
static UW access_array(UINT csr, csr_op_t op, UW operand) {
  const UINT width = csr == XH3IRQ_MEIPRA ? 4 : 1;
  const UINT per_window = 16 / width;
  const UINT first = (operand & 0x1f) * per_window;
  const UW mask = (1u << width) - 1;
  UW window = 0;
  for (UINT i = 0; i < per_window && first + i < XH3IRQ_COUNT; ++i) {
    const UINT irq = first + i;
    const UINT shift = 16 + width * i;
    const UW bits = (operand >> shift) & mask;
    switch (csr) {
    case XH3IRQ_MEIEA:
      window |= (UW)xh3irq.enabled[irq] << shift;
      xh3irq.enabled[irq] = changed(xh3irq.enabled[irq], op, bits) & mask;
      break;
    case XH3IRQ_MEIPA:
      window |= (UW)is_pending(irq) << shift; // Read-only.
      break;
    case XH3IRQ_MEIFA:
      window |= (UW)xh3irq.forced[irq] << shift;
      xh3irq.forced[irq] = changed(xh3irq.forced[irq], op, bits) & mask;
      break;
    default:
      window |= (UW)xh3irq.priority[irq] << shift;
      xh3irq.priority[irq] = changed(xh3irq.priority[irq], op, bits) & mask;
      break;
    }
  }
  return window;
}

// Reading MEINEXT takes back the force bit of the source that it shows. With
// update, MEICONTEXT also gets that source and its priority.
static UW read_next(BOOL update) {
  const UINT irq = next_irq(ppreempt());
  if (update) {
    set_priorities(preempt_above(irq), ppreempt(), pppreempt());
    // IRQ is undefined without a source: here it is 0.
    xh3irq.context = (xh3irq.context & 0xffff000f & ~(UW)NOIRQ) |
                     (irq == XH3IRQ_COUNT ? (UW)NOIRQ : irq << 4);
  }
  if (irq == XH3IRQ_COUNT) {
    // The bits below the top one are undefined then: here they are those of a
    // source in the handler table of the kernel.
    return 0x80000000u | (10u << 2);
  }
  xh3irq.forced[irq] = FALSE;
  return irq << 2;
}

BOOL xh3irq_access(UINT csr, csr_op_t op, UW operand, UW *old) {
  switch (csr) {
  case XH3IRQ_MEIEA:
  case XH3IRQ_MEIPA:
  case XH3IRQ_MEIFA:
  case XH3IRQ_MEIPRA:
    *old = access_array(csr, op, operand);
    return TRUE;
  case XH3IRQ_MEINEXT:
    if (op != CSR_SET || operand > 1) {
      return FALSE;
    }
    *old = read_next(operand == 1);
    return TRUE;
  case XH3IRQ_MEICONTEXT:
    *old = xh3irq.context;
    xh3irq.context = changed(xh3irq.context, op, operand);
    return TRUE;
  default:
    return FALSE;
  }
}

void xh3irq_enter_external(void) {
  set_priorities(preempt_above(next_irq(preempt())), preempt(), ppreempt());
  xh3irq.context |= MRETEIRQ;
}

void xh3irq_enter_other(void) { xh3irq.context &= ~(UW)MRETEIRQ; }

void xh3irq_mret(void) {
  if (xh3irq.context & MRETEIRQ) {
    set_priorities(ppreempt(), pppreempt(), 0);
    xh3irq.context &= ~(UW)MRETEIRQ;
  }
}

BOOL xh3irq_admits(UINT irq) {
  return xh3irq.enabled[irq] && xh3irq.priority[irq] >= preempt();
}
