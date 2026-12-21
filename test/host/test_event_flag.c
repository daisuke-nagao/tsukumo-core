/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Event flags with more than one waiter, and what tk_clr_flg() clears.
//
// tk_clr_flg(flgid, clrptn) keeps the bits of clrptn (flgptn &= clrptn), as
// μT-Kernel defines it: the bits that are 0 in clrptn are cleared. The kernel
// used to clear the bits that are 1 in clrptn.
//
// A flag that allows one waiter (TA_WSGL) refuses a second one with E_OBJ as
// soon as it finds a waiter, before it looks at the pattern: the second task
// gets E_OBJ even when its pattern is set, and a poll gets E_OBJ too. The
// kernel used to serve a set pattern first, and could clear it (TWF_CLR) from
// under the task that waited.
//
// A flag that allows many waiters (TA_WMUL) wakes every waiter whose pattern a
// set meets, in queue order, and a clear one waiter asked for is seen by the
// waiters behind it. Under TA_TPRI the queue is ordered by priority, then by
// arrival.
//
// tk_del_flg() releases every task that waits for the flag with E_DLT. The flag
// is gone afterwards, and its control block can be made into a new flag.
//
// tk_ref_flg() reports the extended information, the pattern and the first
// waiter. It refuses an ID outside the table, a NULL packet and a missing flag,
// in that order, and a refusal writes nothing.

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "timer.h"

static const UINT SENTINEL = 0xdeadbeefU;

static ID create_flag_with_exinf(void *exinf, ATR flgatr, UINT iflgptn) {
  ID flgid = tk_cre_flg(
      &(T_CFLG){.exinf = exinf, .flgatr = flgatr, .iflgptn = iflgptn});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  return flgid;
}

static ID create_flag(ATR flgatr, UINT iflgptn) {
  return create_flag_with_exinf(0, flgatr, iflgptn);
}

static UINT read_pattern(ID flgid) {
  UINT flgptn = SENTINEL;
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, ~0U, TWF_ORW, &flgptn, TMO_POL));
  return flgptn;
}

// Makes a task at prio wait for waiptn on the flag, for ever, and returns it.
static ID make_waiter(ID flgid, PRI prio, UINT waiptn, UINT wfmode,
                      UINT *flgptn) {
  ID waiter = host_make_task(prio);
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, waiptn, wfmode, flgptn, TMO_FEVR));
  return waiter;
}

static void check_null_flag_creation(void) {
  const BOOL interrupts = host_interrupts_enabled();
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_PAR, tk_cre_flg(NULL));
  TEST_ASSERT_EQUAL_UINT(interrupts, host_interrupts_enabled());
  host_assert_unchanged(&before, "a NULL flag creation packet");
  host_check_kernel_queues();
}

static void test_tk_cre_flg_refuses_null_packet_and_keeps_free_slots(void) {
  for (UINT disabled = 0; disabled < 2; ++disabled) {
    host_reset();
    UINT intsts;
    if (disabled) {
      DI(intsts);
    }
    for (UINT i = 0; i < CFN_MAX_FLGID; ++i) {
      check_null_flag_creation();
    }
    for (UINT i = 0; i < CFN_MAX_FLGID; ++i) {
      TEST_ASSERT_EQUAL(i + 1, create_flag(TA_WSGL, 0));
    }
    check_null_flag_creation();
    TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_flg(&(T_CFLG){.flgatr = TA_WSGL}));
    if (disabled) {
      EI(intsts);
    }
  }
}

static void check_null_output(ID flgid, UINT mode, TMO tmout, ER expected) {
  const BOOL interrupts = host_interrupts_enabled();
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(expected, tk_wai_flg(flgid, 0x1, mode, NULL, tmout));
  TEST_ASSERT_EQUAL_UINT(interrupts, host_interrupts_enabled());
  host_assert_unchanged(&before, "a NULL flag output pointer");
  host_check_kernel_queues();
}

