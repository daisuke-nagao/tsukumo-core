/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "mailbox.h"
#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "list.h"
#include "object_id.h"
#include "task.h"
#include "timer.h"
#include <tk/dbgspt.h>

#include <tk/tkernel.h>

// Array of mailbox control blocks
MBXCB tkmc_mbxcbs[CFN_MAX_MBXID];
_Static_assert(CFN_MAX_MBXID < TKMC_NOEXS_MASK,
               "CFN_MAX_MBXID must be less than TKMC_NOEXS_MASK (0x80000000).");
// Free list that holds mailbox control blocks that are not yet allocated
static tkmc_list_head tkmc_free_mbxcb;

static tkmc_list_head *msg_link(T_MSG *msg) { return &msg->list; }

static T_MSG *msg_from_link(tkmc_list_head *link) {
  return tkmc_list_entry(link, T_MSG, list);
}

static void insert_msg_fifo(MBXCB *mbxcb, T_MSG *msg) {
  tkmc_list_add_tail(msg_link(msg), &mbxcb->mbx_queue);
}

// Queues msg behind the queued messages of the same or a higher priority, and
// ahead of those of a lower one (a lower msgpri is a higher priority).
//
// Interrupts are disabled for the call. A message that goes at the head or at
// the tail takes a constant number of steps. One that goes between two queued
// messages takes a number of steps up to the number of messages ahead of it, so
// Task-context measurements in Debug and MinSizeRel under QEMU meet the
// 31250-instruction reference budget for queues up to 256 messages. The queue
// remains unbounded. qemu-mailbox-cost checks the bound. Counts are in
// docs/developer/notes/mailbox-di-budget.md.
//
// Not done: one list per priority, which would make every insert constant but
// needs a limit on msgpri, and the specification gives none (any positive value
// is valid); and enabling interrupts during the scan, which would end the
// critical section of a caller that has interrupts off (a task inside DI(), the
// boot code) and would let the queue, or the mailbox itself, change under the
// cursor.
static void insert_msg_pri(MBXCB *mbxcb, T_MSG_PRI *msg) {
  tkmc_list_head *new_link = msg_link(&msg->msgque);
  tkmc_list_head *pos = mbxcb->mbx_queue.next;

  // A message that is not ahead of the last one goes at the tail. Checked
  // first, because the scan below would walk the whole queue for it.
  if (!tkmc_list_empty(&mbxcb->mbx_queue)) {
    const T_MSG_PRI *last =
        (const T_MSG_PRI *)msg_from_link(mbxcb->mbx_queue.prev);

    if (msg->msgpri >= last->msgpri) {
      tkmc_list_add_tail(new_link, &mbxcb->mbx_queue);
      return;
    }
  }

  while (pos != &mbxcb->mbx_queue) {
    T_MSG_PRI *queued = (T_MSG_PRI *)msg_from_link(pos);

    if (msg->msgpri < queued->msgpri) {
      tkmc_list_add(new_link, pos->prev);
      return;
    }
    pos = pos->next;
  }

  tkmc_list_add_tail(new_link, &mbxcb->mbx_queue);
}

// The first task on the wait queue needs no check of its state: every end of a
// wait takes the task off the queue (tkmc_complete_wait()).
static TCB *pop_waiting_receiver(MBXCB *mbxcb) {
  if (tkmc_list_empty(&mbxcb->wait_queue)) {
    return NULL;
  }
  TCB *tcb = tkmc_list_first_entry(&mbxcb->wait_queue, TCB, winfo.wait_queue);

  tkmc_list_del(&tcb->winfo.wait_queue);
  tkmc_init_list_head(&tcb->winfo.wait_queue);
  return tcb;
}

static void make_waiter_ready(TCB *tcb, ER cause, T_MSG *msg) {
  tcb->winfo.mailbox.msg = msg;
  tkmc_complete_wait(tcb, cause);
}

/**
 * @brief Initialize the mailbox control block (MBXCB) system.
 *
 * This function sets up the free list of mailbox control blocks (MBXCBs)
 * and initializes each control block with default values.
 *
 * @pre CFN_MAX_MBXID > 0
 * @post All MBXCBs are added to the free list and marked as non-existent.
 * @invariant The free list must always contain unallocated MBXCBs.
 */
