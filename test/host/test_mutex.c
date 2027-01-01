/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Mutexes: creation and deletion (the order of the checks, the attributes and
// ceilings that are accepted, the free-list lifecycle, the contexts in which
// the calls are permitted), locking and unlocking (the queues, the hand-over,
// a mutex that a task holds when it ends), tk_ref_mtx, and the priority that a
// holder runs at under TA_CEILING and TA_INHERIT.

#include <limits.h>

#include <sys/interrupt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "timer.h"

static int s_extended_info;

static T_CMTX packet(ATR mtxatr, PRI ceilpri) {
  return (T_CMTX){
      .exinf = &s_extended_info, .mtxatr = mtxatr, .ceilpri = ceilpri};
}

static ID create_mutex(ATR mtxatr, PRI ceilpri) {
  T_CMTX pk = packet(mtxatr, ceilpri);
  ID mtxid = tk_cre_mtx(&pk);
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  return mtxid;
}

static void exhaust_mutexes(void) {
  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    TEST_ASSERT_EQUAL(i + 1, create_mutex(TA_TFIFO, 0));
  }
}

typedef struct {
  const char *name;
  BOOL packet_is_null;
  ATR mtxatr;
  PRI ceilpri;
  BOOL in_isr;
  ER expected;
} create_refusal_t;

// Each row also has the later failure conditions: an exhausted table, and
// where relevant an ISR. The first failing check must determine the result.
static const create_refusal_t s_precedence[] = {
    {"NULL packet", TRUE, TA_DSNAME, 0, TRUE, E_PAR},
    {"TA_DSNAME", FALSE, TA_DSNAME | TA_CEILING, 0, TRUE, E_RSATR},
    {"an attribute bit that is not defined", FALSE, 0x04, 0, TRUE, E_RSATR},
    {"a ceiling of 0", FALSE, TA_CEILING, 0, TRUE, E_PAR},
    {"a ceiling past the lowest priority", FALSE, TA_CEILING, CFN_MAX_PRI + 1,
     TRUE, E_PAR},
    {"ISR", FALSE, TA_TFIFO, 0, TRUE, E_CTX},
    {"ISR with a valid ceiling", FALSE, TA_CEILING, 1, TRUE, E_CTX},
    {"full table", FALSE, TA_TFIFO, 0, FALSE, E_LIMIT},
};

static void test_tk_cre_mtx_checks_arguments_before_isr_and_limit(void) {
  for (UINT i = 0; i < HOST_COUNT(s_precedence); ++i) {
    const char *where = s_precedence[i].name;
    host_reset();
    exhaust_mutexes();

    host_context_t context = {0};
    if (s_precedence[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    T_CMTX pk = packet(s_precedence[i].mtxatr, s_precedence[i].ceilpri);
    host_snapshot_t before;
    host_take_snapshot(&before);

    ID result = tk_cre_mtx(s_precedence[i].packet_is_null ? NULL : &pk);
    TEST_ASSERT_EQUAL_MESSAGE(s_precedence[i].expected, result, where);
    TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(), where);
    host_assert_unchanged(&before, where);
    if (s_precedence[i].in_isr) {
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

// The protocol is the two low bits: TA_TFIFO, TA_TPRI, TA_INHERIT or
// TA_CEILING. Only TA_CEILING reads the ceiling, so any value passes for the
// others.
static void
test_tk_cre_mtx_accepts_every_protocol_and_the_ceiling_bounds(void) {
  static const struct {
    const char *name;
    ATR mtxatr;
    PRI ceilpri;
  } accepted[] = {
      {"TA_TFIFO", TA_TFIFO, 0},
      {"TA_TPRI", TA_TPRI, CFN_MAX_PRI + 1},
      {"TA_INHERIT", TA_INHERIT, -1},
      {"TA_INHERIT, any ceiling", TA_INHERIT, INT_MIN},
      {"TA_CEILING at the highest priority", TA_CEILING, 1},
      {"TA_CEILING at the lowest priority", TA_CEILING, CFN_MAX_PRI},
  };
  for (UINT i = 0; i < HOST_COUNT(accepted); ++i) {
    const char *where = accepted[i].name;
    host_reset();
    T_CMTX pk = packet(accepted[i].mtxatr, accepted[i].ceilpri);
    ID mtxid = tk_cre_mtx(&pk);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, mtxid, where);

    const MTXCB *mtxcb = &tkmc_mtxcbs[mtxid - 1];
    TEST_ASSERT_EQUAL_MESSAGE(mtxid, mtxcb->mtxid, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_extended_info, mtxcb->exinf, where);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(accepted[i].mtxatr, mtxcb->mtxatr, where);
    if ((accepted[i].mtxatr & TA_CEILING) == TA_CEILING) {
      TEST_ASSERT_EQUAL_MESSAGE(accepted[i].ceilpri, mtxcb->ceilpri, where);
    }
    TEST_ASSERT_FALSE_MESSAGE(
        host_in_queue(&tkmc_free_mtxcb, &mtxcb->free_link), where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_del_mtx(mtxid), where);
    TEST_ASSERT_TRUE_MESSAGE(host_in_queue(&tkmc_free_mtxcb, &mtxcb->free_link),
                             where);
    host_check_kernel_state();
  }
}

static void test_tk_cre_mtx_reuses_deleted_slot_and_refuses_when_full(void) {
  exhaust_mutexes();
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mtxcb));

  T_CMTX full = packet(TA_TFIFO, 0);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_LIMIT, tk_cre_mtx(&full));
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  host_assert_unchanged(&before, "a refused create at the mutex limit");

  enum { SLOT = CFN_MAX_MTXID / 2 };
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(SLOT));
  TEST_ASSERT_EQUAL(SLOT, create_mutex(TA_CEILING, CFN_MAX_PRI));
  TEST_ASSERT_EQUAL_HEX(TA_CEILING, tkmc_mtxcbs[SLOT - 1].mtxatr);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_free_mtxcb));

  for (ID mtxid = 1; mtxid <= CFN_MAX_MTXID; ++mtxid) {
    TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  }
  host_check_kernel_state();
}

static void
test_tk_cre_and_del_mtx_allow_task_di_and_keep_interrupts_off(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  UINT intsts = 0;
  DI(intsts);

  ID mtxid = create_mutex(TA_TPRI, 0);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());

  EI(intsts);
  host_check_kernel_state();
}

// An ID that is out of range is refused in every context before the context is
// looked at, and an ISR is refused before the mutex is looked for.
static void test_tk_del_mtx_checks_id_then_context_then_existence(void) {
  host_context_t context = host_enter(TRUE, FALSE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_ID, tk_del_mtx(0));
  TEST_ASSERT_EQUAL(E_ID, tk_del_mtx(CFN_MAX_MTXID + 1));
  host_assert_unchanged(&before, "an invalid ID in an ISR");

  TEST_ASSERT_EQUAL(E_CTX, tk_del_mtx(1));
  host_assert_unchanged(&before, "a missing ID in an ISR");
  host_leave(context);

  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mtx(1));
  host_assert_unchanged(&before, "a missing mutex");

  ID mtxid = create_mutex(TA_TFIFO, 0);
  context = host_enter(TRUE, FALSE);
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_CTX, tk_del_mtx(mtxid));
  host_assert_unchanged(&before, "an existing mutex in an ISR");
  host_leave(context);

  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_mtx(mtxid));
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// Locking and unlocking (TA_TFIFO and TA_TPRI order).

enum { LEVEL_A = 3, LEVEL_B = 6, LEVEL_C = 9 };

static BOOL is_ready(ID tskid) { return host_tcb(tskid)->tskstat == TTS_RDY; }

static BOOL holds(ID tskid, ID mtxid) {
  return host_in_queue(&host_tcb(tskid)->held_mtx,
                       &tkmc_mtxcbs[mtxid - 1].held_link);
}

// A new task that locks the mutex, and is the running task.
static ID lock_as(PRI prio, ID mtxid) {
  ID tskid = host_make_task(prio);
  host_set_current(tskid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(mtxid, TMO_FEVR));
  return tskid;
}

// A new task that waits for the mutex (for tmout), and is the running task.
static ID wait_as(PRI prio, ID mtxid, TMO tmout) {
  ID tskid = host_make_task(prio);
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_loc_mtx(mtxid, tmout));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(tskid)->tskstat);
  return tskid;
}

