/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The C library functions that lwIP calls and the kernel does not have (the
// kernel has memcpy and memset). Plain loops: this file builds with
// -fno-builtin, or the compiler would turn the loops into calls to themselves.

#include <stddef.h>

int memcmp(const void *a, const void *b, size_t n) {
  const unsigned char *p = a;
  const unsigned char *q = b;
  for (; n != 0; --n, ++p, ++q) {
    if (*p != *q) {
      return *p < *q ? -1 : 1;
    }
  }
  return 0;
}

void *memmove(void *dest, const void *src, size_t n) {
  unsigned char *d = dest;
  const unsigned char *s = src;
  if (d < s) {
    for (; n != 0; --n) {
      *d++ = *s++;
    }
  } else {
    for (d += n, s += n; n != 0; --n) {
      *--d = *--s;
    }
  }
  return dest;
}

size_t strlen(const char *s) {
  size_t n = 0;
  while (s[n] != '\0') {
    ++n;
  }
  return n;
}

int strncmp(const char *a, const char *b, size_t n) {
  for (; n != 0; --n, ++a, ++b) {
    if (*a != *b) {
      return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
    }
    if (*a == '\0') {
      break;
    }
  }
  return 0;
}

int strcmp(const char *a, const char *b) {
  while (*a != '\0' && *a == *b) {
    ++a;
    ++b;
  }
  return (unsigned char)*a - (unsigned char)*b;
}

char *strncpy(char *dest, const char *src, size_t n) {
  size_t i = 0;
  for (; i < n && src[i] != '\0'; ++i) {
    dest[i] = src[i];
  }
  for (; i < n; ++i) {
    dest[i] = '\0';
  }
  return dest;
}

// The decimal number at the start of s, which lwIP reads from the name of a
// network interface ("vn0"): digits only, no sign or space.
int atoi(const char *s) {
  int value = 0;
  for (; *s >= '0' && *s <= '9'; ++s) {
    value = value * 10 + (*s - '0');
  }
  return value;
}

char *strstr(const char *haystack, const char *needle) {
  size_t length = strlen(needle);
  for (; *haystack != '\0'; ++haystack) {
    if (strncmp(haystack, needle, length) == 0) {
      return (char *)haystack;
    }
  }
  return length == 0 ? (char *)haystack : NULL;
}
