/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/interrupt.h>
#include <tk/tkernel.h>

#include "context.h"
#include "device.h"
#include "dispatch.h"
#include "list.h"
#include "task.h"
#include "timer.h"

REQCB tkmc_reqcbs[CFN_MAX_REQDEV];

// The number of tk_sus_dev(TD_DISSUS) calls that no TD_ENASUS undid.
// TD_SUSPEND is refused while it is not 0.
UINT tkmc_dissus_count;

// A limit above the 255 that the specification asks for, as for
// TPW_DISLOWPOW.
enum { DISSUS_MAX = 0xffff };

typedef ER (*OPEN_FN)(ID devid, UINT omode, void *exinf);
typedef ER (*CLOSE_FN)(ID devid, UINT option, void *exinf);
typedef ER (*EXEC_FN)(T_DEVREQ *devreq, TMO tmout, void *exinf);
typedef ER (*EXEC_FN_U)(T_DEVREQ *devreq, TMO_U tmout_u, void *exinf);
typedef INT (*WAIT_FN)(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf);
typedef INT (*WAIT_FN_U)(T_DEVREQ *devreq, INT nreq, TMO_U tmout_u,
                         void *exinf);
typedef ER (*ABORT_FN)(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf);
// The functions of a driver with TDA_DEV_D take the 64-bit packet. A call
// through a pointer of the other type is undefined, so each kind has its own.
typedef ER (*EXEC_FN_D)(T_DEVREQ_D *devreq, TMO tmout, void *exinf);
typedef ER (*EXEC_FN_UD)(T_DEVREQ_D *devreq, TMO_U tmout_u, void *exinf);
typedef INT (*WAIT_FN_D)(T_DEVREQ_D *devreq, INT nreq, TMO tmout, void *exinf);
typedef INT (*WAIT_FN_UD)(T_DEVREQ_D *devreq, INT nreq, TMO_U tmout_u,
                          void *exinf);
typedef ER (*ABORT_FN_D)(ID tskid, T_DEVREQ_D *devreq, INT nreq, void *exinf);
typedef INT (*EVENT_FN)(INT evttyp, void *evtinf, void *exinf);

// The devid of a device that is open: the physical device ID plus the unit.
static ID devid_of(const DEVCB *devcb, INT unitno) {
  return (ID)(((devcb - tkmc_devcbs + 1) << 8) + unitno);
}

static ID dd_of(const OPNCB *opncb) { return (ID)(opncb - tkmc_opncbs + 1); }

static ID reqid_of(const REQCB *reqcb) { return (ID)(reqcb - tkmc_reqcbs + 1); }

// The request that a packet belongs to.
static REQCB *reqcb_of(T_DEVREQ *devreq) {
  return tkmc_container_of(devreq, REQCB, req);
}

// A driver function runs as the quasi-task part of the calling task, as an
// event function of a subsystem does (see tk_evt_ssy()).
static void enter_driver(TCB *caller) {
  UINT intsts = 0;
  DI(intsts);
  ++caller->qtskcnt;
  EI(intsts);
}

// Ends the quasi-task part, with interrupts disabled. A task exception that is
// pending starts here, and its handler may end the task, so a call finishes its
// bookkeeping first (the request, the wait lists, the count that tk_cls_dev()
// waits for) and ends the quasi-task part last, in the same critical section.
static void leave_driver_locked(TCB *caller) {
  if (--caller->qtskcnt == 0 && caller->pendtex != 0) {
    dispatch();
  }
}

// For a call that has nothing to finish after the driver function.
static void leave_driver(TCB *caller) {
  UINT intsts = 0;
  DI(intsts);
  leave_driver_locked(caller);
  EI(intsts);
}

static TMO_U microseconds(TMO tmout) {
  return tmout == TMO_FEVR ? TMO_FEVR : (TMO_U)tmout * 1000;
}

static BOOL is_large(const T_DDEV *ddev) {
  return (ddev->drvatr & TDA_DEV_D) != 0;
}

// The driver gets the limit in its own unit: a driver in ms gets the limit
// rounded up to whole ms, and the most that TMO holds for a longer one.
static TMO driver_timeout_ms(TMO_U us) {
  return us <= 0 ? (TMO)us : (TMO)tkmc_us_to_ms((UD)us, __INT_MAX__);
}

// A driver in us gets the limit as it is, so the conversion to ms, which is a
// 64-bit division, belongs to the other branch only.
static ER call_exec(const T_DDEV *ddev, REQCB *reqcb, TMO_U tmout_u) {
  if ((ddev->drvatr & TDA_TMO_U) != 0) {
    return is_large(ddev)
               ? ((EXEC_FN_UD)ddev->execfn)(&reqcb->req_d, tmout_u, ddev->exinf)
               : ((EXEC_FN_U)ddev->execfn)(&reqcb->req, tmout_u, ddev->exinf);
  }
  const TMO ms = driver_timeout_ms(tmout_u);
  return is_large(ddev)
             ? ((EXEC_FN_D)ddev->execfn)(&reqcb->req_d, ms, ddev->exinf)
             : ((EXEC_FN)ddev->execfn)(&reqcb->req, ms, ddev->exinf);
}

// list is the first request of the list that the packets link.
static INT call_wait(const T_DDEV *ddev, REQCB *list, INT nreq, TMO_U tmout_u) {
  if ((ddev->drvatr & TDA_TMO_U) != 0) {
    return is_large(ddev) ? ((WAIT_FN_UD)ddev->waitfn)(&list->req_d, nreq,
                                                       tmout_u, ddev->exinf)
                          : ((WAIT_FN_U)ddev->waitfn)(&list->req, nreq, tmout_u,
                                                      ddev->exinf);
  }
  const TMO ms = driver_timeout_ms(tmout_u);
  return is_large(ddev)
             ? ((WAIT_FN_D)ddev->waitfn)(&list->req_d, nreq, ms, ddev->exinf)
             : ((WAIT_FN)ddev->waitfn)(&list->req, nreq, ms, ddev->exinf);
}

