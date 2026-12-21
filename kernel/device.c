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
#include "task.h"

DEVCB tkmc_devcbs[CFN_MAX_REGDEV];
DEVLOCK tkmc_devlock;
OPNCB tkmc_opncbs[CFN_MAX_OPNDEV];

// The ID of the physical device at index i. The IDs of its subunits follow it
// (devid + n + 1, n up to 254), so the entries are 256 apart.
#define DEVID(i) ((ID)(((i) + 1) << 8))
#define MAX_SUBUNITS 255

_Static_assert(CFN_MAX_REGDEV >= 1 && CFN_MAX_REGDEV <= 0x7FFF,
               "CFN_MAX_REGDEV must be 1 to 32767 so that the IDs fit an ID");

// The physical name is the kind and the unit: letters, as the specification
// says. A digit would end the name for tk_opn_dev(), which takes it for the
// subunit.
static BOOL is_physical_name(const UB *devnm, UINT *length) {
  UINT n = 0;
  if (devnm == NULL) {
    return FALSE;
  }
  for (; devnm[n] != '\0'; ++n) {
    const UB c = devnm[n];
    if (n == L_DEVNM || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
      return FALSE;
    }
  }
  *length = n;
  return n > 0;
}

// The information calls work in a task, in the quasi-task part and with
// interrupts or dispatch disabled, as they never wait. Called with interrupts
// disabled.
static BOOL may_refer(void) { return !tkmc_in_isr() && current != NULL; }

static BOOL same_name(const UB *a, const UB *b) {
  UINT i = 0;
  while (a[i] == b[i] && a[i] != '\0') {
    ++i;
  }
  return a[i] == b[i];
}

DEVCB *tkmc_find_devcb(const UB *devnm) {
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    if (tkmc_devcbs[i].devnm[0] != '\0' &&
        same_name(tkmc_devcbs[i].devnm, devnm)) {
      return &tkmc_devcbs[i];
    }
  }
  return NULL;
}

BOOL tkmc_device_is_open(const DEVCB *devcb) {
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    if (tkmc_opncbs[i].state != TKMC_OPN_FREE &&
        tkmc_opncbs[i].devcb == devcb) {
      return TRUE;
    }
  }
  return FALSE;
}

// Makes the semaphore that the waiters sleep on, unless another task has made
// it. The first wait makes it, so that a system where nobody waits does not use
// one, and before the task counts itself as a waiter, so that a release always
// has a semaphore to signal. Called with interrupts enabled.
static ER make_registry_semaphore(void) {
  const ID semid = tk_cre_sem(&(T_CSEM){.exinf = NULL,
                                        .sematr = TA_TFIFO | TA_NODISWAI,
                                        .isemcnt = 0,
                                        .maxsem = TK_SEMAPHORE_MAXCNT});
  UINT intsts = 0;
  if (semid < E_OK) {
    // Another task may have made it in the last slot meanwhile.
    DI(intsts);
    const ER ercd = tkmc_devlock.semid != 0 ? E_OK : E_LIMIT;
    EI(intsts);
    return ercd;
  }
  DI(intsts);
  const BOOL made_by_other = tkmc_devlock.semid != 0;
  if (!made_by_other) {
    tkmc_devlock.semid = semid;
  }
  EI(intsts);
  if (made_by_other) {
    tk_del_sem(semid);
  }
  return E_OK;
}

