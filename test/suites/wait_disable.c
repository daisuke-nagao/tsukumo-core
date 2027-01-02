/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The wait factors that tk_dis_wai() disables, and how long they last: a task
// that ends takes them with it, and what is set for a dormant task is there
// when it starts. A task that waits for a disabled factor leaves the wait, and
// what its call returns, and whether it writes its output, is checked here too:
// the PC cannot run a task on past the point where it was switched out. Every
// case ends the tasks it made.
//
// The order in which the calls check their arguments, and the state of the
// tasks around, are checked on the PC (test/host/test_wait_disable.c).

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { CHILD_PRIORITY = 2 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

static _Alignas(16) UW s_stack[256 * TEST_STACK_SCALE];

static volatile UINT s_entries;
static volatile UW s_mask_at_entry;

// A dormant task that runs as soon as the case starts it, and has ended when
// tk_sta_tsk() returns.
static ID create_child(void (*entry)(INT, void *)) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)entry,
                                     .itskpri = CHILD_PRIORITY,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static void check_own_mask_and_end(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTSK own;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &own));
  TEST_ASSERT_EQUAL_UINT32(TTW_SLP | TTX_SVC, own.waitmask);
  ++s_entries;
}

static void tk_sta_tsk_starts_task_with_wait_mask_set_while_dormant(void) {
  s_entries = 0;
  const ID id = create_child(check_own_mask_and_end);
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(id, TTW_SLP | TTX_SVC));

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

  TEST_ASSERT_EQUAL_UINT(1, s_entries);
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

// Records the mask it starts with, disables two factors for itself, and returns
// through the ra that tk_sta_tsk() set, which is tk_ext_tsk().
static void disable_own_waits_and_end(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTSK own;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &own));
  s_mask_at_entry = own.waitmask;
  TEST_ASSERT_EQUAL_INT(0, tk_dis_wai(TSK_SELF, TTW_SEM | TTX_SVC));
  ++s_entries;
}

static void tk_ext_tsk_clears_wait_mask_of_ending_task(void) {
  enum { RUNS = 2 };
  s_entries = 0;
  const ID id = create_child(disable_own_waits_and_end);
  for (UINT run = 1; run <= RUNS; ++run) {
    s_mask_at_entry = TTW_FLG; // The child writes it, and it must be 0.

    TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

    TEST_ASSERT_EQUAL_UINT(run, s_entries);
    TEST_ASSERT_EQUAL_UINT32(0, s_mask_at_entry);
    T_RTSK ended;
    TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &ended));
    TEST_ASSERT_EQUAL_UINT(TTS_DMT, ended.tskstat);
    TEST_ASSERT_EQUAL_UINT32(0, ended.waitmask);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

// Tasks that wait. A child that outranks the case makes a wait call and records
// what it returns. The call has a time limit, so that a wait that nothing ends
// fails an assert and does not hang the suite.
enum { WAIT_LIMIT_MS = 2000, MBF_MESSAGE_BYTES = 4 };

// The result of a call that has not returned.
enum { RESULT_UNSET = 0x7fffffff };

static const UINT PATTERN_SENTINEL = 0xdeadbeefU;

static volatile ER s_result;
static ID s_semid;
static ID s_flgid;
static ID s_mbxid;
static ID s_mtxid;
static ID s_mbfid;
static ID s_mpfid;
static ID s_mplid;
static UINT s_pattern;
static T_MSG *s_message;
static T_MSG s_sentinel;
static void *s_block;
static UB s_no_block;
static _Alignas(16) UB s_mpf_buffer[sizeof(void *)];
enum { MPL_BLOCK_BYTES = 8 };
static _Alignas(16) UB s_mpl_buffer[256];
static CONST UB s_mbf_message[MBF_MESSAGE_BYTES] = {1, 2, 3, 4};
static UB s_mbf_received[MBF_MESSAGE_BYTES];

