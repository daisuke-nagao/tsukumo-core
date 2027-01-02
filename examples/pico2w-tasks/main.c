/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Two tasks that show on the serial line whether the kernel runs on the board:
// the tick, the switch to a task whose sleep has timed out, and the switch back
// to the task that it interrupted.
//
//   The report task has the higher priority. It sleeps, checks each wake, and
//   prints one line a second. It is the only task that prints. It also repeats
//   what was typed since the last line.
//   The work task never waits. It counts up, so the count shows that it goes on
//   after each interrupt.

#include <tk/tkernel.h>

#include "board.h"
#include "panic.h"
#include "pl011.h"

// The initial task has priority 1. usermain() starts both tasks before either
// runs.
enum { REPORT_PRIORITY = 2, WORK_PRIORITY = 3 };

enum {
  STACK_BYTES = 2048,
  TICK_MS = 10,
  SLEEP_MS = 40,
  // The kernel adds one tick to a sleep, and the task goes back to sleep in the
  // tick that woke it: a line takes less than a tick to send.
  PERIOD_MS = SLEEP_MS + TICK_MS,
  WAKES_PER_LINE = 1000 / PERIOD_MS,
};

static UINT s_report_stack[STACK_BYTES / sizeof(UINT)]
    __attribute__((aligned(16)));
static UINT s_work_stack[STACK_BYTES / sizeof(UINT)]
    __attribute__((aligned(16)));

static volatile UW s_flash_data __attribute__((section(".data.flash_check"))) =
    0x12345678u;
static volatile UW s_flash_sdata[2]
    __attribute__((section(".sdata.flash_check"))) = {0x2468ace0u, 0x13579bdfu};

static volatile UW s_work;

// The descriptor of the serial port, or 0 while the text has to go out without
// the driver: before the open, and in the report of a fatal error.
static ID s_serial;

static UW check_flash_data(void) {
  const BOOL initialized = s_flash_data == 0x12345678u &&
                           s_flash_sdata[0] == 0x2468ace0u &&
                           s_flash_sdata[1] == 0x13579bdfu;
  s_flash_data = 0;
  s_flash_sdata[0] = 0;
  s_flash_sdata[1] = 0;
  const BOOL writable =
      s_flash_data == 0 && s_flash_sdata[0] == 0 && s_flash_sdata[1] == 0;
  return initialized && writable ? 0 : 1;
}

static void put_bytes(CONST char *bytes, SZ size) {
  if (s_serial > 0) {
    SZ sent;
    tk_swri_dev(s_serial, 0, bytes, size, &sent);
    return;
  }
  for (SZ i = 0; i < size; i++) {
    board_putc(bytes[i]);
  }
}

static void put_text(CONST char *text) {
  SZ size = 0;
  while (text[size] != '\0') {
    size++;
  }
  put_bytes(text, size);
}

static void put_decimal(CONST char *label, UW value) {
  char digits[10];
  UINT first = sizeof digits;
  put_text(label);
  do {
    digits[--first] = (char)('0' + value % 10);
    value /= 10;
  } while (value != 0);
  put_bytes(&digits[first], (SZ)(sizeof digits - first));
}

static void put_hex(CONST char *label, UW value) {
  put_text(label);
  put_text("0x");
  for (INT shift = 28; shift >= 0; shift -= 4) {
    put_bytes(&"0123456789abcdef"[(value >> shift) & 0xf], 1);
  }
}

// Repeats the bytes that have arrived. Does not wait for more.
static void put_typed(void) {
  char typed[32];
  SZ size = 0;
  tk_srea_dev(s_serial, 0, typed, 0, &size);
  if (size == 0) {
    return;
  }
  if (size > (SZ)sizeof typed) {
    size = sizeof typed;
  }
  tk_srea_dev(s_serial, 0, typed, size, &size);
  put_text("rx=");
  put_bytes(typed, size);
  put_text("\r\n");
}

static __attribute__((__noreturn__)) void stop(void) {
  put_text("\r\n");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

static void work_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    s_work++;
  }
}

static void report_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  UW wakes = 0;
  UW bad = check_flash_data();
  UW work = 0;
  UW reported_work = 0;
  SYSTIM now;
  const ER error = ser_register(&pl011);
  if (error != E_OK) {
    put_hex("serial port not registered error=", (UW)error);
    stop();
  }
  s_serial = tk_opn_dev(SER_DEVICE_NAME, TD_UPDATE);
  if (s_serial < 0) {
    put_hex("serial port not opened error=", (UW)s_serial);
    stop();
  }

  // The first wake is measured from here.
  tk_get_otm(&now);
  UW wake_ms = now.lo;

  put_text("tsukumo pico2w tasks\r\n");
  for (UW seq = 1;; seq++) {
    for (UINT i = 0; i < WAKES_PER_LINE; i++) {
      // tk_dly_tsk() would hide a call that goes on before the task switch: it
      // returns E_OK for a delay that ended and for one that has not begun.
      const ER result = tk_slp_tsk(SLEEP_MS);
      tk_get_otm(&now);
      const UW work_now = s_work;
      const BOOL late_or_early = now.lo - wake_ms != PERIOD_MS;
      if (result != E_TMOUT || late_or_early || work_now == work) {
        bad++;
      }
      wakes++;
      wake_ms = now.lo;
      work = work_now;
    }
    put_decimal("task=hi seq=", seq);
    put_decimal(" t=", wake_ms);
    put_decimal(" wakes=", wakes);
    put_decimal(" work=+", work - reported_work);
    put_decimal(" bad=", bad);
    put_text("\r\n");
    put_typed();
    reported_work = work;
  }
}

// The reports of a fatal error. The kernel calls them with interrupts off,
// before usermain() as well, so each sets up the board by itself. They start a
// new line, because the error can come in the middle of one.

static void start_report(void) {
  s_serial = 0;
  board_init();
}

__attribute__((__noreturn__)) void tkmc_panic(UW mcause, UW mepc, UW mtval) {
  start_report();
  put_hex("\r\ntrap mcause=", mcause);
  put_hex(" mepc=", mepc);
  put_hex(" mtval=", mtval);
  stop();
}

__attribute__((__noreturn__)) void tkmc_startup_panic(tkmc_startup_stage stage,
                                                      ER error) {
  start_report();
  put_decimal("\r\nstartup failed stage=", (UW)stage);
  put_hex(" error=", (UW)error);
  stop();
}

__attribute__((__noreturn__)) void tkmc_context_panic(tkmc_context_api api) {
  start_report();
  put_decimal("\r\ncall from an invalid context api=", (UW)api);
  stop();
}

static void start_task(FP task, PRI priority, void *stack) {
  T_CTSK packet = {.exinf = NULL,
                   .tskatr = TA_HLNG | TA_RNG0 | TA_USERBUF,
                   .task = task,
                   .itskpri = priority,
                   .stksz = STACK_BYTES,
                   .bufptr = stack};
  const ID id = tk_cre_tsk(&packet);
  const ER error = id > 0 ? tk_sta_tsk(id, 0) : id;
  if (error != E_OK) {
    put_hex("task not started error=", (UW)error);
    stop();
  }
}

void usermain(INT stacd) {
  (void)stacd;
  board_init();
  start_task((FP)report_task, REPORT_PRIORITY, s_report_stack);
  start_task((FP)work_task, WORK_PRIORITY, s_work_stack);
}
