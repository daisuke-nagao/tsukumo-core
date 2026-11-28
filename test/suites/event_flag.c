/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Tests of event flags (tk_cre_flg, tk_wai_flg, tk_set_flg).
//
// Event flags cannot be deleted, so every case that creates one leaks it, and
// the kernel has 16. This suite creates ten.
//
// The cases that block run a child at priority 5, below the case (4): the child
// only starts once the case has blocked in tk_wai_flg(), and then sets bits.

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  CASE_WAIT_MS = 1000,
  CHILD_WAIT_MS = 2000,
  TIMEOUT_MS = 50,
  SETTER_PRIORITY = 5,
  TIMEOUT_STARTUP_DELAY_MS = 10,
  TIMEOUT_SPIN_MS = 100
};
_Static_assert(SETTER_PRIORITY > TEST_CASE_PRIORITY,
               "the child must not run until the case blocks");

static ID create_flag(ATR attributes, UINT initial) {
  ID flgid = tk_cre_flg(
      &(T_CFLG){.exinf = 0, .flgatr = attributes, .iflgptn = initial});
  TEST_ASSERT_GREATER_THAN(E_OK, flgid);
  return flgid;
}

// Waits on a flag without blocking (TMO_POL) in every wait mode, and checks
// which bits each mode clears and which pattern it reports.
static void tk_wai_flg_poll_clears_and_reports_per_wait_mode(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0x00FFFFFF);
  UINT flgptn = 0xdeadbeefU;

  // The clear modes are mutually exclusive. Rejection leaves the output and
  // the whole pattern, including bits outside the request, unchanged.
  TEST_ASSERT_EQUAL(E_PAR, tk_wai_flg(flgid, 0x00000001,
                                      TWF_ANDW | TWF_CLR | TWF_BITCLR, &flgptn,
                                      TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0xdeadbeefU, flgptn);
  TEST_ASSERT_EQUAL(E_OK,
                    tk_wai_flg(flgid, 0x00000001, TWF_ANDW, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x00FFFFFF, flgptn);

  // All requested bits are set, and TWF_BITCLR clears just those bits.
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x00a5a5a5, TWF_ANDW | TWF_BITCLR,
                                     &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x00FFFFFF, flgptn);
  // The same request now fails, because the bits are gone.
  TEST_ASSERT_EQUAL(
      E_TMOUT,
      tk_wai_flg(flgid, 0x00a5a5a5, TWF_ANDW | TWF_BITCLR, &flgptn, TMO_POL));

  // One bit of an OR request is enough, and TWF_CLR clears the whole pattern.
  // The pattern reported is the one before it was cleared.
  TEST_ASSERT_EQUAL(
      E_OK, tk_wai_flg(flgid, 0x00a5a5a7, TWF_ORW | TWF_CLR, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x005a5a5a, flgptn);
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(flgid, 0xFFFFFFFF, TWF_ORW, &flgptn, TMO_POL));

  // An AND request needs every bit it names: one of two is not enough.
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x00000001));
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(flgid, 0x00000003, TWF_ANDW, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x00000002));
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x00000003, TWF_ANDW | TWF_CLR,
                                     &flgptn, TMO_POL));

  // A bit set later satisfies an AND request for it, and TWF_CLR consumes it.
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x00000008));
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x00000008, TWF_ANDW | TWF_CLR,
                                     &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(flgid, 0x00000008, TWF_ANDW, &flgptn, TMO_POL));
}

// A wait with a time limit that nobody satisfies returns E_TMOUT, and not
// before the limit. Only a lower bound is checked: a stalled host makes the
// wait longer, never shorter.
static void tk_wai_flg_times_out_not_before_limit(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0);
  UINT flgptn = 0;

  UW start = test_mtime_mid_tick();
  TEST_ASSERT_EQUAL(
      E_TMOUT, tk_wai_flg(flgid, 0x00000001, TWF_ORW, &flgptn, TIMEOUT_MS));
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TIMEOUT_MS * TEST_MTIME_PER_MS,
                                      (UW)(test_mtime() - start));
}

// What a bit-setting child does after the case has blocked.
typedef struct {
  ID flgid;
  UINT first;  // Set first.
  UINT second; // Set after pause_ms; 0 sets nothing.
  TMO pause_ms;
} setter_t;

