/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The debugger's ID lists: td_lst_tsk() and its ten siblings give the IDs of
// the objects that exist, in ascending order. The tests make objects with the
// calls an application uses and read the lists as a debugger does.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { MAX_LIST = 40, SENTINEL = 0x7777 };
_Static_assert(CFN_MAX_TSKID < MAX_LIST && CFN_MAX_SEMID < MAX_LIST &&
                   CFN_MAX_FLGID < MAX_LIST && CFN_MAX_MBXID < MAX_LIST &&
                   CFN_MAX_MTXID < MAX_LIST && CFN_MAX_MBFID < MAX_LIST &&
                   CFN_MAX_MPFID < MAX_LIST && CFN_MAX_MPLID < MAX_LIST &&
                   CFN_MAX_CYCID < MAX_LIST && CFN_MAX_ALMID < MAX_LIST &&
                   CFN_MAX_SSYID < MAX_LIST,
               "the lists of the tests must hold a full table");

static _Alignas(16) UW s_stacks[CFN_MAX_TSKID][64];
static _Alignas(16) unsigned char s_mbf[CFN_MAX_MBFID][64];
static _Alignas(16) unsigned char s_mpf[CFN_MAX_MPFID][64];
static _Alignas(16) unsigned char s_mpl[CFN_MAX_MPLID][256];

static void task_entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}
static void handler(void *exinf) { (void)exinf; }

// One kind of object: the list call, how to make the index-th object (its ID,
// or an error), how to delete it, and how many the table holds.
typedef struct {
  const char *name;
  INT (*list)(ID[], INT);
  ID (*create)(UINT index);
  ER (*remove)(ID);
  UINT limit;
} kind_t;

static ID create_tsk(UINT i) {
  return tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF,
                              .task = (FP)task_entry,
                              .itskpri = HOST_LOW_PRIORITY,
                              .stksz = sizeof s_stacks[i],
                              .bufptr = s_stacks[i]});
}
static ID create_sem(UINT i) {
  (void)i;
  return tk_cre_sem(&(T_CSEM){.sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
}
static ID create_flg(UINT i) {
  (void)i;
  return tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO});
}
static ID create_mbx(UINT i) {
  (void)i;
  return tk_cre_mbx(&(T_CMBX){.mbxatr = TA_TFIFO | TA_MFIFO});
}
static ID create_mtx(UINT i) {
  (void)i;
  return tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
}
static ID create_mbf(UINT i) {
  return tk_cre_mbf(&(T_CMBF){.mbfatr = TA_USERBUF | TA_TFIFO,
                              .bufsz = sizeof s_mbf[i],
                              .maxmsz = 16,
                              .bufptr = s_mbf[i]});
}
static ID create_mpf(UINT i) {
  return tk_cre_mpf(&(T_CMPF){.mpfatr = TA_USERBUF | TA_TFIFO,
                              .mpfcnt = 2,
                              .blfsz = 16,
                              .bufptr = s_mpf[i]});
}
static ID create_mpl(UINT i) {
  return tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF | TA_TFIFO,
                              .mplsz = sizeof s_mpl[i],
                              .bufptr = s_mpl[i]});
}
static ID create_cyc(UINT i) {
  (void)i;
  return tk_cre_cyc(
      &(T_CCYC){.cycatr = TA_HLNG, .cychdr = (FP)handler, .cyctim = 10});
}
static ID create_alm(UINT i) {
  (void)i;
  return tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)handler});
}
static ID create_ssy(UINT i) {
  const ID ssid = (ID)(i + 1);
  const ER ercd = tk_def_ssy(ssid, &(T_DSSY){.ssypri = 1});
  return ercd == E_OK ? ssid : ercd;
}
static ER remove_ssy(ID ssid) { return tk_def_ssy(ssid, NULL); }

static const kind_t kinds[] = {
    {"td_lst_tsk", td_lst_tsk, create_tsk, tk_del_tsk, CFN_MAX_TSKID},
    {"td_lst_sem", td_lst_sem, create_sem, tk_del_sem, CFN_MAX_SEMID},
    {"td_lst_flg", td_lst_flg, create_flg, tk_del_flg, CFN_MAX_FLGID},
    {"td_lst_mbx", td_lst_mbx, create_mbx, tk_del_mbx, CFN_MAX_MBXID},
    {"td_lst_mtx", td_lst_mtx, create_mtx, tk_del_mtx, CFN_MAX_MTXID},
    {"td_lst_mbf", td_lst_mbf, create_mbf, tk_del_mbf, CFN_MAX_MBFID},
    {"td_lst_mpf", td_lst_mpf, create_mpf, tk_del_mpf, CFN_MAX_MPFID},
    {"td_lst_mpl", td_lst_mpl, create_mpl, tk_del_mpl, CFN_MAX_MPLID},
    {"td_lst_cyc", td_lst_cyc, create_cyc, tk_del_cyc, CFN_MAX_CYCID},
    {"td_lst_alm", td_lst_alm, create_alm, tk_del_alm, CFN_MAX_ALMID},
    {"td_lst_ssy", td_lst_ssy, create_ssy, remove_ssy, CFN_MAX_SSYID},
};