// A task that ends while it counts as a waiter (from the count to the end of
// its wait) never takes the count back. A count that stays too high makes every
// release signal the semaphore too often, until the signal would overflow it
// and changes nothing, and the real waiters sleep for good. So the task is
// taken out of the count here. A release hands its tokens to the tasks that
// already wait in tk_wai_sem(), so a task that ends after that leaves nothing.
// A task that counted itself and ends before it enters tk_wai_sem() leaves one
// token for each release in between, and the next waiter to run may find it and
// look at the lock again, which is harmless.
//
// The task that holds the registry lock ended in an event function, so it never
// releases the lock: release it for the task, with every level of depth, and
// let the waiters look at it again. Called with interrupts disabled, from the
// end of a task; the signal only asks for a dispatch, which the call that ends
// the task makes.
void tkmc_release_device_lock(ID tskid) {
  TCB *const tcb = &tkmc_tcbs[tskid - 1];
  if (tcb->devlock_waiting) {
    tcb->devlock_waiting = FALSE;
    --tkmc_devlock.waiters;
  }
  if (tkmc_devlock.owner != tskid) {
    return;
  }
  tkmc_devlock.owner = 0;
  tkmc_devlock.depth = 0;
  if (tkmc_devlock.waiters > 0) {
    tk_sig_sem(tkmc_devlock.semid, tkmc_devlock.waiters);
  }
}

/**
 * @brief Register a device driver, update its registration, or delete it.
 *
 * Keeps ddev for the physical device devnm. A name that is registered keeps its
 * ID and takes the new information. A NULL ddev deletes the registration. A
 * task or a task with interrupts disabled may call it, but not with dispatch
 * disabled: the subsystems are told afterwards with tk_evt_ssy(), which refuses
 * that state.
 *
 * Every subsystem is told after the table changed, outside the critical
 * section: TSEVT_DEVICE_REGIST for a registration and an update,
 * TSEVT_DEVICE_DELETE for a delete, with the device ID. What the event
 * functions return is ignored. A task that holds a recursive lock from the
 * change to the end of the event keeps the events in the order of the changes:
 * another task that calls tk_def_dev() waits until then, and an event function
 * can call it. A caller with interrupts disabled cannot wait and does not take
 * the lock, so it can overtake a task that is between its change and its
 * event.
 *
 * @param devnm The physical device name: 1 to L_DEVNM ASCII letters.
 * @param ddev The registration, or NULL. nsub is 0 to 255, and the logical
 *        names (devnm and the number of a subunit) must fit L_DEVNM characters.
 *        drvatr may hold TDA_OPENREQ and TDA_TMO_U, and TDA_DEV_D with
 *        TK_SUPPORT_LARGEDEV.
 * @param idev Where to write the initial information, or NULL. A delete writes
 *        nothing.
 * @return The device ID, also for a delete; E_PAR for a name or an nsub that is
 *         not allowed; E_RSATR for a driver attribute that is not defined;
 *         E_NOSPT for TDA_DEV_D without TK_SUPPORT_LARGEDEV; E_CTX for an ISR,
 *         for dispatch disabled and for the code before the first task;
 *         E_LIMIT if the table is full, or if the first wait for the lock finds
 *         no semaphore; E_NOEXS for a delete of a name that
 *         is not registered; E_BUSY for a delete of a device that has an open
 *         descriptor, and for an update of an open device that adds or removes
 *         TDA_DEV_D (any other update is allowed). The checks run in this
 *         order. A refusal changes nothing and writes nothing.
 */
