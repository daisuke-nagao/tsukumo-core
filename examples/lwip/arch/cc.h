/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The compiler and the C library of the port. There is no C library: lwIP takes
// no <inttypes.h> and no <ctype.h>, and the few functions that it calls come
// from the kernel (memcpy, memset) and libc_min.c.

#ifndef UUID_01A2728D_DBCD_77A2_8ADD_B793F0FF4CC9
#define UUID_01A2728D_DBCD_77A2_8ADD_B793F0FF4CC9

#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1

// The printf formats of the lwIP types (ILP32).
#define X8_F "02x"
#define U16_F "hu"
#define S16_F "hd"
#define X16_F "hx"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"

// Writes a string to the serial port of the QEMU virt machine.
void lwip_port_puts(const char *s);
// Writes the message and stops the system.
void lwip_port_assert(const char *msg, const char *file, int line)
    __attribute__((__noreturn__));
unsigned lwip_port_rand(void);

// lwIP's default diagnostic output is printf. LWIP_DEBUG is off, so nothing
// reaches this.
#define LWIP_PLATFORM_DIAG(x)                                                  \
  do {                                                                         \
  } while (0)
#define LWIP_PLATFORM_ASSERT(x) lwip_port_assert(x, __FILE__, __LINE__)
#define LWIP_RAND() lwip_port_rand()

#endif /* UUID_01A2728D_DBCD_77A2_8ADD_B793F0FF4CC9 */
