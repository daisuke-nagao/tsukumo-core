/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_630F_774D_A0AA_C016179C5999
#define UUID_01A28A39_630F_774D_A0AA_C016179C5999

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The registration of a device driver. The table has one entry for each
// physical device, at index (devid >> 8) - 1, and needs no initialization: all
// zero is "not registered", because the name of a registered device is not
// empty.
typedef struct DEVCB {
  UB devnm[L_DEVNM +
           1]; // The physical device name, or "" while the entry is free
  T_DDEV ddev; // What tk_def_dev() was given
} DEVCB;

extern DEVCB tkmc_devcbs[CFN_MAX_REGDEV];

// The lock that keeps the events of tk_def_dev() in the order of the changes of
// the table: a task holds it from the change to the end of the event. It is
// recursive, so that an event function can call tk_def_dev(). All zero is
// "free".
typedef struct {
  ID owner;    // The task that holds it, or 0
  UINT depth;  // The calls of tk_def_dev() of the owner that are not finished
  INT waiters; // The tasks that wait for it, are about to, or are woken and
               // have not run yet (TCB.devlock_waiting is set for each)
  ID semid;    // The semaphore they wait on; 0 until the first wait makes it
} DEVLOCK;

extern DEVLOCK tkmc_devlock;

// An open device: the entry that a device descriptor (dd = index + 1) names.
// All zero is "free", and the table needs no initialization.
enum {
  TKMC_OPN_FREE = 0,
  TKMC_OPN_OPENING, // tk_opn_dev() is calling the open function.
  TKMC_OPN_OPEN,    // The descriptor is valid.
  TKMC_OPN_CLOSING, // tk_cls_dev() is aborting the requests.
  TKMC_OPN_RETIRED, // Out of the device's open list, until closefn returns,
                    // or for good when the driver holds its packets (owner).
};

struct tkmc_reqcb;

typedef struct OPNCB {
  UINT state;   // TKMC_OPN_xxx
  DEVCB *devcb; // The device that is open
  INT unitno;   // 0 for the physical device, n + 1 for subunit n
  UINT omode;   // The open mode
  struct tkmc_reqcb *first_req; // The requests, oldest first
  struct tkmc_reqcb *last_req;
  INT waitone; // The tasks in tk_wai_dev() for one request
  INT nwaireq; // The requests that a task in tk_wai_dev(dd, 0) waits for
  struct tkmc_reqcb *waireqlst; // and their list, or NULL
  INT abort_cnt;  // The calls of driver functions that tk_cls_dev() waits for
  ID abort_semid; // The semaphore it waits on, or 0 once it is deleted
  ID owner; // The task in tk_opn_dev() (OPENING) or tk_cls_dev() (CLOSING,
            // RETIRED). 0 for a CLOSING descriptor whose task ended while
            // calls were still in driver functions: the last one to
            // return frees it. 0 for a RETIRED descriptor whose task ended
            // while the driver held packets of its requests: it stays.
} OPNCB;

extern OPNCB tkmc_opncbs[CFN_MAX_OPNDEV];

// A request that tk_rea_dev() or tk_wri_dev() started and tk_wai_dev() has not
// yet waited for to the end (reqid = index + 1). All zero is "free".
//
// The packet is a T_DEVREQ, or a T_DEVREQ_D when the driver has TDA_DEV_D. The
// two have the same fields up to and including abort, so the kernel reads and
// writes only those through req and goes through the layout of the driver for
// the others. A driver cannot change TDA_DEV_D while a descriptor is open (see
// tk_def_dev()), so a packet and its driver always agree.
typedef struct tkmc_reqcb {
  OPNCB *opncb;            // The open device of the request, NULL while free
  struct tkmc_reqcb *link; // The next request of the same open device
  ID tskid;                // The task that is in a driver function for it (the
                           // start function or the wait function), or 0
  BOOL waiting_one;        // In tk_wai_dev with a specific request ID
  BOOL aborted; // The abort function was called for it. FALSE again when its
                // raiser ended before the call returned (it was cut short) or
                // before it was made
  ID aborting;  // The task that raised the abort: its abort call still uses the
                // packet. 0 if none. The kernel finishes the call when it ends.
  struct tkmc_reqcb *abort_next; // Next driver call to abort
  BOOL done; // The driver finished with it; close frees it, or
             // an abort function still has the packet
  union {
    T_DEVREQ req;     // The packet that the driver functions get
    T_DEVREQ_D req_d; // and its 64-bit form
  };
} REQCB;

extern REQCB tkmc_reqcbs[CFN_MAX_REQDEV];

// The number of tk_sus_dev(TD_DISSUS) calls that no TD_ENASUS undid.
extern UINT tkmc_dissus_count;

// Whether the device has an open descriptor. Called with interrupts disabled.
extern BOOL tkmc_device_is_open(const DEVCB *devcb);

// The registered device named devnm, or NULL. Called with interrupts disabled.
extern DEVCB *tkmc_find_devcb(const UB *devnm);

// Splits a device name into the physical name (at least L_DEVNM + 1 bytes) and
// the unit: 0 for the physical device, n + 1 for subunit n. FALSE for a name
// that no registration can have.
extern BOOL tkmc_split_device_name(const UB *devnm, UB *physical, INT *unitno);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_630F_774D_A0AA_C016179C5999 */
