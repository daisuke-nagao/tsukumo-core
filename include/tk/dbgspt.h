/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The debugger support (uT-Kernel/DS) calls. A debugger may call them from an
// interrupt handler or a task exception handler, with interrupts or dispatching
// disabled, and they do not enable either.
// See docs/kernel/behavior.md#debugger-support.

#ifndef UUID_01A28A39_5378_7699_B227_DFA415DBD680
#define UUID_01A28A39_5378_7699_B227_DFA415DBD680

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

extern ER td_get_reg(ID tskid, T_REGS *pk_regs, T_EIT *pk_eit,
                     T_CREGS *pk_cregs);
extern ER td_set_reg(ID tskid, CONST T_REGS *pk_regs, CONST T_EIT *pk_eit,
                     CONST T_CREGS *pk_cregs);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_5378_7699_B227_DFA415DBD680 */
