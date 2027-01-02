/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The 16550 UART of QEMU virt, for ser_register().

#ifndef UUID_01A2D499_DD33_79E2_A5D7_EE0A0F3DE724
#define UUID_01A2D499_DD33_79E2_A5D7_EE0A0F3DE724

#include "ser.h"

extern const SerHw ns16550;

// Sends a text without the driver and without the kernel, for a report of an
// error that leaves nothing else to run.
extern void ns16550_report(const char *text);

#endif /* UUID_01A2D499_DD33_79E2_A5D7_EE0A0F3DE724 */