static ER call_abort(const T_DDEV *ddev, ID tskid, REQCB *list, INT nreq) {
  return is_large(ddev)
             ? ((ABORT_FN_D)ddev->abortfn)(tskid, &list->req_d, nreq,
                                           ddev->exinf)
             : ((ABORT_FN)ddev->abortfn)(tskid, &list->req, nreq, ddev->exinf);
}

static ID wait_request(ID dd, ID reqid, SZ *asize, ER *ioer, TMO_U tmout_u);

// The next request of the list that the packets link, or NULL.
static REQCB *next_request(const REQCB *reqcb) {
  return reqcb->req.next == NULL ? NULL : reqcb_of(reqcb->req.next);
}

// The result of a request: its place in the packet follows the start number,
// so it depends on the layout.
static SZ packet_asize(const REQCB *reqcb, BOOL large) {
  return large ? reqcb->req_d.asize : reqcb->req.asize;
}

static ER packet_error(const REQCB *reqcb, BOOL large) {
  return large ? reqcb->req_d.error : reqcb->req.error;
}

// Whether the caller may call the I/O calls: a task, with interrupts and
// dispatch enabled. intsts is the interrupt state at entry.
static BOOL may_call(UINT intsts) { return tkmc_can_block(intsts); }

// Whether the unit has an open descriptor. The descriptors that are out of the
// list (RETIRED), among them the one that tk_cls_dev() is closing, do not
// count. Called with interrupts disabled.
static BOOL is_open_elsewhere(const DEVCB *devcb, INT unitno) {
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    const OPNCB *opncb = &tkmc_opncbs[i];
    if (opncb->state != TKMC_OPN_FREE && opncb->state != TKMC_OPN_RETIRED &&
        opncb->devcb == devcb && opncb->unitno == unitno) {
      return TRUE;
    }
  }
  return FALSE;
}

// E_BUSY if the modes of the descriptors that are open now (those of the unit,
// of the physical device and of every subunit when the physical device is
// opened) forbid omode, as the table of tk_opn_dev() says. Called with
// interrupts disabled.
static ER check_open_mode(const DEVCB *devcb, INT unitno, UINT omode) {
  INT readers = 0;
  INT writers = 0;
  INT rexcl = 0;
  INT wexcl = 0;
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    const OPNCB *opncb = &tkmc_opncbs[i];
    if (opncb->state == TKMC_OPN_FREE || opncb->devcb != devcb) {
      continue;
    }
    // A descriptor cannot rely on unfinished setup or race the last close.
    if (opncb->unitno == unitno && (opncb->state == TKMC_OPN_OPENING ||
                                    opncb->state == TKMC_OPN_RETIRED)) {
      return E_BUSY;
    }
    if (opncb->state == TKMC_OPN_RETIRED) {
      continue;
    }
    if (unitno == 0 || opncb->unitno == 0 || opncb->unitno == unitno) {
      readers += (opncb->omode & TD_READ) != 0;
      writers += (opncb->omode & TD_WRITE) != 0;
      rexcl += (opncb->omode & (TD_EXCL | TD_REXCL)) != 0;
      wexcl += (opncb->omode & (TD_EXCL | TD_WEXCL)) != 0;
    }
  }
  if (((omode & (TD_EXCL | TD_REXCL)) != 0 && readers > 0) ||
      ((omode & (TD_EXCL | TD_WEXCL)) != 0 && writers > 0) ||
      ((omode & TD_READ) != 0 && rexcl > 0) ||
      ((omode & TD_WRITE) != 0 && wexcl > 0)) {
    return E_BUSY;
  }
  return E_OK;
}

/**
 * @brief Open a device.
 *
 * devnm is the physical name of a registered device, or a logical name: the
 * physical name followed by the number of a subunit. The call checks that the
 * open modes allow the descriptor (the table in the specification), takes one
 * of the CFN_MAX_OPNDEV entries and one semaphore of the system that
 * tk_cls_dev() waits on, and calls the open function of the driver in the
 * caller as a quasi-task part. A device that is open already calls it again
 * only with TDA_OPENREQ. A task, with interrupts and dispatch enabled, may call
 * it.
 *
 * @param devnm The device name.
 * @param omode TD_READ, TD_WRITE or TD_UPDATE, and TD_EXCL, TD_WEXCL or
 *        TD_REXCL.
 * @return The device descriptor, 1 or more; E_PAR for a NULL name and for an
 *         omode without TD_UPDATE bits; E_CTX in an ISR, with interrupts or
 *         dispatch disabled and before the first task; E_NOEXS for a name that
 *         is not registered or whose subunit does not exist; E_BUSY if the open
 *         modes forbid it or the unit is opening or retiring; E_LIMIT if no
 *         descriptor or no semaphore is left; the error of the open function.
 *         The checks run in this order. A refusal opens nothing, and the error
 *         of the open function frees the descriptor again.
 */
