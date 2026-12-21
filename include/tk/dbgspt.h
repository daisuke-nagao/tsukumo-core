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

// Lists the IDs of the objects that exist, in ascending order, in list[0] to
// list[nent - 1]. The result is the number of objects that exist: when it is
// more than nent, the list is incomplete. A NULL list is E_PAR unless nent is 0
// or less.
extern INT td_lst_tsk(ID list[], INT nent);
extern INT td_lst_sem(ID list[], INT nent);
extern INT td_lst_flg(ID list[], INT nent);
extern INT td_lst_mbx(ID list[], INT nent);
extern INT td_lst_mtx(ID list[], INT nent);
extern INT td_lst_mbf(ID list[], INT nent);
extern INT td_lst_mpf(ID list[], INT nent);
extern INT td_lst_mpl(ID list[], INT nent);
extern INT td_lst_cyc(ID list[], INT nent);
extern INT td_lst_alm(ID list[], INT nent);
extern INT td_lst_ssy(ID list[], INT nent);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_5378_7699_B227_DFA415DBD680 */
