/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The serial port driver of the examples: the device "sera" of
// <device/dev_ser.h>. ser.c is the same for every UART. A SerHw describes one
// kind of UART.

#ifndef UUID_01A2D499_DD2D_7EC2_B627_26C72E909287
#define UUID_01A2D499_DD2D_7EC2_B627_26C72E909287

#include <tk/tkernel.h>

#define SER_DEVICE_NAME ((CONST UB *)"sera")

// Bytes that wait in the driver, in each direction.
enum { SER_RX_BYTES = 64, SER_TX_BYTES = 256 };

// What a UART gives to ser.c. ser.c calls every function with interrupts
// disabled or in the interrupt handler.
typedef struct {
  UINT intno;
  INT level; // The level for EnableInt().
  // Sets the mode and the speed and starts the UART with its receive interrupt
  // on and its transmit interrupt off. E_PAR, and no change, for a mode or a
  // speed that the UART cannot do. Called only while nothing is being sent.
  ER (*configure)(UW mode, UW speed);
  void (*stop)(void); // Turns the interrupts of the UART off.
  // Takes one byte out of the UART, or returns -1 when there is none. Adds the
  // DEV_SER_ERR_ bits of the byte to *errors.
  INT (*receive)(UW *errors);
  BOOL (*send)(UB byte);               // FALSE when the UART is full.
  void (*transmit_interrupt)(BOOL on); // An interrupt when it has room again.
  // TRUE when the last bit has left. Also called before the first configure().
  BOOL (*idle)(void);
  void (*set_break)(BOOL on);
} SerHw;

// Registers "sera". Call it from a task, and only while the device is closed.
// hw must stay valid.
extern ER ser_register(const SerHw *hw);

#endif /* UUID_01A2D499_DD2D_7EC2_B627_26C72E909287 */