ID tk_opn_dev(CONST UB *devnm, UINT omode) {
  if (devnm == NULL || (omode & TD_UPDATE) == 0) {
    return E_PAR;
  }
  UB physical[L_DEVNM + 1];
  INT unitno = 0;
  const BOOL name_ok = tkmc_split_device_name(devnm, physical, &unitno);

  UINT intsts = 0;
  DI(intsts);
  if (!may_call(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  DEVCB *const devcb = name_ok ? tkmc_find_devcb(physical) : NULL;
  if (devcb == NULL || unitno > devcb->ddev.nsub) {
    EI(intsts);
    return E_NOEXS;
  }
  ER ercd = check_open_mode(devcb, unitno, omode);
  if (ercd != E_OK) {
    EI(intsts);
    return ercd;
  }
  OPNCB *opncb = NULL;
  for (UINT i = 0; i < CFN_MAX_OPNDEV && opncb == NULL; ++i) {
    if (tkmc_opncbs[i].state == TKMC_OPN_FREE) {
      opncb = &tkmc_opncbs[i];
    }
  }
  if (opncb == NULL) {
    EI(intsts);
    return E_LIMIT;
  }
  // Created in this critical section, with the descriptor that holds it: a
  // task that ends between the two would leave a semaphore that nothing frees.
  const ID semid =
      tk_cre_sem(&(T_CSEM){.exinf = NULL,
                           .sematr = TA_TFIFO | TA_FIRST | TA_NODISWAI,
                           .isemcnt = 0,
                           .maxsem = 1});
  if (semid < E_OK) {
    EI(intsts);
    return E_LIMIT;
  }
  const T_DDEV ddev = devcb->ddev;
  const BOOL call_open =
      ddev.openfn != NULL &&
      (!is_open_elsewhere(devcb, unitno) || (ddev.drvatr & TDA_OPENREQ) != 0);
  *opncb = (OPNCB){.state = TKMC_OPN_OPENING,
                   .devcb = devcb,
                   .unitno = unitno,
                   .omode = omode,
                   .abort_semid = semid,
                   .owner = current->tskid};
  EI(intsts);

  TCB *const caller = current;
  if (call_open) {
    enter_driver(caller);
    ercd = ((OPEN_FN)ddev.openfn)(devid_of(devcb, unitno), omode, ddev.exinf);
  }

  DI(intsts);
  const ID dd = ercd < E_OK ? ercd : dd_of(opncb);
  if (ercd < E_OK) {
    // With the descriptor, so that the hook of a task that ends here finds the
    // semaphore deleted or the descriptor still holding it, never both.
    tk_del_sem(semid);
    *opncb = (OPNCB){0};
  } else {
    opncb->state = TKMC_OPN_OPEN;
  }
  if (call_open) {
    leave_driver_locked(caller);
  }
  EI(intsts);
  return dd;
}

// Called with interrupts disabled. Takes the request off its open device and
// makes it free.
static void free_request(REQCB *reqcb) {
  OPNCB *const opncb = reqcb->opncb;
  REQCB *previous = NULL;
  for (REQCB *r = opncb->first_req; r != reqcb; r = r->link) {
    previous = r;
  }
  if (previous == NULL) {
    opncb->first_req = reqcb->link;
  } else {
    previous->link = reqcb->link;
  }
  if (opncb->last_req == reqcb) {
    opncb->last_req = previous;
  }
  *reqcb = (REQCB){0};
}

// Called with interrupts disabled, when no call is in a driver function of the
// descriptor any more. Frees a descriptor that no task is going to close any
// more, with its semaphore and the requests that are done. A request that is
// not done may still be written by the driver, which got its packet and never
// told the end, so it stays, and the descriptor with it, retired and with no
// owner, for good: its slots are never handed out again.
static void release_opncb(OPNCB *opncb) {
  if (opncb->abort_semid != 0) {
    tk_del_sem(opncb->abort_semid);
    opncb->abort_semid = 0;
  }
  for (REQCB *r = opncb->first_req; r != NULL;) {
    REQCB *const next = r->link;
    if (r->done) {
      free_request(r);
    }
    r = next;
  }
  if (opncb->first_req != NULL) {
    opncb->state = TKMC_OPN_RETIRED;
    opncb->owner = 0;
    return;
  }
  *opncb = (OPNCB){0};
}

// Called with interrupts disabled by a task that has left a driver function:
// tells the task in tk_cls_dev() that one call returned, or frees the
// descriptor if that task has ended. abort_cnt is the count of that close, and
// a descriptor that is not closing has none.
static void notify_abort_done(OPNCB *opncb) {
  if (opncb->state != TKMC_OPN_CLOSING || --opncb->abort_cnt != 0) {
    return;
  }
  if (opncb->owner == 0) {
    release_opncb(opncb);
  } else {
    tk_sig_sem(opncb->abort_semid, 1);
  }
}

// Called with interrupts disabled when the abort call for the request has
// ended, or its issuer has. Frees the request if it is done and its descriptor
// is open, and tells tk_cls_dev() that the call is over. The request may be
// gone afterwards.
static void finish_abort(REQCB *reqcb) {
  OPNCB *const opncb = reqcb->opncb;
  reqcb->aborting = 0;
  if (reqcb->done && opncb->state == TKMC_OPN_OPEN) {
    free_request(reqcb);
  }
  notify_abort_done(opncb);
}

// Whether a task waits for the request with tk_wai_dev(dd, 0): the abort
// function is called once for that whole wait. Called with interrupts disabled.
static BOOL is_in_wait_list(const OPNCB *opncb, const REQCB *reqcb) {
  for (const REQCB *r = opncb->waireqlst; r != NULL; r = next_request(r)) {
    if (r == reqcb) {
      return TRUE;
    }
  }
  return FALSE;
}

// A terminated task cannot return from the driver, nor finish tk_opn_dev() or
// tk_cls_dev(). Drop its wait ownership before the ID can be reused, but keep
// the requests whose packets the driver holds. The descriptors it was opening
// or closing are out of the application's reach (tk_cls_dev() is E_ID for
// them), so they are released here, or by the last call in a driver function
// when there are any (see release_opncb()). The driver functions are not
// called for the ended task, nor
// unwound: the driver sees an open or a close that never finished. Open
// descriptors stay. Called for every ended task, with interrupts disabled.
void tkmc_detach_device_calls(ID tskid) {
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    REQCB *const r = &tkmc_reqcbs[i];
    if (r->tskid != tskid) {
      continue;
    }
    OPNCB *const opncb = r->opncb;
    if (is_in_wait_list(opncb, r)) {
      for (REQCB *d = opncb->waireqlst; d != NULL; d = next_request(d)) {
        d->tskid = 0;
      }
      opncb->waireqlst = NULL;
      opncb->nwaireq = 0;
    } else {
      if (r->waiting_one) {
        --opncb->waitone;
        r->waiting_one = FALSE;
      }
      r->tskid = 0;
    }
    notify_abort_done(opncb);
  }
  // The task never returns from tkmc_abort_device_requests(), which would end
  // the aborts it started: those whose abort function it was in, and those
  // that it had still to call. What the abort function did is unknown or never
  // happened, so the requests count as not aborted: tk_cls_dev() and the next
  // task exception call the abort function again for a task still in the
  // driver. A tk_cls_dev() that is already waiting skipped those requests, so
  // it is woken to scan again. The abort flag of the packet stays as the task
  // left it.
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    REQCB *const r = &tkmc_reqcbs[i];
    if (r->aborting == tskid) {
      OPNCB *const opncb = r->opncb;
      r->aborted = FALSE;
      finish_abort(r);
      if (opncb->state == TKMC_OPN_CLOSING && opncb->owner != 0 &&
          opncb->abort_cnt > 0) {
        tk_sig_sem(opncb->abort_semid, 1);
      }
    }
  }
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    OPNCB *const opncb = &tkmc_opncbs[i];
    if (opncb->owner != tskid || opncb->state == TKMC_OPN_FREE ||
        opncb->state == TKMC_OPN_OPEN) {
      continue;
    }
    if (opncb->state == TKMC_OPN_CLOSING && opncb->abort_cnt > 0) {
      opncb->owner = 0;
    } else {
      release_opncb(opncb);
    }
  }
}

