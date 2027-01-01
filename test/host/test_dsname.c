/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The DS object names with TKM_USE_DSNAME set to 1. test_dbgspt_name.c has the
// calls of a kernel without names, which is the default.

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

// The order of the fields is the specification's. A designated initializer
// compiles with any other.
_Static_assert(offsetof(T_CTSK, stksz) < offsetof(T_CTSK, dsname) &&
                   offsetof(T_CTSK, dsname) < offsetof(T_CTSK, bufptr),
               "dsname is not between stksz and bufptr");
_Static_assert(offsetof(T_CMBF, maxmsz) < offsetof(T_CMBF, dsname) &&
                   offsetof(T_CMBF, dsname) < offsetof(T_CMBF, bufptr) &&
                   offsetof(T_CMPF, blfsz) < offsetof(T_CMPF, dsname) &&
                   offsetof(T_CMPF, dsname) < offsetof(T_CMPF, bufptr) &&
                   offsetof(T_CMPL, mplsz) < offsetof(T_CMPL, dsname) &&
                   offsetof(T_CMPL, dsname) < offsetof(T_CMPL, bufptr),
               "dsname is not before bufptr");
_Static_assert(offsetof(T_CSEM, maxsem) < offsetof(T_CSEM, dsname) &&
                   offsetof(T_CFLG, iflgptn) < offsetof(T_CFLG, dsname) &&
                   offsetof(T_CMBX, mbxatr) < offsetof(T_CMBX, dsname) &&
                   offsetof(T_CMTX, ceilpri) < offsetof(T_CMTX, dsname) &&
                   offsetof(T_CCYC, cycphs) < offsetof(T_CCYC, dsname) &&
                   offsetof(T_CCYC_U, cycphs_u) < offsetof(T_CCYC_U, dsname) &&
                   offsetof(T_CALM, almhdr) < offsetof(T_CALM, dsname),
               "dsname is not the last field");

enum { SENTINEL = 0xa5 };

// What td_ref_dsname() writes, 9 bytes, and one byte that it must not touch.
typedef struct {
  UB text[9];
  UB after;
} name_area_t;

static const UB s_eight[8] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'};

void setUp(void) { host_reset(); }
void tearDown(void) {}

static void entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

// No task of these tests runs, so they can share the stack.
static UB s_stack[1024] __attribute__((aligned(16)));

// Puts name, which has 8 bytes or fewer with a '\0' at the end, in a packet.
// The kernel must not copy what comes after the end.
static void put_name(UB dsname[8], const UB *name) {
  memset(dsname, SENTINEL, 8);
  for (UINT i = 0; i < 8; ++i) {
    dsname[i] = name[i];
    if (name[i] == '\0') {
      break;
    }
  }
}

