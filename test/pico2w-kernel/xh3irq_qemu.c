/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The machine of the suites xh3irq and xh3irq-depth on QEMU virt, which has no
// Xh3irq. The CSR instructions of the kernel raise an illegal instruction
// exception there. It comes here and is carried out on the model of
// test/xh3irq_model.h, so the kernel is built from the sources that the board
// runs, unchanged.
//
// The external interrupt of the hart (MEIP) is real: the RTC raises it through
// the PLIC, whose source 11 stays enabled. The kernel does not know either. The
// RTC runs on the clock of mtime only with "-rtc clock=vm".

#include <tk/tkernel.h>

#include "intctl.h"
#include "panic.h"
#include "qemu_virt.h"
#include "runner.h"
#include "xh3irq_board.h"
#include "xh3irq_model.h"

enum {
  PLIC = 0x0c000000,
  PLIC_RTC_PRIORITY = PLIC + 4 * RTC_IRQ,
  PLIC_ENABLE_WORD_0 = PLIC + 0x2000,
  PLIC_HART_THRESHOLD = PLIC + 0x200000,
  PLIC_HART_CLAIM = PLIC + 0x200004,
};
enum { ALARM_IRQ = 0, COUNTS_PER_US = TEST_MTIME_PER_MS / 1000 };
enum { NS_PER_COUNT = 1000 / COUNTS_PER_US };

static BOOL s_armed;
static UW s_due;
static BOOL s_raised_without_a_source;
static volatile UINT s_reads_without_a_source;

UW alarm_time(void) { return test_mtime(); }

// Sets the RTC alarm. An alarm in the past fires at once.
static void raise_after(UW counts) {
  const UW low = in_w(RTC_TIME_LOW); // Latches the high word.
  const unsigned long long at =
      (((unsigned long long)in_w(RTC_TIME_HIGH) << 32) | low) +
      (unsigned long long)counts * NS_PER_COUNT;
  out_w(RTC_IRQ_ENABLED, 1);
  out_w(RTC_ALARM_HIGH, (UW)(at >> 32));
  out_w(RTC_ALARM_LOW, (UW)at);
}

// Brings the request of the alarm and MEIP up to date with the model. The
// caller keeps interrupts off.
static void update(void) {
  const UW now = alarm_time();
  if (s_armed && (W)(now - s_due) >= 0) {
    s_armed = FALSE;
    xh3irq.line[ALARM_IRQ] = TRUE;
  }

  // The PLIC keeps a request until it is claimed and completed.
  rtc_quiet();
  const UW claimed = in_w(PLIC_HART_CLAIM);
  if (claimed != 0) {
    out_w(PLIC_HART_CLAIM, claimed);
  }
  if (xh3irq_raises() || s_raised_without_a_source) {
    raise_after(0);
  } else if (s_armed && xh3irq_admits(ALARM_IRQ)) {
    raise_after(s_due - now);
  }
}

UW set_alarm(UW delay_us) {
  UINT intsts;
  DI(intsts);
  const UW due = alarm_time() + delay_us * COUNTS_PER_US;
  s_due = due;
  s_armed = TRUE;
  update();
  EI(intsts);
  return due;
}

void stop_alarm(void) {
  UINT intsts;
  DI(intsts);
  s_armed = FALSE;
  update();
  EI(intsts);
}

void clear_alarm(void) {
  UINT intsts;
  DI(intsts);
  xh3irq.line[ALARM_IRQ] = FALSE;
  update();
  EI(intsts);
}

BOOL alarm_is_pending(void) {
  UINT intsts;
  DI(intsts);
  update();
  const BOOL pending = xh3irq.line[ALARM_IRQ];
  EI(intsts);
  return pending;
}

void raise_without_a_source(void) {
  UINT intsts;
  DI(intsts);
  s_raised_without_a_source = TRUE;
  update();
  EI(intsts);
}

UINT reads_without_a_source(void) { return s_reads_without_a_source; }

// Called by xh3irq_trap (xh3irq_trap.S) with the registers of the interrupted
// code. QEMU puts the instruction into mtval.
void xh3irq_emulate(UW *registers, tkm_ureg mcause, tkm_ureg mepc,
                    tkm_ureg mtval) {
  enum { ILLEGAL_INSTRUCTION = 2, SYSTEM = 0x73 };
  enum { FUNCT3_IMMEDIATE = 4, FUNCT3_RW = 1, FUNCT3_RS = 2, FUNCT3_RC = 3 };
  const UINT funct3 = (mtval >> 12) & 7;
  const UINT source = (mtval >> 15) & 0x1f;
  const UINT destination = (mtval >> 7) & 0x1f;
  const UINT csr = mtval >> 20;
  if (mcause != ILLEGAL_INSTRUCTION || (mtval & 0x7f) != SYSTEM ||
      (funct3 & 3) == 0) {
    tkmc_fatal_trap(mcause, mepc, mtval);
  }

  static const csr_op_t ops[] = {
      [FUNCT3_RW] = CSR_WRITE, [FUNCT3_RS] = CSR_SET, [FUNCT3_RC] = CSR_CLEAR};
  const UW operand = (funct3 & FUNCT3_IMMEDIATE) != 0 ? source
                     : source == 0                    ? 0
                                                      : registers[source];
  update(); // An alarm may have come due since the last access.
  UW old;
  if (!xh3irq_access(csr, ops[funct3 & 3], operand, &old)) {
    tkmc_fatal_trap(mcause, mepc, mtval);
  }
  if (csr == XH3IRQ_MEINEXT && (old >> 31) != 0) {
    ++s_reads_without_a_source;
    s_raised_without_a_source = FALSE;
  }
  update();
  if (destination != 0) {
    registers[destination] = old;
  }
}