// Enter and return with interrupts disabled. Pin all active packet lists
// before the first callback can let the target resume or close its device.
void tkmc_abort_device_requests(TCB *target, UINT restore_interrupts) {
  if (target == current || target->qtskcnt == 0) {
    return;
  }
  REQCB *pending = NULL;
  const ID tskid = target->tskid;
  const ID issuer_id = current->tskid;
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    REQCB *const r = &tkmc_reqcbs[i];
    OPNCB *const opncb = r->opncb;
    if (opncb == NULL || opncb->state != TKMC_OPN_OPEN || r->tskid != tskid ||
        r->aborted) {
      continue;
    }
    REQCB *const head = is_in_wait_list(opncb, r) ? opncb->waireqlst : r;
    const BOOL callback = opncb->devcb->ddev.abortfn != NULL;
    // Aborting a wait for several requests ends only the wait.
    if (head->req.next == NULL) {
      head->req.abort = TRUE;
    }
    for (REQCB *d = head; d != NULL; d = next_request(d)) {
      d->aborted = TRUE;
      d->aborting = callback ? issuer_id : 0;
    }
    if (callback) {
      head->abort_next = pending;
      pending = head;
    }
  }
  if (pending == NULL) {
    return;
  }
  TCB *const issuer = current;
  ++issuer->qtskcnt;
  while (pending != NULL) {
    REQCB *const head = pending;
    pending = head->abort_next;
    OPNCB *const opncb = head->opncb;
    const T_DDEV ddev = opncb->devcb->ddev;
    INT nreq = 0;
    for (REQCB *d = head; d != NULL; d = next_request(d)) {
      ++nreq;
    }
    EI(restore_interrupts);
    call_abort(&ddev, tskid, head, nreq);
    UINT intsts = 0;
    DI(intsts);
    for (REQCB *d = head; d != NULL;) {
      REQCB *const r = d;
      d = next_request(d);
      finish_abort(r);
    }
  }
  leave_driver_locked(issuer);
}

// Aborts what the tasks inside driver functions of the open device are doing,
// waits for those calls to return, and then finishes the requests that the
// driver has still to complete (a wait with the abort flag set). The caller
// is in the quasi-task part for the whole close, so that a task exception
// raised for it starts after the close has finished.
static void abort_all_requests(OPNCB *opncb, UINT intsts) {
  const T_DDEV ddev = opncb->devcb->ddev;
  // Counts every call that is in a driver function now, before interrupts go
  // on. The state is CLOSING, so no other call can start: each task that leaves
  // while the abort functions run is one of those counted, and the count does
  // not reach 0 before all of them have left. The caller is not counted, so
  // that a close whose task ends has exactly the calls that others still make.
  opncb->abort_cnt = 0;
  if (opncb->nwaireq > 0) {
    ++opncb->abort_cnt; // The task in the wait for any request
  }
  for (REQCB *r = opncb->first_req; r != NULL; r = r->link) {
    opncb->abort_cnt += r->aborting != 0;
    if (r->tskid != 0 && !is_in_wait_list(opncb, r)) {
      ++opncb->abort_cnt;
    }
  }

  // Aborts every call that is not aborted. A task whose abort was under way
  // ends while we wait (see tkmc_detach_device_calls()), and wakes the wait
  // below to scan again: the calls it had marked are not aborted any more.
  for (;;) {
    REQCB *const list = opncb->waireqlst;
    const INT nreq = opncb->nwaireq;
    BOOL abort_wait = FALSE;
    for (const REQCB *d = list; d != NULL; d = next_request(d)) {
      abort_wait |= !d->aborted;
    }
    REQCB *next = NULL;
    for (REQCB *r = opncb->first_req; r != NULL && next == NULL; r = r->link) {
      if (r->tskid != 0 && !r->aborted && !is_in_wait_list(opncb, r)) {
        next = r;
      }
    }
    if (abort_wait) {
      // A task waits for any of several requests: one call ends its wait.
      if (nreq == 1) {
        list->req.abort = TRUE;
      }
      for (REQCB *d = list; d != NULL; d = next_request(d)) {
        d->aborted = TRUE;
      }
      const ID waiter = list->tskid;
      EI(intsts);
      if (ddev.abortfn != NULL) {
        call_abort(&ddev, waiter, list, nreq);
      }
    } else if (next != NULL) {
      next->req.abort = TRUE;
      next->aborted = TRUE;
      const ID tskid = next->tskid;
      EI(intsts);
      if (ddev.abortfn != NULL) {
        call_abort(&ddev, tskid, next, 1);
      }
    } else if (opncb->abort_cnt > 0) {
      // tk_rel_wai() ends the wait without the count being 0: the tasks in
      // driver functions are still using the requests and this descriptor, so
      // wait again.
      EI(intsts);
      tk_wai_sem(opncb->abort_semid, 1, TMO_FEVR);
    } else {
      break;
    }
    DI(intsts);
  }

  // Requests that the driver accepted and the application never waited for:
  // wait for each to end, with the abort flag set, and free it.
  while (opncb->first_req != NULL) {
    REQCB *const reqcb = opncb->first_req;
    if (!reqcb->done && ddev.waitfn != NULL) {
      reqcb->req.abort = TRUE;
      reqcb->req.next = NULL;
      EI(intsts);
      call_wait(&ddev, reqcb, 1, TMO_FEVR);
      DI(intsts);
    }
    free_request(reqcb);
  }
  EI(intsts);
}

