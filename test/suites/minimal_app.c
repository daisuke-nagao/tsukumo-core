/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An application that uses task APIs only: usermain() creates one task and
// starts it, and the task prints "MINIMAL APP OK". It has no test runner, which
// calls tk_cre_mbx() and would link the mailbox module into every suite.
//
// The suite shows that such an application boots and runs. That the kernel
// modules it does not use (event flags, mailboxes, semaphores, message buffers,
// mutexes, cyclic handlers) are not linked into its ELF is checked by the
// ctests minimal-app-symbols and minimal-app-symbols-control*, which read the
// symbol table of this ELF.

#include <tk/tkernel.h>

#include "finish.h"
#include "putstring.h"

enum { APP_TASK_PRIORITY = 2, APP_TASK_STACK_WORDS = 256 };

// 16 bytes, the alignment the kernel gives its own task stacks.
static UINT g_app_stack[APP_TASK_STACK_WORDS] __attribute__((aligned(16)));

static void app_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  putstring("MINIMAL APP OK\n");
  test_exit(0);
}

// The first task of the system. It runs on a small stack, so the work is done
// in a task of its own.
void usermain(int a0) {
  (void)a0;

  T_CTSK pk_ctsk = {
      .exinf = NULL,
      .tskatr = TA_USERBUF,
      .task = (FP)app_task,
      .itskpri = APP_TASK_PRIORITY,
      .stksz = sizeof(g_app_stack),
      .bufptr = g_app_stack,
  };
  ID tskid = tk_cre_tsk(&pk_ctsk);
  if (tskid <= 0) {
    test_fail(":FAIL:", "tk_cre_tsk failed");
  }
  if (tk_sta_tsk(tskid, 0) != E_OK) {
    test_fail(":FAIL:", "tk_sta_tsk failed");
  }
}