ID tk_def_dev(CONST UB *devnm, CONST T_DDEV *ddev, T_IDEV *idev) {
  UINT length = 0;
  if (!is_physical_name(devnm, &length)) {
    return E_PAR;
  }
  if (ddev != NULL) {
    if (ddev->nsub < 0 || ddev->nsub > MAX_SUBUNITS) {
      return E_PAR;
    }
    // The longest subunit number is nsub - 1: 1 to 3 digits.
    UINT digits = ddev->nsub > 0 ? 1 : 0;
    for (INT n = ddev->nsub - 1; n >= 10; n /= 10) {
      ++digits;
    }
    if (length + digits > L_DEVNM) {
      return E_PAR;
    }
    const ATR known = TDA_OPENREQ | TDA_TMO_U | TDA_DEV_D;
    if ((ddev->drvatr & ~known) != 0) {
      return E_RSATR;
    }
    if (!TK_SUPPORT_LARGEDEV && (ddev->drvatr & TDA_DEV_D) != 0) {
      return E_NOSPT;
    }
  }

  UINT intsts = 0;
  DI(intsts);
  if (tkmc_in_isr() || current == NULL || tkmc_dispatch_disabled) {
    EI(intsts);
    return E_CTX;
  }
  TCB *const caller = current;
  const BOOL may_wait = tkmc_can_block(intsts);
  while (may_wait && tkmc_devlock.owner != 0 &&
         tkmc_devlock.owner != caller->tskid) {
    if (tkmc_devlock.semid == 0) {
      EI(intsts);
      const ER made = make_registry_semaphore();
      DI(intsts);
      if (made != E_OK) {
        EI(intsts);
        return made;
      }
      continue;
    }
    ++tkmc_devlock.waiters;
    caller->devlock_waiting = TRUE;
    EI(intsts);
    // A tk_rel_wai() on the task ends the wait with E_RLWAI, which counts like
    // a wake-up: the task looks at the lock again.
    const ER waited = tk_wai_sem(tkmc_devlock.semid, 1, TMO_FEVR);
    DI(intsts);
    caller->devlock_waiting = FALSE;
    --tkmc_devlock.waiters;
    if (waited != E_OK && waited != E_RLWAI) {
      EI(intsts);
      return waited;
    }
  }
  DEVCB *devcb = NULL;
  DEVCB *free_entry = NULL;
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    if (tkmc_devcbs[i].devnm[0] == '\0') {
      if (free_entry == NULL) {
        free_entry = &tkmc_devcbs[i];
      }
    } else if (same_name(tkmc_devcbs[i].devnm, devnm)) {
      devcb = &tkmc_devcbs[i];
      break;
    }
  }
  ER ercd = E_OK;
  if (devcb == NULL) {
    if (ddev == NULL) {
      ercd = E_NOEXS;
    } else if (free_entry == NULL) {
      ercd = E_LIMIT;
    } else {
      devcb = free_entry;
      for (UINT i = 0; i <= length; ++i) {
        devcb->devnm[i] = devnm[i];
      }
    }
  }
  if (ercd == E_OK && ddev == NULL && tkmc_device_is_open(devcb)) {
    ercd = E_BUSY;
  }
  // The request packets of the open descriptors have the layout that TDA_DEV_D
  // chose, and the driver functions read them with it.
  if (ercd == E_OK && ddev != NULL &&
      ((devcb->ddev.drvatr ^ ddev->drvatr) & TDA_DEV_D) != 0 &&
      tkmc_device_is_open(devcb)) {
    ercd = E_BUSY;
  }
  if (ercd != E_OK) {
    EI(intsts);
    return ercd;
  }
  const ID devid = DEVID(devcb - tkmc_devcbs);
  if (ddev != NULL) {
    devcb->ddev = *ddev;
  } else {
    *devcb = (DEVCB){0};
  }
  if (may_wait) {
    // The quasi-task part keeps a task exception from starting a handler, which
    // may end the task, before the lock is released.
    tkmc_devlock.owner = caller->tskid;
    ++tkmc_devlock.depth;
    ++caller->qtskcnt;
  }
  EI(intsts);

  // The event goes out after the critical section, so that the event functions
  // do not run with interrupts disabled for their whole length. The lock is
  // recursive because an event function may call tk_def_dev(): a lock that the
  // task could not take again would deadlock that subsystem.
  if (ddev != NULL && idev != NULL) {
    idev->evtmbfid = 0;
  }
  tk_evt_ssy(0, ddev != NULL ? TSEVT_DEVICE_REGIST : TSEVT_DEVICE_DELETE,
             devid);
  if (may_wait) {
    DI(intsts);
    if (--tkmc_devlock.depth == 0) {
      tkmc_devlock.owner = 0;
      if (tkmc_devlock.waiters > 0) {
        // Every waiter looks at the lock again, so that a waiter that finds
        // the call refused, or that ends, cannot leave the next one asleep.
        tk_sig_sem(tkmc_devlock.semid, tkmc_devlock.waiters);
      }
    }
    if (--caller->qtskcnt == 0 && caller->pendtex != 0) {
      dispatch();
    }
    EI(intsts);
  }
  return devid;
}