// The arguments are checked first (E_ID, E_PAR), then the context (E_CTX: an
// ISR, interrupts disabled, dispatch disabled, no task), then whether the mutex
// exists, as for tk_wai_sem(). A refusal changes nothing, a request that could
// succeed at once included.
static void test_tk_loc_mtx_checks_arguments_then_context_then_existence(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  const ID free_mutex = create_mutex(TA_TFIFO, 0);
  enum { TASK, ISR, DI_TASK, NO_TASK, DISPATCH_DISABLED };
  enum { LITERAL, FREE_MUTEX, MISSING };
  static const struct {
    const char *name;
    int where;
    int which;
    ID id; // Used by LITERAL
    TMO tmout;
    ER expected;
  } rows[] = {
      {"ID 0", TASK, LITERAL, 0, TMO_POL, E_ID},
      {"an ID past the table", ISR, LITERAL, CFN_MAX_MTXID + 1, -2, E_ID},
      {"a timeout below TMO_FEVR", TASK, FREE_MUTEX, 0, -2, E_PAR},
      {"a timeout below TMO_FEVR in an ISR", ISR, FREE_MUTEX, 0, INT_MIN,
       E_PAR},
      {"an ISR", ISR, FREE_MUTEX, 0, TMO_FEVR, E_CTX},
      {"interrupts disabled", DI_TASK, FREE_MUTEX, 0, TMO_POL, E_CTX},
      {"dispatch disabled", DISPATCH_DISABLED, FREE_MUTEX, 0, TMO_POL, E_CTX},
      {"no task", NO_TASK, FREE_MUTEX, 0, TMO_FEVR, E_CTX},
      {"an ISR for a mutex that does not exist", ISR, MISSING, 0, TMO_FEVR,
       E_CTX},
      {"a mutex that does not exist", TASK, MISSING, 0, TMO_FEVR, E_NOEXS},
  };
  TCB *const running = current;
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    ID id = rows[i].id;
    if (rows[i].which == FREE_MUTEX) {
      id = free_mutex;
    } else if (rows[i].which == MISSING) {
      id = free_mutex + 1;
    }
    if (rows[i].where == NO_TASK) {
      current = NULL;
    }
    if (rows[i].where == DISPATCH_DISABLED) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_dis_dsp(), where);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    host_context_t context =
        host_enter(rows[i].where == ISR, rows[i].where == DI_TASK);
    ER result = tk_loc_mtx(id, rows[i].tmout);
    host_leave(context);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    host_assert_unchanged(&before, where);
    current = running;
    if (rows[i].where == DISPATCH_DISABLED) {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ena_dsp(), where);
    }
  }
  host_check_kernel_state();
}

static void test_tk_loc_mtx_locks_a_free_mutex_once_per_task(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(HOST_HIGH_PRIORITY, mtxid);
  TEST_ASSERT_TRUE(holds(owner, mtxid));
  TEST_ASSERT_EQUAL_PTR(host_tcb(owner), tkmc_mtxcbs[mtxid - 1].holder);
  host_check_kernel_state();

  // A second lock by the holder is E_ILUSE whatever the timeout, and does not
  // wait.
  static const TMO timeouts[] = {TMO_POL, HOST_WAIT_MS, TMO_FEVR};
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < HOST_COUNT(timeouts); ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(E_ILUSE, tk_loc_mtx(mtxid, timeouts[i]),
                              "the holder locks again");
    TEST_ASSERT_TRUE(host_interrupts_enabled());
  }
  host_assert_unchanged(&before, "a second lock");

  // Another task polls, and gets nothing.
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(other);
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_TMOUT, tk_loc_mtx(mtxid, TMO_POL));
  host_assert_unchanged(&before, "a poll of a locked mutex");
  TEST_ASSERT_TRUE(holds(owner, mtxid));
  host_check_kernel_state();
}

// One task holds two mutexes at once.
static void test_a_task_can_hold_several_mutexes(void) {
  const ID first = create_mutex(TA_TFIFO, 0);
  const ID second = create_mutex(TA_TPRI, 0);
  const ID owner = lock_as(HOST_HIGH_PRIORITY, first);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(second, TMO_POL));
  TEST_ASSERT_TRUE(holds(owner, first));
  TEST_ASSERT_TRUE(holds(owner, second));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(first));
  TEST_ASSERT_FALSE(holds(owner, first));
  TEST_ASSERT_TRUE(holds(owner, second));
  host_check_kernel_state();
}

// The ID is checked, then the context (an ISR only: unlocking is not a wait),
// then whether the mutex exists, then whether the caller holds it.
static void
test_tk_unl_mtx_checks_id_then_context_then_existence_then_owner(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(HOST_HIGH_PRIORITY, mtxid);
  const ID free_mutex = create_mutex(TA_TFIFO, 0);
  const ID other = host_make_task(HOST_HIGH_PRIORITY);
  enum { OWNER, OTHER, NO_TASK, ISR_OVER_OWNER };
  enum { LITERAL, LOCKED, FREE, MISSING };
  static const struct {
    const char *name;
    int caller;
    int which;
    ID id; // Used by LITERAL
    ER expected;
  } rows[] = {
      {"ID 0", OWNER, LITERAL, 0, E_ID},
      {"an ID past the table", OWNER, LITERAL, CFN_MAX_MTXID + 1, E_ID},
      {"an ISR over the holder", ISR_OVER_OWNER, LOCKED, 0, E_CTX},
      {"an ISR with a bad ID", ISR_OVER_OWNER, LITERAL, 0, E_ID},
      {"a mutex that does not exist", OWNER, MISSING, 0, E_NOEXS},
      {"a mutex nobody holds", OWNER, FREE, 0, E_ILUSE},
      {"a mutex another task holds", OTHER, LOCKED, 0, E_ILUSE},
      {"no task", NO_TASK, LOCKED, 0, E_ILUSE},
      {"no task, a mutex nobody holds", NO_TASK, FREE, 0, E_ILUSE},
  };
  TCB *const running = host_tcb(owner);
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    ID id = rows[i].id;
    if (rows[i].which == LOCKED) {
      id = mtxid;
    } else if (rows[i].which == FREE) {
      id = free_mutex;
    } else if (rows[i].which == MISSING) {
      id = free_mutex + 1;
    }
    host_set_current(rows[i].caller == OTHER ? other : owner);
    if (rows[i].caller == NO_TASK) {
      current = NULL;
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    host_context_t context =
        host_enter(rows[i].caller == ISR_OVER_OWNER, FALSE);
    ER result = tk_unl_mtx(id);
    host_leave(context);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    host_assert_unchanged(&before, where);
    current = running;
  }
  host_check_kernel_state();
}

static void test_tk_unl_mtx_leaves_a_mutex_nobody_waits_for_unlocked(void) {
  const ID mtxid = create_mutex(TA_TPRI, 0);
  const ID owner = lock_as(HOST_HIGH_PRIORITY, mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_NULL(tkmc_mtxcbs[mtxid - 1].holder);
  TEST_ASSERT_FALSE(holds(owner, mtxid));

  // Another task locks it now, and the first one may not unlock it.
  const ID other = lock_as(HOST_HIGH_PRIORITY, mtxid);
  TEST_ASSERT_TRUE(holds(other, mtxid));
  host_set_current(owner);
  TEST_ASSERT_EQUAL(E_ILUSE, tk_unl_mtx(mtxid));
  host_check_kernel_state();
}

// The first waiter gets the mutex at the unlock, in the order of the queue: of
// arrival under TA_TFIFO, of priority otherwise, and of arrival among equal
// priorities.
static void test_tk_unl_mtx_hands_the_mutex_to_the_first_waiter(void) {
  static const struct {
    const char *name;
    ATR mtxatr;
    PRI ceilpri;
    PRI first_pri, second_pri, third_pri;
    int expected; // Which waiter (0, 1 or 2) gets the mutex
  } rows[] = {
      {"TA_TFIFO ignores priority", TA_TFIFO, 0, LEVEL_B, LEVEL_A, LEVEL_C, 0},
      {"TA_TPRI takes the highest", TA_TPRI, 0, LEVEL_B, LEVEL_A, LEVEL_C, 1},
      {"TA_TPRI keeps arrival order among equals", TA_TPRI, 0, LEVEL_B, LEVEL_B,
       LEVEL_C, 0},
      {"TA_INHERIT takes the highest", TA_INHERIT, 0, LEVEL_C, LEVEL_B, LEVEL_B,
       1},
      {"TA_CEILING takes the highest", TA_CEILING, 1, LEVEL_C, LEVEL_B, LEVEL_A,
       2},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mtxid = create_mutex(rows[i].mtxatr, rows[i].ceilpri);
    const ID owner = lock_as(LEVEL_C, mtxid);
    ID waiters[3];
    waiters[0] = wait_as(rows[i].first_pri, mtxid, TMO_FEVR);
    waiters[1] = wait_as(rows[i].second_pri, mtxid, TMO_FEVR);
    waiters[2] = wait_as(rows[i].third_pri, mtxid, TMO_FEVR);
    for (UINT w = 0; w < 3; ++w) {
      host_tcb(waiters[w])->wupcause = E_SYS;
    }
    host_set_current(owner);
    host_check_kernel_state();

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_unl_mtx(mtxid), where);
    const ID winner = waiters[rows[i].expected];
    TEST_ASSERT_TRUE_MESSAGE(is_ready(winner), where);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, host_tcb(winner)->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(winner),
                                  tkmc_mtxcbs[mtxid - 1].holder, where);
    TEST_ASSERT_TRUE_MESSAGE(holds(winner, mtxid), where);
    TEST_ASSERT_FALSE_MESSAGE(holds(owner, mtxid), where);
    for (UINT w = 0; w < 3; ++w) {
      if (waiters[w] != winner) {
        TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(waiters[w])->tskstat,
                                       where);
      }
    }
    host_check_kernel_state();
  }
}

