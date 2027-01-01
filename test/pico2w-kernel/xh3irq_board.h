/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2BB27_153C_7993_850A_74C737BFE416
#define UUID_01A2BB27_153C_7993_850A_74C737BFE416

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// What the suites xh3irq and xh3irq-depth need from the machine they run on:
// xh3irq_rp2350.c has it for the Raspberry Pi Pico 2 W and xh3irq_qemu.c for
// QEMU virt. The alarm is the device of IRQ 0. Its request stays up until the
// cause is cleared.

/// Makes the console, mtime and the alarm ready. Called once, before the test
/// runner starts.
extern void xh3irq_board_init(void);

/// A clock that counts at the rate of mtime and wraps after 2^32 counts.
extern UW alarm_time(void);

/// Sets the alarm and returns the time it is due, in counts of alarm_time().
extern UW set_alarm(UW delay_us);

/// Takes back an alarm that is not due yet.
extern void stop_alarm(void);

/// Clears the cause of the request. The request is down when this returns.
extern void clear_alarm(void);

extern BOOL alarm_is_pending(void);

#ifdef XH3IRQ_ON_QEMU
/// Raises the external interrupt of the hart while no source asks for it, until
/// the kernel has read MEINEXT.
extern void raise_without_a_source(void);

/// How often a read of MEINEXT found no source.
extern UINT reads_without_a_source(void);
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2BB27_153C_7993_850A_74C737BFE416 */
