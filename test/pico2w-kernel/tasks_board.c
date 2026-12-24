/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The board functions of examples/pico2w-tasks for QEMU virt, so that its tasks
// and its log can be tested without the RP2350. The run ends with status 0
// after the last line that the test reads.
//
// With TASKS_BOARD_DISTURBS the functions disturb the program at the end of its
// lines, and each time the log has to show it. Each of the first four breaks
// one check of the program and no other: the first wake comes late, a later
// wake comes late, a sleep returns E_OK though its wake is on time, and the low
// priority task stops. The last is an illegal instruction.

#include <tk/tkernel.h>

#include "board.h"
#include "putstring.h"

#ifdef TASKS_BOARD_DISTURBS
enum { LINES = 7 }; // Banner, four lines, the rest of the line, the trap.
#else
enum { LINES = 4 }; // Banner and three lines.
#endif

// The sleep of the high priority task, shorter than that, and longer than its
// period.
enum { SLEEP_MS = 40, EARLY_MS = 20, LATE_MS = 60 };

static BOOL s_ready;

void board_init(void) { s_ready = TRUE; }

#ifdef TASKS_BOARD_DISTURBS
static void wake_report_task(void *exinf) { tk_wup_tsk((ID)exinf); }

static void disturb(UINT line) {
  if (line == 1 || line == 2) {
    SYSTIM start;
    SYSTIM now;
    tk_get_otm(&start);
    do {
      tk_get_otm(&now);
    } while (now.lo - start.lo < LATE_MS);
  } else if (line == 3) {
    // This delay takes the place of the next sleep. The wakeup that comes
    // during it is queued, so that the sleep returns E_OK at once.
    T_CALM packet = {.exinf = (void *)tk_get_tid(),
                     .almatr = TA_HLNG,
                     .almhdr = (FP)wake_report_task};
    tk_sta_alm(tk_cre_alm(&packet), EARLY_MS);
    tk_dly_tsk(SLEEP_MS);
  } else if (line == 4) {
    // The program creates the low priority task right after this one.
    tk_sus_tsk(tk_get_tid() + 1);
  } else if (line == 5) {
    // The report has to set up the UART again by itself.
    s_ready = FALSE;
    __asm__ volatile(".4byte 0");
  }
}
#endif

void board_putc(char c) {
  static UINT lines;
  if (!s_ready) {
    return;
  }
  tkmc_putchar(c);
  if (c != '\n') {
    return;
  }
  lines++;
  if (lines == LINES) {
    test_exit(0);
  }
#ifdef TASKS_BOARD_DISTURBS
  disturb(lines);
#endif
}
