/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of intctl.c that is about Xh3irq, the interrupt controller of
// Hazard3 (section 3.8.6.1 of the RP2350 datasheet). intctl.c alone includes
// it, for the reason given in intctl_plic.h.
//
// MEICONTEXT holds the priority that the hart is at. The hart raises it at a
// trap and puts it back at the mret, but only for the innermost trap: a nested
// one clears MRETEIRQ and pushes the saved priorities out. The kernel therefore
// keeps the value of each trap and writes it back before the mret.

#ifndef UUID_01A2BAF3_C71B_7F81_9385_82CFF9D1C939
#define UUID_01A2BAF3_C71B_7F81_9385_82CFF9D1C939

#include "intctl.h"
#include <tk/tkernel.h>

_Static_assert(CFN_MAX_INTNO <= TKM_BOARD_XH3IRQ_SOURCE_COUNT,
               "CFN_MAX_INTNO must not exceed the IRQs of the board");

enum {
  CSR_MEIEA = 0xbe0,      // Enable, an array of a bit for each IRQ.
  CSR_MEIPA = 0xbe1,      // Pending, a read-only array of a bit for each IRQ.
  CSR_MEIFA = 0xbe2,      // Force, an array of a bit for each IRQ.
  CSR_MEIPRA = 0xbe3,     // Priority, an array of 4 bits for each IRQ.
  CSR_MEINEXT = 0xbe4,    // The IRQ to serve, shifted left by 2.
  CSR_MEICONTEXT = 0xbe5, // The priorities that the hart is at.
  MEICONTEXT_NOIRQ = 1 << 15,      // Set by a reset.
  MEICONTEXT_PREEMPT = 0x1f << 16, // The lowest priority that gets in.
  PREEMPT_SHIFT = 16,
  MEINEXT_UPDATE = 1,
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
// Reads the CSR and sets bits in the same instruction. An array CSR needs it
// for the number of the window, which sets no bit of the array: csrr reaches
// window 0 only.
#define csr_read_set(csr, bits)                                                \
  __extension__({                                                              \
    UW csr_value_;                                                             \
    asm volatile("csrrs %0, %1, %2"                                            \
                 : "=r"(csr_value_)                                            \
                 : "i"(csr), "r"((UW)(bits))                                   \
                 : "memory");                                                  \
    csr_value_;                                                                \
  })
#else
// The PC unit tests define these (test/host/fakes_xh3irq.c).
extern void csr_write(UINT csr, UW value);
extern void csr_set(UINT csr, UW bits);
extern void csr_clear(UINT csr, UW bits);
extern UW csr_read(UINT csr);
extern UW csr_read_set(UINT csr, UW bits);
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
//
// UPDATE goes with the read: a source of a higher priority can have come since
// the trap, and the priority of the hart must be that of the source that is
// served.
static UINT take_interrupt(tkmc_interrupt_context *ctx) {
  const UW before = csr_read(CSR_MEICONTEXT);
  const UW next = csr_read_set(CSR_MEINEXT, MEINEXT_UPDATE);
  // The bits below the top one are undefined when there is no source.
  if ((next >> 31) != 0) {
    csr_write(CSR_MEICONTEXT, before); // UPDATE has masked every source.
    return NO_INTERRUPT;
  }
  ctx->saved_threshold = (before & ~(UW)MEICONTEXT_PREEMPT) |
                         (csr_read(CSR_MEICONTEXT) & MEICONTEXT_PREEMPT);
  return next >> 2;
}

// The hart and take_interrupt() have set the priority already.
static void enter_handler(tkmc_interrupt_context *ctx) { (void)ctx; }

// Gives the mret of this trap the MEICONTEXT that the trap came with. The
// caller keeps mstatus.MIE off until then.
static void leave_interrupt(tkmc_interrupt_context *ctx) {
  if (ctx->handler == NULL) {
    // A source without a handler stays pending, and would trap again at once.
    set_enabled(ctx->intno, FALSE);
  }
  csr_write(CSR_MEICONTEXT, ctx->saved_threshold);
}

// The caller keeps interrupts off: the priority is 0 between the two steps.
static void enable_at_level(UINT intno, INT level) {
  csr_clear(CSR_MEIPRA, PRIORITY_OPERAND(intno, 0xf));
  csr_set(CSR_MEIPRA, PRIORITY_OPERAND(intno, level));
  set_enabled(intno, TRUE);
}

// Puts back what a reset sets, for a kernel that is started again at _start.
// PREEMPT is 1 and not the 0 of a reset, so that it is INTLEVEL_EI. It lets the
// same sources in, because EnableInt() gives none the priority 0.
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
  csr_write(CSR_MEICONTEXT, MEICONTEXT_NOIRQ | INTLEVEL_EI << PREEMPT_SHIFT);
}

BOOL CheckInt(UINT intno) {
  return is_intno(intno) &&
         (csr_read_set(CSR_MEIPA, intno / IRQS_PER_BIT_WINDOW) >>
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

_Static_assert(INTLEVEL_EI == 1 &&
                   INTLEVEL_DI == TKM_BOARD_XH3IRQ_MAX_PRIORITY + 1,
               "the mask levels are the priorities plus the level above them "
               "that lets none through");

// The level that the innermost handler was entered with, or INTLEVEL_EI in a
// task. A handler cannot go below it: Xh3irq has no claim, so the source of the
// handler still asks for an interrupt and would run the handler inside itself.
static UW level_floor_of_active_handler(void) {
  for (const tkmc_interrupt_context *ctx = tkmc_active_interrupt_context;
       ctx != NULL; ctx = ctx->previous) {
    if (ctx->handler != NULL) {
      return (ctx->saved_threshold & MEICONTEXT_PREEMPT) >> PREEMPT_SHIFT;
    }
  }
  return INTLEVEL_EI;
}

// PREEMPT is the lowest priority that gets in, which is what the level means. A
// level outside INTLEVEL_EI to INTLEVEL_DI is cut to the nearest one.
//
// Interrupts stay off from the read of MEICONTEXT until the write has arrived.
// A trap between the two would lose its change of the register. One that is
// taken with PREEMPT at INTLEVEL_DI would not come back to it: the hart saves
// only 4 bits of PREEMPT, and 16 becomes 0.
void SetCtrlIntLevel(INT level) {
  if (level < INTLEVEL_EI) {
    level = INTLEVEL_EI;
  } else if (level > INTLEVEL_DI) {
    level = INTLEVEL_DI;
  }
  UINT intsts;
  DI(intsts);
  const UW floor = level_floor_of_active_handler();
  const UW preempt = (UW)level < floor ? floor : (UW)level;
  csr_write(CSR_MEICONTEXT,
            (csr_read(CSR_MEICONTEXT) & ~(UW)MEICONTEXT_PREEMPT) |
                preempt << PREEMPT_SHIFT);
  (void)csr_read(CSR_MEICONTEXT);
  EI(intsts);
}

INT GetCtrlIntLevel(void) {
  return (INT)((csr_read(CSR_MEICONTEXT) & MEICONTEXT_PREEMPT) >>
               PREEMPT_SHIFT);
}

#endif /* UUID_01A2BAF3_C71B_7F81_9385_82CFF9D1C939 */