static ID create_task(ATR attribute, const UB *name) {
  T_CTSK packet = {.tskatr = TA_HLNG | TA_USERBUF | attribute,
                   .task = (FP)entry,
                   .itskpri = HOST_HIGH_PRIORITY,
                   .stksz = sizeof s_stack,
                   .bufptr = s_stack};
  put_name(packet.dsname, name);
  const ID id = tk_cre_tsk(&packet);
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

static ID create_semaphore(ATR attribute, const UB *name) {
  T_CSEM packet = {.sematr = attribute, .isemcnt = 1, .maxsem = 1};
  put_name(packet.dsname, name);
  return tk_cre_sem(&packet);
}

static ID create_event_flag(ATR attribute, const UB *name) {
  T_CFLG packet = {.flgatr = attribute};
  put_name(packet.dsname, name);
  return tk_cre_flg(&packet);
}

static ID create_mailbox(ATR attribute, const UB *name) {
  T_CMBX packet = {.mbxatr = attribute};
  put_name(packet.dsname, name);
  return tk_cre_mbx(&packet);
}

static ID create_mutex(ATR attribute, const UB *name) {
  T_CMTX packet = {.mtxatr = attribute};
  put_name(packet.dsname, name);
  return tk_cre_mtx(&packet);
}

// No test puts data in these objects at the same time, so they can share the
// buffer.
static UB s_buffer[64] __attribute__((aligned(16)));

static ID create_message_buffer(ATR attribute, const UB *name) {
  T_CMBF packet = {.mbfatr = TA_USERBUF | attribute,
                   .bufsz = sizeof s_buffer,
                   .maxmsz = 8,
                   .bufptr = s_buffer};
  put_name(packet.dsname, name);
  return tk_cre_mbf(&packet);
}

static ID create_fixed_size_pool(ATR attribute, const UB *name) {
  T_CMPF packet = {.mpfatr = TA_USERBUF | attribute,
                   .mpfcnt = 2,
                   .blfsz = sizeof s_buffer / 2,
                   .bufptr = s_buffer};
  put_name(packet.dsname, name);
  return tk_cre_mpf(&packet);
}

static ID create_variable_size_pool(ATR attribute, const UB *name) {
  T_CMPL packet = {.mplatr = TA_USERBUF | attribute,
                   .mplsz = sizeof s_buffer,
                   .bufptr = s_buffer};
  put_name(packet.dsname, name);
  return tk_cre_mpl(&packet);
}

static void handler(void *exinf) { (void)exinf; }

static ID create_cyclic_handler(ATR attribute, const UB *name) {
  T_CCYC packet = {
      .cycatr = TA_HLNG | attribute, .cychdr = (FP)handler, .cyctim = 10};
  put_name(packet.dsname, name);
  return tk_cre_cyc(&packet);
}

static ID create_cyclic_handler_us(ATR attribute, const UB *name) {
  T_CCYC_U packet = {
      .cycatr = TA_HLNG | attribute, .cychdr = (FP)handler, .cyctim_u = 10000};
  put_name(packet.dsname, name);
  return tk_cre_cyc_u(&packet);
}

static ID create_alarm_handler(ATR attribute, const UB *name) {
  T_CALM packet = {.almatr = TA_HLNG | attribute, .almhdr = (FP)handler};
  put_name(packet.dsname, name);
  return tk_cre_alm(&packet);
}

// Every kind of object that can have a name, and every call that creates it.
static const struct {
  UINT type;
  ID max;
  ID (*create)(ATR attribute, const UB *name);
  ER (*delete)(ID id);
} s_kinds[] = {
    {TN_TSK, CFN_MAX_TSKID, create_task, tk_del_tsk},
    {TN_SEM, CFN_MAX_SEMID, create_semaphore, tk_del_sem},
    {TN_FLG, CFN_MAX_FLGID, create_event_flag, tk_del_flg},
    {TN_MBX, CFN_MAX_MBXID, create_mailbox, tk_del_mbx},
    {TN_MTX, CFN_MAX_MTXID, create_mutex, tk_del_mtx},
    {TN_MBF, CFN_MAX_MBFID, create_message_buffer, tk_del_mbf},
    {TN_MPF, CFN_MAX_MPFID, create_fixed_size_pool, tk_del_mpf},
    {TN_MPL, CFN_MAX_MPLID, create_variable_size_pool, tk_del_mpl},
    {TN_CYC, CFN_MAX_CYCID, create_cyclic_handler, tk_del_cyc},
    {TN_CYC, CFN_MAX_CYCID, create_cyclic_handler_us, tk_del_cyc},
    {TN_ALM, CFN_MAX_ALMID, create_alarm_handler, tk_del_alm},
};

static void check_name(UINT type, ID id, const UB *expected) {
  char where[64];
  snprintf(where, sizeof where, "type %u, ID %d", (unsigned)type, (int)id);
  name_area_t area;
  memset(&area, SENTINEL, sizeof area);
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, td_ref_dsname(type, id, area.text),
                                where);
  UB padded[sizeof area.text] = {0};
  for (UINT i = 0; i < 8 && expected[i] != '\0'; ++i) {
    padded[i] = expected[i];
  }
  TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(padded, area.text, sizeof padded, where);
  TEST_ASSERT_EQUAL_HEX8_MESSAGE(SENTINEL, area.after, where);
}

