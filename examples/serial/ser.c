/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of the serial port driver that is the same for every UART: two
// rings, the interrupt handler, the attributes and the driver functions of
// tk_def_dev(). One port.
//
// The handler fills the receive ring and empties the transmit ring. The tasks
// do the opposite with interrupts disabled. A request runs to its end in the
// start function, so the wait function has nothing to wait for.

#include "ser.h"

#include <device/dev_ser.h>

enum { RECEIVED = 1, SENT = 2 }; // Bits of s_flag.
enum { DRAIN_LIMIT_MS = 1000 };

static const SerHw *s_hw;
static ID s_flag; // Woken by the handler, and by an abort.

static UB s_rx[SER_RX_BYTES];
static UINT s_rx_first;
static volatile UINT s_rx_count;
static UB s_tx[SER_TX_BYTES];
static UINT s_tx_first;
static volatile UINT s_tx_count;
static volatile UINT s_sent; // All bytes that the UART has taken. Wraps.
static UW s_errors;

// The direction is busy while a request moves data.
static BOOL s_reading;
static BOOL s_writing;

static UW s_mode = DEV_SER_MODE_8BIT | DEV_SER_MODE_1STOP | DEV_SER_MODE_PNON;
static UW s_speed = 115200;
static TMO s_send_limit = TMO_FEVR;
static TMO s_receive_limit = TMO_FEVR;

// Moves bytes from the ring to the UART until the ring is empty or the UART is
// full. With interrupts disabled, or in the handler.
static void transmit(void) {
  while (s_tx_count != 0 && s_hw->send(s_tx[s_tx_first])) {
    s_tx_first = (s_tx_first + 1) % SER_TX_BYTES;
    s_tx_count--;
    s_sent++;
  }
  s_hw->transmit_interrupt(s_tx_count != 0);
}

// Moves the bytes of the UART to the ring. Returns RECEIVED when there was one.
// With interrupts disabled, or in the handler.
static UINT receive(void) {
  UINT moved = 0;
  INT byte;
  while ((byte = s_hw->receive(&s_errors)) >= 0) {
    if (s_rx_count == SER_RX_BYTES) {
      s_errors |= DEV_SER_ERR_ROVR;
      continue;
    }
    s_rx[(s_rx_first + s_rx_count) % SER_RX_BYTES] = (UB)byte;
    s_rx_count++;
    moved = RECEIVED;
  }
  return moved;
}

