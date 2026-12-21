/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "context.h"
#include "dispatch.h"
#include "object_id.h"
#include "subsystem.h"
#include "task.h"

SSYCB tkmc_ssycbs[CFN_MAX_SSYID];

/**
 * @brief Define a subsystem, or remove its definition.
 *
 * Keeps the priority and the three function addresses of pk_dssy for ssid. The
 * kernel has no extended SVC entry, so it never calls svchdr or breakfn; it
 * keeps them, and none of the three addresses is checked, so a subsystem may
 * have no handler at all. A NULL pk_dssy removes the definition, and the ID
 * can be defined again. A task or a task with interrupts disabled may call it.
 *
 * @param ssid The subsystem ID, 1 to CFN_MAX_SSYID.
 * @param pk_dssy The definition, or NULL. ssyatr must be 0; ssypri is 1 to
 *        CFN_MAX_SSYPRI.
 * @return E_OK; E_ID for an ID out of range; E_RSATR for a nonzero ssyatr;
 *         E_PAR for a priority out of range; E_CTX for an ISR and for the code
 *         before the first task; E_OBJ if ssid is defined; E_NOEXS if pk_dssy
 *         is NULL and ssid is not defined. The checks run in this order (a
 *         NULL pk_dssy has no packet to check). A refusal changes nothing.
 *         E_NOMEM is never returned: the table is static.
 */
ER tk_def_ssy(ID ssid, CONST T_DSSY *pk_dssy) {
  if (ssid < 1 || ssid > CFN_MAX_SSYID) {
    return E_ID;
  }
  if (pk_dssy != NULL) {
    if (pk_dssy->ssyatr != 0) {
      return E_RSATR;
    }
    if (pk_dssy->ssypri < 1 || pk_dssy->ssypri > CFN_MAX_SSYPRI) {
      return E_PAR;
    }
  }

  UINT intsts = 0;
  DI(intsts);
  ER ercd = E_OK;
  if (tkmc_in_isr() || current == NULL) {
    ercd = E_CTX;
  } else {
    SSYCB *ssycb = &tkmc_ssycbs[ssid - 1];
    if (pk_dssy == NULL) {
      if (ssycb->ssypri == 0) {
        ercd = E_NOEXS;
      } else {
        ssycb->ssypri = 0;
        ssycb->svchdr = NULL;
        ssycb->breakfn = NULL;
        ssycb->eventfn = NULL;
      }
    } else if (ssycb->ssypri != 0) {
      ercd = E_OBJ;
    } else {
      ssycb->ssypri = pk_dssy->ssypri;
      ssycb->svchdr = pk_dssy->svchdr;
      ssycb->breakfn = pk_dssy->breakfn;
      ssycb->eventfn = pk_dssy->eventfn;
    }
  }
  EI(intsts);
  return ercd;
}

typedef ER (*EVENT_FN)(INT evttyp, INT info);

// The largest call_order_key() must fit in a UINT, or the keys of different
// subsystems wrap and collide.
_Static_assert((unsigned long long)CFN_MAX_SSYPRI *(CFN_MAX_SSYID + 1) +
                       CFN_MAX_SSYID <=
                   ~(UINT)0,
               "call_order_key() overflows UINT: lower CFN_MAX_SSYPRI or "
               "CFN_MAX_SSYID");

// The place of a subsystem in the order its event function is called: by
// priority, the highest first when high_first, and by ID among equals (the
// specification leaves that order open). The keys of the subsystems differ, and
// all are above 0.
static UINT call_order_key(ID ssid, PRI ssypri, BOOL high_first) {
  const UINT rank = high_first ? ssypri : CFN_MAX_SSYPRI + 1 - ssypri;
  return rank * (CFN_MAX_SSYID + 1) + ssid;
}

// Calls the event function of every defined subsystem, in the order of
// call_order_key(), and returns the first error. An error does not stop the
// calls. The table is read again before each call, with interrupts off, as a
// function may define or remove subsystems: one that an earlier function of
// this call removed is not called. A function that removes its own subsystem
// and defines it again with a lower place in the order is called a second time.
// A task that preempts this one may remove a subsystem after its function has
// been picked, and that function is still called once.
static ER call_all_event_functions(INT evttyp, INT info) {
  const BOOL high_first = (evttyp & 1) != 0;
  UINT done = 0; // The key of the subsystem called last.
  ER result = E_OK;
  for (;;) {
    UINT intsts = 0;
    DI(intsts);
    ID next_ssid = 0;
    UINT next_key = 0;
    EVENT_FN eventfn = NULL;
    for (ID ssid = 1; ssid <= CFN_MAX_SSYID; ++ssid) {
      const SSYCB *ssycb = &tkmc_ssycbs[ssid - 1];
      if (ssycb->ssypri == 0) {
        continue;
      }
      const UINT key = call_order_key(ssid, ssycb->ssypri, high_first);
      if (key > done && (next_ssid == 0 || key < next_key)) {
        next_ssid = ssid;
        next_key = key;
        eventfn = (EVENT_FN)ssycb->eventfn;
      }
    }
    EI(intsts);
    if (next_ssid == 0) {
      return result;
    }
    done = next_key;
    if (eventfn != NULL) {
      const ER ercd = eventfn(evttyp, info);
      if (result == E_OK) {
        result = ercd;
      }
    }
  }
}