static void set_bits(void *arg) {
  setter_t *setter = arg;
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(setter->flgid, setter->first));
  if (setter->second != 0) {
    tk_dly_tsk(setter->pause_ms);
    TEST_ASSERT_EQUAL(E_OK, tk_set_flg(setter->flgid, setter->second));
  }
  test_checkpoint();
}

// A blocked OR wait wakes on one of its bits, reports the pattern at that
// moment, and TWF_BITCLR then clears only the bits it asked for.
static setter_t g_or_setter;

static void tk_wai_flg_or_wait_wakes_on_one_bit_set_later(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0);
  g_or_setter = (setter_t){flgid, 0x00000006, 0, 0};
  UINT flgptn = 0;

  test_spawn(set_bits, SETTER_PRIORITY, &g_or_setter);
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x00000012, TWF_ORW | TWF_BITCLR,
                                     &flgptn, CASE_WAIT_MS));
  test_join_expect(1);

  TEST_ASSERT_EQUAL_HEX32(0x00000006, flgptn);
  // Bit 1 was asked for and is gone; bit 2 was not and is still set.
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(flgid, 0x00000002, TWF_ORW, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK,
                    tk_wai_flg(flgid, 0x00000004, TWF_ANDW, &flgptn, TMO_POL));
}

// A blocked AND wait stays blocked while only some of its bits are set: the
// child sets one bit, pauses, then sets the other, and the case must not wake
// before the pause is over. TWF_CLR then clears the whole pattern.
static setter_t g_and_setter;

static void tk_wai_flg_and_wait_blocks_until_all_bits_are_set(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0);
  g_and_setter = (setter_t){flgid, 0x00000001, 0x00000002, TIMEOUT_MS};
  UINT flgptn = 0;

  UW start = test_mtime_mid_tick();
  test_spawn(set_bits, SETTER_PRIORITY, &g_and_setter);
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x00000003, TWF_ANDW | TWF_CLR,
                                     &flgptn, CASE_WAIT_MS));
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TIMEOUT_MS * TEST_MTIME_PER_MS,
                                      (UW)(test_mtime() - start));
  test_join_expect(1);

  TEST_ASSERT_EQUAL_HEX32(0x00000003, flgptn);
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(flgid, 0xFFFFFFFF, TWF_ORW, &flgptn, TMO_POL));
}

// A flag created with TA_WSGL accepts one waiter. The case waits first; the
// child runs below the case, so it can only start once the case is blocked, and
// its own wait must be refused. Its tk_set_flg() then wakes the case.
static void second_waiter_child(void *arg) {
  ID flgid = (ID)(INT)arg;
  UINT flgptn = 0;
  TEST_ASSERT_EQUAL(
      E_OBJ, tk_wai_flg(flgid, 0xFFFFFFFF, TWF_ORW, &flgptn, CHILD_WAIT_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0xFFFFFFFF));
  test_checkpoint();
}

static void tk_wai_flg_refuses_second_waiter_on_single_wait_flag(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0);

  test_spawn(second_waiter_child, SETTER_PRIORITY, (void *)(INT)flgid);

  UINT flgptn = 0;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x00000008, TWF_ANDW | TWF_CLR,
                                     &flgptn, CASE_WAIT_MS));
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFF, flgptn);
  test_join_expect(1);

  // TWF_CLR cleared the whole pattern on the wake path too.
  TEST_ASSERT_EQUAL(E_TMOUT,
                    tk_wai_flg(flgid, 0xFFFFFFFF, TWF_ORW, &flgptn, TMO_POL));
}

// A wait that times out while a task of higher priority is running: the waiter
// is ready at once, but it cannot run, and a set that comes in the meantime
// must not treat it as a waiter any more. It asked for TWF_CLR, so a waiter
// that was woken wrongly would clear the pattern the setter left.
typedef struct {
  ID flgid;
  volatile ER result;
} timed_wait_t;

static timed_wait_t g_timed;

static ER wait_on_event_flag(void *arg) {
  timed_wait_t *timed = arg;
  UINT flgptn = 0;
  return tk_wai_flg(timed->flgid, 0x00000001, TWF_ANDW | TWF_CLR, &flgptn,
                    TIMEOUT_MS);
}

static test_callback_task_t g_timed_task = {wait_on_event_flag, &g_timed,
                                            &g_timed.result};