static void test_tk_wai_flg_null_output_neither_clears_nor_waits(void) {
  const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  const UINT modes[] = {TWF_ORW, TWF_ORW | TWF_CLR, TWF_ORW | TWF_BITCLR};
  for (UINT pattern = 0; pattern < 2; ++pattern) {
    host_reset();
    ID flgid = create_flag(TA_WSGL, pattern);
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    for (UINT disabled = 0; disabled < 2; ++disabled) {
      UINT intsts;
      if (disabled) {
        DI(intsts);
      }
      for (UINT t = 0; t < HOST_COUNT(limits); ++t) {
        for (UINT m = 0; m < HOST_COUNT(modes); ++m) {
          check_null_output(flgid, modes[m], limits[t], E_PAR);
        }
      }
      if (disabled) {
        EI(intsts);
      }
    }
    UINT output = SENTINEL;
    TEST_ASSERT_EQUAL(pattern ? E_OK : E_TMOUT,
                      tk_wai_flg(flgid, 0x1, TWF_ORW, &output, TMO_POL));
    TEST_ASSERT_EQUAL_HEX32(pattern ? pattern : SENTINEL, output);
  }
}

static void test_tk_wai_flg_checks_null_output_after_id_before_existence(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID bad_ids[] = {0, -1, CFN_MAX_FLGID + 1};
  for (UINT disabled = 0; disabled < 2; ++disabled) {
    UINT intsts;
    if (disabled) {
      DI(intsts);
    }
    for (UINT i = 0; i < HOST_COUNT(bad_ids); ++i) {
      check_null_output(bad_ids[i], TWF_ORW, TMO_POL, E_ID);
    }
    check_null_output(1, TWF_ORW, TMO_POL, E_PAR); // In range, not created.
    if (disabled) {
      EI(intsts);
    }
  }
}

static void test_tk_wai_flg_checks_null_output_before_single_waiter_rule(void) {
  ID flgid = create_flag(TA_WSGL, 0x1);
  UINT output = SENTINEL;
  make_waiter(flgid, HOST_HIGH_PRIORITY, 0x2, TWF_ORW, &output);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  for (UINT disabled = 0; disabled < 2; ++disabled) {
    UINT intsts;
    if (disabled) {
      DI(intsts);
    }
    for (UINT i = 0; i < HOST_COUNT(limits); ++i) {
      check_null_output(flgid, TWF_ORW | TWF_CLR, limits[i], E_PAR);
    }
    if (disabled) {
      EI(intsts);
    }
  }
  TEST_ASSERT_EQUAL_HEX32(SENTINEL, output);
}

static void test_tk_clr_flg_keeps_bits_of_mask(void) {
  host_set_current(host_make_task(4));
  ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0x0F);

  TEST_ASSERT_EQUAL(E_OK, tk_clr_flg(flgid, 0x03));
  TEST_ASSERT_EQUAL_HEX32(0x03, read_pattern(flgid));

  // A mask of 0 clears every bit: no poll finds one.
  TEST_ASSERT_EQUAL(E_OK, tk_clr_flg(flgid, 0));
  UINT flgptn = SENTINEL;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_wai_flg(flgid, ~0U, TWF_ORW, &flgptn, TMO_POL));
}

static void test_tk_wai_flg_refuses_second_waiter_before_pattern_check(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WSGL, 0);
  UINT first_ptn = SENTINEL;
  make_waiter(flgid, HOST_HIGH_PRIORITY, 0x2, TWF_ORW, &first_ptn);
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x1)); // Not what the waiter wants.
  host_set_current(host_make_task(HOST_LOW_PRIORITY));

  static const TMO limits[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  for (UINT i = 0; i < HOST_COUNT(limits); ++i) {
    UINT flgptn = SENTINEL;
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL(
        E_OBJ, tk_wai_flg(flgid, 0x1, TWF_ORW | TWF_CLR, &flgptn, limits[i]));
    TEST_ASSERT_TRUE(host_interrupts_enabled());
    TEST_ASSERT_EQUAL_HEX32(SENTINEL, flgptn);
    host_assert_unchanged(&before, "a second waiter on a TA_WSGL flag");
  }
  TEST_ASSERT_EQUAL_HEX32(0x1, tkmc_flgcbs[flgid - 1].flgptn);
  host_check_kernel_state();
}