static ER call_slp(void) { return tk_slp_tsk(WAIT_LIMIT_MS); }
static ER call_dly(void) { return tk_dly_tsk(WAIT_LIMIT_MS); }
static ER call_sem(void) { return tk_wai_sem(s_semid, 1, WAIT_LIMIT_MS); }
static ER call_flg(void) {
  return tk_wai_flg(s_flgid, 0x1, TWF_ORW, &s_pattern, WAIT_LIMIT_MS);
}
static ER call_mbx(void) {
  return tk_rcv_mbx(s_mbxid, &s_message, WAIT_LIMIT_MS);
}
static ER call_mtx(void) { return tk_loc_mtx(s_mtxid, WAIT_LIMIT_MS); }
static ER call_smbf(void) {
  return tk_snd_mbf(s_mbfid, s_mbf_message, MBF_MESSAGE_BYTES, WAIT_LIMIT_MS);
}
static ER call_rmbf(void) {
  return tk_rcv_mbf(s_mbfid, s_mbf_received, WAIT_LIMIT_MS);
}
static ER call_mpf(void) {
  return tk_get_mpf(s_mpfid, &s_block, WAIT_LIMIT_MS);
}
static ER call_mpl(void) {
  return tk_get_mpl(s_mplid, MPL_BLOCK_BYTES, &s_block, WAIT_LIMIT_MS);
}
static ER call_tev(void) { return tk_wai_tev(0x1, WAIT_LIMIT_MS); }

// The objects are made so that a call waits at once. Each one starts with its
// output set to a value that no wait gives.
static void make_sem(void) {
  s_semid =
      tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_semid);
}
static void destroy_sem(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_sem(s_semid)); }
static void make_flg(void) {
  s_pattern = PATTERN_SENTINEL;
  s_flgid = tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WMUL, .iflgptn = 0});
  TEST_ASSERT_GREATER_THAN(0, s_flgid);
}
static void destroy_flg(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_flg(s_flgid)); }
static void make_mbx(void) {
  s_message = &s_sentinel;
  s_mbxid = test_create_mailbox(TA_TFIFO | TA_MFIFO);
}
static void destroy_mbx(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_mbx(s_mbxid)); }
static void make_mtx(void) {
  s_mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, s_mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(s_mtxid, TMO_POL)); // The case holds it.
}
static void destroy_mtx(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(s_mtxid)); }
static void make_mbf(void) {
  // No ring: a send and a receive wait for each other.
  s_mbfid = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                                 .bufsz = 0,
                                 .maxmsz = MBF_MESSAGE_BYTES});
  TEST_ASSERT_GREATER_THAN(0, s_mbfid);
}
static void destroy_mbf(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_mbf(s_mbfid)); }
static void make_mpf(void) {
  s_block = &s_no_block;
  s_mpfid = tk_cre_mpf(&(T_CMPF){.mpfatr = TA_TFIFO | TA_USERBUF,
                                 .mpfcnt = 1,
                                 .blfsz = sizeof(s_mpf_buffer),
                                 .bufptr = s_mpf_buffer});
  TEST_ASSERT_GREATER_THAN(0, s_mpfid);
  // The case takes the one block.
  void *taken;
  TEST_ASSERT_EQUAL(E_OK, tk_get_mpf(s_mpfid, &taken, TMO_POL));
}
static void destroy_mpf(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_mpf(s_mpfid)); }
static void make_mpl(void) {
  s_block = &s_no_block;
  s_mplid = tk_cre_mpl(&(T_CMPL){.mplatr = TA_TFIFO | TA_USERBUF,
                                 .mplsz = sizeof(s_mpl_buffer),
                                 .bufptr = s_mpl_buffer});
  TEST_ASSERT_GREATER_THAN(0, s_mplid);
  // The case takes every block. How many there are depends on the method of
  // TKM_MPL_ALLOCATOR.
  ER ercd = E_OK;
  while (ercd == E_OK) {
    void *taken;
    ercd = tk_get_mpl(s_mplid, MPL_BLOCK_BYTES, &taken, TMO_POL);
  }
  TEST_ASSERT_EQUAL(E_TMOUT, ercd);
}
static void destroy_mpl(void) { TEST_ASSERT_EQUAL(E_OK, tk_del_mpl(s_mplid)); }

static BOOL flg_untouched(void) { return s_pattern == PATTERN_SENTINEL; }
static BOOL mbx_untouched(void) { return s_message == &s_sentinel; }
static BOOL block_untouched(void) { return s_block == &s_no_block; }