static void tk_set_flg_after_wait_timeout_keeps_pattern(void) {
  g_timed.flgid = create_flag(TA_TFIFO | TA_WSGL, 0);
  g_timed.result = E_SYS;

  test_spawn(test_run_callback_task, SETTER_PRIORITY, &g_timed_task);

  // Spin without blocking, past the waiter's time limit. The waiter is ready
  // by then and is starved by the case.
  test_delay_then_spin(TIMEOUT_STARTUP_DELAY_MS, TIMEOUT_SPIN_MS);

  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(g_timed.flgid, 0x00000001));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_TMOUT, g_timed.result);

  UINT flgptn = 0;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(g_timed.flgid, 0x00000001,
                                     TWF_ANDW | TWF_CLR, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x00000001, flgptn);
}

// Waiting on and setting a flag with an ID below the range are refused, and a
// flag that exists keeps its pattern. The wait polls with a plain mode, so the
// ID is the only reason to refuse it.
static void check_flag_calls_refused(ID bad_id) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0x0000005A);
  UINT flgptn = 0xdeadbeefU;
  TEST_ASSERT_EQUAL(E_ID,
                    tk_wai_flg(bad_id, 0x00000001, TWF_ORW, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0xdeadbeefU, flgptn);
  TEST_ASSERT_EQUAL(E_ID, tk_set_flg(bad_id, 0x00000001));

  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, ~0U, TWF_ORW, &flgptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x0000005A, flgptn);
}

// These two cases come last: before the fix they read and may write the memory
// in front of the flag table, and the cases after them would run on what is
// left.
static void event_flag_calls_with_id_zero_are_refused(void) {
  check_flag_calls_refused(0);
}
static void event_flag_calls_with_negative_id_are_refused(void) {
  check_flag_calls_refused(-1);
}

static void tk_cre_flg_refuses_null_packet(void) {
  TEST_ASSERT_EQUAL(E_PAR, tk_cre_flg(NULL));
  UINT intsts, after;
  DI(intsts);
  ID refused = tk_cre_flg(NULL);
  DI(after);
  EI(intsts);
  TEST_ASSERT_EQUAL(E_PAR, refused);
  TEST_ASSERT_TRUE(isDI(after));

  ID flgid = create_flag(TA_WSGL, 0x1);
  UINT output = 0;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x1, TWF_ORW, &output, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x1, output);
}

static void tk_wai_flg_with_null_output_neither_clears_nor_waits(void) {
  ID flgid = create_flag(TA_WSGL, 0x1);
  const TMO limits[] = {TMO_POL, CASE_WAIT_MS, TMO_FEVR};
  const UINT modes[] = {TWF_ORW | TWF_CLR, TWF_ORW | TWF_BITCLR};
  for (UINT request = 1; request <= 2; ++request) {
    for (UINT t = 0; t < sizeof(limits) / sizeof(limits[0]); ++t) {
      for (UINT m = 0; m < sizeof(modes) / sizeof(modes[0]); ++m) {
        TEST_ASSERT_EQUAL(
            E_PAR, tk_wai_flg(flgid, request, modes[m], NULL, limits[t]));
      }
    }
  }
  UINT intsts, after;
  DI(intsts);
  ER refused = tk_wai_flg(flgid, 0x1, TWF_ORW | TWF_CLR, NULL, TMO_POL);
  DI(after);
  EI(intsts);
  TEST_ASSERT_EQUAL(E_PAR, refused);
  TEST_ASSERT_TRUE(isDI(after));

  UINT output = 0;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x1, TWF_ORW, &output, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0x1, output);
}

static const test_case_t s_cases[] = {
    CASE(tk_cre_flg_refuses_null_packet),
    CASE(tk_wai_flg_with_null_output_neither_clears_nor_waits),
    CASE(tk_wai_flg_poll_clears_and_reports_per_wait_mode),
    CASE(tk_wai_flg_times_out_not_before_limit),
    CASE(tk_wai_flg_or_wait_wakes_on_one_bit_set_later),
    CASE(tk_wai_flg_and_wait_blocks_until_all_bits_are_set),
    CASE(tk_wai_flg_refuses_second_waiter_on_single_wait_flag),
    CASE(tk_set_flg_after_wait_timeout_keeps_pattern),
    CASE(event_flag_calls_with_id_zero_are_refused),
    CASE(event_flag_calls_with_negative_id_are_refused),
};

TEST_SUITE_MAIN("event-flag", s_cases, 5000)
