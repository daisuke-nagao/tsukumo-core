/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The operating system types of lwIP, on the kernel. A semaphore, a mutex and a
// thread are kernel IDs, a mailbox is a ring buffer (sys_arch.c). The types do
// not include a header of the kernel, so that lwIP does not see its names.

#ifndef UUID_01A2728D_DBD1_7C03_B399_D5155C935C62
#define UUID_01A2728D_DBD1_7C03_B399_D5155C935C62

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// id is the ID of the kernel's semaphore, or 0 for none.
typedef struct {
  int id;
} sys_sem_t;

// id is the ID of the kernel's mutex, or 0 for none.
typedef struct {
  int id;
} sys_mutex_t;

struct sys_mbox;
typedef struct sys_mbox *sys_mbox_t;

typedef int sys_thread_t;

// The state of the interrupt enable bit before sys_arch_protect().
typedef unsigned int sys_prot_t;

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2728D_DBD1_7C03_B399_D5155C935C62 */
