/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The part of <string.h> that lwIP uses. memcpy and memset are the kernel's
// (kernel/memcpy.c, kernel/memset.c); the others are in libc_min.c.

#ifndef UUID_01A27290_D231_7603_BE1A_28FE54752B64
#define UUID_01A27290_D231_7603_BE1A_28FE54752B64

#include <stddef.h>

void *memcpy(void *restrict dest, const void *restrict src, size_t n);
void *memset(void *dest, int c, size_t n);
void *memmove(void *dest, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strncpy(char *dest, const char *src, size_t n);
char *strstr(const char *haystack, const char *needle);

#endif /* UUID_01A27290_D231_7603_BE1A_28FE54752B64 */