// Both calls give error, and change neither the area of the caller nor the
// kernel.
static void check_refused(ER error, UINT type, ID id) {
  char where[64];
  snprintf(where, sizeof where, "type %u, ID %d", (unsigned)type, (int)id);
  host_snapshot_t before;
  host_take_snapshot(&before);
  name_area_t area;
  memset(&area, SENTINEL, sizeof area);
  TEST_ASSERT_EQUAL_INT_MESSAGE(error, td_ref_dsname(type, id, area.text),
                                where);
  TEST_ASSERT_EACH_EQUAL_HEX8_MESSAGE(SENTINEL, &area, sizeof area, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(error, td_set_dsname(type, id, s_eight), where);
  host_assert_unchanged(&before, where);
}

static void check_refused_without_name(ER error, UINT type, ID id) {
  char where[64];
  snprintf(where, sizeof where, "type %u, ID %d", (unsigned)type, (int)id);
  TEST_ASSERT_EQUAL_INT_MESSAGE(error, td_ref_dsname(type, id, NULL), where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(error, td_set_dsname(type, id, NULL), where);
}

static void
test_the_name_calls_read_and_change_the_name_of_every_kind_of_object(void) {
  for (UINT k = 0; k < HOST_COUNT(s_kinds); ++k) {
    // The objects of each kind have names of their own.
    const UB names[][8] = {{'a', (UB)('0' + k)}, "b", "c"};
    const ID first = s_kinds[k].create(TA_DSNAME, names[0]);
    const ID second = s_kinds[k].create(TA_DSNAME, names[1]);
    check_name(s_kinds[k].type, first, names[0]);
    check_name(s_kinds[k].type, second, names[1]);
    TEST_ASSERT_EQUAL_INT(E_OK,
                          td_set_dsname(s_kinds[k].type, first, names[2]));
    check_name(s_kinds[k].type, first, names[2]);
    check_name(s_kinds[k].type, second, names[1]);
  }
  host_check_kernel_state();
}

static void test_the_name_calls_check_every_kind_of_object_alike(void) {
  for (UINT k = 0; k < HOST_COUNT(s_kinds); ++k) {
    const UINT type = s_kinds[k].type;
    const ID max = s_kinds[k].max;
    check_refused(E_ID, type, max + 1);
    check_refused_without_name(E_ID, type, max + 1);
    check_refused(E_ID, type, -1);
    check_refused_without_name(E_PAR, type, max);
    check_refused(E_NOEXS, type, max);
    check_refused(E_OBJ, type, s_kinds[k].create(0, s_eight));
  }
}

// The ID 0 stands for the calling task, and for nothing of another kind: not
// for the object whose ID is that of the task.
static void test_zero_is_an_id_for_tasks_only(void) {
  const ID self = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(self);
  for (UINT k = 0; k < HOST_COUNT(s_kinds); ++k) {
    if (s_kinds[k].type != TN_TSK) {
      s_kinds[k].create(TA_DSNAME, s_eight);
      check_name(s_kinds[k].type, self, s_eight);
      check_refused(E_ID, s_kinds[k].type, 0);
    }
  }
}

static UINT s_deleted_kind; // In s_kinds
static ID s_deleted_id;
static void the_object_is_deleted(void) {
  TEST_ASSERT_EQUAL_INT(E_OK, s_kinds[s_deleted_kind].delete(s_deleted_id));
}

// An interrupt that arrives just before the calls disable interrupts may lead
// to the end of the object. They look for it only after that.
static void test_the_name_calls_find_the_object_with_interrupts_disabled(void) {
  for (UINT k = 0; k < HOST_COUNT(s_kinds); ++k) {
    s_deleted_kind = k;
    UB name[9];
    s_deleted_id = s_kinds[k].create(TA_DSNAME, s_eight);
    host_run_before_next_di(the_object_is_deleted);
    TEST_ASSERT_EQUAL_INT(E_NOEXS,
                          td_ref_dsname(s_kinds[k].type, s_deleted_id, name));
    s_deleted_id = s_kinds[k].create(TA_DSNAME, s_eight);
    host_run_before_next_di(the_object_is_deleted);
    TEST_ASSERT_EQUAL_INT(
        E_NOEXS, td_set_dsname(s_kinds[k].type, s_deleted_id, s_eight));
  }
  host_check_kernel_state();
}

static void
test_a_reused_id_does_not_show_the_old_name_of_any_kind_of_object(void) {
  for (UINT k = 0; k < HOST_COUNT(s_kinds); ++k) {
    const UINT type = s_kinds[k].type;
    const ID id = s_kinds[k].create(TA_DSNAME, s_eight);
    TEST_ASSERT_GREATER_THAN(0, id);
    TEST_ASSERT_EQUAL_INT(E_OK, s_kinds[k].delete(id));
    check_refused(E_NOEXS, type, id);
    // The kernel may give a free ID again only after the others.
    ID reused;
    do {
      reused = s_kinds[k].create(0, (const UB *)"");
      TEST_ASSERT_GREATER_THAN(0, reused);
    } while (reused != id);
    check_refused(E_OBJ, type, id);
  }
}

// The name does not change what the attribute says otherwise.
static void test_a_named_object_works_like_one_without_a_name(void) {
  const ID task = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(task);
  const ID semid = create_semaphore(TA_TPRI | TA_DSNAME, s_eight);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_wai_sem(semid, 1, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_TMOUT, tk_wai_sem(semid, 1, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sig_sem(semid, 1));
  check_name(TN_SEM, semid, s_eight);
  const ID mtxid = create_mutex(TA_INHERIT | TA_DSNAME, s_eight);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_loc_mtx(mtxid, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_ILUSE, tk_loc_mtx(mtxid, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_unl_mtx(mtxid));
  check_name(TN_MTX, mtxid, s_eight);
  host_check_kernel_state();
}

static void test_td_ref_dsname_reads_the_name_a_task_was_created_with(void) {
  check_name(TN_TSK, create_task(TA_DSNAME, (const UB *)"abc"),
             (const UB *)"abc");
}

static void test_td_ref_dsname_ends_a_name_of_eight_characters(void) {
  check_name(TN_TSK, create_task(TA_DSNAME, s_eight), s_eight);
}

static void test_td_set_dsname_replaces_the_whole_name(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, (const UB *)"xy"));
  check_name(TN_TSK, id, (const UB *)"xy");
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, s_eight));
  check_name(TN_TSK, id, s_eight);
}