extern void _start(void);
extern void xh3irq_vectors(void);
extern void software_entry_exit(void);
extern void timer_entry_exit(void);
extern void external_entry_exit(void);
extern void xh3irq_mret_stub(void);
extern void xh3irq_asm_entry(void);

// Called by external_entry. The alarm that raised the trap may have come due
// since the last access: the priority has to come from it then.
void xh3irq_on_external(void) {
  update();
  xh3irq_enter_external();
}

// Called by xh3irq_mret_stub.
void xh3irq_on_mret(void) {
  xh3irq_mret();
  update();
}

// Writes "j target" at the address. An mret can be at an address that is not a
// multiple of 4, so the 4 bytes are written as two halfwords.
static void write_jump(UW at, UW target) {
  const UW offset = target - at;
  const UW jump = 0x6fu | (offset & 0x000ff000u) | (offset & 0x800u) << 9 |
                  (offset & 0x7feu) << 20 | (offset & 0x100000u) << 11;
  out_h((INT)at, (UH)jump);
  out_h((INT)(at + 2), (UH)(jump >> 16));
}

// Sends every mret between the two addresses to xh3irq_mret_stub and returns
// how many there were.
static UINT redirect_mrets(UW from, UW to) {
  enum { MRET_LOW = 0x0073, MRET_HIGH = 0x3020 };
  UINT count = 0;
  for (UW at = from; at < to; at += 2) {
    if (in_h((INT)at) == MRET_LOW && in_h((INT)(at + 2)) == MRET_HIGH) {
      write_jump(at, (UW)xh3irq_mret_stub);
      ++count;
    }
  }
  return count;
}

// Sends the first mret at or after the address to xh3irq_mret_stub.
static void redirect_first_mret(UW at) {
  while (redirect_mrets(at, at + 2) == 0) {
    at += 2;
  }
}

// Leaves the controller as a run of the kernel before this one could have.
static void leave_a_used_controller(void) {
  enum { HIGHEST_PRIORITY = 15, USED_CONTEXT = 0x12345678 };
  for (UINT irq = 0; irq < XH3IRQ_COUNT; ++irq) {
    xh3irq.enabled[irq] = TRUE;
    xh3irq.forced[irq] = TRUE;
    xh3irq.priority[irq] = HIGHEST_PRIORITY;
  }
  xh3irq.context = USED_CONTEXT;
}

static UB s_model_stack[2048] __attribute__((aligned(16)));

// Linked in for the call of tkmc_init_tcb() in tkmc_start(), which is between
// the clearing of .bss, where the model is, and the first access of the kernel
// to the controller. The vector table of xh3irq_trap.S takes the place of the
// one that _start has set, and the mrets behind that one go through
// xh3irq_mret_stub.
extern void __real_tkmc_init_tcb(void);
void __wrap_tkmc_init_tcb(void) {
  // Before the first CSR instruction of the kernel, which SAVE_ALL serves.
  __asm__ volatile("csrw mscratch, %0"
                   :
                   : "r"(s_model_stack + sizeof(s_model_stack)));
  UW vectors;
  __asm__ volatile("csrr %0, mtvec" : "=r"(vectors));
  vectors &= ~3u;
  enum { SOFTWARE = 3, TIMER = 7, EXTERNAL = 11, KERNEL_MRETS = 5 };
  write_jump((UW)software_entry_exit, vectors + 4 * SOFTWARE);
  write_jump((UW)timer_entry_exit, vectors + 4 * TIMER);
  write_jump((UW)external_entry_exit, vectors + 4 * EXTERNAL);
  const UINT mrets = redirect_mrets((UW)_start, vectors);
  if (mrets != KERNEL_MRETS) {
    tkmc_fatal_trap(0, vectors, mrets);
  }
  // The ways out of a TA_ASM handler: tk_ret_int() and TKMC_RET_INT_ASM.
  redirect_first_mret((UW)tkmc_restore_external_interrupt_frame);
  redirect_first_mret((UW)xh3irq_asm_entry);
  __asm__ volatile(".word 0x0000100f" ::: "memory"); // fence.i
  __asm__ volatile("csrw mtvec, %0" : : "r"((UW)xh3irq_vectors | 1u));

  out_w(PLIC_RTC_PRIORITY, 1);
  out_w(PLIC_ENABLE_WORD_0, 1u << RTC_IRQ);
  out_w(PLIC_HART_THRESHOLD, 0);

  leave_a_used_controller();
  __real_tkmc_init_tcb();
}

void xh3irq_board_init(void) {}