static void
test_tk_set_flg_wakes_every_satisfied_waiter_of_multi_waiter_flag(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0);
  UINT ptn_a = SENTINEL, ptn_b = SENTINEL, ptn_c = SENTINEL;
  ID a = make_waiter(flgid, HOST_HIGH_PRIORITY, 0x1, TWF_ORW, &ptn_a);
  ID b = make_waiter(flgid, HOST_HIGH_PRIORITY, 0x2, TWF_ORW, &ptn_b);
  ID c = make_waiter(flgid, HOST_HIGH_PRIORITY, 0x4, TWF_ORW, &ptn_c);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));

  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x3));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(a)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(b)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(c)->tskstat);
  // The pattern each woken task is handed, as tk_wai_flg() will report it.
  TEST_ASSERT_EQUAL_HEX32(0x3, host_tcb(a)->winfo.event_flag.flgptn);
  TEST_ASSERT_EQUAL_HEX32(0x3, host_tcb(b)->winfo.event_flag.flgptn);
  TEST_ASSERT_EQUAL_PTR(host_tcb(a), next);
  host_check_kernel_queues();
}

static void
test_tk_wai_flg_clear_by_one_waiter_reaches_waiters_behind_it(void) {
  ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0);
  UINT ptn_a = SENTINEL, ptn_b = SENTINEL;
  ID a = make_waiter(flgid, HOST_HIGH_PRIORITY, 0x1, TWF_ORW | TWF_CLR, &ptn_a);
  ID b = make_waiter(flgid, HOST_HIGH_PRIORITY, 0x1, TWF_ORW, &ptn_b);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));

  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x1));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(a)->tskstat);
  TEST_ASSERT_EQUAL_HEX32(0x1, host_tcb(a)->winfo.event_flag.flgptn);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(b)->tskstat);
  TEST_ASSERT_EQUAL_HEX32(0, tkmc_flgcbs[flgid - 1].flgptn);
  host_check_kernel_queues();
}

// Three waiters arrive low, high, low. A TA_TPRI flag queues them by priority
// and then by arrival; a TA_TFIFO flag by arrival alone, which a priority queue
// would change.
static void
test_tk_wai_flg_queues_waiters_by_priority_under_tpri_by_arrival_under_tfifo(
    void) {
  enum { WAITERS = 3 };
  static const struct {
    const char *name;
    ATR flgatr;
    UINT queued[WAITERS]; // The arrival of the waiter at each place.
  } rows[] = {
      {"TA_TPRI", TA_TPRI | TA_WMUL, {1, 0, 2}},
      {"TA_TFIFO", TA_TFIFO | TA_WMUL, {0, 1, 2}},
  };
  const PRI prios[WAITERS] = {HOST_LOW_PRIORITY, HOST_HIGH_PRIORITY,
                              HOST_LOW_PRIORITY};
  for (UINT r = 0; r < sizeof rows / sizeof rows[0]; ++r) {
    ID flgid = create_flag(rows[r].flgatr, 0);
    UINT ptn = SENTINEL;
    ID waiter[WAITERS];
    for (UINT i = 0; i < WAITERS; ++i) {
      waiter[i] = make_waiter(flgid, prios[i], 0x1, TWF_ORW, &ptn);
    }

    const tkmc_list_head *queue = &tkmc_flgcbs[flgid - 1].wait_queue;
    const tkmc_list_head *pos = queue->next;
    for (UINT i = 0; i < WAITERS; ++i, pos = pos->next) {
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          &host_tcb(waiter[rows[r].queued[i]])->winfo.wait_queue, pos,
          rows[r].name);
    }
    TEST_ASSERT_EQUAL_PTR_MESSAGE(queue, pos, rows[r].name);
  }
  host_check_kernel_state();
}