// The unlock makes a task of higher priority than the caller ready: it runs
// at once.
static void test_tk_unl_mtx_switches_to_a_higher_priority_new_holder(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_A, mtxid, TMO_FEVR);
  host_set_current(owner);
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL_PTR(host_tcb(waiter), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

// A waiter that leaves without the mutex, by its time limit or tk_rel_wai(),
// is off the queue and the mutex stays with its holder.
static void test_a_waiter_that_leaves_does_not_get_the_mutex(void) {
  static const struct {
    const char *name;
    BOOL by_time_out;
    ER cause;
  } rows[] = {
      {"time limit", TRUE, E_TMOUT},
      {"tk_rel_wai", FALSE, E_RLWAI},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mtxid = create_mutex(TA_TPRI, 0);
    const ID owner = lock_as(LEVEL_C, mtxid);
    const ID leaver =
        wait_as(LEVEL_A, mtxid, rows[i].by_time_out ? HOST_WAIT_MS : TMO_FEVR);
    const ID stayer = wait_as(LEVEL_B, mtxid, TMO_FEVR);
    host_set_current(owner);
    host_tcb(leaver)->wupcause = E_SYS;

    if (rows[i].by_time_out) {
      host_tick(tkmc_ms_to_ticks(HOST_WAIT_MS));
    } else {
      TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rel_wai(leaver), where);
    }
    TEST_ASSERT_TRUE_MESSAGE(is_ready(leaver), where);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].cause, host_tcb(leaver)->wupcause, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(owner),
                                  tkmc_mtxcbs[mtxid - 1].holder, where);
    TEST_ASSERT_FALSE_MESSAGE(holds(leaver, mtxid), where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(stayer)->tskstat, where);
    host_check_kernel_state();

    host_set_current(owner);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_unl_mtx(mtxid), where);
    TEST_ASSERT_TRUE_MESSAGE(holds(stayer, mtxid), where);
    host_check_kernel_state();
  }
}

// The waiters get E_DLT, and the holder no longer holds the mutex.
static void test_tk_del_mtx_ends_every_wait_and_frees_the_holder(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID other = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(other, TMO_POL));
  const ID first = wait_as(LEVEL_A, mtxid, TMO_FEVR);
  const ID second = wait_as(LEVEL_B, mtxid, HOST_WAIT_MS);
  host_set_current(owner);
  host_tcb(first)->wupcause = E_SYS;
  host_tcb(second)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_TRUE(is_ready(first));
  TEST_ASSERT_TRUE(is_ready(second));
  TEST_ASSERT_EQUAL(E_DLT, host_tcb(first)->wupcause);
  TEST_ASSERT_EQUAL(E_DLT, host_tcb(second)->wupcause);
  TEST_ASSERT_FALSE(holds(owner, mtxid));
  TEST_ASSERT_TRUE(holds(owner, other));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_unl_mtx(mtxid));
  host_check_kernel_state();

  // The block comes back clean: a new mutex in it is unlocked. The free list
  // hands the other blocks out first.
  for (UINT i = 0; i < CFN_MAX_MTXID && tkmc_mtxcbs[mtxid - 1].mtxid != mtxid;
       ++i) {
    create_mutex(TA_TFIFO, 0);
  }
  TEST_ASSERT_EQUAL(mtxid, tkmc_mtxcbs[mtxid - 1].mtxid);
  TEST_ASSERT_NULL(tkmc_mtxcbs[mtxid - 1].holder);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_mtxcbs[mtxid - 1].wait_queue));
  host_check_kernel_state();
}

// What tk_ext_tsk() does to a task around the unlock: it leaves the ready queue
// and is dormant with the priority it was created with.
static void end_task(ID tskid) {
  TCB *tcb = host_tcb(tskid);
  tkmc_mtx_unlock_all(tcb);
  tkmc_list_del(&tcb->head);
  tcb->tskstat = TTS_DMT;
  tcb->tskpri = tcb->bpri = tcb->itskpri;
}

// When a task ends, each mutex it holds goes to the first task that waits for
// it, and the others become free.
static void test_the_end_of_a_task_unlocks_every_mutex_it_holds(void) {
  const ID with_waiter = create_mutex(TA_TFIFO, 0);
  const ID without_waiter = create_mutex(TA_TPRI, 0);
  const ID owner = lock_as(LEVEL_C, with_waiter);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(without_waiter, TMO_POL));
  const ID waiter = wait_as(LEVEL_B, with_waiter, TMO_FEVR);
  host_tcb(waiter)->wupcause = E_SYS;

  end_task(owner);
  TEST_ASSERT_TRUE(is_ready(waiter));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(waiter)->wupcause);
  TEST_ASSERT_TRUE(holds(waiter, with_waiter));
  TEST_ASSERT_NULL(tkmc_mtxcbs[without_waiter - 1].holder);
  TEST_ASSERT_TRUE(tkmc_list_empty(&host_tcb(owner)->held_mtx));
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// Referring to a mutex.

static int s_unwritten;

static T_RMTX unwritten_state(void) {
  return (T_RMTX){.exinf = &s_unwritten, .htsk = -1, .wtsk = -1};
}

// Refers to the mutex and checks the three fields, and that the call changed
// nothing.
static void check_state(ID mtxid, ID htsk, ID wtsk, const char *where) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RMTX state = unwritten_state();
  TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_ref_mtx(mtxid, &state), where);
  host_assert_unchanged(&before, where);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_extended_info, state.exinf, where);
  TEST_ASSERT_EQUAL_MESSAGE(htsk, state.htsk, where);
  TEST_ASSERT_EQUAL_MESSAGE(wtsk, state.wtsk, where);
}

// The checks come in this order: the ID, the packet, the context, and then
// whether the mutex exists. Each row also has every later failure present. A
// refused call writes nothing to the packet and changes nothing.
static void
test_tk_ref_mtx_checks_id_then_packet_then_context_then_existence(void) {
  enum { EXISTING = 1, MISSING = 2 };
  static const struct {
    const char *name;
    ID mtxid;
    BOOL null_packet;
    BOOL in_isr;
    ER expected;
  } rows[] = {
      {"ID 0", 0, TRUE, TRUE, E_ID},
      {"an ID past the table", CFN_MAX_MTXID + 1, TRUE, TRUE, E_ID},
      {"ID 0 with a packet", 0, FALSE, TRUE, E_ID},
      {"a NULL packet", MISSING, TRUE, TRUE, E_PAR},
      {"a missing mutex in an ISR", MISSING, FALSE, TRUE, E_CTX},
      {"an existing mutex in an ISR", EXISTING, FALSE, TRUE, E_CTX},
      {"a deleted mutex", MISSING, FALSE, FALSE, E_NOEXS},
  };
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  TEST_ASSERT_EQUAL(EXISTING, create_mutex(TA_TFIFO, 0));
  TEST_ASSERT_EQUAL(MISSING, create_mutex(TA_TFIFO, 0));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(MISSING));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(EXISTING, TMO_POL));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_context_t context = {0};
    if (rows[i].in_isr) {
      context = host_enter(TRUE, FALSE);
    }
    host_snapshot_t before;
    host_take_snapshot(&before);
    T_RMTX state = unwritten_state();

    const ER result =
        tk_ref_mtx(rows[i].mtxid, rows[i].null_packet ? NULL : &state);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    host_assert_unchanged(&before, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(&s_unwritten, state.exinf, where);
    TEST_ASSERT_EQUAL_MESSAGE(-1, state.htsk, where);
    TEST_ASSERT_EQUAL_MESSAGE(-1, state.wtsk, where);
    if (rows[i].in_isr) {
      host_leave(context);
    }
  }
  host_check_kernel_state();
}

