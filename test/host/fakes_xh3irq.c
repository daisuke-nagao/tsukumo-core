/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Xh3irq of the fake machine (see fakes.h): the model of test/xh3irq_model.h,
// with the MEIE bit of mie and what the tests ask about the accesses.

#include "fakes.h"

#include <string.h>

#include <unity.h>

#include "intctl.h"
#include "xh3irq_model.h"

enum { CSR_MIE = 0x304, MIE_MEIE = 1 << 11 };

static BOOL s_meie;
static UINT s_accesses;
static UINT s_accesses_since_meie;

BOOL host_controller_raises(void) { return s_meie && xh3irq_raises(); }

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

static void access_csr(UINT csr, csr_op_t op, UW operand) {
  ++s_accesses;
  ++s_accesses_since_meie;
  if (csr == CSR_MIE) {
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(MIE_MEIE, operand,
                                    "a bit of mie other than MEIE changed");
    TEST_ASSERT_NOT_EQUAL_MESSAGE(CSR_WRITE, op, "mie was overwritten");
    host_xh3irq_set_meie(op == CSR_SET);
    return;
  }
  if (csr == XH3IRQ_MEIPRA) {
    // A priority takes a clear and a set, and a trap between the two would see
    // the source at priority 0.
    TEST_ASSERT_TRUE_MESSAGE(op == CSR_WRITE || !host_interrupts_enabled(),
                             "a priority was changed with interrupts on");
  }
  UW old;
  TEST_ASSERT_TRUE_MESSAGE(xh3irq_access(csr, op, operand, &old),
                           "a write to a CSR that the kernel must not write");
}

// What kernel/intctl_xh3irq.h calls on a machine that has no RISC-V CSRs.
void csr_write(UINT csr, UW value) { access_csr(csr, CSR_WRITE, value); }
void csr_set(UINT csr, UW bits) { access_csr(csr, CSR_SET, bits); }
void csr_clear(UINT csr, UW bits) { access_csr(csr, CSR_CLEAR, bits); }

UW csr_read(UINT csr) {
  TEST_ASSERT_EQUAL_HEX_MESSAGE(XH3IRQ_MEINEXT, csr,
                                "only MEINEXT is read by the kernel");
  ++s_accesses;
  ++s_accesses_since_meie;
  UW value = 0;
  xh3irq_access(csr, CSR_SET, 0, &value);
  return value;
}

UW csr_read_window(UINT csr, UW window) {
  TEST_ASSERT_LESS_THAN_UINT_MESSAGE(32, window, "more than a window number");
  ++s_accesses;
  ++s_accesses_since_meie;
  UW value = 0;
  TEST_ASSERT_TRUE_MESSAGE(xh3irq_access(csr, CSR_SET, window, &value),
                           "a read of a CSR that the kernel does not use");
  return value;
}

void tkmc_enable_external_interrupt(void) { csr_set(CSR_MIE, MIE_MEIE); }

void host_controller_enter(void) { xh3irq_enter_external(); }
void host_controller_leave(void) { xh3irq_mret(); }

void host_controller_reset(void) {
  memset(&xh3irq, 0, sizeof(xh3irq));
  xh3irq.context = 0x8000;
  s_meie = FALSE;
  host_xh3irq_forget_accesses();
}

void host_xh3irq_set_line(UINT irq, BOOL up) { xh3irq.line[irq] = up; }
BOOL host_xh3irq_is_forced(UINT irq) { return xh3irq.forced[irq]; }
void host_xh3irq_set_forced(UINT irq, BOOL on) { xh3irq.forced[irq] = on; }
BOOL host_xh3irq_is_enabled(UINT irq) { return xh3irq.enabled[irq]; }
void host_xh3irq_set_enabled(UINT irq, BOOL on) { xh3irq.enabled[irq] = on; }
UINT host_xh3irq_priority(UINT irq) { return xh3irq.priority[irq]; }
void host_xh3irq_set_priority(UINT irq, UINT priority) {
  xh3irq.priority[irq] = priority;
}
UW host_xh3irq_context(void) { return xh3irq.context; }
void host_xh3irq_set_context(UW context) { xh3irq.context = context; }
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