/**
 * @brief Close a device.
 *
 * Aborts the requests of the descriptor that are in a driver function (the
 * abort function of the driver, and the abort flag of every request), waits
 * for those driver functions to return (a tk_rel_wai() on the caller does not
 * end that wait), waits for the requests that the driver
 * accepted to end, calls the close function of the driver in the caller as a
 * quasi-task part, and frees the descriptor. The close function is called for
 * the last descriptor of the unit only, or for every one with TDA_OPENREQ, and
 * TD_EJECT reaches it only for the last. A task, with interrupts and dispatch
 * enabled, may call it.
 *
 * @param dd The device descriptor.
 * @param option TD_EJECT or 0.
 * @return E_OK or the error of the close function; E_ID for a descriptor that
 *         is out of range or not open; E_CTX in an ISR, with interrupts or
 *         dispatch disabled and before the first task. The checks run in this
 *         order. A refusal changes nothing.
 */
ER tk_cls_dev(ID dd, UINT option) {
  if (dd < 1 || dd > CFN_MAX_OPNDEV) {
    return E_ID;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_call(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  OPNCB *const opncb = &tkmc_opncbs[dd - 1];
  if (opncb->state != TKMC_OPN_OPEN) {
    EI(intsts);
    return E_ID;
  }
  opncb->state = TKMC_OPN_CLOSING;
  TCB *const caller = current;
  opncb->owner = caller->tskid;
  ++caller->qtskcnt; // Until the descriptor is free: see abort_all_requests()
  abort_all_requests(opncb, intsts);

  DI(intsts);
  const DEVCB *const devcb = opncb->devcb;
  const INT unitno = opncb->unitno;
  const T_DDEV ddev = devcb->ddev;
  const ID devid = devid_of(devcb, unitno);
  opncb->state = TKMC_OPN_RETIRED;
  CLOSE_FN closefn = (CLOSE_FN)ddev.closefn;
  if (is_open_elsewhere(devcb, unitno)) {
    option &= ~TD_EJECT;
    if ((ddev.drvatr & TDA_OPENREQ) == 0) {
      closefn = NULL;
    }
  }
  // Deleted with the state change: the hook of a task that ends in the close
  // function does not delete it again.
  tk_del_sem(opncb->abort_semid);
  opncb->abort_semid = 0;
  EI(intsts);

  ER ercd = E_OK;
  if (closefn != NULL) {
    ercd = closefn(devid, option, ddev.exinf);
  }
  DI(intsts);
  *opncb = (OPNCB){0};
  leave_driver_locked(caller);
  EI(intsts);
  return ercd;
}

static ID start_request(ID dd, D start_d, void *buf, SZ size, TMO_U tmout_u,
                        INT cmd) {
  if (dd < 1 || dd > CFN_MAX_OPNDEV) {
    return E_ID;
  }
  if (tmout_u < TMO_FEVR) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_call(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  OPNCB *const opncb = &tkmc_opncbs[dd - 1];
  if (opncb->state != TKMC_OPN_OPEN) {
    EI(intsts);
    return E_ID;
  }
  const T_DDEV ddev = opncb->devcb->ddev;
  const BOOL large = is_large(&ddev);
  if (!large && (start_d < -__INT_MAX__ - 1 || start_d > __INT_MAX__)) {
    EI(intsts);
    return E_PAR;
  }
  const UINT mode = cmd == TDC_READ ? TD_READ : TD_WRITE;
  if ((opncb->omode & mode) == 0) {
    EI(intsts);
    return E_OACV;
  }
  if (ddev.execfn == NULL) {
    EI(intsts);
    return E_NOSPT;
  }
  REQCB *reqcb = NULL;
  for (UINT i = 0; i < CFN_MAX_REQDEV && reqcb == NULL; ++i) {
    if (tkmc_reqcbs[i].opncb == NULL) {
      reqcb = &tkmc_reqcbs[i];
    }
  }
  if (reqcb == NULL) {
    EI(intsts);
    return E_LIMIT;
  }
  TCB *const caller = current;
  *reqcb = (REQCB){.opncb = opncb, .tskid = caller->tskid};
  if (large) {
    reqcb->req_d = (T_DEVREQ_D){.devid = devid_of(opncb->devcb, opncb->unitno),
                                .cmd = cmd,
                                .start_d = start_d,
                                .size = size,
                                .buf = buf};
  } else {
    reqcb->req = (T_DEVREQ){.devid = devid_of(opncb->devcb, opncb->unitno),
                            .cmd = cmd,
                            .start = (W)start_d,
                            .size = size,
                            .buf = buf};
  }
  if (opncb->last_req == NULL) {
    opncb->first_req = reqcb;
  } else {
    opncb->last_req->link = reqcb;
  }
  opncb->last_req = reqcb;
  ++caller->qtskcnt;
  EI(intsts);

  const ER ercd = call_exec(&ddev, reqcb, tmout_u);

  DI(intsts);
  reqcb->tskid = 0;
  const ID reqid = reqid_of(reqcb);
  if (ercd < E_OK) {
    // The driver did not take the request.
    if (opncb->state == TKMC_OPN_OPEN && !reqcb->aborting) {
      free_request(reqcb);
    } else {
      reqcb->done = TRUE;
    }
  }
  notify_abort_done(opncb);
  leave_driver_locked(caller);
  EI(intsts);
  return ercd < E_OK ? ercd : reqid;
}

/**
 * @brief Start reading from a device.
 *
 * Starts the request with the start function of the driver, in the caller as a
 * quasi-task part, and returns without waiting for the end: tk_wai_dev() waits
 * for it, and buf must stay until it has. The open mode applies to attribute
 * data as well as ordinary data. A task, with
 * interrupts and dispatch enabled, may call it.
 *
 * @param dd The device descriptor.
 * @param start The first data number, or the number of the attribute data.
 * @param buf Where the data goes.
 * @param size The size, in the unit of the device.
 * @param tmout The time in ms that the driver may wait to accept the request,
 *        TMO_POL or TMO_FEVR.
 * @return The request ID, 1 or more; E_ID for a descriptor that is out of
 * range; E_PAR for a tmout below TMO_FEVR; E_CTX in an ISR, with interrupts or
 *         dispatch disabled and before the first task; E_ID for a descriptor
 *         that is not open; E_OACV if the open mode does not allow reading;
 *         E_NOSPT if the driver has no start function; E_LIMIT if
 *         CFN_MAX_REQDEV requests are in use; the error of the start function.
 *         The checks run in this order. An error frees the request again.
 */
ID tk_rea_dev(ID dd, W start, void *buf, SZ size, TMO tmout) {
  return start_request(dd, start, buf, size, microseconds(tmout), TDC_READ);
}

/**
 * @brief Start reading from a device, with a 64-bit start number and a limit in
 * microseconds.
 *
 * As tk_rea_dev(). A driver without TDA_DEV_D gets the start number as a W, and
 * a start_d that does not fit is E_PAR; a driver without TDA_TMO_U gets the
 * limit rounded up to whole ms (at most INT_MAX ms). The open mode applies to
 * all start numbers.
 *
 * @param dd The device descriptor.
 * @param start_d The first data number, or the number of the attribute data.
 * @param buf Where the data goes.
 * @param size The size, in the unit of the device.
 * @param tmout_u The time in us that the driver may wait to accept the request,
 *        TMO_POL or TMO_FEVR.
 * @return The request ID; the errors of tk_rea_dev(), and E_PAR for a start_d
 *         that does not fit W when the driver has no TDA_DEV_D. That E_PAR
 *         comes after E_ID for a descriptor that is not open and before
 *         E_OACV.
 */
ID tk_rea_dev_du(ID dd, D start_d, void *buf, SZ size, TMO_U tmout_u) {
  return start_request(dd, start_d, buf, size, tmout_u, TDC_READ);
}

/**
 * @brief Start writing to a device.
 *
 * As tk_rea_dev(), for writing: the open mode must allow it.
 *
 * @param dd The device descriptor.
 * @param start The first data number, or the number of the attribute data.
 * @param buf The data.
 * @param size The size, in the unit of the device.
 * @param tmout The time in ms that the driver may wait to accept the request.
 * @return The request ID; the errors of tk_rea_dev().
 */
ID tk_wri_dev(ID dd, W start, CONST void *buf, SZ size, TMO tmout) {
  return start_request(dd, start, (void *)buf, size, microseconds(tmout),
                       TDC_WRITE);
}

/**
 * @brief Start writing to a device, with a 64-bit start number and a limit in
 * microseconds.
 *
 * As tk_rea_dev_du(), for writing: the open mode must allow it.
 *
 * @param dd The device descriptor.
 * @param start_d The first data number, or the number of the attribute data.
 * @param buf The data.
 * @param size The size, in the unit of the device.
 * @param tmout_u The time in us that the driver may wait to accept the request.
 * @return The request ID; the errors of tk_rea_dev_du().
 */
ID tk_wri_dev_du(ID dd, D start_d, CONST void *buf, SZ size, TMO_U tmout_u) {
  return start_request(dd, start_d, (void *)buf, size, tmout_u, TDC_WRITE);
}

/**
 * @brief Wait for the end of a request that tk_rea_dev() or tk_wri_dev()
 * started.
 *
 * Calls the wait function of the driver in the caller as a quasi-task part.
 * With reqid 0 it waits for any request of dd that the driver has accepted
 * (those that a task is still starting do not count). The size and the error
 * of the request go to asize and ioer, and the request ends; with an error as
 * the return value (a time out, an abort) they are not written and the request
 * goes on. Two tasks cannot wait for the same request, and a task cannot wait
 * for any request while another waits for one.
 *
 * @param dd The device descriptor.
 * @param reqid The request ID, or 0 for any request of dd.
 * @param asize Where the size of the request goes.
 * @param ioer Where the error of the request goes.
 * @param tmout The time in ms to wait, TMO_POL or TMO_FEVR.
 * @return The ID of the request that ended; E_ID for a descriptor or a request
 *         that is out of range, not open or not of dd; E_PAR for a NULL asize
 *         or ioer and for a tmout below TMO_FEVR; E_CTX in an ISR, with
 *         interrupts or dispatch disabled and before the first task; E_OBJ if
 *         another task waits for the request; E_NOEXS if reqid is 0 and no
 *         request is there to wait for; E_NOSPT if the driver has no wait
 *         function; the error of the wait function (E_TMOUT, E_ABORT).
 */
ID tk_wai_dev(ID dd, ID reqid, SZ *asize, ER *ioer, TMO tmout) {
  return wait_request(dd, reqid, asize, ioer, microseconds(tmout));
}

/**
 * @brief Wait for the end of a request, with a limit in microseconds.
 *
 * As tk_wai_dev(). A driver without TDA_TMO_U gets the limit rounded up to
 * whole ms (at most INT_MAX ms).
 *
 * @param dd The device descriptor.
 * @param reqid The request ID, or 0 for any request of dd.
 * @param asize Where the size of the request goes.
 * @param ioer Where the error of the request goes.
 * @param tmout_u The time in us to wait, TMO_POL or TMO_FEVR.
 * @return The ID of the request that ended, or an error: those of tk_wai_dev().
 */
ID tk_wai_dev_u(ID dd, ID reqid, SZ *asize, ER *ioer, TMO_U tmout_u) {
  return wait_request(dd, reqid, asize, ioer, tmout_u);
}

static ID wait_request(ID dd, ID reqid, SZ *asize, ER *ioer, TMO_U tmout_u) {
  if (dd < 1 || dd > CFN_MAX_OPNDEV || reqid < 0 || reqid > CFN_MAX_REQDEV) {
    return E_ID;
  }
  if (asize == NULL || ioer == NULL || tmout_u < TMO_FEVR) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_call(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  OPNCB *const opncb = &tkmc_opncbs[dd - 1];
  if (opncb->state != TKMC_OPN_OPEN) {
    EI(intsts);
    return E_ID;
  }
  const T_DDEV ddev = opncb->devcb->ddev;
  const BOOL large = is_large(&ddev);
  TCB *const caller = current;
  REQCB *list = NULL;
  INT nreq = 0;
  if (reqid == 0) {
    if (opncb->nwaireq > 0 || opncb->waitone > 0) {
      EI(intsts);
      return E_OBJ;
    }
    REQCB *last = NULL;
    for (REQCB *r = opncb->first_req; r != NULL; r = r->link) {
      if (r->tskid != 0 || r->done || r->aborting) {
        continue;
      }
      if (last == NULL) {
        list = r;
      } else {
        last->req.next = &r->req;
      }
      last = r;
      ++nreq;
    }
    if (nreq == 0) {
      EI(intsts);
      return E_NOEXS;
    }
    last->req.next = NULL;
  } else {
    REQCB *const r = &tkmc_reqcbs[reqid - 1];
    if (r->opncb != opncb || r->done) {
      EI(intsts);
      return E_ID;
    }
    if (opncb->nwaireq > 0 || r->tskid != 0 || r->aborting) {
      EI(intsts);
      return E_OBJ;
    }
    r->req.next = NULL;
    list = r;
    nreq = 1;
  }
  if (ddev.waitfn == NULL) {
    EI(intsts);
    return E_NOSPT;
  }
  for (REQCB *r = list; r != NULL; r = next_request(r)) {
    r->tskid = caller->tskid;
    r->aborted = FALSE;
  }
  if (reqid == 0) {
    opncb->waireqlst = list;
    opncb->nwaireq = nreq;
  } else {
    list->waiting_one = TRUE;
    ++opncb->waitone;
  }
  ++caller->qtskcnt;
  EI(intsts);

  const INT creqno = call_wait(&ddev, list, nreq, tmout_u);

  DI(intsts);
  ER ercd = E_OK;
  if (creqno < E_OK) {
    ercd = creqno;
  } else if (creqno >= nreq) {
    ercd = E_SYS;
  }
  if (reqid == 0) {
    opncb->nwaireq = 0;
    opncb->waireqlst = NULL;
  } else {
    list->waiting_one = FALSE;
    --opncb->waitone;
  }
  REQCB *completed = NULL;
  INT index = 0;
  for (REQCB *r = list; r != NULL; r = next_request(r), ++index) {
    if (index == creqno && ercd == E_OK) {
      completed = r;
      *asize = packet_asize(r, large);
      *ioer = packet_error(r, large);
    }
    r->tskid = 0;
  }
  const ID done_reqid = completed != NULL ? reqid_of(completed) : 0;
  if (completed != NULL) {
    if (opncb->state == TKMC_OPN_OPEN && !completed->aborting) {
      free_request(completed);
    } else {
      completed->done = TRUE;
    }
  }
  notify_abort_done(opncb);
  leave_driver_locked(caller);
  EI(intsts);
  return ercd < E_OK ? ercd : done_reqid;
}

static ER sync_request(ID dd, D start_d, void *buf, SZ size, SZ *asize,
                       INT cmd) {
  if (asize == NULL) {
    return E_PAR;
  }
  ER ioer = E_OK;
  ER ercd = start_request(dd, start_d, buf, size, TMO_FEVR, cmd);
  if (ercd > 0) {
    ercd = wait_request(dd, ercd, asize, &ioer, TMO_FEVR);
    if (ercd > 0) {
      ercd = ioer;
    }
  }
  return ercd;
}

/**
 * @brief Read from a device and wait for the end.
 *
 * tk_rea_dev() with TMO_FEVR, then tk_wai_dev() for its request.
 *
 * @param dd The device descriptor.
 * @param start The first data number, or the number of the attribute data.
 * @param buf Where the data goes.
 * @param size The size, in the unit of the device.
 * @param asize Where the size that was read goes.
 * @return E_OK, or the error of the request; the errors of tk_rea_dev() and
 *         tk_wai_dev(), and E_PAR for a NULL asize before anything starts.
 */
ER tk_srea_dev(ID dd, W start, void *buf, SZ size, SZ *asize) {
  return sync_request(dd, start, buf, size, asize, TDC_READ);
}

/**
 * @brief Read from a device with a 64-bit start number and wait for the end.
 *
 * tk_rea_dev_du() with TMO_FEVR, then tk_wai_dev() for its request.
 *
 * @param dd The device descriptor.
 * @param start_d The first data number, or the number of the attribute data.
 * @param buf Where the data goes.
 * @param size The size, in the unit of the device.
 * @param asize Where the size that was read goes.
 * @return As tk_srea_dev(), and E_PAR for a start_d that does not fit W when
 *         the driver has no TDA_DEV_D.
 */
ER tk_srea_dev_d(ID dd, D start_d, void *buf, SZ size, SZ *asize) {
  return sync_request(dd, start_d, buf, size, asize, TDC_READ);
}

/**
 * @brief Write to a device and wait for the end.
 *
 * tk_wri_dev() with TMO_FEVR, then tk_wai_dev() for its request.
 *
 * @param dd The device descriptor.
 * @param start The first data number, or the number of the attribute data.
 * @param buf The data.
 * @param size The size, in the unit of the device.
 * @param asize Where the size that was written goes.
 * @return E_OK, or the error of the request; the errors of tk_wri_dev() and
 *         tk_wai_dev(), and E_PAR for a NULL asize before anything starts.
 */
ER tk_swri_dev(ID dd, W start, CONST void *buf, SZ size, SZ *asize) {
  return sync_request(dd, start, (void *)buf, size, asize, TDC_WRITE);
}

/**
 * @brief Write to a device with a 64-bit start number and wait for the end.
 *
 * tk_wri_dev_du() with TMO_FEVR, then tk_wai_dev() for its request.
 *
 * @param dd The device descriptor.
 * @param start_d The first data number, or the number of the attribute data.
 * @param buf The data.
 * @param size The size, in the unit of the device.
 * @param asize Where the size that was written goes.
 * @return As tk_swri_dev(), and E_PAR for a start_d that does not fit W when
 *         the driver has no TDA_DEV_D.
 */
ER tk_swri_dev_d(ID dd, D start_d, CONST void *buf, SZ size, SZ *asize) {
  return sync_request(dd, start_d, (void *)buf, size, asize, TDC_WRITE);
}

// Calls the event function of the physical device at index, outside the
// critical section.
static void send_event(UINT index, INT evttyp, TCB *caller) {
  UINT intsts = 0;
  DI(intsts);
  const T_DDEV ddev = tkmc_devcbs[index].ddev;
  EI(intsts);
  if (ddev.eventfn != NULL) {
    enter_driver(caller);
    ((EVENT_FN)ddev.eventfn)(evttyp, NULL, ddev.exinf);
    leave_driver(caller);
  }
}

// Sends the event to every physical device of the kind: the disk devices, or
// the others.
static void send_event_to_all(INT evttyp, BOOL disks, TCB *caller) {
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    UINT intsts = 0;
    DI(intsts);
    const BOOL is_disk = (tkmc_devcbs[i].ddev.devatr & TD_DEVTYPE) == TDK_DISK;
    EI(intsts);
    if (is_disk == disks) {
      send_event(i, evttyp, caller);
    }
  }
}

/**
 * @brief Suspend the devices, or forbid or allow it.
 *
 * TD_DISSUS and TD_ENASUS count the requests that forbid suspending, and
 * TD_CHECK only returns the count. TD_SUSPEND, refused with E_BUSY while the
 * count is not 0 unless TD_FORCE is given, tells the subsystems
 * (TSEVT_SUSPEND_BEGIN), sends TDV_SUSPEND to every registered physical device
 * (the devices that are not disks first), tells the subsystems again
 * (TSEVT_SUSPEND_DONE), runs tk_set_pow(TPW_DOSUSPEND), and on its return does
 * the same in the opposite order with TSEVT_RESUME_BEGIN, TDV_RESUME and
 * TSEVT_RESUME_DONE. What the event functions and the subsystems return is
 * ignored. A task, with interrupts and dispatch enabled, may call it.
 *
 * @param mode TD_SUSPEND with or without TD_FORCE, TD_DISSUS, TD_ENASUS or
 *        TD_CHECK.
 * @return The count of the requests that forbid suspending after the call (a
 *         TD_ENASUS with none to undo changes nothing); E_PAR when the low 4
 *         bits of mode are none of the four; E_CTX in an ISR, with interrupts
 * or dispatch disabled and before the first task; E_BUSY for TD_SUSPEND while
 * suspending is forbidden; E_QOVR when 65535 requests forbid it. The checks run
 * in this order. A refusal changes nothing.
 */
INT tk_sus_dev(UINT mode) {
  const UINT action = mode & 0xf;
  if (action < TD_SUSPEND || action > TD_CHECK) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_call(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  BOOL suspend = FALSE;
  if (action == TD_SUSPEND) {
    if (tkmc_dissus_count > 0 && (mode & TD_FORCE) == 0) {
      EI(intsts);
      return E_BUSY;
    }
    suspend = TRUE;
  } else if (action == TD_DISSUS) {
    if (tkmc_dissus_count >= DISSUS_MAX) {
      EI(intsts);
      return E_QOVR;
    }
    ++tkmc_dissus_count;
  } else if (action == TD_ENASUS) {
    if (tkmc_dissus_count > 0) {
      --tkmc_dissus_count;
    }
  }
  INT count = (INT)tkmc_dissus_count;
  EI(intsts);

  if (suspend) {
    TCB *const caller = current;
    tk_evt_ssy(0, TSEVT_SUSPEND_BEGIN, 0);
    send_event_to_all(TDV_SUSPEND, FALSE, caller);
    send_event_to_all(TDV_SUSPEND, TRUE, caller);
    tk_evt_ssy(0, TSEVT_SUSPEND_DONE, 0);
    tk_set_pow(TPW_DOSUSPEND);
    tk_evt_ssy(0, TSEVT_RESUME_BEGIN, 0);
    send_event_to_all(TDV_RESUME, TRUE, caller);
    send_event_to_all(TDV_RESUME, FALSE, caller);
    tk_evt_ssy(0, TSEVT_RESUME_DONE, 0);
    DI(intsts);
    count = (INT)tkmc_dissus_count;
    EI(intsts);
  }
  return count;
}

/**
 * @brief Send a driver request event to a device.
 *
 * Calls the event function of the driver with evttyp and evtinf, in the caller
 * as a quasi-task part, and returns what it returns. The negative event types
 * belong to the device management itself (tk_sus_dev()). A task, with
 * interrupts and dispatch enabled, may call it.
 *
 * @param devid The device ID of a physical device or a subunit.
 * @param evttyp The event type, 0 or more.
 * @param evtinf The information of the event, passed on.
 * @return What the event function returns; E_PAR for a negative evttyp; E_CTX
 *         in an ISR, with interrupts or dispatch disabled and before the first
 *         task; E_NOEXS for a devid that is not a registered device or one of
 *         its subunits; E_NOSPT if the driver has no event function. The checks
 *         run in this order. A refusal calls nothing.
 */
INT tk_evt_dev(ID devid, INT evttyp, void *evtinf) {
  if (evttyp < 0) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_call(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  const INT index = devid > 0 ? (devid >> 8) - 1 : -1;
  const INT unitno = devid & 0xff;
  if (index < 0 || index >= CFN_MAX_REGDEV ||
      tkmc_devcbs[index].devnm[0] == '\0' ||
      unitno > tkmc_devcbs[index].ddev.nsub) {
    EI(intsts);
    return E_NOEXS;
  }
  const T_DDEV ddev = tkmc_devcbs[index].ddev;
  if (ddev.eventfn == NULL) {
    EI(intsts);
    return E_NOSPT;
  }
  TCB *const caller = current;
  ++caller->qtskcnt;
  EI(intsts);

  const INT retcode = ((EVENT_FN)ddev.eventfn)(evttyp, evtinf, ddev.exinf);
  leave_driver(caller);
  return retcode;
}

#define TKMC_SVC_WRAP_DEVICEIO
#include "svc_trace_wrappers.h"
