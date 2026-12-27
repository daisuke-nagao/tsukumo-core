/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Xh3irq of the fake machine (see fakes.h), written from section 3.8.6.1 of the
// RP2350 datasheet. The CSR numbers and the layout of the array CSRs are
// written out here and not taken from the kernel, so that a wrong one in the
// kernel fails the tests.

#include "fakes.h"

#include <string.h>

#include <unity.h>

#include "intctl.h"

enum {
  CSR_MIE = 0x304,
  CSR_MEIEA = 0xbe0,
  CSR_MEIFA = 0xbe2,
  CSR_MEIPRA = 0xbe3,
  CSR_MEINEXT = 0xbe4,
  CSR_MEICONTEXT = 0xbe5,
};
enum { IRQ_COUNT = 52, MIE_MEIE = 1 << 11 };

static BOOL s_line[IRQ_COUNT];
static BOOL s_forced[IRQ_COUNT];
static BOOL s_enabled[IRQ_COUNT];
static UINT s_priority[IRQ_COUNT];
static UW s_context;
static BOOL s_meie;
static UINT s_accesses;
static UINT s_accesses_since_meie;

// The source that MEINEXT shows, or IRQ_COUNT.
static UINT next_irq(UINT least_priority) {
  UINT next = IRQ_COUNT;
  for (UINT irq = 0; irq < IRQ_COUNT; ++irq) {
    if ((s_line[irq] || s_forced[irq]) && s_enabled[irq] &&
        s_priority[irq] >= least_priority &&
        (next == IRQ_COUNT || s_priority[irq] > s_priority[next])) {
      next = irq;
    }
  }
  return next;
}

static UINT preempt(void) { return (s_context >> 16) & 0x1f; }
static UINT ppreempt(void) { return (s_context >> 24) & 0xf; }

BOOL host_controller_raises(void) {
  return s_meie && next_irq(preempt()) != IRQ_COUNT;
}

BOOL host_controller_out(INT port, UW data) {
  (void)port;
  (void)data;
  return FALSE; // Xh3irq has no memory-mapped register.
}

BOOL host_controller_in(INT port, UW *value) {
  (void)port;
  (void)value;
  return FALSE;
}

typedef enum { CSR_WRITE, CSR_SET, CSR_CLEAR } csr_op_t;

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
// 16 bits, and the high 16 bits are the operand for it. An element of the array
// is width bits. A window beyond the sources does nothing.
static void access_array(UINT csr, csr_op_t op, UW operand) {
  const UINT width = csr == CSR_MEIPRA ? 4 : 1;
  const UINT per_window = 16 / width;
  const UINT first = (operand & 0x1f) * per_window;
  const UW mask = (1u << width) - 1;
  for (UINT i = 0; i < per_window && first + i < IRQ_COUNT; ++i) {
    const UINT irq = first + i;
    const UW bits = (operand >> (16 + width * i)) & mask;
    switch (csr) {
    case CSR_MEIEA:
      s_enabled[irq] = changed(s_enabled[irq], op, bits) & mask;
      break;
    case CSR_MEIFA:
      s_forced[irq] = changed(s_forced[irq], op, bits) & mask;
      break;
    default:
      s_priority[irq] = changed(s_priority[irq], op, bits) & mask;
      break;
    }
  }
}

static void access_csr(UINT csr, csr_op_t op, UW operand) {
  ++s_accesses;
  ++s_accesses_since_meie;
  switch (csr) {
  case CSR_MIE:
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(MIE_MEIE, operand,
                                    "a bit of mie other than MEIE changed");
    TEST_ASSERT_NOT_EQUAL_MESSAGE(CSR_WRITE, op, "mie was overwritten");
    host_xh3irq_set_meie(op == CSR_SET);
    break;
  case CSR_MEIPRA:
    // A priority takes a clear and a set, and a trap between the two would see
    // the source at priority 0.
    TEST_ASSERT_TRUE_MESSAGE(op == CSR_WRITE || !host_interrupts_enabled(),
                             "a priority was changed with interrupts on");
    access_array(csr, op, operand);
    break;
  case CSR_MEIEA:
  case CSR_MEIFA:
    access_array(csr, op, operand);
    break;
  case CSR_MEICONTEXT:
    s_context = changed(s_context, op, operand);
    break;
  default:
    TEST_FAIL_MESSAGE("a write to a CSR the fake machine does not have");
  }
}

// What kernel/intctl_xh3irq.h calls on a machine that has no RISC-V CSRs.
void csr_write(UINT csr, UW value) { access_csr(csr, CSR_WRITE, value); }
void csr_set(UINT csr, UW bits) { access_csr(csr, CSR_SET, bits); }
void csr_clear(UINT csr, UW bits) { access_csr(csr, CSR_CLEAR, bits); }

UW csr_read(UINT csr) {
  TEST_ASSERT_EQUAL_HEX_MESSAGE(CSR_MEINEXT, csr,
                                "only MEINEXT is read by the kernel");
  ++s_accesses;
  ++s_accesses_since_meie;
  const UINT irq = next_irq(ppreempt());
  if (irq == IRQ_COUNT) {
    // The bits below the top one are undefined then: here they are those of a
    // source in the table.
    return 0x80000000u | (10u << 2);
  }
  s_forced[irq] = FALSE;
  return irq << 2;
}

void tkmc_enable_external_interrupt(void) { csr_set(CSR_MIE, MIE_MEIE); }

void host_controller_reset(void) {
  memset(s_line, 0, sizeof(s_line));
  memset(s_forced, 0, sizeof(s_forced));
  memset(s_enabled, 0, sizeof(s_enabled));
  memset(s_priority, 0, sizeof(s_priority));
  s_context = 0x8000;
  s_meie = FALSE;
  host_xh3irq_forget_accesses();
}

void host_xh3irq_set_line(UINT irq, BOOL up) { s_line[irq] = up; }
BOOL host_xh3irq_is_forced(UINT irq) { return s_forced[irq]; }
void host_xh3irq_set_forced(UINT irq, BOOL on) { s_forced[irq] = on; }
BOOL host_xh3irq_is_enabled(UINT irq) { return s_enabled[irq]; }
void host_xh3irq_set_enabled(UINT irq, BOOL on) { s_enabled[irq] = on; }
UINT host_xh3irq_priority(UINT irq) { return s_priority[irq]; }
void host_xh3irq_set_priority(UINT irq, UINT priority) {
  s_priority[irq] = priority;
}
UW host_xh3irq_context(void) { return s_context; }
void host_xh3irq_set_context(UW context) { s_context = context; }
BOOL host_xh3irq_meie(void) { return s_meie; }
void host_xh3irq_set_meie(BOOL on) {
  s_meie = on;
  if (on) {
    s_accesses_since_meie = 0;
  }
}
UINT host_xh3irq_accesses(void) { return s_accesses; }
UINT host_xh3irq_accesses_since_meie(void) { return s_accesses_since_meie; }
void host_xh3irq_forget_accesses(void) {
  s_accesses = 0;
  s_accesses_since_meie = 0;
}