static void interrupt(UINT intno) {
  (void)intno;
  // Only the direction that moved a byte is woken. A wake-up starts the time
  // limit of a request again, and the other direction must not do that.
  UINT moved = receive();
  const UINT before = s_tx_count;
  transmit();
  if (s_tx_count != before) {
    moved |= SENT;
  }
  if (moved != 0) {
    tk_set_flg(s_flag, moved);
  }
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

// Another task sets the abort flag of the packet.
static BOOL aborted(const T_DEVREQ *devreq) {
  return ((const volatile T_DEVREQ *)devreq)->abort;
}

static ER transfer(T_DEVREQ *devreq) {
  const BOOL reading = devreq->cmd == TDC_READ;
  const UINT bit = reading ? RECEIVED : SENT;
  const TMO limit = reading ? s_receive_limit : s_send_limit;
  UB *bytes = devreq->buf;
  for (;;) {
    // The bit is cleared before the ring is read: an interrupt or an abort that
    // comes after that sets it again, and the wait ends at once.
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
    if (aborted(devreq)) {
      return E_ABORT;
    }
    if (devreq->asize != before) {
      continue;
    }
    UINT pattern;
    const ER ercd = tk_wai_flg(s_flag, bit, TWF_ORW, &pattern, limit);
    if (ercd < E_OK) {
      // The close can come between the end of the wait and this line.
      return aborted(devreq) ? E_ABORT : ercd;
    }
  }
}

static BOOL all_sent(void) {
  UINT intsts;
  DI(intsts);
  const BOOL sent = s_tx_count == 0 && s_hw->idle();
  EI(intsts);
  return sent;
}

// Waits until the last byte has left the UART. Gives up when no byte has left
// for DRAIN_LIMIT_MS, as the other end can hold the line. Also ends with the
// abort of devreq, which is NULL in the open and the close.
static ER drain(const T_DEVREQ *devreq) {
  SYSTIM now;
  tk_get_otm(&now);
  UW since = now.lo;
  UINT sent = s_sent;
  while (!all_sent()) {
    tk_dly_tsk(1);
    if (devreq != NULL && aborted(devreq)) {
      return E_ABORT;
    }
    tk_get_otm(&now);
    if (s_sent != sent) {
      sent = s_sent;
      since = now.lo;
    } else if (now.lo - since >= DRAIN_LIMIT_MS) {
      // This task may have run late: the last byte can be out by now.
      return all_sent() ? E_OK : E_TMOUT;
    }
  }
  return E_OK;
}

// Sets TDN_SER_MODE or TDN_SER_SPEED. The other one is read only when nothing
// is being sent any more, as another task can set it during the wait.
static ER set_line(W number, UW value, const T_DEVREQ *devreq) {
  UINT intsts;
  for (;;) {
    const ER ercd = drain(devreq);
    if (ercd < E_OK) {
      return ercd;
    }
    DI(intsts);
    if (all_sent()) {
      break;
    }
    EI(intsts); // Another task has sent a byte since.
  }
  const UW mode = number == TDN_SER_MODE ? value : s_mode;
  const UW speed = number == TDN_SER_SPEED ? value : s_speed;
  const ER ercd = s_hw->configure(mode, speed);
  if (ercd >= E_OK) {
    s_mode = mode;
    s_speed = speed;
  }
  // The new setting can have dropped the interrupt of a byte that is in the
  // UART.
  const UINT moved = receive();
  EI(intsts);
  if (moved != 0) {
    tk_set_flg(s_flag, moved);
  }
  return ercd;
}

static ER read_attribute(W number, UW *value, BOOL clear) {
  UINT intsts;
  switch (number) {
  case TDN_SER_MODE:
    *value = s_mode;
    return E_OK;
  case TDN_SER_SPEED:
    *value = s_speed;
    return E_OK;
  case TDN_SER_SNDTMO:
    *value = (UW)s_send_limit;
    return E_OK;
  case TDN_SER_RCVTMO:
    *value = (UW)s_receive_limit;
    return E_OK;
  case TDN_SER_COMERR:
    DI(intsts);
    *value = s_errors;
    if (clear) {
      s_errors = 0;
    }
    EI(intsts);
    return E_OK;
  default:
    return E_PAR;
  }
}

static ER write_attribute(W number, UW value, const T_DEVREQ *devreq) {
  UINT intsts;
  switch (number) {
  case TDN_SER_MODE:
  case TDN_SER_SPEED:
    return set_line(number, value, devreq);
  case TDN_SER_SNDTMO:
  case TDN_SER_RCVTMO:
    if ((TMO)value < TMO_FEVR) {
      return E_PAR;
    }
    *(number == TDN_SER_SNDTMO ? &s_send_limit : &s_receive_limit) = (TMO)value;
    return E_OK;
  case TDN_SER_BREAK:
    DI(intsts);
    s_hw->set_break(value != 0);
    EI(intsts);
    return E_OK;
  default:
    return E_PAR;
  }
}

// Every attribute is one UW or one TMO, which have the same size.
static ER attribute(T_DEVREQ *devreq) {
  const BOOL reading = devreq->cmd == TDC_READ;
  const BOOL wanted = devreq->size != 0;
  UW value = 0;
  if (wanted && devreq->size < (SZ)sizeof value) {
    return E_PAR;
  }
  ER ercd;
  if (reading) {
    ercd = read_attribute(devreq->start, &value, wanted);
  } else if (!wanted) {
    ercd = devreq->start <= TDN_SER_MODE && devreq->start >= TDN_SER_BREAK &&
                   devreq->start != TDN_SER_COMERR
               ? E_OK
               : E_PAR;
  } else {
    value = *(const UW *)devreq->buf;
    ercd = write_attribute(devreq->start, value, devreq);
  }
  if (ercd >= E_OK) {
    if (reading && wanted) {
      *(UW *)devreq->buf = value;
    }
    devreq->asize = (SZ)sizeof value;
  }
  return ercd;
}

static ER ser_open(ID devid, UINT omode, void *exinf) {
  (void)devid;
  (void)omode;
  (void)exinf;
  s_rx_count = 0;
  s_tx_count = 0;
  s_errors = 0;
  const ER ercd = set_line(TDN_SER_SPEED, s_speed, NULL);
  if (ercd >= E_OK) {
    EnableInt(s_hw->intno, s_hw->level);
  }
  return ercd;
}

static ER ser_close(ID devid, UINT option, void *exinf) {
  (void)devid;
  (void)option;
  (void)exinf;
  const ER ercd = drain(NULL);
  UINT intsts;
  DI(intsts);
  DisableInt(s_hw->intno);
  s_hw->stop();
  EI(intsts);
  return ercd;
}

static ER ser_start(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  (void)tmout;
  (void)exinf;
  devreq->asize = 0;
  devreq->error = E_OK;
  if (devreq->start < 0) {
    return attribute(devreq);
  }
  if (devreq->start != 0 || devreq->size < 0) {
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
  if (ercd == E_ABORT) {
    return ercd; // The caller cannot wait for a request of a closing device.
  }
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

// Wakes only the direction of devreq: a wake starts the limit of a transfer
// again. The wait for a new mode or speed looks at the abort flag by itself.
static ER ser_abort(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf) {
  (void)tskid;
  (void)nreq;
  (void)exinf;
  if (devreq->start < 0) {
    return E_OK;
  }
  return tk_set_flg(s_flag, devreq->cmd == TDC_READ ? RECEIVED : SENT);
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
                                        .abortfn = (FP)ser_abort,
                                        .eventfn = NULL},
                              NULL);
  return devid < 0 ? devid : E_OK;
}
