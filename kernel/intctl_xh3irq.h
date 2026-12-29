/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of intctl.c that is about Xh3irq, the interrupt controller of
// Hazard3 (section 3.8.6.1 of the RP2350 datasheet). intctl.c alone includes
// it, for the reason given in intctl_plic.h.
//
// Not done: nesting. A handler that turns interrupts on is not interrupted by
// another external interrupt, because MEIE is off while a handler runs, nor by
// the timer or the software interrupt, which start.S masks. A trap inside a
// handler would have to save and restore MEICONTEXT, which holds the priority
// that the hart is at: a trap of any kind clears MRETEIRQ there, and the mret
// of the handler then leaves the hart at the priority of its source. Without a
// nested trap the hart puts the priority back by itself.

#ifndef UUID_01A2BAF3_C71B_7F81_9385_82CFF9D1C939
#define UUID_01A2BAF3_C71B_7F81_9385_82CFF9D1C939

#include "intctl.h"
#include <tk/tkernel.h>

_Static_assert(CFN_MAX_INTNO <= TKM_BOARD_XH3IRQ_SOURCE_COUNT,
               "CFN_MAX_INTNO must not exceed the IRQs of the board");

enum {
  CSR_MIE = 0x304,
  CSR_MEIEA = 0xbe0,      // Enable, an array of a bit for each IRQ.
  CSR_MEIPA = 0xbe1,      // Pending, a read-only array of a bit for each IRQ.
  CSR_MEIFA = 0xbe2,      // Force, an array of a bit for each IRQ.
  CSR_MEIPRA = 0xbe3,     // Priority, an array of 4 bits for each IRQ.
  CSR_MEINEXT = 0xbe4,    // The IRQ to serve, shifted left by 2.
  CSR_MEICONTEXT = 0xbe5, // The priorities that the hart is at.
  MIE_MEIE = 1 << 11,
  MEICONTEXT_AT_RESET = 1 << 15,
};

#ifdef __riscv
// Macros, because the number of the CSR is a part of the instruction.
#define csr_write(csr, value)                                                  \
  asm volatile("csrw %0, %1" ::"i"(csr), "r"((UW)(value)) : "memory")
#define csr_set(csr, bits)                                                     \
  asm volatile("csrs %0, %1" ::"i"(csr), "r"((UW)(bits)) : "memory")
#define csr_clear(csr, bits)                                                   \
  asm volatile("csrc %0, %1" ::"i"(csr), "r"((UW)(bits)) : "memory")
#define csr_read(csr)                                                          \
  __extension__({                                                              \
    UW csr_value_;                                                             \
    asm volatile("csrr %0, %1" : "=r"(csr_value_) : "i"(csr) : "memory");      \
    csr_value_;                                                                \
  })
// The window of an array CSR. It has to come from the instruction that reads,
// so csrr reaches window 0 only. The number sets no bit of the array.
#define csr_read_window(csr, window)                                           \
  __extension__({                                                              \
    UW csr_value_;                                                             \
    asm volatile("csrrs %0, %1, %2"                                            \
                 : "=r"(csr_value_)                                            \
                 : "i"(csr), "r"((UW)(window))                                 \
                 : "memory");                                                  \
    csr_value_;                                                                \
  })
#else
// The PC unit tests define these (test/host/fakes_xh3irq.c).
extern void csr_write(UINT csr, UW value);
extern void csr_set(UINT csr, UW bits);
extern void csr_clear(UINT csr, UW bits);
extern UW csr_read(UINT csr);
extern UW csr_read_window(UINT csr, UW window);
#endif

// An access to an array CSR reaches the window of 16 bits that the low 5 bits
// of the operand select, with the high 16 bits. Setting and clearing bits
// change no other bit of the window.
#define IRQS_PER_BIT_WINDOW 16
#define IRQS_PER_PRIORITY_WINDOW 4
#define BIT_OPERAND(irq)                                                       \
  ((irq) / IRQS_PER_BIT_WINDOW | (1u << (16 + (irq) % IRQS_PER_BIT_WINDOW)))
