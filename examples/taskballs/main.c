/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// TASKBALLS on the kernel: every ball is a task with its own priority and
// period, so the picture shows what the scheduler does. A hog task of middle
// priority, switched with the H key, starves the balls below it.
//
//   UART interrupt --tk_wup_tsk--> key task --event flag--> hog task
//   The ball, fade and stats tasks draw and print; a semaphore is the lock of
//   the serial console.

#include <sys/ioport.h>
#include <tk/tkernel.h>

#include "ball.h"
#include "draw.h"
#include "ramfb.h"

// QEMU virt machine.
enum {
  UART_BASE = 0x10000000, // 16550: RBR at +0, IER at +1, LSR at +5.
  UART_IER = UART_BASE + 1,
  UART_LSR = UART_BASE + 5,
  UART_IRQ = 10,               // PLIC source of the UART.
  CLINT_MTIME_LO = 0x0200BFF8, // Counts at 10 MHz.
  MTIME_PER_MS = 10000,
  FINISHER = 0x100000, // Writing 0x5555 makes QEMU exit with status 0.
  FINISHER_PASS = 0x5555
};

enum {
  SCREEN_W = 640,
  SCREEN_H = 480,
  BALLS = 6,
  RADIUS = 12,
  STACK_BYTES = 1024,
  KEY_SLOTS = 16, // Bytes in flight between the handler and the key task.
  PRI_KEY = 1,
  PRI_STATS = 3,
  PRI_HOG = 6,
  PRI_FADE = 14,
  FADE_MS = 90,   // tk_dly_tsk(90) is 100 ms.
  STATS_MS = 990, // tk_dly_tsk(990) is 1 s.
  // Each ball below the hog runs about once per hog sleep, so a short cycle
  // would leave the slow balls almost unaffected: the cycle is long.
  HOG_BUSY_MS = 160,
  HOG_SLEEP_MS = 30, // tk_dly_tsk(30) is 40 ms: busy 160 ms of every 200.
  HOG_BIT = 1
};

// The balls move the same distance per millisecond but are updated at
// different rates. Balls 1 to 3 are above the hog in priority, 4 to 6 below.
// tk_dly_tsk(ms) waits ceil(ms / 10) + 1 ticks of 10 ms.
typedef struct {
  const char *name;
  UW color;
  PRI pri;
  RELTIM dly;
  UINT period_ms; // What dly really waits.
  INT vx, vy;
  INT x, y;
} BallSpec;

static const BallSpec s_spec[BALLS] = {
    {"red", 0xFF4040, 2, 10, 20, 3, 2, 100, 100},
    {"orange", 0xFFA030, 4, 30, 40, 6, 4, 300, 140},
    {"yellow", 0xFFE040, 5, 70, 80, 12, 8, 500, 180},
    {"green", 0x40FF60, 7, 10, 20, -2, 3, 140, 300},
    {"cyan", 0x40C0FF, 9, 30, 40, -4, 6, 340, 340},
    {"violet", 0xC060FF, 11, 70, 80, -8, 12, 540, 380},
};

static UW s_fb[SCREEN_W * SCREEN_H]
    __attribute__((section(".framebuffer"), aligned(4096)));

static ID s_console; // Semaphore, count 1: the lock of the serial console.
static ID s_flag;
static ID s_key_task;

static volatile UW s_moves[BALLS]; // Each written by its ball task only.
static volatile UINT s_hog;        // 0 or 1, written by the key task only.

static void put_char(char c) { out_w(UART_BASE, (UW)c); }

static void put_str(const char *s) {
  while (*s != '\0') {
    put_char(*s++);
  }
}

static void put_uint(UW v) {
  char digits[10];
  int n = 0;
  do {
    digits[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v != 0);
  while (n > 0) {
    put_char(digits[--n]);
  }
}

static void lock_console(void) { tk_wai_sem(s_console, 1, TMO_FEVR); }
static void unlock_console(void) { tk_sig_sem(s_console, 1); }

// A failed setup call leaves nothing to run: say so and stop.
static void fail(const char *what) {
  put_str("taskballs: ");
  put_str(what);
  put_str(" failed\r\n");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

// The keys typed, from the interrupt handler to the key task. The handler
// writes head and the task writes tail, each only its own, so no lock is
// needed. A full ring drops the byte. The bytes are volatile too, so that the
// task cannot read one before it has seen head move past it.
static volatile UB s_ring[KEY_SLOTS];
static volatile UINT s_head;
static volatile UINT s_tail;

// UART receive interrupt. tk_def_int() installs it and the kernel completes the
// PLIC source, but the handler must empty the receiver itself or the interrupt
// stays asserted. tk_wup_tsk() is one of the calls allowed in a handler. It
// returns E_QOVR when wake-ups pile up, which is fine: the task drains the
// ring.
static void uart_handler(UINT intno) {
  (void)intno;
  while (in_b(UART_LSR) & 1u) {
    UB byte = in_b(UART_BASE);
    UINT next = (s_head + 1) % KEY_SLOTS;
    if (next != s_tail) {
      s_ring[s_head] = byte;
      s_head = next;
    }
  }
  tk_wup_tsk(s_key_task);
}

// Ends the program. The console lock is kept on purpose, so that nothing
// prints after BYE.
static void quit(void) {
  lock_console();
  put_str("BYE\r\n");
  out_w(FINISHER, FINISHER_PASS);
  for (;;) {
    __asm__ volatile("wfi");
  }
}

// Key task: sleeps until the handler wakes it, then takes every byte typed.
// H switches the hog, Q ends the program. It has the highest priority so that a
// key is never held up by the rest.
static void key_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    tk_slp_tsk(TMO_FEVR);
    while (s_tail != s_head) {
      UB key = s_ring[s_tail];
      s_tail = (s_tail + 1) % KEY_SLOTS;
      if (key == 'h' || key == 'H') {
        s_hog ^= 1;
        if (s_hog) {
          tk_set_flg(s_flag, HOG_BIT);
        } else {
          tk_clr_flg(s_flag, ~(UINT)HOG_BIT);
        }
        lock_console();
        put_str(s_hog ? "HOG ON\r\n" : "HOG OFF\r\n");
        unlock_console();
      } else if (key == 'q' || key == 'Q') {
        quit();
      }
    }
  }
}