// htsk follows the lock and every hand-over, and wtsk is the task that the
// next unlock serves: the first to arrive under TA_TFIFO, the highest priority
// under the other protocols.
static void test_tk_ref_mtx_reports_the_holder_and_the_first_waiter(void) {
  static const struct {
    const char *name;
    ATR mtxatr;
    PRI ceilpri;
    PRI first_pri, second_pri;
    int expected; // Which of the two waits first (0 or 1)
  } rows[] = {
      {"TA_TFIFO", TA_TFIFO, 0, LEVEL_B, LEVEL_A, 0},
      {"TA_TPRI", TA_TPRI, 0, LEVEL_B, LEVEL_A, 1},
      {"TA_INHERIT", TA_INHERIT, 0, LEVEL_B, LEVEL_A, 1},
      {"TA_CEILING", TA_CEILING, 1, LEVEL_B, LEVEL_A, 1},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mtxid = create_mutex(rows[i].mtxatr, rows[i].ceilpri);
    check_state(mtxid, 0, 0, where);

    const ID owner = lock_as(LEVEL_C, mtxid);
    check_state(mtxid, owner, 0, where);
    ID waiters[2];
    waiters[0] = wait_as(rows[i].first_pri, mtxid, TMO_FEVR);
    check_state(mtxid, owner, waiters[0], where);
    waiters[1] = wait_as(rows[i].second_pri, mtxid, TMO_FEVR);
    const ID first = waiters[rows[i].expected];
    const ID second = waiters[1 - rows[i].expected];
    check_state(mtxid, owner, first, where);

    host_set_current(owner);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_unl_mtx(mtxid), where);
    check_state(mtxid, first, second, where);

    host_set_current(first);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_unl_mtx(mtxid), where);
    check_state(mtxid, second, 0, where);
    host_set_current(second);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_unl_mtx(mtxid), where);
    check_state(mtxid, 0, 0, where);
    host_check_kernel_state();
  }
}

// A waiter that leaves (time limit, tk_rel_wai) is no longer reported.
static void test_tk_ref_mtx_drops_a_waiter_that_leaves(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  const ID timed = wait_as(LEVEL_A, mtxid, 3);
  const ID released = wait_as(LEVEL_B, mtxid, TMO_FEVR);
  const ID stayer = wait_as(LEVEL_B, mtxid, TMO_FEVR);
  host_set_current(owner);
  check_state(mtxid, owner, timed, "three waiters");

  host_tick(3);
  TEST_ASSERT_EQUAL(TTS_RDY, host_tcb(timed)->tskstat);
  check_state(mtxid, owner, released, "after the time limit");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(released));
  check_state(mtxid, owner, stayer, "after tk_rel_wai");
  host_check_kernel_state();
}

// tk_ref_mtx() is not a wait call: the start-up code may call it before the
// first task, and a task with interrupts disabled, which stay disabled.
static void test_tk_ref_mtx_allows_no_current_task_and_task_di(void) {
  const ID mtxid = create_mutex(TA_TPRI, 0);
  check_state(mtxid, 0, 0, "no current task");
  const ID owner = lock_as(LEVEL_A, mtxid);
  UINT intsts = 0;
  DI(intsts);
  T_RMTX state = unwritten_state();
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mtx(mtxid, &state));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(owner, state.htsk);
  EI(intsts);
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// TA_CEILING: the current priority follows the ceilings of the mutexes a task
// holds.

static PRI current_priority(ID tskid) { return host_tcb(tskid)->tskpri; }

static BOOL first_in_ready_queue(ID tskid) {
  return tkmc_ready_queue[host_tcb(tskid)->tskpri - 1].next ==
         &host_tcb(tskid)->head;
}

// A task whose base priority is above the ceiling cannot lock the mutex, with
// the time limit it would use or without, and a refusal changes nothing. A base
// priority equal to the ceiling is fine.
static void test_tk_loc_mtx_refuses_a_base_priority_above_the_ceiling(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_B);
  static const TMO tmouts[] = {TMO_POL, TMO_FEVR, 5};
  const ID high = host_make_task(LEVEL_A);
  host_set_current(high);
  for (UINT i = 0; i < HOST_COUNT(tmouts); ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL(E_ILUSE, tk_loc_mtx(mtxid, tmouts[i]));
    host_assert_unchanged(&before, "a base priority above the ceiling");
  }
  // Also when another task holds the mutex, so that the call would wait.
  const ID owner = lock_as(LEVEL_B, mtxid);
  host_set_current(high);
  TEST_ASSERT_EQUAL(E_ILUSE, tk_loc_mtx(mtxid, TMO_FEVR));
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, host_tcb(high)->tskstat);
  TEST_ASSERT_EQUAL(owner, tkmc_mtxcbs[mtxid - 1].holder->tskid);
  host_check_kernel_state();
}

// The holder runs at the ceiling while it holds the mutex, ahead of the tasks
// of that level that were ready already, and goes back to its base priority at
// the unlock.
static void test_ta_ceiling_raises_the_holder_and_the_unlock_restores_it(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_A);
  const ID peer = host_make_task(LEVEL_A);
  const ID owner = lock_as(LEVEL_C, mtxid);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(owner));
  TEST_ASSERT_EQUAL_INT(LEVEL_C, host_tcb(owner)->bpri);
  TEST_ASSERT_TRUE(first_in_ready_queue(owner));
  TEST_ASSERT_TRUE(is_ready(peer));
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL_INT(LEVEL_C, current_priority(owner));
  TEST_ASSERT_EQUAL_INT(LEVEL_C, host_tcb(owner)->bpri);
  TEST_ASSERT_TRUE(first_in_ready_queue(owner));
  host_check_kernel_state();
}

// A ceiling equal to the base priority changes nothing, a ceiling above it
// raises the holder, and the other kinds of mutex never change a priority.
static void test_only_a_ceiling_below_the_priority_changes_it(void) {
  static const struct {
    const char *name;
    ATR mtxatr;
    PRI ceilpri;
    PRI base;
    PRI expected;
  } rows[] = {
      {"the ceiling is the base priority", TA_CEILING, LEVEL_B, LEVEL_B,
       LEVEL_B},
      {"the ceiling is above the base priority", TA_CEILING, LEVEL_A, LEVEL_B,
       LEVEL_A},
      {"TA_TFIFO", TA_TFIFO, 0, LEVEL_C, LEVEL_C},
      {"TA_TPRI", TA_TPRI, 0, LEVEL_C, LEVEL_C},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mtxid = create_mutex(rows[i].mtxatr, rows[i].ceilpri);
    const ID owner = lock_as(rows[i].base, mtxid);
    TEST_ASSERT_EQUAL_INT_MESSAGE(rows[i].expected, current_priority(owner),
                                  where);
    host_check_kernel_state();
  }
}

// Each unlock lowers the priority to the highest ceiling that is left, and the
// last one to the base priority. A mutex of another kind that the task holds
// does not count.
static void test_each_unlock_lowers_to_the_highest_ceiling_left(void) {
  const ID high = create_mutex(TA_CEILING, LEVEL_A);
  const ID low = create_mutex(TA_CEILING, LEVEL_B);
  const ID plain = create_mutex(TA_TPRI, 0);
  const ID owner = lock_as(LEVEL_C, low);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(plain, TMO_POL));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(owner));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(high, TMO_POL));
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(owner));

  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(high));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(owner));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(plain));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(owner));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(low));
  TEST_ASSERT_EQUAL_INT(LEVEL_C, current_priority(owner));
  host_check_kernel_state();
}

// The unlock gives the mutex to a waiter, which takes the ceiling at once; it
// outranks the caller, so it runs.
static void test_the_unlock_raises_the_new_holder_to_the_ceiling(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_A);
  const ID owner = lock_as(LEVEL_B, mtxid);
  const ID waiter = wait_as(LEVEL_C, mtxid, TMO_FEVR);
  host_set_current(owner);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(waiter));
  TEST_ASSERT_EQUAL_INT(LEVEL_C, host_tcb(waiter)->bpri);
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(owner));
  TEST_ASSERT_EQUAL_PTR(host_tcb(waiter), next);
  host_check_kernel_state();
}

// The end of a task and the delete of a mutex also lower the holder.
static void test_the_end_and_the_delete_lower_the_holder(void) {
  const ID doomed = create_mutex(TA_CEILING, LEVEL_A);
  const ID kept = create_mutex(TA_CEILING, LEVEL_B);
  const ID holder = lock_as(LEVEL_C, doomed);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(kept, TMO_POL));
  const ID waiter = wait_as(LEVEL_C, kept, TMO_FEVR);
  host_set_current(holder);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(holder));

  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(doomed));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(holder));
  host_check_kernel_state();

  end_task(holder);
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(waiter));
  TEST_ASSERT_TRUE(holds(waiter, kept));
  host_check_kernel_state();
}

