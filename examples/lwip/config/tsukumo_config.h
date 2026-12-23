/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The limits of the kernel for the lwIP example, where they differ from the
// defaults of include/sys/config.h. Every mailbox of lwIP is a ring buffer with
// two semaphores (sys_arch.c), and each socket has mailboxes of its own.

#ifndef UUID_01A2728D_DBC4_7200_B68F_603A8FB603A1
#define UUID_01A2728D_DBC4_7200_B68F_603A8FB603A1

#define CFN_MAX_TSKID 8
#define CFN_MAX_SEMID 64

#endif /* UUID_01A2728D_DBC4_7200_B68F_603A8FB603A1 */
