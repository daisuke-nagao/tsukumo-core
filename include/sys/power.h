/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_4B4D_72F9_A355_F7E8B63414BA
#define UUID_01A28A39_4B4D_72F9_A355_F7E8B63414BA

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The power-saving functions of the specification. The kernel calls them with
// interrupts disabled, and they must not enable interrupts. The kernel defines
// both as weak functions that wait for an interrupt with the wfi instruction,
// so a board that has a real low-power or suspend mode defines its own.
//
// low_pow() is called by the idle task, in place of the dispatcher, when no
// other task is ready. off_pow() is called by tk_set_pow(TPW_DOSUSPEND). A
// program does not call either.
//
// low_pow() runs on the stack of the idle task, 512 bytes on RV32 and 1024 on
// RV64. off_pow() waits for an interrupt that is enabled in mie, a pending
// dispatch request included. With the weak default and no such source enabled,
// tk_set_pow(TPW_DOSUSPEND) does not return. A board's definition has to be in
// an object file that is linked directly, or in a library linked with
// --whole-archive: the weak definitions are in the kernel library, and the
// linker does not take a member of a later library to replace a weak definition
// it already has.
extern void low_pow(void);
extern void off_pow(void);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_4B4D_72F9_A355_F7E8B63414BA */