// Splits a device name into the physical name and the unit: the letters, then
// the number n of a subunit, which makes the unit n + 1. FALSE for a name that
// no registration can have: more than L_DEVNM characters in all, or anything
// but up to three digits after the letters.
BOOL tkmc_split_device_name(const UB *devnm, UB *physical, INT *unitno) {
  UINT n = 0;
  while (devnm[n] != '\0' && (devnm[n] < '0' || devnm[n] > '9')) {
    if (n == L_DEVNM) {
      return FALSE;
    }
    physical[n] = devnm[n];
    ++n;
  }
  physical[n] = '\0';
  INT unit = 0;
  UINT digits = 0;
  for (; devnm[n] != '\0'; ++n, ++digits) {
    if (devnm[n] < '0' || devnm[n] > '9' || digits == 3) {
      return FALSE;
    }
    unit = unit * 10 + (devnm[n] - '0');
  }
  if (n > L_DEVNM) {
    return FALSE;
  }
  *unitno = digits > 0 ? unit + 1 : 0;
  return TRUE;
}

/**
 * @brief Refer to the initial device information, the packet that tk_def_dev()
 * gives.
 *
 * The kernel has no system default event notification message buffer
 * (TDEvtMbfSz is not defined), so evtmbfid is 0.
 *
 * @param idev Where to write the information.
 * @return E_OK; E_PAR for a NULL idev; E_CTX for an ISR and for the code before
 *         the first task. A refusal writes nothing.
 */
ER tk_ref_idv(T_IDEV *idev) {
  if (idev == NULL) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  const BOOL refused = !may_refer();
  EI(intsts);
  if (refused) {
    return E_CTX;
  }
  idev->evtmbfid = 0;
  return E_OK;
}

// The ID of the physical device at index i plus the unit.
static ID devid_at(INT index, INT unitno) { return DEVID(index) + unitno; }

static void fill_rdev(T_RDEV *rdev, const DEVCB *devcb, INT unitno) {
  if (rdev != NULL) {
    *rdev = (T_RDEV){.devatr = devcb->ddev.devatr,
                     .blksz = devcb->ddev.blksz,
                     .nsub = devcb->ddev.nsub,
                     .subno = unitno};
  }
}

/**
 * @brief Get the name of a device from its ID.
 *
 * The name of a physical device is the registered name; the name of subunit n
 * is that name followed by the number n (so the unit n + 1 of the ID).
 *
 * @param devid The ID of a physical device or of a subunit.
 * @param devnm Where to write the name, at least L_DEVNM + 1 bytes.
 * @return The ID of the physical device; E_PAR for a NULL devnm; E_CTX for an
 *         ISR and for the code before the first task; E_NOEXS for an ID that is
 *         not a registered device or one of its subunits. The checks run in
 *         this order. A refusal writes nothing. A task with interrupts or
 *         dispatch disabled may call it.
 */
ID tk_get_dev(ID devid, UB *devnm) {
  if (devnm == NULL) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_refer()) {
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
  UINT n = 0;
  for (; tkmc_devcbs[index].devnm[n] != '\0'; ++n) {
    devnm[n] = tkmc_devcbs[index].devnm[n];
  }
  if (unitno > 0) {
    UB digits[3];
    UINT count = 0;
    INT number = unitno - 1;
    do {
      digits[count++] = (UB)('0' + number % 10);
      number /= 10;
    } while (number > 0);
    while (count > 0) {
      devnm[n++] = digits[--count];
    }
  }
  devnm[n] = '\0';
  EI(intsts);
  return devid_at(index, 0);
}

/**
 * @brief Get the information of a device from its name.
 *
 * @param devnm The name of a physical device, or of a subunit: the physical
 *        name followed by the number of the subunit.
 * @param rdev Where to write the information, or NULL for none.
 * @return The ID of the device (that of the subunit for a logical name); E_PAR
 *         for a NULL devnm; E_CTX for an ISR and for the code before the first
 *         task; E_NOEXS for a name that is not registered or whose subunit does
 *         not exist. The checks run in this order. A refusal writes nothing. A
 *         task with interrupts or dispatch disabled may call it.
 */
