/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An application that uses task APIs only: usermain() creates one task and
// starts it, and the task prints "MINIMAL APP OK". It has no test runner, which
// calls tk_cre_mbx() and would link the mailbox module into every suite.
//
// The suite shows that such an application boots and runs, and that the machine
// does not accept external interrupts: the interrupt management module is not
// linked, so nothing could handle one. That the kernel modules it does not use
// (event flags, mailboxes, semaphores, message buffers, mutexes, fixed-size and
// variable-size memory pools, cyclic handlers, alarm handlers, interrupt
// management) are not linked into its ELF is checked by the ctests
// minimal-app-symbols and minimal-app-symbols-control*, which read the symbol
// table of this ELF.

#include <tk/tkernel.h>

#include "finish.h"
#include "putstring.h"

enum {
  APP_TASK_PRIORITY = 2,
  // 1024 bytes on RV32 and 2048 on RV64, where a register takes twice the room.
  APP_TASK_STACK_WORDS = 256 * (sizeof(tkm_ureg) / sizeof(UINT)),
  // The enable bits of mie: machine software, timer and external interrupts.
  MIE_MSIE = 1 << 3,
  MIE_MTIE = 1 << 7,
  MIE_MEIE = 1 << 11,
};

// 16 bytes, the alignment the kernel gives its own task stacks.
static UINT g_app_stack[APP_TASK_STACK_WORDS] __attribute__((aligned(16)));

static void app_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  UINT mie;
  __asm__ volatile("csrr %0, mie" : "=r"(mie));
  if ((mie & (MIE_MSIE | MIE_MTIE)) != (MIE_MSIE | MIE_MTIE)) {
    test_fail(":FAIL:", "the software and timer interrupts are not enabled");
  }
  if ((mie & MIE_MEIE) != 0) {
    test_fail(":FAIL:", "external interrupts are enabled without a handler");
  }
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