// Ball task: one entry for all six, told its ball by stacd (1 to 6).
static void ball_task(INT stacd, void *exinf) {
  (void)exinf;
  UINT i = (UINT)stacd - 1;
  const BallSpec *s = &s_spec[i];
  Ball ball = {.x = s->x, .y = s->y, .vx = s->vx, .vy = s->vy, .r = RADIUS};
  for (;;) {
    ball_step(&ball, SCREEN_W, SCREEN_H);
    draw_disc(s_fb, SCREEN_W, SCREEN_H, ball.x, ball.y, RADIUS, s->color);
    s_moves[i]++;
    tk_dly_tsk(s->dly);
  }
}

// Fade task: the lowest priority, so that it dims the screen only when nothing
// else has work. Every ball leaves a trail that fades out.
static void fade_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    draw_dim(s_fb, SCREEN_W * SCREEN_H);
    tk_dly_tsk(FADE_MS);
  }
}

// Hog task: waits for the HOG bit and, while it stays set, burns the CPU for
// 160 ms out of every 200. tk_wai_flg() has no TWF_CLR or TWF_BITCLR, so the
// bit stays and the flag works as a switch. Subtracting mtime is correct across
// the wrap of the counter.
static void hog_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    UINT bits;
    tk_wai_flg(s_flag, HOG_BIT, TWF_ORW, &bits, TMO_FEVR);
    UW start = in_w(CLINT_MTIME_LO);
    while (in_w(CLINT_MTIME_LO) - start < HOG_BUSY_MS * MTIME_PER_MS) {
    }
    tk_dly_tsk(HOG_SLEEP_MS);
  }
}

// Stats task: once a second prints how many times each ball moved.
static void stats_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  UW prev[BALLS] = {0};
  for (;;) {
    tk_dly_tsk(STATS_MS);
    UW now[BALLS];
    for (UINT i = 0; i < BALLS; i++) {
      now[i] = s_moves[i];
    }
    lock_console();
    put_str("RATE");
    for (UINT i = 0; i < BALLS; i++) {
      put_char(' ');
      put_uint(now[i] - prev[i]);
      prev[i] = now[i];
    }
    put_str(" HOG ");
    put_char(s_hog ? '1' : '0');
    put_str("\r\n");
    unlock_console();
  }
}

static UW s_stack[BALLS + 4][STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));
static UINT s_stacks_used;

static ID start_task(FP entry, PRI pri, INT stacd) {
  ID id = tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF,
                               .task = entry,
                               .itskpri = pri,
                               .stksz = STACK_BYTES,
                               .bufptr = s_stack[s_stacks_used++]});
  if (id < 0 || tk_sta_tsk(id, stacd) != E_OK) {
    fail("task");
  }
  return id;
}

// Runs in the 512-byte initial task: set up and return, the tasks do the work.
void usermain(int a0) {
  (void)a0;

  for (UINT i = 0; i < SCREEN_W * SCREEN_H; i++) {
    s_fb[i] = 0;
  }
  ER er = ramfb_setup(s_fb, SCREEN_W, SCREEN_H);
  if (er != E_OK) {
    // Without -device ramfb there is nothing to show: say so and stop.
    put_str("RAMFB ERROR -");
    put_uint((UW)-MERCD(er));
    put_str("\r\n");
    for (;;) {
      __asm__ volatile("wfi");
    }
  }
  put_str("RAMFB OK 640x480\r\n");

  for (UINT i = 0; i < BALLS; i++) {
    put_str("BALL ");
    put_uint(i + 1);
    put_char(' ');
    put_str(s_spec[i].name);
    put_str(" prio ");
    put_uint((UW)s_spec[i].pri);
    put_str(" every ");
    put_uint(s_spec[i].period_ms);
    put_str(" ms\r\n");
  }
  put_str("HOG prio 6: press H\r\n");

  s_console =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 1, .maxsem = 1});
  s_flag = tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WSGL, .iflgptn = 0});
  if (s_console < 0 || s_flag < 0) {
    fail("object creation");
  }

  s_key_task = start_task((FP)key_task, PRI_KEY, 0);
  for (UINT i = 0; i < BALLS; i++) {
    start_task((FP)ball_task, s_spec[i].pri, (INT)i + 1);
  }
  start_task((FP)fade_task, PRI_FADE, 0);
  start_task((FP)hog_task, PRI_HOG, 0);
  start_task((FP)stats_task, PRI_STATS, 0);

  if (tk_def_int(UART_IRQ, &(T_DINT){.intatr = TA_HLNG,
                                     .inthdr = (FP)uart_handler}) != E_OK) {
    fail("tk_def_int");
  }
  EnableInt(UART_IRQ, 1);
  out_b(UART_IER, 0x01);
}