// tk_chg_pri() refuses a base priority above the ceiling of a CEILING mutex
// that the task holds or waits for, and changes nothing. A base priority at the
// ceiling or below it is accepted.
static void test_tk_chg_pri_refuses_a_base_priority_above_a_ceiling(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_B);
  const ID plain = create_mutex(TA_TFIFO, 0);
  const ID other = host_make_task(LEVEL_C);
  const ID holder = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_C, mtxid, TMO_FEVR);
  static const struct {
    const char *name;
    BOOL waiting; // The target waits for the mutex; otherwise it holds it
    PRI tskpri;
    ER expected;
  } rows[] = {
      {"holder: above the ceiling", FALSE, LEVEL_A, E_ILUSE},
      {"holder: priority 1", FALSE, 1, E_ILUSE},
      {"waiter: above the ceiling", TRUE, LEVEL_A, E_ILUSE},
      {"holder: at the ceiling", FALSE, LEVEL_B, E_OK},
      {"waiter: at the ceiling", TRUE, LEVEL_B, E_OK},
      {"holder: below the ceiling", FALSE, LEVEL_C, E_OK},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    const ID target = rows[i].waiting ? waiter : holder;
    host_set_current(other);
    host_snapshot_t before;
    host_take_snapshot(&before);
    const ER result = tk_chg_pri(target, rows[i].tskpri);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, result, where);
    if (result == E_ILUSE) {
      host_assert_unchanged(&before, where);
    } else {
      TEST_ASSERT_EQUAL_INT_MESSAGE(rows[i].tskpri, host_tcb(target)->bpri,
                                    where);
    }
    host_check_kernel_state();
  }
  // A mutex of another kind sets no ceiling.
  host_set_current(other);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(plain, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(other, 1));
  TEST_ASSERT_EQUAL_INT(1, current_priority(other));

  // TPRI_INI is the priority that the task was created with: above the
  // ceiling for a task that locked the mutex after it changed its priority.
  const ID created_high = host_make_task(LEVEL_A);
  host_set_current(created_high);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, LEVEL_C));
  const ID second = create_mutex(TA_CEILING, LEVEL_B);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(second, TMO_POL));
  TEST_ASSERT_EQUAL(E_ILUSE, tk_chg_pri(TSK_SELF, TPRI_INI));
  TEST_ASSERT_EQUAL_INT(LEVEL_C, host_tcb(created_high)->bpri);
  host_check_kernel_state();
}

// A task that waits for the mutex and is also suspended still waits for it: a
// base priority above the ceiling is refused, and one at the ceiling is taken.
static void
test_tk_chg_pri_refuses_priority_above_ceiling_for_waiting_suspended_task(
    void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_B);
  lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_C, mtxid, TMO_FEVR);
  const ID other = host_make_task(LEVEL_C);
  host_set_current(other);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(waiter));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, host_tcb(waiter)->tskstat);

  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL(E_ILUSE, tk_chg_pri(waiter, LEVEL_A));
  host_assert_unchanged(&before, "above the ceiling");
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(waiter, LEVEL_B));
  TEST_ASSERT_EQUAL_INT(LEVEL_B, host_tcb(waiter)->bpri);
  host_check_kernel_state();
}

// A holder that runs above its base priority because of a ceiling keeps that
// priority when its base priority changes; the current priority is the higher
// of the base priority and the ceiling.
static void test_tk_chg_pri_keeps_the_ceiling_boost(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_B);
  const ID holder = lock_as(LEVEL_C, mtxid);
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(holder));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(holder, LEVEL_C - 1));
  TEST_ASSERT_EQUAL_INT(LEVEL_C - 1, host_tcb(holder)->bpri);
  TEST_ASSERT_EQUAL_INT(LEVEL_B, current_priority(holder));
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL_INT(LEVEL_C - 1, current_priority(holder));
  host_check_kernel_state();
}

// A running holder that is raised or lowered by a mutex keeps the processor
// against the tasks of its new level (the specification leaves the order to the
// implementation, and a change of order there is a task switch for nothing),
// where tk_chg_pri() puts the caller at the end of its level.
static void test_a_mutex_does_not_make_the_running_holder_yield(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_B);
  const ID peer = host_make_task(LEVEL_B);
  const ID holder = lock_as(LEVEL_C, mtxid);
  const ID lower_peer = host_make_task(LEVEL_C);
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));
  TEST_ASSERT_TRUE(is_ready(peer));
  TEST_ASSERT_TRUE(is_ready(lower_peer));
  host_set_current(holder);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// TA_INHERIT: a holder runs at the priority of its best waiter.

static void check_priorities(ID tskid, PRI tskpri, PRI bpri,
                             const char *where) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(tskpri, host_tcb(tskid)->tskpri, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(bpri, host_tcb(tskid)->bpri, where);
}

// A task that exists already begins to wait for the mutex.
static void wait_with(ID tskid, ID mtxid, TMO tmout) {
  host_set_current(tskid);
  HOST_EXPECT_WAIT(tk_loc_mtx(mtxid, tmout));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(tskid)->tskstat);
}

enum { LEVEL_AB = 4, LEVEL_BC = 7 };

// A waiter that outranks the holder lifts it to its own priority; one that
// does not changes nothing. The base priority stays.
static void test_ta_inherit_lifts_the_holder_to_its_best_waiter(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_B, mtxid);
  wait_as(LEVEL_C, mtxid, TMO_FEVR);
  check_priorities(owner, LEVEL_B, LEVEL_B, "a lower waiter");
  wait_as(LEVEL_B - 1, mtxid, TMO_FEVR);
  check_priorities(owner, LEVEL_B - 1, LEVEL_B, "a waiter above the holder");
  wait_as(LEVEL_A, mtxid, TMO_FEVR);
  check_priorities(owner, LEVEL_A, LEVEL_B, "the best waiter");
  wait_as(LEVEL_AB, mtxid, TMO_FEVR);
  check_priorities(owner, LEVEL_A, LEVEL_B, "a waiter in between");
  host_check_kernel_state();
}

// A suspended holder is on no ready queue, so the priority a waiter lends it is
// only stored. The resume puts the holder on the queue of that priority, not of
// its base priority.
static void
test_tk_rsm_tsk_readies_suspended_holder_at_priority_a_waiter_lent(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID holder = lock_as(LEVEL_C, mtxid);
  const ID caller = host_make_task(LEVEL_B);
  host_set_current(caller);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(holder));
  wait_as(LEVEL_A, mtxid, TMO_FEVR);
  host_set_current(caller);
  check_priorities(holder, LEVEL_A, LEVEL_C, "a suspended holder");
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, host_tcb(holder)->tskstat);
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(holder));
  check_priorities(holder, LEVEL_A, LEVEL_C, "the resumed holder");
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));
  TEST_ASSERT_EQUAL_PTR(host_tcb(holder), next);
  host_check_kernel_state();
}

// The first waiter has the best priority of the queue, so the unlock puts the
// old holder back to its base priority, and the new one is at its own.
static void test_the_unlock_puts_an_inheriting_holder_back(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  wait_as(LEVEL_B, mtxid, TMO_FEVR);
  const ID best = wait_as(LEVEL_A, mtxid, TMO_FEVR);
  host_set_current(owner);
  check_priorities(owner, LEVEL_A, LEVEL_C, "before");

  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  check_priorities(owner, LEVEL_C, LEVEL_C, "the old holder");
  check_priorities(best, LEVEL_A, LEVEL_A, "the new holder");
  TEST_ASSERT_TRUE(holds(best, mtxid));
  host_check_kernel_state();
}

// A waiter that goes away without the mutex (time limit, tk_rel_wai) is no
// longer inherited from: the holder goes down to the next best waiter, and at
// the end to its base priority.
static void test_a_waiter_that_leaves_lowers_the_inheriting_holder(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  const ID middle = wait_as(LEVEL_B, mtxid, TMO_FEVR);
  wait_as(LEVEL_A, mtxid, 3);
  host_set_current(owner);
  check_priorities(owner, LEVEL_A, LEVEL_C, "two waiters");

  host_tick(3);
  check_priorities(owner, LEVEL_B, LEVEL_C, "after the time limit");
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(middle));
  check_priorities(owner, LEVEL_C, LEVEL_C, "after tk_rel_wai");
  host_check_kernel_state();
}

// A waiter that is also suspended still waits for the mutex: it lifts the
// holder as far as its priority goes, the holder follows when tk_chg_pri()
// changes that priority, and the lift ends when the waiter leaves.
static void test_ta_inherit_lends_priority_of_waiting_suspended_task(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_B, mtxid, 3);
  host_set_current(owner);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(waiter));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, host_tcb(waiter)->tskstat);
  check_priorities(owner, LEVEL_B, LEVEL_C, "the waiter is suspended");

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(waiter, LEVEL_A));
  check_priorities(owner, LEVEL_A, LEVEL_C, "the waiter is raised");
  host_check_kernel_state();

  host_tick(3);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, host_tcb(waiter)->tskstat);
  check_priorities(owner, LEVEL_C, LEVEL_C, "the waiter has left");
  host_check_kernel_state();
}