#define PRIORITY_OPERAND(irq, value)                                           \
  ((irq) / IRQS_PER_PRIORITY_WINDOW |                                          \
   ((UW)(value) << (16 + 4 * ((irq) % IRQS_PER_PRIORITY_WINDOW))))

// The number that take_interrupt() returns when no source is pending. Not 0,
// which is an IRQ. start.S tests its sign.
#define NO_INTERRUPT 0xffffffffu

// The highest level of EnableInt(), which is the priority of the source.
#define MAX_LEVEL TKM_BOARD_XH3IRQ_MAX_PRIORITY

// A TA_ASM handler returns through tk_ret_int() or TKMC_RET_INT_ASM, which are
// written for a PLIC.
#define HAS_ASM_HANDLERS 0

static BOOL is_intno(UINT intno) { return intno < CFN_MAX_INTNO; }

static void set_enabled(UINT irq, BOOL on) {
  if (on) {
    csr_set(CSR_MEIEA, BIT_OPERAND(irq));
  } else {
    csr_clear(CSR_MEIEA, BIT_OPERAND(irq));
  }
}

// The pending source of the highest priority. Reading it takes nothing from a
// device: the source stays pending until its cause is gone.
static UINT take_interrupt(void) {
  const UW next = csr_read(CSR_MEINEXT);
  // The bits below the top one are undefined when there is no source.
  return (next >> 31) != 0 ? NO_INTERRUPT : next >> 2;
}

static void enter_handler(tkmc_interrupt_context *ctx) {
  (void)ctx;
  csr_clear(CSR_MIE, MIE_MEIE);
}

// Undoes enter_handler(). The caller keeps mstatus.MIE off, so the next
// external interrupt waits for the end of the trap.
static void leave_interrupt(tkmc_interrupt_context *ctx) {
  if (ctx->handler != NULL) {
    tkmc_enable_external_interrupt();
  } else {
    // A source without a handler stays pending, and would trap again at once.
    set_enabled(ctx->intno, FALSE);
  }
}

// The caller keeps interrupts off: the priority is 0 between the two steps.
static void enable_at_level(UINT intno, INT level) {
  csr_clear(CSR_MEIPRA, PRIORITY_OPERAND(intno, 0xf));
  csr_set(CSR_MEIPRA, PRIORITY_OPERAND(intno, level));
  set_enabled(intno, TRUE);
}

// Puts back what a reset sets, for a kernel that is started again at _start.
static void init_controller(void) {
  for (UINT irq = 0; irq < TKM_BOARD_XH3IRQ_SOURCE_COUNT;
       irq += IRQS_PER_BIT_WINDOW) {
    csr_write(CSR_MEIEA, irq / IRQS_PER_BIT_WINDOW);
    csr_write(CSR_MEIFA, irq / IRQS_PER_BIT_WINDOW);
  }
  for (UINT irq = 0; irq < TKM_BOARD_XH3IRQ_SOURCE_COUNT;
       irq += IRQS_PER_PRIORITY_WINDOW) {
    csr_write(CSR_MEIPRA, irq / IRQS_PER_PRIORITY_WINDOW);
  }
  csr_write(CSR_MEICONTEXT, MEICONTEXT_AT_RESET);
}

BOOL CheckInt(UINT intno) {
  return is_intno(intno) &&
         (csr_read_window(CSR_MEIPA, intno / IRQS_PER_BIT_WINDOW) >>
              (16 + intno % IRQS_PER_BIT_WINDOW) &
          1) != 0;
}

// Takes back a request that software made (MEIFA). MEIPA cannot be written: the
// request of a device is a level, which only the device takes back.
void ClearInt(UINT intno) {
  if (is_intno(intno)) {
    csr_clear(CSR_MEIFA, BIT_OPERAND(intno));
  }
}

// Xh3irq has no EOI: a request ends when the device takes it back, or for one
// of MEIFA when take_interrupt() reads it.
void EndOfInt(UINT intno) { (void)intno; }

#endif /* UUID_01A2BAF3_C71B_7F81_9385_82CFF9D1C939 */
