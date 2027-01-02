/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The interface between an application and a driver of a serial port (UART).
// The kernel has no such driver. docs/device-interfaces.md describes the
// device name, the transfers and each attribute.

#ifndef UUID_01A2D46B_B6D6_7EC2_A28D_2C529979E1BF
#define UUID_01A2D46B_B6D6_7EC2_A28D_2C529979E1BF

// Attribute data numbers, for the start argument of the device calls.
#define TDN_SER_MODE (-100)   /* RW UW:  DEV_SER_MODE_ bits */
#define TDN_SER_SPEED (-101)  /* RW UW:  Speed in bits per second */
#define TDN_SER_SNDTMO (-102) /* RW TMO: Send time limit per byte, in ms */
#define TDN_SER_RCVTMO (-103) /* RW TMO: Receive time limit per byte, in ms */
#define TDN_SER_COMERR (-104) /* R- UW:  DEV_SER_ERR_ bits; a read clears */
#define TDN_SER_BREAK (-105)  /* -W UW:  Not 0 starts a break, 0 ends it */

// TDN_SER_MODE: the OR of one data length, one stop length, one parity and the
// flow controls. 8 bits is not 0, so a mode of 0 is not 8N1.
#define DEV_SER_MODE_7BIT 0x00000040U  /* 7 data bits */
#define DEV_SER_MODE_8BIT 0x00000060U  /* 8 data bits */
#define DEV_SER_MODE_1STOP 0x00000000U /* 1 stop bit */
#define DEV_SER_MODE_2STOP 0x00000008U /* 2 stop bits */
#define DEV_SER_MODE_PNON 0x00000000U  /* No parity */
#define DEV_SER_MODE_PODD 0x00000002U  /* Odd parity */
#define DEV_SER_MODE_PEVEN 0x00000006U /* Even parity */
#define DEV_SER_MODE_RTSEN 0x00004000U /* RTS flow control of the receiver */
#define DEV_SER_MODE_CTSEN 0x00008000U /* CTS flow control of the sender */

// TDN_SER_COMERR
#define DEV_SER_ERR_FE 0x00000001U   /* Framing error */
#define DEV_SER_ERR_PE 0x00000002U   /* Parity error */
#define DEV_SER_ERR_OE 0x00000008U   /* Overrun in the hardware */
#define DEV_SER_ERR_ROVR 0x00000080U /* The receive buffer was full */

#endif /* UUID_01A2D46B_B6D6_7EC2_A28D_2C529979E1BF */