// The unlock hands the mutex to its first waiter also when that waiter is
// suspended. The waiter holds the mutex, at the priority the protocol gives
// its holder, and stays suspended: it is not ready, so no switch follows
// although it outranks the old holder. The resume readies it at that priority.
static void
test_tk_unl_mtx_hands_mutex_to_waiting_suspended_task_which_stays_suspended(
    void) {
  static const struct {
    const char *name;
    ATR mtxatr;
    PRI ceilpri;
    PRI waiter_bpri; // Of the waiter
    PRI holder_pri;  // What the mutex gives the new holder
  } rows[] = {
      {"TA_TFIFO", TA_TFIFO, 0, LEVEL_A, LEVEL_A},
      {"TA_CEILING", TA_CEILING, LEVEL_B, LEVEL_C, LEVEL_B},
      {"TA_INHERIT", TA_INHERIT, 0, LEVEL_A, LEVEL_A},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    const char *where = rows[i].name;
    host_reset();
    const ID mtxid = create_mutex(rows[i].mtxatr, rows[i].ceilpri);
    const ID owner = lock_as(LEVEL_C, mtxid);
    const ID waiter = wait_as(rows[i].waiter_bpri, mtxid, TMO_FEVR);
    host_set_current(owner);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(waiter), where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAS, host_tcb(waiter)->tskstat, where);
    const UINT requests = host_write_count(HOST_MSIP);

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_unl_mtx(mtxid), where);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_SUS, host_tcb(waiter)->tskstat, where);
    TEST_ASSERT_TRUE_MESSAGE(holds(waiter, mtxid), where);
    check_priorities(waiter, rows[i].holder_pri, rows[i].waiter_bpri, where);
    check_priorities(owner, LEVEL_C, LEVEL_C, where);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(requests, host_write_count(HOST_MSIP),
                                   where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(owner), next, where);
    host_check_kernel_state();

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_rsm_tsk(waiter), where);
    TEST_ASSERT_TRUE_MESSAGE(is_ready(waiter), where);
    TEST_ASSERT_TRUE_MESSAGE(first_in_ready_queue(waiter), where);
    check_priorities(waiter, rows[i].holder_pri, rows[i].waiter_bpri, where);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(host_tcb(waiter), next, where);
    host_check_kernel_state();
  }
}

// H waits for M2, which M holds, and M waits for M1, which L holds: H lifts M
// and L. X waits for M1 too, between H and M in rank, and M, now ahead of X,
// goes first in the queue of M1. When H leaves, both go down step by step.
static void test_inheritance_goes_along_a_chain_of_waits(void) {
  const ID m1 = create_mutex(TA_INHERIT, 0);
  const ID m2 = create_mutex(TA_INHERIT, 0);
  const ID low = lock_as(LEVEL_C, m1);
  const ID mid = lock_as(LEVEL_B, m2);
  host_set_current(low);
  const ID x = wait_as(LEVEL_AB, m1, TMO_FEVR);
  wait_with(mid, m1, TMO_FEVR);
  check_priorities(low, LEVEL_AB, LEVEL_C, "X is the best waiter");
  check_state(m1, low, x, "X first");

  const ID high = wait_as(LEVEL_A, m2, 3);
  check_priorities(mid, LEVEL_A, LEVEL_B, "M inherits from H");
  check_priorities(low, LEVEL_A, LEVEL_C, "L inherits through M");
  check_state(m1, low, mid, "M goes ahead of X");
  host_check_kernel_state();

  host_tick(3);
  TEST_ASSERT_EQUAL(TTS_RDY, host_tcb(high)->tskstat);
  check_priorities(mid, LEVEL_B, LEVEL_B, "H has left");
  check_priorities(low, LEVEL_AB, LEVEL_C, "L falls back to X");
  check_state(m1, low, x, "X first again");
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(x));
  check_priorities(low, LEVEL_B, LEVEL_C, "X has left");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(mid));
  check_priorities(low, LEVEL_C, LEVEL_C, "M has left");
  host_check_kernel_state();
}

// tk_chg_pri() on a waiter moves the holder, and on through a chain; on the
// holder it changes the base priority only.
static void test_tk_chg_pri_on_a_waiter_moves_the_holders(void) {
  const ID m1 = create_mutex(TA_INHERIT, 0);
  const ID m2 = create_mutex(TA_INHERIT, 0);
  const ID low = lock_as(LEVEL_C, m1);
  const ID mid = lock_as(LEVEL_BC, m2);
  wait_with(mid, m1, TMO_FEVR);
  const ID high = wait_as(LEVEL_C, m2, TMO_FEVR);
  check_priorities(low, LEVEL_BC, LEVEL_C, "from M");
  host_set_current(low);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(high, LEVEL_A));
  check_priorities(mid, LEVEL_A, LEVEL_BC, "M follows H");
  check_priorities(low, LEVEL_A, LEVEL_C, "L follows M");
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(high, LEVEL_C));
  check_priorities(mid, LEVEL_BC, LEVEL_BC, "M goes back");
  check_priorities(low, LEVEL_BC, LEVEL_C, "L goes back");
  host_check_kernel_state();

  // The holder has its own base priority changed meanwhile: it stays lifted.
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(high, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(low, LEVEL_B));
  check_priorities(low, LEVEL_A, LEVEL_B, "L has a new base priority");
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(high));
  check_priorities(mid, LEVEL_BC, LEVEL_BC, "M after H left");
  check_priorities(low, LEVEL_B, LEVEL_B, "L after H left");
  host_check_kernel_state();
}

// Deleting the mutex ends the inheritance: the holder goes back, and the
// waiters, ready with E_DLT, no longer count.
static void test_tk_del_mtx_ends_the_inheritance(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  wait_as(LEVEL_A, mtxid, TMO_FEVR);
  host_set_current(owner);
  check_priorities(owner, LEVEL_A, LEVEL_C, "before");
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  check_priorities(owner, LEVEL_C, LEVEL_C, "after");
  host_check_kernel_state();
}

// A task is as high as the best of its base priority, the ceilings it holds and
// the waiters of the inheriting mutexes it holds.
static void test_ceilings_and_inheritance_add_up_to_the_best(void) {
  const ID ceiling = create_mutex(TA_CEILING, LEVEL_B);
  const ID inherit = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, inherit);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(ceiling, TMO_POL));
  check_priorities(owner, LEVEL_B, LEVEL_C, "the ceiling");
  const ID waiter = wait_as(LEVEL_A, inherit, 3);
  check_priorities(owner, LEVEL_A, LEVEL_C, "a better waiter");
  host_tick(3);
  TEST_ASSERT_EQUAL(TTS_RDY, host_tcb(waiter)->tskstat);
  check_priorities(owner, LEVEL_B, LEVEL_C, "the waiter has left");
  host_set_current(owner);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(ceiling));
  check_priorities(owner, LEVEL_C, LEVEL_C, "the ceiling is unlocked");
  host_check_kernel_state();
}

// The best of the ceilings and the waiters wins, whichever mutex the task
// locked first: a ceiling above a waiter that is itself above the base
// priority.
static void test_a_ceiling_above_the_best_waiter_keeps_the_holder_at_it(void) {
  const ID ceiling = create_mutex(TA_CEILING, LEVEL_A);
  const ID inherit = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, ceiling);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(inherit, TMO_POL));
  wait_as(LEVEL_B, inherit, TMO_FEVR);
  check_priorities(owner, LEVEL_A, LEVEL_C, "ceiling locked first");
  host_check_kernel_state();
}

// With two inheriting mutexes that have waiters, the holder is as high as the
// best waiter of either, not the last one it looked at.
static void test_the_best_waiter_of_several_mutexes_lifts_the_holder(void) {
  const ID first = create_mutex(TA_INHERIT, 0);
  const ID second = create_mutex(TA_INHERIT, 0);
  const ID owner = lock_as(LEVEL_C, first);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(second, TMO_POL));
  wait_as(LEVEL_A, first, TMO_FEVR);
  wait_as(LEVEL_B, second, TMO_FEVR);
  check_priorities(owner, LEVEL_A, LEVEL_C, "the best waiter is of the first");
  host_check_kernel_state();
}

