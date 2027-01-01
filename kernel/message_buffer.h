/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2473C_8275_7089_92D9_36ECE242F9B0
#define UUID_01A2473C_8275_7089_92D9_36ECE242F9B0

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct MBFCB {
  tkmc_list_head free_link;
  ID mbfid;
  void *exinf;
  ATR mbfatr;
  SZ bufsz;
  INT maxmsz;
  void *bufptr;
  // The ring: each message is its size in 4 bytes, least significant first,
  // then its body, with no padding. frbufsz is the free bytes, the one
  // record that tells a full ring from an empty one (head == tail in both).
  // head is the offset of the oldest message and tail the offset the next one
  // is written at, each below bufsz (0 when bufsz is 0).
  SZ frbufsz;
  SZ head;
  SZ tail;
  // The tasks waiting to receive, in the order they began: TA_TPRI orders
  // senders only. A task waits to receive only while the ring is empty and no
  // task waits to send, and a send goes to the first of them, so neither a
  // message nor a sender is there while any waits.
  tkmc_list_head recv_queue;
  // The tasks waiting to send, in the order they began, or under TA_TPRI by
  // priority and then in the order they began. Their messages go on in this
  // order.
  tkmc_list_head send_queue;
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in mbfatr.
#endif
} MBFCB;

extern MBFCB tkmc_mbfcbs[CFN_MAX_MBFID];
extern tkmc_list_head tkmc_free_mbfcb;

extern void tkmc_init_mbfcb(void);

// Sends the messages of the waiting senders into the ring, from the first,
// while they fit, and ends the wait of each of those senders. Stops at the
// first that does not fit. Returns whether it sent a message. Called after a
// receive makes room, and when the first sender leaves without its message
// sent (tkmc_complete_wait()). Interrupts must be disabled. The caller
// schedules.
extern BOOL tkmc_mbf_send_waiting_messages(MBFCB *mbfcb);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* UUID_01A2473C_8275_7089_92D9_36ECE242F9B0 */