/**
 * @brief Call the event function of a subsystem.
 *
 * Calls the event function of ssid in the calling task, as the quasi-task part
 * of the caller, and returns what it returns. The function runs outside the
 * kernel's critical section, with interrupts as the caller had them, and may
 * call the kernel, tk_def_ssy() on its own subsystem included. A subsystem
 * without an event function is not an error.
 *
 * Task exceptions raised for the caller while the function runs wait: their
 * handlers start after the outermost tk_evt_ssy() call returns, before it
 * returns to its caller if the caller has interrupts enabled, and when it
 * enables them otherwise. A handler that has started and not ended still holds
 * back every code but 0, and tk_end_tex(FALSE) called in the function takes a
 * waiting code in, as it does anywhere.
 *
 * @param ssid The subsystem ID, 1 to CFN_MAX_SSYID.
 * @param evttyp The kind of event, passed on.
 * @param info A parameter of the event, passed on.
 * @return What the event function returns; E_ID for an ID out of range; E_CTX
 *         for an ISR, for the code before the first task and while dispatch is
 *         disabled (interrupts off do not matter); E_NOEXS if ssid is not
 *         defined. The checks run in this order. A refusal calls nothing.
 */
ER tk_evt_ssy(ID ssid, INT evttyp, INT info) {
  if (ssid < 0 || ssid > CFN_MAX_SSYID) {
    return E_ID;
  }

  UINT intsts = 0;
  DI(intsts);
  if (tkmc_in_isr() || current == NULL || tkmc_dispatch_disabled) {
    EI(intsts);
    return E_CTX;
  }
  const SSYCB *ssycb = ssid == 0 ? NULL : &tkmc_ssycbs[ssid - 1];
  if (ssycb != NULL && ssycb->ssypri == 0) {
    EI(intsts);
    return E_NOEXS;
  }
  TCB *const caller = current;
  ++caller->qtskcnt;
  const EVENT_FN eventfn = ssycb != NULL ? (EVENT_FN)ssycb->eventfn : NULL;
  EI(intsts);

  ER ercd = E_OK;
  if (ssid == 0) {
    ercd = call_all_event_functions(evttyp, info);
  } else if (eventfn != NULL) {
    ercd = eventfn(evttyp, info);
  }

  DI(intsts);
  if (--caller->qtskcnt == 0 && caller->pendtex != 0) {
    // The trap that EI() takes, when interrupts were enabled, starts the
    // handler of a code that was raised while the function ran, as in
    // tk_ras_tex().
    dispatch();
  }
  EI(intsts);
  return ercd;
}

static ER ref_ssy(ID ssid, T_RSSY *pk_rssy, BOOL isr_ok);

/**
 * @brief Refer to the definition of a subsystem.
 *
 * Writes the priority that tk_def_ssy() gave ssid into pk_rssy. A task or a
 * task with interrupts disabled may call it.
 *
 * @param ssid The subsystem ID, 1 to CFN_MAX_SSYID.
 * @param pk_rssy Where to write the priority.
 * @return E_OK; E_ID for an ID out of range; E_PAR for a NULL pk_rssy; E_CTX
 *         for an ISR and for the code before the first task; E_NOEXS if ssid
 *         is not defined. The checks run in this order. A refusal writes
 *         nothing.
 */
ER tk_ref_ssy(ID ssid, T_RSSY *pk_rssy) {
  return ref_ssy(ssid, pk_rssy, FALSE);
}

// The work of tk_ref_ssy(), and of td_ref_ssy() when isr_ok: an ISR and the
// code before the first task are refused only when it is not.
static ER ref_ssy(ID ssid, T_RSSY *pk_rssy, BOOL isr_ok) {
  if (ssid < 1 || ssid > CFN_MAX_SSYID) {
    return E_ID;
  }
  if (pk_rssy == NULL) {
    return E_PAR;
  }

  UINT intsts = 0;
  DI(intsts);
  ER ercd = E_OK;
  if (!isr_ok && (tkmc_in_isr() || current == NULL)) {
    ercd = E_CTX;
  } else if (tkmc_ssycbs[ssid - 1].ssypri == 0) {
    ercd = E_NOEXS;
  } else {
    pk_rssy->ssypri = tkmc_ssycbs[ssid - 1].ssypri;
  }
  EI(intsts);
  return ercd;
}

// Refers to the definition of a subsystem as tk_ref_ssy() does, and an ISR and
// the code before the first task may call it. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_ssy(ID ssid, TD_RSSY *pk_rssy) {
  return ref_ssy(ssid, pk_rssy, TRUE);
}

// Refers to the subsystem IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_ssy(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_SSYID; ++i) {
    if (tkmc_ssycbs[i].ssypri != 0) {
      tkmc_id_list_add(list, nent, &count, (ID)(i + 1));
    }
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_SUBSYSTEM
#include "svc_trace_wrappers.h"