// The delete of a ceiling mutex that a task holds lowers it, though it waits
// for an inheriting mutex itself: the holder of that mutex, which the waiter
// had lifted, goes down with it.
static void test_tk_del_mtx_lowers_the_chain_behind_a_waiting_holder(void) {
  const ID ceiling = create_mutex(TA_CEILING, LEVEL_A);
  const ID inherit = create_mutex(TA_INHERIT, 0);
  const ID low = lock_as(LEVEL_C, inherit);
  const ID high = lock_as(LEVEL_B, ceiling);
  wait_with(high, inherit, TMO_FEVR);
  check_priorities(high, LEVEL_A, LEVEL_B, "held at the ceiling");
  check_priorities(low, LEVEL_A, LEVEL_C,
                   "lifted by the holder of the ceiling");

  host_set_current(host_make_task(LEVEL_C));
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(ceiling));
  check_priorities(high, LEVEL_B, LEVEL_B, "without the ceiling");
  check_priorities(low, LEVEL_B, LEVEL_C, "behind the waiting holder");
  host_check_kernel_state();
}

// Two tasks that wait for each other's mutex deadlock, and the kernel does not
// look for it; the lifting still ends, and the time limit gets them out. The
// walk reaches its fixed point before the bound of CFN_MAX_TSKID steps, so
// this test does not check that bound.
static void test_a_deadlock_does_not_loop_the_inheritance(void) {
  const ID m1 = create_mutex(TA_INHERIT, 0);
  const ID m2 = create_mutex(TA_INHERIT, 0);
  const ID a = lock_as(LEVEL_A, m1);
  const ID b = lock_as(LEVEL_B, m2);
  wait_with(b, m1, 3);
  check_priorities(a, LEVEL_A, LEVEL_A, "A above B");
  wait_with(a, m2, TMO_FEVR);
  check_priorities(b, LEVEL_A, LEVEL_B, "B inherits from A");
  host_check_kernel_state();

  host_tick(3);
  TEST_ASSERT_EQUAL(TTS_RDY, host_tcb(b)->tskstat);
  check_priorities(b, LEVEL_A, LEVEL_B, "B still has A waiting for it");
  host_check_kernel_state();
}

// ---------------------------------------------------------------------------
// Lifted tasks and the task switch that follows a mutex call: the ceilings a
// lifted task may lock, tk_chg_pri() on a lifted holder, the place of a lifted
// task in its ready queue, and callers with interrupts disabled.

// tk_loc_mtx() compares the base priority with the ceiling, not the current
// priority: a task that a ceiling or an inheritance has lifted above the
// ceiling of another mutex may lock it.
static void test_a_lifted_task_may_lock_a_ceiling_below_its_priority(void) {
  const ID high = create_mutex(TA_CEILING, LEVEL_A);
  const ID low = create_mutex(TA_CEILING, LEVEL_B);
  const ID inherit = create_mutex(TA_INHERIT, 0);
  const ID lifted_by_ceiling = lock_as(LEVEL_C, high);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(lifted_by_ceiling));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(low, TMO_POL));
  TEST_ASSERT_TRUE(holds(lifted_by_ceiling, low));
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(low));

  const ID lifted_by_waiter = lock_as(LEVEL_C, inherit);
  wait_as(LEVEL_A, inherit, TMO_FEVR);
  host_set_current(lifted_by_waiter);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(lifted_by_waiter));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(low, TMO_POL));
  TEST_ASSERT_TRUE(holds(lifted_by_waiter, low));
  host_check_kernel_state();
}

// A holder that inheritance lifts has its base priority lowered below the best
// waiter: it goes down to the waiter, not to the new base priority, and goes
// back up when the base priority rises above the waiter. The running holder
// keeps its place against the tasks of the level it goes down to: its
// priority is not the one tk_chg_pri() set.
static void test_tk_chg_pri_on_a_lifted_holder_stops_at_the_best_waiter(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID holder = lock_as(LEVEL_A, mtxid);
  wait_as(LEVEL_B, mtxid, TMO_FEVR);
  const ID peer = host_make_task(LEVEL_B);
  host_set_current(holder);
  check_priorities(holder, LEVEL_A, LEVEL_A, "before");

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(holder, LEVEL_C));
  check_priorities(holder, LEVEL_B, LEVEL_C,
                   "a base priority below the waiter");
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));
  TEST_ASSERT_TRUE(is_ready(peer));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(holder, LEVEL_A));
  check_priorities(holder, LEVEL_A, LEVEL_A,
                   "a base priority above the waiter");
  host_check_kernel_state();
}

// A running holder that a mutex keeps above its base priority still goes to the
// end of its level when tk_chg_pri() sets the base priority to the priority it
// runs at: the two are equal after the call.
static void test_tk_chg_pri_to_the_priority_of_the_mutex_yields_to_peers(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID holder = lock_as(LEVEL_C, mtxid);
  wait_as(LEVEL_B, mtxid, TMO_FEVR);
  const ID peer = host_make_task(LEVEL_B);
  host_set_current(holder);
  check_priorities(holder, LEVEL_B, LEVEL_C, "lifted");
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(holder, LEVEL_B));
  check_priorities(holder, LEVEL_B, LEVEL_B, "at its own level");
  TEST_ASSERT_TRUE(first_in_ready_queue(peer));
  host_check_kernel_state();
}

// A holder that is ready, not running, goes behind the ready tasks of the level
// that a waiter lifts it to: only the running task keeps its place.
static void test_a_ready_holder_goes_behind_the_tasks_of_its_new_level(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID holder = lock_as(LEVEL_C, mtxid);
  host_tcb(holder)->tskstat = TTS_RDY;
  const ID peer = host_make_task(LEVEL_B);
  wait_as(LEVEL_B, mtxid, TMO_FEVR);
  check_priorities(holder, LEVEL_B, LEVEL_C, "lifted");
  TEST_ASSERT_TRUE(first_in_ready_queue(peer));
  TEST_ASSERT_FALSE(first_in_ready_queue(holder));
  host_check_kernel_state();
}

// A waiter that does not outrank the holder changes no priority, so a ready
// holder keeps its place in front of the ready tasks of its level.
static void test_a_waiter_below_a_ready_holder_does_not_move_it(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID holder = lock_as(LEVEL_B, mtxid);
  host_tcb(holder)->tskstat = TTS_RDY;
  const ID peer = host_make_task(LEVEL_B);
  wait_as(LEVEL_C, mtxid, TMO_FEVR);
  check_priorities(holder, LEVEL_B, LEVEL_B, "after the waiter");
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));
  TEST_ASSERT_FALSE(first_in_ready_queue(peer));
  host_check_kernel_state();
}

// A ready holder that a waiter lifts keeps its place in the queue of that level
// when its base priority changes to another level below the waiter: its
// current priority does not change, so it does not move.
static void test_tk_chg_pri_keeps_the_place_of_a_lifted_ready_holder(void) {
  const ID mtxid = create_mutex(TA_INHERIT, 0);
  const ID holder = lock_as(LEVEL_C, mtxid);
  wait_as(LEVEL_B, mtxid, TMO_FEVR);
  const ID peer = host_make_task(LEVEL_B);
  host_set_current(peer);
  host_tcb(holder)->tskstat = TTS_RDY;
  check_priorities(holder, LEVEL_B, LEVEL_C, "before");
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(holder, LEVEL_C - 1));
  check_priorities(holder, LEVEL_B, LEVEL_C - 1, "after");
  TEST_ASSERT_TRUE(first_in_ready_queue(holder));
  host_check_kernel_state();
}