// The AddressSanitizer stops the program if the kernel reads on.
static void test_td_set_dsname_stops_reading_at_the_end_of_the_name(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  static const UB two_bytes[2] = {'x', '\0'};
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, two_bytes));
  check_name(TN_TSK, id, two_bytes);
}

static void test_an_empty_name_is_a_name(void) {
  check_name(TN_TSK, create_task(TA_DSNAME, (const UB *)""), (const UB *)"");
}

static void test_the_name_calls_refuse_an_unknown_type(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  static const UINT types[] = {0, TN_POR, TN_ALM + 1, UINT_MAX};
  for (UINT t = 0; t < HOST_COUNT(types); ++t) {
    check_refused(E_PAR, types[t], id);
    // The type is checked before the ID.
    check_refused(E_PAR, types[t], -1);
  }
}

static void test_the_name_calls_check_the_id_before_the_name(void) {
  static const ID ids[] = {-1, CFN_MAX_TSKID + 1, INT_MIN, INT_MAX};
  for (UINT i = 0; i < HOST_COUNT(ids); ++i) {
    check_refused(E_ID, TN_TSK, ids[i]);
    check_refused_without_name(E_ID, TN_TSK, ids[i]);
  }
}

static void test_the_name_calls_refuse_a_null_name_before_a_missing_task(void) {
  check_refused_without_name(E_PAR, TN_TSK, CFN_MAX_TSKID);
  const ID id = create_task(TA_DSNAME, s_eight);
  check_refused_without_name(E_PAR, TN_TSK, id);
  check_name(TN_TSK, id, s_eight);
}

