/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2BB27_1537_7150_BF2F_BB2794FE04C6
#define UUID_01A2BB27_1537_7150_BF2F_BB2794FE04C6

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The state of Xh3irq, the interrupt controller of Hazard3, written from
// section 3.8.6.1 of the RP2350 datasheet. The PC unit tests use it through
// test/host/fakes_xh3irq.c and the suite xh3irq on QEMU through
// test/pico2w-kernel/xh3irq_qemu.c. The CSR numbers and the layout of the array
// CSRs are written out here and not taken from the kernel, so that a wrong one
// in the kernel fails the tests.
//
// The hart is left out: it raises the priority in MEICONTEXT when it takes an
// interrupt and lowers it at mret, and the model does neither.

enum {
  XH3IRQ_MEIEA = 0xbe0,
  XH3IRQ_MEIPA = 0xbe1,
  XH3IRQ_MEIFA = 0xbe2,
  XH3IRQ_MEIPRA = 0xbe3,
  XH3IRQ_MEINEXT = 0xbe4,
  XH3IRQ_MEICONTEXT = 0xbe5,
};
enum { XH3IRQ_COUNT = 52 };

typedef struct {
  BOOL line[XH3IRQ_COUNT]; // The requests of the devices.
  BOOL forced[XH3IRQ_COUNT];
  BOOL enabled[XH3IRQ_COUNT];
  UINT priority[XH3IRQ_COUNT];
  UW context;
} xh3irq_model;
extern xh3irq_model xh3irq;

typedef enum { CSR_WRITE, CSR_SET, CSR_CLEAR } csr_op_t;

/// Whether an enabled source asks for the interrupt of the hart.
extern BOOL xh3irq_raises(void);

/// Carries out a CSR instruction and stores the value read in *old. FALSE, with
/// nothing done, for a CSR that is not one of the above and for a write to
/// MEINEXT, which the kernel only reads. MEIPA takes the number of a window,
/// and the other bits written to it do nothing.
extern BOOL xh3irq_access(UINT csr, csr_op_t op, UW operand, UW *old);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2BB27_1537_7150_BF2F_BB2794FE04C6 */
