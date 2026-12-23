/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An application for a board without a PLIC. It links with what such a board
// supports: tasks, the timer, and td_hok_int(), which TK_SUPPORT_DBGSPT
// promises on every board. The service profile must say that the interrupt
// controller calls are missing.
//
// Where the board is QEMU virt without its PLIC the application also runs. It
// fails unless a task of a higher priority runs at once and its sleep times
// out while usermain() goes on, and td_hok_int() refuses with E_NOSPT.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "finish.h"
#include "putstring.h"

_Static_assert(TK_SUPPORT_INTCTRL == FALSE,
               "the board has no interrupt controller to manage");
_Static_assert(TK_HAS_ENAINTLEVEL == FALSE,
               "the board has no EnableInt() to give a level to");
_Static_assert(TK_SUPPORT_CTRLINTLEVEL == FALSE,
               "the board has no interrupt controller mask level");
_Static_assert(TK_SUPPORT_DBGSPT == TRUE,
               "the debugger support does not depend on the board");
#if defined(INTLEVEL_EI) || defined(INTLEVEL_DI)
#error "the mask levels are defined without an interrupt controller"
#endif

enum { SLEEPER_STACK_WORDS = 256, SLEEP_MS = 200 };

// The initial task has priority 1, so it goes to a lower one to be outranked.
enum { SLEEPER_PRIORITY = 2, MAIN_PRIORITY = 3 };

static UINT g_sleeper_stack[SLEEPER_STACK_WORDS] __attribute__((aligned(16)));
static volatile BOOL g_sleeper_started;
static volatile BOOL g_sleep_ended;
static volatile ER g_sleep_result = E_SYS;

static void sleeper(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  g_sleeper_started = TRUE;
  g_sleep_result = tk_slp_tsk(SLEEP_MS);
  g_sleep_ended = TRUE;
  tk_ext_tsk();
}

static void require(BOOL condition, const char *what) {
  if (!condition) {
    test_fail(":FAIL:", what);
  }
}

void usermain(INT stacd) {
  (void)stacd;
  TD_HINT hooks = {.enter = NULL, .leave = NULL};
  require(td_hok_int(&hooks) == E_NOSPT, "td_hok_int() sets a hook");
  require(td_hok_int(NULL) == E_NOSPT, "td_hok_int() clears a hook");

  require(tk_chg_pri(TSK_SELF, MAIN_PRIORITY) == E_OK, "tk_chg_pri() failed");
  T_CTSK packet = {.exinf = NULL,
                   .tskatr = TA_HLNG | TA_RNG0 | TA_USERBUF,
                   .task = (FP)sleeper,
                   .itskpri = SLEEPER_PRIORITY,
                   .stksz = sizeof(g_sleeper_stack),
                   .bufptr = g_sleeper_stack};
  const ID id = tk_cre_tsk(&packet);
  require(id > 0 && tk_sta_tsk(id, 0) == E_OK, "the task does not start");
  require(g_sleeper_started && !g_sleep_ended,
          "the software interrupt did not switch to the task and back");
  while (!g_sleep_ended) {
  }
  require(g_sleep_result == E_TMOUT, "the sleep did not time out");

  putstring("NO PLIC APP OK\n");
  test_exit(0);
}