// TWF_ANDW waits for every bit of its pattern. A flag that holds only some of
// them satisfies neither a poll nor a waiter, whatever other bits it holds;
// one that holds them all satisfies both. With a pattern of one bit, AND and
// OR would behave the same, so the pattern has three.
static void test_tk_wai_flg_andw_needs_every_bit_of_pattern(void) {
  ID setter = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(setter);
  ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0x5);
  UINT ptn = SENTINEL;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_wai_flg(flgid, 0x7, TWF_ANDW, &ptn, TMO_POL));

  UINT got = SENTINEL;
  ID waiter = make_waiter(flgid, HOST_HIGH_PRIORITY, 0x7, TWF_ANDW, &got);
  host_set_current(setter);
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x8));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(waiter)->tskstat,
                                 "a flag without bit 1 woke the AND waiter");
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x2));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(waiter)->tskstat);
  TEST_ASSERT_EQUAL_HEX32(0xf, host_tcb(waiter)->winfo.event_flag.flgptn);
  host_check_kernel_queues();

  host_set_current(setter);
  TEST_ASSERT_EQUAL(E_OK, tk_wai_flg(flgid, 0x7, TWF_ANDW, &ptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0xf, ptn);
}

// TWF_BITCLR clears only the bits of the pattern, both when a wait is
// satisfied at once and when a set wakes the waiter (two separate paths in
// the kernel). The other bits of the flag stay.
static void test_tk_wai_flg_bitclr_clears_only_bits_of_pattern(void) {
  ID setter = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(setter);
  ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0xf3);
  UINT ptn = SENTINEL;
  TEST_ASSERT_EQUAL(
      E_OK, tk_wai_flg(flgid, 0x3, TWF_ANDW | TWF_BITCLR, &ptn, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(0xf3, ptn);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xf0, read_pattern(flgid),
                                  "the poll path cleared other bits");

  UINT got = SENTINEL;
  ID waiter =
      make_waiter(flgid, HOST_HIGH_PRIORITY, 0x3, TWF_ORW | TWF_BITCLR, &got);
  host_set_current(setter);
  // 0x4 is outside the pattern: it must stay, and a kernel that cleared the
  // bits just set instead of the pattern's would take it away.
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x5));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(waiter)->tskstat);
  TEST_ASSERT_EQUAL_HEX32(0xf5, host_tcb(waiter)->winfo.event_flag.flgptn);
  host_set_current(setter);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xf4, read_pattern(flgid),
                                  "the wake path cleared other bits");
  host_check_kernel_queues();
}

typedef struct {
  UINT wait_mode;
  UINT initial_pattern;
  TMO timeout;
  const char *label;
} combined_clear_case_t;

static void check_combined_clear_mode(const combined_clear_case_t *test_case,
                                      BOOL interrupts_off) {
  host_reset();
  ID current_task = host_make_task(HOST_LOW_PRIORITY);
  ID flgid = create_flag(TA_TFIFO | TA_WMUL, test_case->initial_pattern);

  // Keep an unrelated timed waiter on the flag while the invalid call runs.
  // Its wait queue entry, timer, task state, next task and dispatch count must
  // all survive a refused request.
  UINT waiter_pattern = SENTINEL;
  ID waiter = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(waiter);
  HOST_EXPECT_WAIT(
      tk_wai_flg(flgid, 0x80, TWF_ORW, &waiter_pattern, HOST_WAIT_MS));
  host_set_current(current_task);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(waiter)->tskstat);
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_flgcbs[flgid - 1].wait_queue,
                                 &host_tcb(waiter)->winfo.wait_queue));
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_timer_queue, &host_tcb(waiter)->head));
  host_check_kernel_state();

  UINT intsts = 0;
  if (interrupts_off) {
    DI(intsts);
  }
  const BOOL interrupts_before = host_interrupts_enabled();
  UINT output = SENTINEL;
  host_snapshot_t before;
  host_take_snapshot(&before);

  ER ercd = E_SYS;
  BOOL waited;
  HOST_TRY_WAIT(waited,
                ercd = tk_wai_flg(flgid, 0x3,
                                  test_case->wait_mode | TWF_CLR | TWF_BITCLR,
                                  &output, test_case->timeout));

  TEST_ASSERT_FALSE_MESSAGE(waited, test_case->label);
  TEST_ASSERT_EQUAL_MESSAGE(E_PAR, ercd, test_case->label);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(SENTINEL, output, test_case->label);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(interrupts_before, host_interrupts_enabled(),
                                 test_case->label);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(SENTINEL, waiter_pattern,
                                  "the existing timed wait wrote its output");
  host_assert_unchanged(&before, test_case->label);
  if (interrupts_off) {
    EI(intsts);
  }
  host_check_kernel_state();
}