static void test_tsk_self_names_the_calling_task_only_from_a_task(void) {
  create_task(TA_DSNAME, (const UB *)"other");
  const ID self = create_task(TA_DSNAME, (const UB *)"self");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(self, 0));
  check_refused(E_ID, TN_TSK, TSK_SELF); // No task runs yet
  host_set_current(self);
  check_name(TN_TSK, TSK_SELF, (const UB *)"self");
  TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, TSK_SELF, s_eight));
  check_name(TN_TSK, self, s_eight);

  const host_context_t entered = host_enter(TRUE, TRUE);
  check_refused(E_ID, TN_TSK, TSK_SELF);
  host_leave(entered);
}

static void
test_the_name_calls_work_in_an_isr_and_with_interrupts_disabled(void) {
  const ID id = create_task(TA_DSNAME, s_eight);
  for (UINT c = 0; c < 4; ++c) {
    const UB name[] = {(UB)('0' + c), '\0'};
    const host_context_t entered = host_enter((c & 1U) != 0, (c & 2U) != 0);
    TEST_ASSERT_EQUAL_INT(E_OK, td_set_dsname(TN_TSK, id, name));
    check_name(TN_TSK, id, name);
    TEST_ASSERT_EQUAL((c & 2U) == 0, host_interrupts_enabled());
    host_leave(entered);
    host_check_kernel_state();
  }
}

// What the first call of read_own_name() got. The first cyclic handler has
// ID 1.
static ER s_own_result;
static UB s_own_name[9];
static void read_own_name(void *exinf) {
  (void)exinf;
  s_own_result = td_ref_dsname(TN_CYC, 1, s_own_name);
}

// With TA_STA and a phase of 0, tk_cre_cyc() calls the handler.
static void
test_a_cyclic_handler_that_starts_at_creation_can_read_its_name(void) {
  s_own_result = E_SYS;
  memset(s_own_name, SENTINEL, sizeof s_own_name);
  T_CCYC packet = {.cycatr = TA_HLNG | TA_STA | TA_DSNAME,
                   .cychdr = (FP)read_own_name,
                   .cyctim = 10};
  put_name(packet.dsname, s_eight);
  TEST_ASSERT_EQUAL_INT(1, tk_cre_cyc(&packet));
  TEST_ASSERT_EQUAL_INT(E_OK, s_own_result);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(s_eight, s_own_name, sizeof s_eight);
  TEST_ASSERT_EQUAL_HEX8('\0', s_own_name[8]);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  UNITY_BEGIN();
  RUN_TEST(test_td_ref_dsname_reads_the_name_a_task_was_created_with);
  RUN_TEST(test_td_ref_dsname_ends_a_name_of_eight_characters);
  RUN_TEST(test_td_set_dsname_replaces_the_whole_name);
  RUN_TEST(test_td_set_dsname_stops_reading_at_the_end_of_the_name);
  RUN_TEST(test_an_empty_name_is_a_name);
  RUN_TEST(test_the_name_calls_refuse_an_unknown_type);
  RUN_TEST(test_the_name_calls_check_the_id_before_the_name);
  RUN_TEST(test_the_name_calls_refuse_a_null_name_before_a_missing_task);
  RUN_TEST(
      test_the_name_calls_read_and_change_the_name_of_every_kind_of_object);
  RUN_TEST(test_the_name_calls_check_every_kind_of_object_alike);
  RUN_TEST(test_zero_is_an_id_for_tasks_only);
  RUN_TEST(test_the_name_calls_find_the_object_with_interrupts_disabled);
  RUN_TEST(test_a_reused_id_does_not_show_the_old_name_of_any_kind_of_object);
  RUN_TEST(test_a_named_object_works_like_one_without_a_name);
  RUN_TEST(test_tsk_self_names_the_calling_task_only_from_a_task);
  RUN_TEST(test_the_name_calls_work_in_an_isr_and_with_interrupts_disabled);
  RUN_TEST(test_a_cyclic_handler_that_starts_at_creation_can_read_its_name);
  return UNITY_END();
}
