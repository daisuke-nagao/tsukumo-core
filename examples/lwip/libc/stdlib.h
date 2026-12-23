/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of <stdlib.h> that lwIP uses. atoi is in libc_min.c. The heap is
// lwIP's own, and the random numbers are lwip_port_rand().

#ifndef UUID_01A27291_2016_71B2_995E_EB0180137B7B
#define UUID_01A27291_2016_71B2_995E_EB0180137B7B

int atoi(const char *s);

#endif /* UUID_01A27291_2016_71B2_995E_EB0180137B7B */