void tkmc_init_mbxcb(void) {
  // Initialize the free list head.
  tkmc_init_list_head(&tkmc_free_mbxcb);

  // Iterate through all mailbox control blocks and initialize them.
  for (int i = 0; i < CFN_MAX_MBXID; ++i) {
    MBXCB *mbxcb = &tkmc_mbxcbs[i];
    *mbxcb = (MBXCB){
        // Set mbxid to (i+1) and mark as non-existent initially.
        .mbxid = (i + 1) | TKMC_NOEXS_MASK,
        .exinf = NULL, // Extended information (user data), initially NULL.
        .mbxatr = 0,   // Mailbox attributes; will be set on creation.
    };

    // Initialize the wait queue list head for each mailbox.
    tkmc_init_list_head(&mbxcb->wait_queue);

    // Initialize the mailbox queue list head for each mailbox.
    tkmc_init_list_head(&mbxcb->mbx_queue);

    // Add the mailbox control block's wait queue to the free list.
    tkmc_list_add_tail(&mbxcb->wait_queue, &tkmc_free_mbxcb);
  }
}

/**
 * @brief Create a mailbox object.
 *
 * This function allocates a mailbox control block (MBXCB) from the free list
 * and initializes it with the specified attributes and extended information.
 *
 * @param[in] pk_cmbx Pointer to the mailbox creation parameter structure.
 * @return The ID of the created mailbox, or an error code: E_PAR for a NULL
 *         packet, E_RSATR for an attribute bit the kernel does not support,
 *         E_LIMIT when no mailbox is left. A refusal changes nothing.
 *
 * @post If successful, a new mailbox is created and removed from the free list.
 * @invariant The free list must always contain unallocated MBXCBs.
 */
ID tk_cre_mbx(CONST T_CMBX *pk_cmbx) {
  if (pk_cmbx == NULL) {
    return E_PAR;
  }

  const ATR mbxatr = pk_cmbx->mbxatr;
  static const ATR VALID_MBXATR =
      TA_TFIFO | TA_TPRI | TA_MFIFO | TA_MPRI | TA_NODISWAI | TKMC_DSNAME_ATR;

  if ((mbxatr & ~VALID_MBXATR) != 0) {
    return E_RSATR; // Return error for invalid attributes.
  }

  ID new_mbxid = 0; // Initialize mailbox ID to 0.

  UINT intsts = 0; // Variable to store interrupt status.
  MBXCB *new_mbxcb = NULL;

  DI(intsts); // Disable interrupts to protect shared data.

  // Check if the free list is empty.
  if (tkmc_list_empty(&tkmc_free_mbxcb) == FALSE) {
    // Allocate a MBXCB from the free list.
    new_mbxcb = tkmc_list_first_entry(&tkmc_free_mbxcb, MBXCB, wait_queue);

    // Remove the allocated MBXCB from the free list.
    tkmc_list_del(&new_mbxcb->wait_queue);

    // Reinitialize the wait queue for the allocated MBXCB.
    tkmc_init_list_head(&new_mbxcb->wait_queue);
    tkmc_init_list_head(&new_mbxcb->mbx_queue);

    // Update mailbox ID to mark it as valid.
    new_mbxid = new_mbxcb->mbxid & ~TKMC_NOEXS_MASK;

    // Initialize the allocated MBXCB with the provided parameters.
    new_mbxcb->mbxid = new_mbxid;
    new_mbxcb->exinf = pk_cmbx->exinf;
    new_mbxcb->mbxatr = mbxatr; // The checked value, not a second read.
    TKMC_KEEP_DSNAME(new_mbxcb, mbxatr, pk_cmbx);
  } else {
    // No available MBXCBs in the free list.
    new_mbxid = (ID)E_LIMIT; // Return error for resource limit.
  }

  EI(intsts); // Restore interrupts.

  return new_mbxid; // Return the new mailbox ID or error code.
}

/**
 * @brief Delete a mailbox object.
 *
 * Tasks that wait on the mailbox end their wait with E_DLT. Messages still
 * queued are left to the application: the kernel does not touch them, so their
 * link is undefined afterwards and they may be sent again. Interrupts are
 * disabled for a time that does not depend on the number of queued messages
 * (it grows with the number of waiting tasks, at most CFN_MAX_TSKID).
 */