typedef struct {
  const char *name;
  UW factor;        // What the call waits for.
  ER (*call)(void); // It waits once make() has run.
  void (*make)(void);
  void (*destroy)(void);
  // Whether the call left its output as it was, or NULL for a call that has
  // none.
  BOOL (*untouched)(void);
} wait_row_t;

enum {
  ROW_SLP,
  ROW_DLY,
  ROW_SEM,
  ROW_FLG,
  ROW_MBX,
  ROW_MTX,
  ROW_SMBF,
  ROW_RMBF,
  ROW_MPF,
  ROW_MPL,
  ROW_TEV
};

// Not const: test_spawn() takes a row as its argument, as a void *.
static wait_row_t s_rows[] = {
    [ROW_SLP] = {"tk_slp_tsk", TTW_SLP, call_slp, NULL, NULL, NULL},
    [ROW_DLY] = {"tk_dly_tsk", TTW_DLY, call_dly, NULL, NULL, NULL},
    [ROW_SEM] = {"tk_wai_sem", TTW_SEM, call_sem, make_sem, destroy_sem, NULL},
    [ROW_FLG] = {"tk_wai_flg", TTW_FLG, call_flg, make_flg, destroy_flg,
                 flg_untouched},
    [ROW_MBX] = {"tk_rcv_mbx", TTW_MBX, call_mbx, make_mbx, destroy_mbx,
                 mbx_untouched},
    [ROW_MTX] = {"tk_loc_mtx", TTW_MTX, call_mtx, make_mtx, destroy_mtx, NULL},
    [ROW_SMBF] = {"tk_snd_mbf", TTW_SMBF, call_smbf, make_mbf, destroy_mbf,
                  NULL},
    [ROW_RMBF] = {"tk_rcv_mbf", TTW_RMBF, call_rmbf, make_mbf, destroy_mbf,
                  NULL},
    [ROW_MPF] = {"tk_get_mpf", TTW_MPF, call_mpf, make_mpf, destroy_mpf,
                 block_untouched},
    [ROW_MPL] = {"tk_get_mpl", TTW_MPL, call_mpl, make_mpl, destroy_mpl,
                 block_untouched},
    [ROW_TEV] = {"tk_wai_tev", TTW_EV1, call_tev, NULL, NULL, NULL},
};

// A child only records: an assert in it could leave the case with a task that
// waits.
static void call_and_record(void *arg) {
  const wait_row_t *row = arg;
  s_result = row->call();
  test_checkpoint();
}

// The child outranks the case, so it waits before test_spawn() returns and has
// run on before tk_dis_wai() returns: what the case reads then is what the
// child saw. A row cleans up before it asserts, as the object that goes ends
// the wait of a task that was not released.
static void tk_dis_wai_ends_wait_of_each_wait_call_with_e_diswai(void) {
  for (UINT i = 0; i < sizeof(s_rows) / sizeof(s_rows[0]); ++i) {
    wait_row_t *row = &s_rows[i];
    s_result = RESULT_UNSET;
    if (row->make != NULL) {
      row->make();
    }
    const ID child = test_spawn(call_and_record, CHILD_PRIORITY, row);
    T_RTSK waiting;
    const ER referred = tk_ref_tsk(child, &waiting);
    const ER before = s_result;

    const INT released = tk_dis_wai(child, row->factor);

    const ER after = s_result;
    const BOOL untouched = row->untouched == NULL || row->untouched();
    if (row->destroy != NULL) {
      row->destroy();
    }
    test_join_expect(i + 1);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, referred, row->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, waiting.tskstat, row->name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(row->factor, waiting.tskwait, row->name);
    TEST_ASSERT_EQUAL_MESSAGE(RESULT_UNSET, before, row->name);
    TEST_ASSERT_EQUAL_MESSAGE(0, released, row->name);
    TEST_ASSERT_EQUAL_MESSAGE(E_DISWAI, after, row->name);
    TEST_ASSERT_TRUE_MESSAGE(untouched, row->name);
  }
}