// A task to call from, which is also the one task that exists.
static void setup(void) {
  host_reset();
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static INT list_all(const kind_t *kind, ID ids[MAX_LIST]) {
  const INT count = kind->list(ids, MAX_LIST);
  TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(0, count, kind->name);
  TEST_ASSERT_LESS_OR_EQUAL_MESSAGE(MAX_LIST, count, kind->name);
  for (INT i = 0; i < count; ++i) {
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(1, ids[i], kind->name);
    TEST_ASSERT_LESS_OR_EQUAL_MESSAGE((ID)kind->limit, ids[i], kind->name);
  }
  return count;
}

// The IDs of the list that kind must give: those of before and of made, in
// ascending order, each once.
static INT expected_ids(const ID *before, INT nbefore, const ID *made,
                        INT nmade, ID ids[MAX_LIST]) {
  BOOL present[MAX_LIST + 1] = {FALSE};
  for (INT i = 0; i < nbefore; ++i) {
    present[before[i]] = TRUE;
  }
  for (INT i = 0; i < nmade; ++i) {
    present[made[i]] = TRUE;
  }
  INT count = 0;
  for (ID id = 1; id <= MAX_LIST; ++id) {
    if (present[id]) {
      ids[count++] = id;
    }
  }
  return count;
}

static void expect_list(const kind_t *kind, const ID *expected, INT count,
                        const char *when) {
  char where[96];
  snprintf(where, sizeof where, "%s, %s", kind->name, when);
  ID ids[MAX_LIST];
  TEST_ASSERT_EQUAL_INT_MESSAGE(count, list_all(kind, ids), where);
  for (INT i = 0; i < count; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected[i], ids[i], where);
  }
}

// A list holds the IDs of the objects that exist, once each and in ascending
// order, and loses one when its object is deleted.
static void test_a_list_holds_the_IDs_of_the_objects_that_exist_in_order(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    ID before[MAX_LIST];
    const INT nbefore = list_all(kind, before);

    ID made[3];
    for (UINT i = 0; i < 3; ++i) {
      made[i] = kind->create(i);
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, made[i], kind->name);
    }
    ID expected[MAX_LIST];
    INT count = expected_ids(before, nbefore, made, 3, expected);
    TEST_ASSERT_EQUAL_INT_MESSAGE(nbefore + 3, count, kind->name);
    expect_list(kind, expected, count, "after three are made");

    // The middle one by ID, so that a list that drops the last or the first
    // entry shows.
    ID lowest = made[0], highest = made[0];
    for (UINT i = 1; i < 3; ++i) {
      lowest = made[i] < lowest ? made[i] : lowest;
      highest = made[i] > highest ? made[i] : highest;
    }
    const ID gone = made[0] + made[1] + made[2] - lowest - highest;
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, kind->remove(gone), kind->name);
    ID rest[2];
    INT nrest = 0;
    for (UINT i = 0; i < 3; ++i) {
      if (made[i] != gone) {
        rest[nrest++] = made[i];
      }
    }
    count = expected_ids(before, nbefore, rest, nrest, expected);
    expect_list(kind, expected, count, "after one is deleted");
    host_check_kernel_state();
  }
}

// The count is that of the objects that exist, not the number of entries the
// caller has room for; when the table is full, the list is the whole table.
static void test_a_full_table_is_listed_whole(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    for (UINT i = 0; i < kind->limit; ++i) {
      if (kind->create(i) < 0) {
        break;
      }
    }
    ID ids[MAX_LIST];
    TEST_ASSERT_EQUAL_INT_MESSAGE((INT)kind->limit, list_all(kind, ids),
                                  kind->name);
    for (UINT i = 0; i < kind->limit; ++i) {
      TEST_ASSERT_EQUAL_INT_MESSAGE((ID)(i + 1), ids[i], kind->name);
    }
    host_check_kernel_state();
  }
}