static void test_tk_wai_flg_rejects_combined_clear_modes_without_waiting(void) {
  UINT output = SENTINEL;
  TEST_ASSERT_EQUAL(E_ID,
                    tk_wai_flg(0, 0x3, TWF_CLR | TWF_BITCLR, &output, TMO_POL));
  TEST_ASSERT_EQUAL_HEX32(SENTINEL, output);

  static const combined_clear_case_t cases[] = {
      {TWF_ANDW, 0x7, TMO_POL, "AND poll with extra matched bits"},
      {TWF_ORW, 0x7, TMO_POL, "OR poll with extra matched bits"},
      {TWF_ANDW, 0x1, TMO_POL, "unmatched AND poll"},
      {TWF_ORW, 0x4, TMO_POL, "unmatched OR poll"},
      {TWF_ANDW, 0x1, HOST_WAIT_MS, "unmatched finite AND wait"},
      {TWF_ORW, 0x4, HOST_WAIT_MS, "unmatched finite OR wait"},
  };

  for (UINT disabled = 0; disabled < 2; ++disabled) {
    for (UINT i = 0; i < HOST_COUNT(cases); ++i) {
      check_combined_clear_mode(&cases[i], disabled != 0);
    }
  }
}

// The waiters of the deleted flag are ready with the cause that says it was
// deleted, a task of another flag keeps waiting, and a time limit goes with its
// wait: it would otherwise end a wait that has ended, later, and replace the
// cause.
static void
test_tk_del_flg_releases_every_waiter_with_e_dlt_and_no_other(void) {
  const ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0);
  const ID other = create_flag(TA_TFIFO | TA_WMUL, 0);
  UINT ptn_forever = SENTINEL, ptn_timed = SENTINEL, ptn_other = SENTINEL;
  const ID forever =
      make_waiter(flgid, HOST_HIGH_PRIORITY, 0x1, TWF_ORW, &ptn_forever);
  const ID timed = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(timed);
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 0x2, TWF_ANDW, &ptn_timed, HOST_WAIT_MS));
  const ID bystander =
      make_waiter(other, HOST_HIGH_PRIORITY, 0x1, TWF_ORW, &ptn_other);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  host_check_kernel_state();
  // A cause no wake writes, so a wake that skips it fails below.
  host_tcb(forever)->wupcause = E_SYS;
  host_tcb(timed)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_del_flg(flgid));

  const ID released[] = {forever, timed};
  for (UINT i = 0; i < HOST_COUNT(released); ++i) {
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_tcb(released[i])->tskstat,
                                   "a released waiter");
    TEST_ASSERT_EQUAL_MESSAGE(E_DLT, host_tcb(released[i])->wupcause,
                              "a released waiter");
  }
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(bystander)->tskstat);
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_flgcbs[other - 1].wait_queue,
                                 &host_tcb(bystander)->winfo.wait_queue));
  host_check_kernel_state();

  host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS));
  TEST_ASSERT_EQUAL(E_DLT, host_tcb(timed)->wupcause);
  host_check_kernel_state();
}

// A deleted control block goes to the tail of the free list, so flags are
// created until the same one returns. The new waiter of the reused flag is not
// the task of the deleted wait: it would be ended only through the control
// block, by a time limit that outlived the delete.
static void
test_tk_del_flg_leaves_no_time_out_that_acts_on_the_reused_flag(void) {
  const ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0);
  UINT ptn_timed = SENTINEL, ptn_new = SENTINEL;
  const ID timed = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(timed);
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 0x2, TWF_ANDW, &ptn_timed, HOST_WAIT_MS));
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  host_tcb(timed)->wupcause = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, tk_del_flg(flgid));
  TEST_ASSERT_EQUAL(E_DLT, host_tcb(timed)->wupcause);

  ID again = 0;
  while (again != flgid) {
    again = create_flag(TA_TFIFO | TA_WMUL, 0x4);
  }
  const ID fresh =
      make_waiter(again, HOST_HIGH_PRIORITY, 0x1, TWF_ORW, &ptn_new);
  // A cause no wake writes, so a stale time-out that replaces it shows.
  host_tcb(fresh)->wupcause = E_SYS;
  host_set_current(host_make_task(HOST_LOW_PRIORITY));

  host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS));

  TEST_ASSERT_EQUAL(E_DLT, host_tcb(timed)->wupcause);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(fresh)->tskstat);
  TEST_ASSERT_EQUAL(E_SYS, host_tcb(fresh)->wupcause);
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_flgcbs[again - 1].wait_queue,
                                 &host_tcb(fresh)->winfo.wait_queue));
  host_check_kernel_state();

  // The waiter is still reachable through the flag.
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(again, 0x1));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, host_tcb(fresh)->tskstat);
  TEST_ASSERT_EQUAL(E_OK, host_tcb(fresh)->wupcause);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_flgcbs[again - 1].wait_queue));
  host_check_kernel_state();
}

