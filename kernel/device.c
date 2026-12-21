/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/interrupt.h>
#include <tk/tkernel.h>

#include "context.h"
#include "device.h"
#include "task.h"

DEVCB tkmc_devcbs[CFN_MAX_REGDEV];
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
 * functions return is ignored.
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
 *         E_LIMIT if the table is full; E_NOEXS for a delete of a name that
 *         is not registered; E_BUSY for a delete of a device that has an open
 *         descriptor (an update of such a device is allowed). The checks run in
 *         this order. A refusal changes nothing and writes nothing.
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
  EI(intsts);

  // The event goes out after the critical section, so that the event functions
  // do not run with interrupts disabled for their whole length. No lock spans
  // the change and the event: a lock would deadlock a subsystem whose event
  // function calls tk_def_dev(). A task that preempts the caller here can
  // therefore change the table and send its own event first, so the events can
  // arrive in a different order than the changes.
  if (ddev != NULL && idev != NULL) {
    idev->evtmbfid = 0;
  }
  tk_evt_ssy(0, ddev != NULL ? TSEVT_DEVICE_REGIST : TSEVT_DEVICE_DELETE,
             devid);
  return devid;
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
  const BOOL refused = tkmc_in_isr() || current == NULL;
  EI(intsts);
  if (refused) {
    return E_CTX;
  }
  idev->evtmbfid = 0;
  return E_OK;
}