ID tk_ref_dev(CONST UB *devnm, T_RDEV *rdev) {
  if (devnm == NULL) {
    return E_PAR;
  }
  UB physical[L_DEVNM + 1];
  INT unitno = 0;
  const BOOL name_ok = tkmc_split_device_name(devnm, physical, &unitno);
  UINT intsts = 0;
  DI(intsts);
  if (!may_refer()) {
    EI(intsts);
    return E_CTX;
  }
  const DEVCB *const devcb = name_ok ? tkmc_find_devcb(physical) : NULL;
  if (devcb == NULL || unitno > devcb->ddev.nsub) {
    EI(intsts);
    return E_NOEXS;
  }
  fill_rdev(rdev, devcb, unitno);
  const ID devid = devid_at((INT)(devcb - tkmc_devcbs), unitno);
  EI(intsts);
  return devid;
}

/**
 * @brief Get the information of an open device from its descriptor.
 *
 * @param dd The device descriptor.
 * @param rdev Where to write the information, or NULL for none.
 * @return The ID of the device that dd names (a subunit's ID for a subunit);
 *         E_ID for a descriptor that is out of range; E_CTX for an ISR and for
 *         the code before the first task; E_ID for a descriptor that is not
 *         open or is being closed. The checks run in this order. A refusal
 *         writes nothing. A task with interrupts or dispatch disabled may call
 *         it.
 */
ID tk_oref_dev(ID dd, T_RDEV *rdev) {
  if (dd < 1 || dd > CFN_MAX_OPNDEV) {
    return E_ID;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_refer()) {
    EI(intsts);
    return E_CTX;
  }
  const OPNCB *const opncb = &tkmc_opncbs[dd - 1];
  if (opncb->state != TKMC_OPN_OPEN) {
    EI(intsts);
    return E_ID;
  }
  fill_rdev(rdev, opncb->devcb, opncb->unitno);
  const ID devid = devid_at((INT)(opncb->devcb - tkmc_devcbs), opncb->unitno);
  EI(intsts);
  return devid;
}

/**
 * @brief List the registered physical devices.
 *
 * The devices are numbered 0 to N - 1 in the order of the entries of the
 * registration table, and the numbers change when a device is registered or
 * deleted. The call writes the devices start to start + ndev - 1 to ldev.
 *
 * @param ldev An array for ndev entries; it may be NULL if ndev is 0.
 * @param start The number of the first device to write.
 * @param ndev How many devices to write at most.
 * @return N - start, the devices from start on, also when ndev is smaller (a
 *         result at most ndev means that all were written); E_PAR for a
 *         negative start or ndev and for a NULL ldev with ndev above 0; E_CTX
 *         for an ISR and for the code before the first task; E_NOEXS if start
 *         is N or more. The checks run in this order. A refusal writes nothing.
 *         A task with interrupts or dispatch disabled may call it.
 */
INT tk_lst_dev(T_LDEV *ldev, INT start, INT ndev) {
  if (start < 0 || ndev < 0 || (ndev > 0 && ldev == NULL)) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (!may_refer()) {
    EI(intsts);
    return E_CTX;
  }
  INT registered = 0;
  INT written = 0;
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    const DEVCB *const devcb = &tkmc_devcbs[i];
    if (devcb->devnm[0] == '\0') {
      continue;
    }
    if (registered >= start && written < ndev) {
      T_LDEV *const entry = &ldev[written++];
      *entry = (T_LDEV){.devatr = devcb->ddev.devatr,
                        .blksz = devcb->ddev.blksz,
                        .nsub = devcb->ddev.nsub};
      for (UINT k = 0; k < L_DEVNM && devcb->devnm[k] != '\0'; ++k) {
        entry->devnm[k] = devcb->devnm[k];
      }
    }
    ++registered;
  }
  EI(intsts);
  return start >= registered ? E_NOEXS : registered - start;
}

#define TKMC_SVC_WRAP_DEVICE
#include "svc_trace_wrappers.h"