// Every call that names the flag then finds none, and all the flags the kernel
// has can be created again. The call leaves interrupts as it found them.
static void test_tk_del_flg_removes_the_flag_and_frees_its_control_block(void) {
  for (UINT interrupts_off = 0; interrupts_off < 2; ++interrupts_off) {
    const char *where = interrupts_off ? "interrupts off" : "interrupts on";
    host_reset();
    host_set_current(host_make_task(HOST_HIGH_PRIORITY));
    const ID flgid = create_flag(TA_TFIFO | TA_WMUL, 0xff);

    const host_context_t entered = host_enter(FALSE, interrupts_off != 0);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_flg(flgid), where);
    TEST_ASSERT_EQUAL_MESSAGE(!interrupts_off, host_interrupts_enabled(),
                              where);
    host_leave(entered);

    UINT flgptn = SENTINEL;
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_set_flg(flgid, 0x1), where);
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_clr_flg(flgid, 0), where);
    TEST_ASSERT_EQUAL_MESSAGE(
        E_NOEXS, tk_wai_flg(flgid, 0x1, TWF_ORW, &flgptn, TMO_POL), where);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(SENTINEL, flgptn, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, tk_del_flg(flgid), where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(CFN_MAX_FLGID, host_count_creatable_flags(),
                                   where);
    host_check_kernel_state();
  }
}

// ---------------------------------------------------------------------------
// Referring to an event flag.

static int s_extended_info;
static int s_unwritten;

static T_RFLG unwritten_packet(void) {
  return (T_RFLG){.exinf = &s_unwritten, .wtsk = -1, .flgptn = SENTINEL};
}

// Refers to the flag and checks the three fields, and that the call changed
// nothing.
static void check_reference(ID flgid, ID wtsk, UINT flgptn, const char *where) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RFLG packet = unwritten_packet();
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_flg(flgid, &packet), where);
  host_assert_unchanged(&before, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_extended_info, packet.exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(wtsk, packet.wtsk, where);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(flgptn, packet.flgptn, where);
}

// The checks come in this order: the ID, the packet, and then whether the flag
// exists. Each row also has every later failure present. A refused call writes
// nothing to the packet and changes nothing.
static void test_tk_ref_flg_checks_id_then_packet_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID flgid;
    BOOL null_packet;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, E_ID},
      {"an ID past the table", CFN_MAX_FLGID + 1, TRUE, E_ID},
      {"ID 0 with a packet", 0, FALSE, E_ID},
      {"a NULL packet and a deleted flag", MISSING, TRUE, E_PAR},
      {"a NULL packet and an existing flag", EXISTING, TRUE, E_PAR},
      {"a deleted flag", MISSING, FALSE, E_NOEXS},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(EXISTING, create_flag(TA_TFIFO, 0));
  TEST_ASSERT_EQUAL(MISSING, create_flag(TA_TFIFO, 0));
  TEST_ASSERT_EQUAL(E_OK, tk_del_flg(MISSING));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    T_RFLG packet = unwritten_packet();

    const ER result =
        tk_ref_flg(rows[i].flgid, rows[i].null_packet ? NULL : &packet);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, rows[i].name);
    host_assert_unchanged(&before, rows[i].name);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, packet.exinf, rows[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(-1, packet.wtsk, rows[i].name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(SENTINEL, packet.flgptn, rows[i].name);
  }
  host_check_kernel_state();
}

