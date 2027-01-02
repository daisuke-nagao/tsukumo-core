/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// HOSHIFURI on the kernel: three tasks and the kernel objects that connect
// them. The rules, the key decoder, the renderer and the time formatting are in
// the other files and know nothing of the kernel.
//
//   serial driver --tk_srea_dev()--> key task --event flag--> game task
//                                                    clock task --+
//   game task and clock task share the terminal through a semaphore.

#include <sys/ioport.h>
#include <tk/tkernel.h>

#include "game.h"
#include "keys.h"
#include "ns16550.h"
#include "render.h"
#include "timefmt.h"

// QEMU virt machine.
enum {
  RTC_BASE = 0x101000, // goldfish RTC: TIME_LOW at +0, TIME_HIGH at +4.
  FINISHER = 0x100000, // Writing 0x5555 makes QEMU exit with status 0.
  FINISHER_PASS = 0x5555
};

// Bits of the event flag. The first three are the game's input bits, so that
// they go to game_step() as they are.
enum {
  FLG_LEFT = GAME_IN_LEFT,
  FLG_RIGHT = GAME_IN_RIGHT,
  FLG_START = GAME_IN_START,
  FLG_PAUSE = 1u << 3,
  FLG_QUIT = 1u << 4,
  FLG_ALL = FLG_LEFT | FLG_RIGHT | FLG_START | FLG_PAUSE | FLG_QUIT
};

enum {
  STACK_BYTES = 2048,
  FRAME_MS = 90, // tk_dly_tsk(90) is 100 ms: 10 frames a second.
  CLOCK_MS = 990 // tk_dly_tsk(990) is 1 s.
};

static ID s_console; // Semaphore, count 1: the lock of the terminal.
static ID s_flag;
static ID s_serial; // The descriptor of the serial port.

static void put_bytes(CONST char *s, UINT n) {
  SZ sent;
  tk_swri_dev(s_serial, 0, s, (SZ)n, &sent);
}

static void put_str(CONST char *s) {
  UINT n = 0;
  while (s[n] != '\0') {
    n++;
  }
  put_bytes(s, n);
}

static void put_uint(UW v) {
  char digits[10];
  UINT first = sizeof digits;
  do {
    digits[--first] = (char)('0' + v % 10);
    v /= 10;
  } while (v != 0);
  put_bytes(&digits[first], sizeof digits - first);
}

static void lock_console(void) { tk_wai_sem(s_console, 1, TMO_FEVR); }
static void unlock_console(void) { tk_sig_sem(s_console, 1); }

// A failed setup call leaves nothing to run: say so and stop.
static void fail(CONST char *what) {
  ns16550_report("hoshifuri: ");
  ns16550_report(what);
  ns16550_report(" failed\r\n");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

// Key task: opens the serial port and clears the screen, before the other two
// run. Then it sleeps in tk_srea_dev() until a byte comes, decodes it and
// publishes the key as an event flag bit. It has the highest priority so that a
// key press is never held up by the game or the clock.
static void key_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  if (ser_register(&ns16550) != E_OK) {
    fail("ser_register");
  }
  s_serial = tk_opn_dev(SER_DEVICE_NAME, TD_UPDATE);
  if (s_serial < 0) {
    fail("tk_opn_dev");
  }
  put_str("\033[2J\033[?25l");
  KeyDecoder dec;
  keys_init(&dec);
  for (;;) {
    UB byte;
    SZ size;
    if (tk_srea_dev(s_serial, 0, &byte, 1, &size) != E_OK) {
      tk_slp_tsk(TMO_FEVR); // quit() has closed the port.
      continue;
    }

    UINT bit = 0;
    switch (keys_feed(&dec, byte)) {
    case KEY_LEFT:
      bit = FLG_LEFT;
      break;
    case KEY_RIGHT:
      bit = FLG_RIGHT;
      break;
    case KEY_START:
      bit = FLG_START;
      break;
    case KEY_PAUSE:
      bit = FLG_PAUSE;
      break;
    case KEY_QUIT:
      bit = FLG_QUIT;
      break;
    default:
      break;
    }
    if (bit != 0) {
      tk_set_flg(s_flag, bit);
    }
  }
}