ER tk_del_mbx(ID mbxid) {
  if (!tkmc_id_in_range(mbxid, CFN_MAX_MBXID)) {
    return E_ID;
  }
  MBXCB *mbxcb = &tkmc_mbxcbs[mbxid - 1];
  UINT intsts = 0;

  DI(intsts);

  if ((mbxcb->mbxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  TCB *tcb = NULL;
  while ((tcb = pop_waiting_receiver(mbxcb)) != NULL) {
    make_waiter_ready(tcb, E_DLT, NULL);
  }

  // The queued messages are not visited. The application owns them, and
  // tk_snd_mbx() overwrites a message's link, so a deleted mailbox that still
  // linked them would not harm a later send of one of them.
  mbxcb->mbxid = mbxid | TKMC_NOEXS_MASK;
  mbxcb->exinf = NULL;
  mbxcb->mbxatr = 0;
  tkmc_init_list_head(&mbxcb->wait_queue);
  tkmc_init_list_head(&mbxcb->mbx_queue);
  tkmc_list_add_tail(&mbxcb->wait_queue, &tkmc_free_mbxcb);

  tkmc_dispatch_if_needed();

  EI(intsts);
  return E_OK;
}

/**
 * @brief Send a message to a mailbox.
 *
 * This function sends a message to the specified mailbox. If tasks are waiting
 * for messages in the mailbox, the message is delivered to the highest-priority
 * waiting task. Otherwise, the message is added to the mailbox's message queue.
 *
 * @param[in] mbxid Mailbox ID.
 * @param[in] pk_msg Pointer to the message to be sent.
 * @return E_OK on success, or an error code such as E_ID, E_PAR, or E_NOEXS.
 *
 * Interrupts are disabled for a time that does not depend on the number of
 * queued messages, except for a TA_MPRI message that goes between two queued
 * ones (see insert_msg_pri()), whose time grows with the messages ahead of it.
 * The QEMU reference is for task-context sends. Hardware latency requires
 * target-specific measurement.
 *
 *
 * @pre mbxid > 0 && mbxid <= CFN_MAX_MBXID
 * @pre pk_msg != NULL
 * @post The message is either delivered to a waiting task or added to the
 *       mailbox's message queue.
 * @invariant The mailbox's message queue and wait queue must remain consistent.
 */
ER tk_snd_mbx(ID mbxid, T_MSG *pk_msg) {
  // Validate the mailbox ID.
  if (!tkmc_id_in_range(mbxid, CFN_MAX_MBXID)) {
    return E_ID; // Invalid mailbox ID.
  }

  // Validate the message pointer.
  if (pk_msg == NULL) {
    return E_PAR; // Invalid parameter.
  }

  // Retrieve the mailbox control block.
  MBXCB *mbxcb = &tkmc_mbxcbs[mbxid - 1];

  UINT intsts = 0;
  DI(intsts); // Disable interrupts to protect shared data.

  // Check if the mailbox exists.
  if ((mbxcb->mbxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS; // Mailbox does not exist.
  }

  // Handle priority-based message validation for TA_MPRI.
  if (mbxcb->mbxatr & TA_MPRI) {
    T_MSG_PRI *msg_pri = (T_MSG_PRI *)pk_msg;
    if (msg_pri->msgpri <= 0) {
      EI(intsts);
      return E_PAR; // Invalid message priority.
    }
  }

  // Check if there are tasks waiting for messages in the mailbox.
  TCB *tcb = pop_waiting_receiver(mbxcb);
  if (tcb != NULL) {
    make_waiter_ready(tcb, E_OK, pk_msg);
    tkmc_dispatch_if_needed();
  } else {
    // No tasks are waiting; add the message to the mailbox queue.
    if (mbxcb->mbxatr & TA_MPRI) {
      insert_msg_pri(mbxcb, (T_MSG_PRI *)pk_msg);
    } else {
      insert_msg_fifo(mbxcb, pk_msg);
    }
  }

  EI(intsts);  // Restore interrupts.
  return E_OK; // Success.
}

static ER rcv_mbx_ticks(ID mbxid, T_MSG **ppk_msg, D tmout) {
  if (!tkmc_id_in_range(mbxid, CFN_MAX_MBXID)) {
    return E_ID;
  }
  if (ppk_msg == NULL || tmout < TMO_FEVR) {
    return E_PAR;
  }
  MBXCB *mbxcb = &tkmc_mbxcbs[mbxid - 1];
  UINT intsts = 0;

  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }

  if ((mbxcb->mbxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  if (tkmc_wait_disabled(current, TTW_MBX, mbxcb->mbxatr)) {
    EI(intsts);
    return E_DISWAI;
  }

  if (!tkmc_list_empty(&mbxcb->mbx_queue)) {
    tkmc_list_head *link = mbxcb->mbx_queue.next;
    T_MSG *msg = msg_from_link(link);

    tkmc_list_del(link);
    tkmc_init_list_head(link);

    *ppk_msg = msg;
    EI(intsts);
    return E_OK;
  }

  if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  }

  TCB *tcb = current;
  tcb->winfo.mailbox.msg = NULL;
  tkmc_init_list_head(&tcb->winfo.wait_queue);
  tkmc_insert_waiter(&mbxcb->wait_queue, tcb, (mbxcb->mbxatr & TA_TPRI) != 0);

  tkmc_start_wait(tmout, TTW_MBX, mbxid, mbxcb->mbxatr);

  EI(intsts);

  DI(intsts);

  // The call that ended the wait took the task off the wait queue and the
  // timer queue and cleared its wait (tkmc_complete_wait()).
  ER ercd = ((volatile TCB *)current)->wupcause;

  if (ercd == E_OK) {
    *ppk_msg = current->winfo.mailbox.msg;
  }

  current->winfo.mailbox.msg = NULL;
  current->wupcause = E_OK;

  EI(intsts);

  return ercd;
}

/**
 * @brief Receive a message from a mailbox.
 *
 * tmout is TMO_POL, TMO_FEVR, or 1 to INT_MAX ms, counted as in tk_slp_tsk().
 *
 * Returns E_CTX if there is no current task, execution is in an ISR, or
 * interrupts or dispatch are disabled (see tk_slp_tsk()). The context check
 * comes before the mailbox is looked at, so even a queued message is refused;
 * nothing is changed and *ppk_msg is not written.
 *
 * Returns E_DISWAI if the caller disabled TTW_MBX with tk_dis_wai() and the
 * mailbox was not made with TA_NODISWAI. That check follows E_NOEXS and comes
 * before the message is looked at: even a queued message and a poll are
 * refused, and nothing is changed. A wait that tk_dis_wai() ends returns
 * E_DISWAI too.
 */
ER tk_rcv_mbx(ID mbxid, T_MSG **ppk_msg, TMO tmout) {
  return rcv_mbx_ticks(mbxid, ppk_msg, tkmc_timeout_ticks(tmout));
}

/**
 * @brief Refer to the state of a mailbox.
 *
 * Writes into pk_rmbx: exinf as created, wtsk (the task at the head of the wait
 * queue, or 0) and pk_msg (the message tk_rcv_mbx() takes next, or NULL if none
 * is queued). Whenever a task waits no message is queued, so pk_msg is NULL or
 * wtsk is 0. Not a wait call: a task with interrupts disabled, a handler and
 * start-up code before the first task may call it. Interrupts are disabled for
 * a time that does not depend on the number of queued messages.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL pk_rmbx,
 *         then E_NOEXS if the mailbox does not exist. A refusal writes
 *         nothing into pk_rmbx.
 */
ER tk_ref_mbx(ID mbxid, T_RMBX *pk_rmbx) {
  if (!tkmc_id_in_range(mbxid, CFN_MAX_MBXID)) {
    return E_ID;
  }
  if (pk_rmbx == NULL) {
    return E_PAR;
  }
  const MBXCB *mbxcb = &tkmc_mbxcbs[mbxid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((mbxcb->mbxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  pk_rmbx->exinf = mbxcb->exinf;
  pk_rmbx->wtsk = tkmc_first_waiter_id(&mbxcb->wait_queue);
  pk_rmbx->pk_msg = tkmc_list_empty(&mbxcb->mbx_queue)
                        ? NULL
                        : msg_from_link(mbxcb->mbx_queue.next);
  EI(intsts);
  return E_OK;
}

/** @brief tk_rcv_mbx() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_rcv_mbx_u(ID mbxid, T_MSG **ppk_msg, TMO_U tmout_u) {
  return rcv_mbx_ticks(mbxid, ppk_msg, tkmc_timeout_ticks_u(tmout_u));
}

// Refers to the mailbox IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_mbx(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_MBXID; ++i) {
    if ((tkmc_mbxcbs[i].mbxid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_mbxcbs[i].mbxid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the state of the object as tk_ref_mbx() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_mbx(ID mbxid, TD_RMBX *pk_rmbx) { return tk_ref_mbx(mbxid, pk_rmbx); }

#if TKM_USE_DSNAME
ER tkmc_mbx_dsname(ID mbxid, UB **name) {
  MBXCB *const mbxcb = &tkmc_mbxcbs[mbxid - 1];
  return tkmc_find_dsname((mbxcb->mbxid & TKMC_NOEXS_MASK) == 0, mbxcb->mbxatr,
                          mbxcb->dsname, name);
}
#endif

// Refers to the tasks that wait to receive from the mailbox, from the head of
// the wait queue. See docs/kernel/behavior.md#debugger-support.
INT td_mbx_que(ID mbxid, ID list[], INT nent) {
  if (!tkmc_id_in_range(mbxid, CFN_MAX_MBXID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const MBXCB *cb = &tkmc_mbxcbs[mbxid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->mbxid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->wait_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_MAILBOX
#include "svc_trace_wrappers.h"