// A list too short for the objects gets the first IDs, and the call returns
// the number of objects that exist so that the caller can tell: it writes no
// entry past nent, and none at all for a nent of 0 or less.
static void test_a_short_list_gets_the_first_IDs_and_the_full_count(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    for (UINT i = 0; i < 3; ++i) {
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, kind->create(i), kind->name);
    }
    ID all[MAX_LIST];
    const INT total = list_all(kind, all);
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(3, total, kind->name);

    const INT nents[] = {INT_MIN, -1, 0, 1, total - 1, total, total + 3};
    for (UINT n = 0; n < HOST_COUNT(nents); ++n) {
      char where[96];
      snprintf(where, sizeof where, "%s, nent %d", kind->name, (int)nents[n]);
      ID out[MAX_LIST];
      for (INT i = 0; i < MAX_LIST; ++i) {
        out[i] = SENTINEL;
      }
      TEST_ASSERT_EQUAL_INT_MESSAGE(total, kind->list(out, nents[n]), where);
      const INT written =
          nents[n] < 0 ? 0 : (nents[n] < total ? nents[n] : total);
      for (INT i = 0; i < MAX_LIST; ++i) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(i < written ? all[i] : SENTINEL, out[i],
                                      where);
      }
    }
    host_check_kernel_state();
  }
}

// A NULL list is a request for the count when there is no room for an entry,
// and a bad pointer when there is; neither changes the kernel.
static void test_a_null_list_is_refused_only_when_it_is_given_room(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    for (UINT i = 0; i < 3; ++i) {
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, kind->create(i), kind->name);
    }
    ID all[MAX_LIST];
    const INT total = list_all(kind, all);
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(3, total, kind->name);
    host_snapshot_t before;
    host_take_snapshot(&before);

    TEST_ASSERT_EQUAL_INT_MESSAGE(total, kind->list(NULL, 0), kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(total, kind->list(NULL, -5), kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, kind->list(NULL, 1), kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, kind->list(NULL, INT_MAX), kind->name);

    host_assert_unchanged(&before, kind->name);
    host_check_kernel_state();
  }
}

// A task is listed in every state it can be in, not only the one a created task
// starts in.
static void test_td_lst_tsk_lists_a_task_in_every_state(void) {
  host_reset();
  const host_scene_t scene = host_build_scene(HOST_CALLER_TASK);
  ID ids[MAX_LIST];
  const INT count = td_lst_tsk(ids, MAX_LIST);
  const ID expected[] = {scene.running, scene.ready, scene.waiting,
                         scene.dormant};
  for (UINT i = 0; i < HOST_COUNT(expected); ++i) {
    BOOL found = FALSE;
    for (INT j = 0; j < count; ++j) {
      found = found || ids[j] == expected[i];
    }
    TEST_ASSERT_TRUE_MESSAGE(found, "a task of each state is listed");
  }
  TEST_ASSERT_EQUAL_INT(HOST_COUNT(expected), count);
  host_check_kernel_state();
}

// A debugger calls the lists from a task, from an ISR, and with interrupts
// disabled: they give the same list, change nothing and leave the interrupt
// state as they found it.
static void
test_a_list_is_the_same_from_every_context_and_changes_nothing(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    for (UINT i = 0; i < 2; ++i) {
      TEST_ASSERT_GREATER_THAN_MESSAGE(0, kind->create(i), kind->name);
    }
    ID all[MAX_LIST];
    const INT total = list_all(kind, all);

    for (UINT context = 0; context < 4; ++context) {
      const BOOL in_isr = (context & 1U) != 0;
      const BOOL off = (context & 2U) != 0;
      char where[96];
      snprintf(where, sizeof where, "%s, %s, interrupts %s", kind->name,
               in_isr ? "an ISR" : "a task", off ? "off" : "on");
      host_snapshot_t before;
      host_take_snapshot(&before);
      ID out[MAX_LIST];
      memset(out, 0, sizeof out);

      const host_context_t entered = host_enter(in_isr, off);
      const INT count = kind->list(out, MAX_LIST);
      const BOOL enabled = host_interrupts_enabled();
      const BOOL still_in_isr = tkmc_in_isr();
      host_leave(entered);

      TEST_ASSERT_EQUAL_MESSAGE(!off, enabled, where);
      TEST_ASSERT_EQUAL_MESSAGE(in_isr, still_in_isr, where);
      TEST_ASSERT_EQUAL_INT_MESSAGE(total, count, where);
      TEST_ASSERT_EQUAL_INT_ARRAY_MESSAGE(all, out, total, where);
      host_assert_unchanged(&before, where);
    }
    host_check_kernel_state();
  }
}

void run_dbgspt_list_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_list_holds_the_IDs_of_the_objects_that_exist_in_order);
  RUN_TEST(test_a_full_table_is_listed_whole);
  RUN_TEST(test_a_short_list_gets_the_first_IDs_and_the_full_count);
  RUN_TEST(test_a_null_list_is_refused_only_when_it_is_given_room);
  RUN_TEST(test_td_lst_tsk_lists_a_task_in_every_state);
  RUN_TEST(test_a_list_is_the_same_from_every_context_and_changes_nothing);
}