// Deleting a mutex ends the waits of tasks that may outrank the caller, and
// lowers a holder that may leave the processor to another task: both ask for a
// task switch.
static void test_tk_del_mtx_asks_for_a_switch_when_a_waiter_outranks(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_A, mtxid, TMO_FEVR);
  host_set_current(owner);
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL_PTR(host_tcb(waiter), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

static void test_tk_del_mtx_lowering_the_holder_lets_another_task_run(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_A);
  const ID middle = host_make_task(LEVEL_B);
  const ID holder = lock_as(LEVEL_C, mtxid);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(holder));
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_del_mtx(mtxid));
  TEST_ASSERT_EQUAL_PTR(host_tcb(middle), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

// An unlock that nobody waits for still lowers a holder that a ceiling lifted,
// and the task that now outranks it gets the processor.
static void test_tk_unl_mtx_lowering_the_holder_lets_another_task_run(void) {
  const ID mtxid = create_mutex(TA_CEILING, LEVEL_A);
  const ID middle = host_make_task(LEVEL_B);
  const ID holder = lock_as(LEVEL_C, mtxid);
  TEST_ASSERT_EQUAL_INT(LEVEL_A, current_priority(holder));
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_EQUAL_PTR(host_tcb(middle), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

// Unlocking is not a wait call: a task with interrupts disabled may do it, and
// they stay disabled.
static void test_tk_unl_mtx_allows_task_di_and_keeps_interrupts_off(void) {
  const ID mtxid = create_mutex(TA_TFIFO, 0);
  const ID owner = lock_as(LEVEL_C, mtxid);
  const ID waiter = wait_as(LEVEL_B, mtxid, TMO_FEVR);
  host_set_current(owner);
  UINT intsts = 0;
  DI(intsts);
  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(mtxid));
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  EI(intsts);
  TEST_ASSERT_TRUE(holds(waiter, mtxid));
  host_check_kernel_state();
}

// A mutex without a protocol (TA_TFIFO or TA_TPRI) changes no priority: its
// holder keeps the priority that a mutex with a ceiling or with inheritance
// gives it, whether it locks or unlocks the other one, and loses it only with
// the mutex that gave it.
static void test_a_mutex_without_a_protocol_keeps_the_lifted_priority(void) {
  static const struct {
    const char *name;
    ATR lifting; // The mutex that lifts the holder, or TA_TFIFO for none
    PRI lifted;
  } rows[] = {
      {"no other mutex", TA_TFIFO, LEVEL_C},
      {"a ceiling", TA_CEILING, LEVEL_B},
      {"inheritance", TA_INHERIT, LEVEL_A},
  };
  static const ATR plain_attributes[] = {TA_TFIFO, TA_TPRI};
  for (UINT a = 0; a < HOST_COUNT(plain_attributes); ++a) {
    for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
      const char *where = rows[i].name;
      const PRI lifted = rows[i].lifted;
      host_reset();
      const ID plain = create_mutex(plain_attributes[a], 0);
      const ID holder = host_make_task(LEVEL_C);
      host_set_current(holder);
      ID lifting = 0;
      if (rows[i].lifting != TA_TFIFO) {
        lifting = create_mutex(rows[i].lifting, LEVEL_B);
        TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(lifting, TMO_POL));
        if (rows[i].lifting == TA_INHERIT) {
          wait_as(LEVEL_A, lifting, TMO_FEVR);
          host_set_current(holder);
        }
      }
      check_priorities(holder, lifted, LEVEL_C, where);
      TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(plain, TMO_POL));
      check_priorities(holder, lifted, LEVEL_C, where);
      TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(plain));
      check_priorities(holder, lifted, LEVEL_C, where);
      TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(plain, TMO_POL));
      check_priorities(holder, lifted, LEVEL_C, where);
      if (lifting != 0) {
        TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(lifting));
      }
      check_priorities(holder, LEVEL_C, LEVEL_C, where);
      TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(plain));
      check_priorities(holder, LEVEL_C, LEVEL_C, where);
      host_check_kernel_state();
    }
  }
}

// A mutex without a protocol that goes from one lifted task to another changes
// the priority of neither.
static void
test_a_mutex_without_a_protocol_changes_hands_between_lifted_tasks(void) {
  const ID plain = create_mutex(TA_TFIFO, 0);
  const ID inherit = create_mutex(TA_INHERIT, 0);
  const ID ceiling = create_mutex(TA_CEILING, LEVEL_AB);
  const ID waiter = lock_as(LEVEL_C, inherit);
  const ID holder = lock_as(LEVEL_B, plain);
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(ceiling, TMO_POL));
  wait_with(waiter, plain, TMO_FEVR);
  wait_as(LEVEL_A, inherit, TMO_FEVR);
  host_set_current(holder);

  TEST_ASSERT_EQUAL(E_OK, tk_unl_mtx(plain));

  TEST_ASSERT_TRUE(holds(waiter, plain));
  check_priorities(holder, LEVEL_AB, LEVEL_B, "the old holder");
  check_priorities(waiter, LEVEL_A, LEVEL_C, "the new holder");
  TEST_ASSERT_TRUE(is_ready(waiter));
  host_check_kernel_state();
}

void run_mutex_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_cre_mtx_checks_arguments_before_isr_and_limit);
  RUN_TEST(test_tk_cre_mtx_accepts_every_protocol_and_the_ceiling_bounds);
  RUN_TEST(test_tk_cre_mtx_reuses_deleted_slot_and_refuses_when_full);
  RUN_TEST(test_tk_cre_and_del_mtx_allow_task_di_and_keep_interrupts_off);
  RUN_TEST(test_tk_del_mtx_checks_id_then_context_then_existence);
  RUN_TEST(test_tk_loc_mtx_checks_arguments_then_context_then_existence);
  RUN_TEST(test_tk_loc_mtx_locks_a_free_mutex_once_per_task);
  RUN_TEST(test_a_task_can_hold_several_mutexes);
  RUN_TEST(test_tk_unl_mtx_checks_id_then_context_then_existence_then_owner);
  RUN_TEST(test_tk_unl_mtx_leaves_a_mutex_nobody_waits_for_unlocked);
  RUN_TEST(test_tk_unl_mtx_hands_the_mutex_to_the_first_waiter);
  RUN_TEST(test_tk_unl_mtx_switches_to_a_higher_priority_new_holder);
  RUN_TEST(test_a_waiter_that_leaves_does_not_get_the_mutex);
  RUN_TEST(test_tk_del_mtx_ends_every_wait_and_frees_the_holder);
  RUN_TEST(test_the_end_of_a_task_unlocks_every_mutex_it_holds);
  RUN_TEST(test_tk_ref_mtx_checks_id_then_packet_then_context_then_existence);
  RUN_TEST(test_tk_ref_mtx_reports_the_holder_and_the_first_waiter);
  RUN_TEST(test_tk_ref_mtx_drops_a_waiter_that_leaves);
  RUN_TEST(test_tk_ref_mtx_allows_no_current_task_and_task_di);
  RUN_TEST(test_tk_loc_mtx_refuses_a_base_priority_above_the_ceiling);
  RUN_TEST(test_ta_ceiling_raises_the_holder_and_the_unlock_restores_it);
  RUN_TEST(test_only_a_ceiling_below_the_priority_changes_it);
  RUN_TEST(test_each_unlock_lowers_to_the_highest_ceiling_left);
  RUN_TEST(test_the_unlock_raises_the_new_holder_to_the_ceiling);
  RUN_TEST(test_the_end_and_the_delete_lower_the_holder);
  RUN_TEST(test_tk_chg_pri_refuses_a_base_priority_above_a_ceiling);
  RUN_TEST(
      test_tk_chg_pri_refuses_priority_above_ceiling_for_waiting_suspended_task);
  RUN_TEST(test_tk_chg_pri_keeps_the_ceiling_boost);
  RUN_TEST(test_a_mutex_does_not_make_the_running_holder_yield);
  RUN_TEST(test_ta_inherit_lifts_the_holder_to_its_best_waiter);
  RUN_TEST(test_tk_rsm_tsk_readies_suspended_holder_at_priority_a_waiter_lent);
  RUN_TEST(test_the_unlock_puts_an_inheriting_holder_back);
  RUN_TEST(test_a_waiter_that_leaves_lowers_the_inheriting_holder);
  RUN_TEST(test_ta_inherit_lends_priority_of_waiting_suspended_task);
  RUN_TEST(
      test_tk_unl_mtx_hands_mutex_to_waiting_suspended_task_which_stays_suspended);
  RUN_TEST(test_inheritance_goes_along_a_chain_of_waits);
  RUN_TEST(test_tk_chg_pri_on_a_waiter_moves_the_holders);
  RUN_TEST(test_tk_del_mtx_ends_the_inheritance);
  RUN_TEST(test_ceilings_and_inheritance_add_up_to_the_best);
  RUN_TEST(test_a_ceiling_above_the_best_waiter_keeps_the_holder_at_it);
  RUN_TEST(test_the_best_waiter_of_several_mutexes_lifts_the_holder);
  RUN_TEST(test_tk_del_mtx_lowers_the_chain_behind_a_waiting_holder);
  RUN_TEST(test_a_deadlock_does_not_loop_the_inheritance);
  RUN_TEST(test_a_lifted_task_may_lock_a_ceiling_below_its_priority);
  RUN_TEST(test_tk_chg_pri_on_a_lifted_holder_stops_at_the_best_waiter);
  RUN_TEST(test_tk_chg_pri_to_the_priority_of_the_mutex_yields_to_peers);
  RUN_TEST(test_a_ready_holder_goes_behind_the_tasks_of_its_new_level);
  RUN_TEST(test_a_waiter_below_a_ready_holder_does_not_move_it);
  RUN_TEST(test_tk_chg_pri_keeps_the_place_of_a_lifted_ready_holder);
  RUN_TEST(test_tk_del_mtx_asks_for_a_switch_when_a_waiter_outranks);
  RUN_TEST(test_tk_del_mtx_lowering_the_holder_lets_another_task_run);
  RUN_TEST(test_tk_unl_mtx_lowering_the_holder_lets_another_task_run);
  RUN_TEST(test_tk_unl_mtx_allows_task_di_and_keeps_interrupts_off);
  RUN_TEST(test_a_mutex_without_a_protocol_keeps_the_lifted_priority);
  RUN_TEST(test_a_mutex_without_a_protocol_changes_hands_between_lifted_tasks);
}