// exinf is as created, and the pattern follows every call that changes it.
// Start-up code may refer to a flag before the first task exists.
static void test_tk_ref_flg_reports_exinf_and_pattern(void) {
  const ID flgid =
      create_flag_with_exinf(&s_extended_info, TA_TFIFO | TA_WMUL, 0x5);
  check_reference(flgid, 0, 0x5, "before the first task");

  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 0x2));
  check_reference(flgid, 0, 0x7, "after tk_set_flg()");
  TEST_ASSERT_EQUAL(E_OK, tk_clr_flg(flgid, 0x6));
  check_reference(flgid, 0, 0x6, "after tk_clr_flg()");
  UINT flgptn = SENTINEL;
  TEST_ASSERT_EQUAL(
      E_OK, tk_wai_flg(flgid, 0x2, TWF_ORW | TWF_CLR, &flgptn, TMO_POL));
  check_reference(flgid, 0, 0, "after a wait that clears");
  host_check_kernel_state();
}

// wtsk is the task at the head of the wait queue: the first to arrive under
// TA_TFIFO, the one of the highest priority under TA_TPRI. It moves on when
// that task leaves, and is 0 once no task waits.
static void test_tk_ref_flg_reports_the_first_waiter(void) {
  static const struct {
    const char *name;
    ATR flgatr;
    UINT first; // Which of the two waiters (0 or 1) is at the head.
  } rows[] = {
      {"TA_TFIFO", TA_TFIFO | TA_WMUL, 0},
      {"TA_TPRI", TA_TPRI | TA_WMUL, 1},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID flgid =
        create_flag_with_exinf(&s_extended_info, rows[i].flgatr, 0);
    check_reference(flgid, 0, 0, where);

    UINT flgptn = SENTINEL;
    const ID low = make_waiter(flgid, HOST_LOW_PRIORITY, 0x1, TWF_ORW, &flgptn);
    check_reference(flgid, low, 0, where);
    const ID high =
        make_waiter(flgid, HOST_HIGH_PRIORITY, 0x1, TWF_ORW, &flgptn);
    const ID waiters[] = {low, high};
    const ID first = waiters[rows[i].first];
    const ID second = waiters[1 - rows[i].first];
    check_reference(flgid, first, 0, where);

    host_set_current(host_make_task(HOST_LOW_PRIORITY + 1));
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(first), where);
    check_reference(flgid, second, 0, where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(second), where);
    check_reference(flgid, 0, 0, where);
    host_check_kernel_state();
  }
}

void run_event_flag_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_clr_flg_keeps_bits_of_mask);
  RUN_TEST(test_tk_wai_flg_refuses_second_waiter_before_pattern_check);
  RUN_TEST(test_tk_set_flg_wakes_every_satisfied_waiter_of_multi_waiter_flag);
  RUN_TEST(test_tk_wai_flg_clear_by_one_waiter_reaches_waiters_behind_it);
  RUN_TEST(
      test_tk_wai_flg_queues_waiters_by_priority_under_tpri_by_arrival_under_tfifo);
  RUN_TEST(test_tk_cre_flg_refuses_null_packet_and_keeps_free_slots);
  RUN_TEST(test_tk_wai_flg_null_output_neither_clears_nor_waits);
  RUN_TEST(test_tk_wai_flg_checks_null_output_after_id_before_existence);
  RUN_TEST(test_tk_wai_flg_checks_null_output_before_single_waiter_rule);
  RUN_TEST(test_tk_wai_flg_andw_needs_every_bit_of_pattern);
  RUN_TEST(test_tk_wai_flg_bitclr_clears_only_bits_of_pattern);
  RUN_TEST(test_tk_wai_flg_rejects_combined_clear_modes_without_waiting);
  RUN_TEST(test_tk_del_flg_releases_every_waiter_with_e_dlt_and_no_other);
  RUN_TEST(test_tk_del_flg_leaves_no_time_out_that_acts_on_the_reused_flag);
  RUN_TEST(test_tk_del_flg_removes_the_flag_and_frees_its_control_block);
  RUN_TEST(test_tk_ref_flg_checks_id_then_packet_then_existence);
  RUN_TEST(test_tk_ref_flg_reports_exinf_and_pattern);
  RUN_TEST(test_tk_ref_flg_reports_the_first_waiter);
}