// Clock task: shows the time of tk_get_utc() on row 1 once a second, paced by
// tk_dly_tsk(). The semaphore keeps its line from interleaving with a frame.
static void clock_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    SYSTIM utc;
    char text[20];
    if (tk_get_utc(&utc) == E_OK) {
      tf_format_jst(&utc, text);
      lock_console();
      put_str("\033[1;1H\033[1;35mHOSHIFURI\033[0m  ");
      put_str(text);
      put_str(" JST\033[K");
      unlock_console();
    }
    tk_dly_tsk(CLOCK_MS);
  }
}

static Game s_game;

// Ends the program: restores the cursor, prints the score and tells QEMU to
// exit. The console lock is kept on purpose, so that nothing prints after BYE.
static void quit(void) {
  lock_console();
  put_str("\033[0m\033[?25h\033[");
  put_uint(RENDER_TOP_ROW + GAME_H + 5);
  put_str(";1H");
  UW best = s_game.best;
  if (s_game.phase == PHASE_PLAY && s_game.score > best) {
    best = s_game.score;
  }
  put_str("BYE  score=");
  put_uint(s_game.score);
  put_str(" best=");
  put_uint(best);
  put_str("\r\n");
  tk_cls_dev(s_serial, 0); // Waits until the last byte has left.
  out_w(FINISHER, FINISHER_PASS);
  for (;;) {
    __asm__ volatile("wfi");
  }
}

static char s_frame[RENDER_CAP];

static void draw(BOOL paused) {
  UINT n = render_frame(&s_game, paused, s_frame, sizeof s_frame);
  lock_console();
  put_bytes(s_frame, n);
  unlock_console();
}

// Game task: one frame every 100 ms. It polls the event flag with TMO_POL and
// TWF_BITCLR, which takes the keys typed since the last frame and clears only
// those bits. Pause blocks in tk_wai_flg() with TMO_FEVR until the next P.
static void game_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    draw(FALSE);
    tk_dly_tsk(FRAME_MS);

    UINT bits;
    if (tk_wai_flg(s_flag, FLG_ALL, TWF_ORW | TWF_BITCLR, &bits, TMO_POL) !=
        E_OK) {
      bits = 0;
    }
    if (bits & FLG_QUIT) {
      quit();
    }
    if ((bits & FLG_PAUSE) && s_game.phase == PHASE_PLAY) {
      draw(TRUE);
      tk_wai_flg(s_flag, FLG_PAUSE | FLG_QUIT, TWF_ORW | TWF_BITCLR, &bits,
                 TMO_FEVR);
      if (bits & FLG_QUIT) {
        quit();
      }
      // Moves typed while paused are stale.
      tk_clr_flg(s_flag, ~(UINT)(FLG_LEFT | FLG_RIGHT | FLG_START));
      continue;
    }
    game_step(&s_game, bits & (FLG_LEFT | FLG_RIGHT | FLG_START));
  }
}

static UW s_key_stack[STACK_BYTES / sizeof(UW)] __attribute__((aligned(16)));
static UW s_clock_stack[STACK_BYTES / sizeof(UW)] __attribute__((aligned(16)));
static UW s_game_stack[STACK_BYTES / sizeof(UW)] __attribute__((aligned(16)));

static void start_task(FP entry, PRI pri, UW *stack) {
  ID id = tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF,
                               .task = entry,
                               .itskpri = pri,
                               .stksz = STACK_BYTES,
                               .bufptr = stack});
  if (id < 0 || tk_sta_tsk(id, 0) != E_OK) {
    fail("task");
  }
}

// Runs in the 512-byte initial task: set up and return, the tasks do the work.
void usermain(int a0) {
  (void)a0;

  // The goldfish RTC holds the host's wall clock in nanoseconds since 1970.
  // Reading TIME_LOW first latches TIME_HIGH. Milliseconds are ns / 1000000.
  UW lo = in_w(RTC_BASE);
  UW hi = in_w(RTC_BASE + 4);
  UW seed = hi ^ lo;
  tf_div64(&hi, &lo, 1000000);
  SYSTIM now = {.hi = (W)hi, .lo = lo};
  if (tk_set_utc(&now) != E_OK) {
    fail("tk_set_utc");
  }

  s_console =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 1, .maxsem = 1});
  s_flag = tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WSGL, .iflgptn = 0});
  if (s_console < 0 || s_flag < 0) {
    fail("object creation");
  }

  game_init(&s_game, seed);
  start_task((FP)key_task, 3, s_key_stack);
  start_task((FP)clock_task, 4, s_clock_stack);
  start_task((FP)game_task, 5, s_game_stack);
}
