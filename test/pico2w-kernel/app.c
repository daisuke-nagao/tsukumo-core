/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An application for a board without a PLIC. It links with what every board
// supports: tasks, the timer, and td_hok_int(), which TK_SUPPORT_DBGSPT
// promises. test/public_declarations checks what the service profile says about
// the interrupt controller calls.
//
// Where the board is QEMU virt without its PLIC, and so without an interrupt
// controller, the application also runs. It fails unless the startup code turns
// the external interrupt off, a task of a higher priority runs at once and its
// sleep times out while usermain() goes on, and td_hok_int() refuses with
// E_NOSPT.

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "finish.h"
#include "putstring.h"

_Static_assert(TK_SUPPORT_DBGSPT == TRUE,
               "the debugger support does not depend on the board");

enum { SLEEPER_STACK_WORDS = 256, SLEEP_MS = 200 };

// The initial task has priority 1, so it goes to a lower one to be outranked.
enum { SLEEPER_PRIORITY = 2, MAIN_PRIORITY = 3 };

// The external interrupt enable bit of mie.
static const UW MIE_MEIE = 1u << 11;

// In .data, because the startup code clears .bss only.
static __attribute__((section(".data"))) BOOL g_booted_before = FALSE;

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

static BOOL external_interrupt_enabled(void) {
  UW mie;
  __asm__ volatile("csrr %0, mie" : "=r"(mie));
  return (mie & MIE_MEIE) != 0;
}

// QEMU resets mie to 0, so the first boot cannot tell whether the startup code
// clears MEIE. The second one starts with MEIE set, as firmware may leave it.
static __attribute__((__noreturn__)) void boot_again_with_meie_set(void) {
  __asm__ volatile("csrci mstatus, 8\n"
                   "csrs mie, %0\n"
                   "tail _start" ::"r"(MIE_MEIE)
                   : "memory");
  __builtin_unreachable();
}

void usermain(INT stacd) {
  (void)stacd;
  require(!external_interrupt_enabled(), "MEIE is set after the startup");
  if (!g_booted_before) {
    g_booted_before = TRUE;
    boot_again_with_meie_set();
  }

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
  require(!external_interrupt_enabled(), "MEIE is set after the task switches");

  putstring("NO PLIC APP OK\n");
  test_exit(0);
}