// A wait that tk_dis_wai() does not end goes on, and the task gets what it
// waited for.
static void
tk_dis_wai_leaves_wait_for_other_factor_or_object_made_with_ta_nodiswai(void) {
  static const struct {
    const char *name;
    ATR sematr;
    BOOL other_factors; // Disable every factor but TTW_SEM, and TTX_SVC.
    UINT tskstat;       // What tk_ref_tsk() says of the task that waits.
  } ROWS[] = {
      {"another factor", TA_TFIFO, TRUE, TTS_WAI},
      {"an object made with TA_NODISWAI", TA_TFIFO | TA_NODISWAI, FALSE,
       TTS_WAI | TTS_NODISWAI},
  };
  for (UINT i = 0; i < sizeof(ROWS) / sizeof(ROWS[0]); ++i) {
    const UW waitmask = ROWS[i].other_factors
                            ? TTW_SLP | TTW_DLY | TTW_FLG | TTW_MBX | TTW_MTX |
                                  TTW_SMBF | TTW_RMBF | TTX_SVC
                            : TTW_SEM;
    s_result = RESULT_UNSET;
    s_semid = tk_cre_sem(
        &(T_CSEM){.sematr = ROWS[i].sematr, .isemcnt = 0, .maxsem = 1});
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, s_semid, ROWS[i].name);
    const ID child =
        test_spawn(call_and_record, CHILD_PRIORITY, &s_rows[ROW_SEM]);
    T_RTSK waiting;
    const ER referred = tk_ref_tsk(child, &waiting);

    const INT still_waits = tk_dis_wai(child, waitmask);

    const ER while_waiting = s_result;
    T_RTSK waiting_after;
    const ER referred_after = tk_ref_tsk(child, &waiting_after);
    const ER signalled = tk_sig_sem(s_semid, 1);
    const ER after_signal = s_result;
    const ER deleted = tk_del_sem(s_semid);
    test_join_expect(i + 1);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, referred, ROWS[i].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(ROWS[i].tskstat, waiting.tskstat,
                                  ROWS[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(TTW_SEM, still_waits, ROWS[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(RESULT_UNSET, while_waiting, ROWS[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, referred_after, ROWS[i].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(ROWS[i].tskstat, waiting_after.tskstat,
                                  ROWS[i].name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(waitmask, waiting_after.waitmask,
                                    ROWS[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, signalled, ROWS[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, after_signal, ROWS[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, deleted, ROWS[i].name);
  }
}

// A task that waits and is suspended is released into the suspended state: it
// runs on, and sees E_DISWAI, only when it is resumed.
static void
tk_dis_wai_leaves_released_task_suspended_if_it_was_suspended(void) {
  s_result = RESULT_UNSET;
  const ID child =
      test_spawn(call_and_record, CHILD_PRIORITY, &s_rows[ROW_SLP]);
  const ER suspended = tk_sus_tsk(child);
  T_RTSK waiting;
  const ER referred = tk_ref_tsk(child, &waiting);

  const INT released = tk_dis_wai(child, TTW_SLP);

  const ER while_suspended = s_result;
  T_RTSK after;
  const ER referred_after = tk_ref_tsk(child, &after);
  const ER resumed = tk_rsm_tsk(child);
  const ER after_resume = s_result;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, suspended);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX(TTS_WAS, waiting.tskstat);
  TEST_ASSERT_EQUAL(0, released);
  TEST_ASSERT_EQUAL(RESULT_UNSET, while_suspended);
  TEST_ASSERT_EQUAL(E_OK, referred_after);
  TEST_ASSERT_EQUAL_HEX(TTS_SUS, after.tskstat);
  TEST_ASSERT_EQUAL(E_OK, resumed);
  TEST_ASSERT_EQUAL(E_DISWAI, after_resume);
}

static const test_case_t s_cases[] = {
    CASE(tk_sta_tsk_starts_task_with_wait_mask_set_while_dormant),
    CASE(tk_ext_tsk_clears_wait_mask_of_ending_task),
    CASE(tk_dis_wai_ends_wait_of_each_wait_call_with_e_diswai),
    CASE(
        tk_dis_wai_leaves_wait_for_other_factor_or_object_made_with_ta_nodiswai),
    CASE(tk_dis_wai_leaves_released_task_suspended_if_it_was_suspended),
};

TEST_SUITE_MAIN("wait-disable", s_cases, 5000)
