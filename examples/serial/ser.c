/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of the serial port driver that is the same for every UART: two
// rings, the interrupt handler and the driver functions of tk_def_dev(). One
// port.
//
// The handler fills the receive ring and empties the transmit ring. The tasks
// do the opposite with interrupts disabled. A request runs to its end in the
// start function, so the wait function has nothing to wait for.

#include "ser.h"

#include <device/dev_ser.h>

enum { RECEIVED = 1, SENT = 2 }; // Bits of s_flag.

static const SerHw *s_hw;
static ID s_flag; // Woken by the handler.

static UB s_rx[SER_RX_BYTES];
static UINT s_rx_first;
static volatile UINT s_rx_count;
static UB s_tx[SER_TX_BYTES];
static UINT s_tx_first;
static volatile UINT s_tx_count;
static UW s_errors;

// The direction is busy while a request moves data.
static BOOL s_reading;
static BOOL s_writing;

static UW s_mode = DEV_SER_MODE_8BIT | DEV_SER_MODE_1STOP | DEV_SER_MODE_PNON;
static UW s_speed = 115200;

// Moves bytes from the ring to the UART until the ring is empty or the UART is
// full. With interrupts disabled, or in the handler.
static void transmit(void) {
  while (s_tx_count != 0 && s_hw->send(s_tx[s_tx_first])) {
    s_tx_first = (s_tx_first + 1) % SER_TX_BYTES;
    s_tx_count--;
  }
  s_hw->transmit_interrupt(s_tx_count != 0);
}

static void interrupt(UINT intno) {
  (void)intno;
  INT byte;
  while ((byte = s_hw->receive(&s_errors)) >= 0) {
    if (s_rx_count == SER_RX_BYTES) {
      s_errors |= DEV_SER_ERR_ROVR;
      continue;
    }
    s_rx[(s_rx_first + s_rx_count) % SER_RX_BYTES] = (UB)byte;
    s_rx_count++;
  }
  transmit();
  tk_set_flg(s_flag, RECEIVED | SENT);
}

static BOOL take(UB *byte) {
  UINT intsts;
  DI(intsts);
  const BOOL taken = s_rx_count != 0;
  if (taken) {
    *byte = s_rx[s_rx_first];
    s_rx_first = (s_rx_first + 1) % SER_RX_BYTES;
    s_rx_count--;
  }
  EI(intsts);
  return taken;
}

static BOOL give(UB byte) {
  UINT intsts;
  DI(intsts);
  const BOOL given = s_tx_count != SER_TX_BYTES;
  if (given) {
    s_tx[(s_tx_first + s_tx_count) % SER_TX_BYTES] = byte;
    s_tx_count++;
    transmit();
  }
  EI(intsts);
  return given;
}

// Claims a direction. Its bit of s_flag has one waiter at most.
static BOOL claim(BOOL *busy) {
  UINT intsts;
  DI(intsts);
  const BOOL free = !*busy;
  *busy = TRUE;
  EI(intsts);
  return free;
}

static ER transfer(T_DEVREQ *devreq) {
  const BOOL reading = devreq->cmd == TDC_READ;
  const UINT bit = reading ? RECEIVED : SENT;
  UB *bytes = devreq->buf;
  for (;;) {
    // The bit is cleared before the ring is read: an interrupt that comes after
    // that sets it again, and the wait ends at once.
    tk_clr_flg(s_flag, ~bit);
    const SZ before = devreq->asize;
    while (
        devreq->asize < devreq->size &&
        (reading ? take(&bytes[devreq->asize]) : give(bytes[devreq->asize]))) {
      devreq->asize++;
    }
    if (devreq->asize == devreq->size) {
      return E_OK;
    }
    if (devreq->asize != before) {
      continue;
    }
    UINT pattern;
    const ER ercd = tk_wai_flg(s_flag, bit, TWF_ORW, &pattern, TMO_FEVR);
    if (ercd < E_OK) {
      return ercd;
    }
  }
}

static ER ser_open(ID devid, UINT omode, void *exinf) {
  (void)devid;
  (void)omode;
  (void)exinf;
  s_rx_count = 0;
  s_tx_count = 0;
  s_errors = 0;
  UINT intsts;
  DI(intsts);
  const ER ercd = s_hw->configure(s_mode, s_speed);
  EI(intsts);
  if (ercd >= E_OK) {
    EnableInt(s_hw->intno, s_hw->level);
  }
  return ercd;
}

static ER ser_close(ID devid, UINT option, void *exinf) {
  (void)devid;
  (void)option;
  (void)exinf;
  UINT intsts;
  DI(intsts);
  DisableInt(s_hw->intno);
  s_hw->stop();
  EI(intsts);
  return E_OK;
}

static ER ser_start(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  (void)tmout;
  (void)exinf;
  devreq->asize = 0;
  devreq->error = E_OK;
  if (devreq->start != 0) {
    return E_PAR;
  }
  const BOOL reading = devreq->cmd == TDC_READ;
  if (devreq->size == 0) {
    devreq->asize = (SZ)(reading ? s_rx_count : SER_TX_BYTES - s_tx_count);
    return E_OK;
  }
  BOOL *busy = reading ? &s_reading : &s_writing;
  if (!claim(busy)) {
    return E_BUSY;
  }
  const ER ercd = transfer(devreq);
  *busy = FALSE;
  // In the packet and not as the result: asize counts only then.
  devreq->error = ercd;
  return E_OK;
}

static INT ser_wait(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf) {
  (void)devreq;
  (void)nreq;
  (void)tmout;
  (void)exinf;
  return 0;
}

ER ser_register(const SerHw *hw) {
  s_hw = hw;
  if (s_flag == 0) {
    const ID flag =
        tk_cre_flg(&(T_CFLG){.flgatr = TA_TFIFO | TA_WMUL, .iflgptn = 0});
    if (flag < 0) {
      return flag;
    }
    s_flag = flag;
  }
  const ER ercd = tk_def_int(
      hw->intno, &(T_DINT){.intatr = TA_HLNG, .inthdr = (FP)interrupt});
  if (ercd < E_OK) {
    return ercd;
  }
  const ID devid = tk_def_dev(SER_DEVICE_NAME,
                              &(T_DDEV){.exinf = NULL,
                                        .drvatr = 0,
                                        .devatr = TDK_UNDEF,
                                        .nsub = 0,
                                        .blksz = 1,
                                        .openfn = (FP)ser_open,
                                        .closefn = (FP)ser_close,
                                        .execfn = (FP)ser_start,
                                        .waitfn = (FP)ser_wait,
                                        .abortfn = NULL,
                                        .eventfn = NULL},
                              NULL);
  return devid < 0 ? devid : E_OK;
}
