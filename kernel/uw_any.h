/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A230B9_5CFE_7690_AA60_2140543E358E
#define UUID_01A230B9_5CFE_7690_AA60_2140543E358E

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The word loops of tkmc_memcpy() and tkmc_memset() read and write objects of
// any type through a word pointer. C lets only character types access any
// object, so a plain UW access to, say, a float is undefined, and an optimizer
// that inlines either function may move it past the caller's own float
// accesses. may_alias (a clang and GCC extension) gives a type the aliasing of
// a character type. The kernel is not built with -fno-strict-aliasing instead,
// which would weaken it everywhere.
// Nested: #if does not skip the right side of ||, and a compiler without
// __has_attribute could not parse it.
#if defined(__has_attribute)
#if !__has_attribute(may_alias)
#error "the word loops need __attribute__((may_alias))"
#endif
#else
#error "the word loops need __attribute__((may_alias))"
#endif
typedef UW __attribute__((may_alias)) tkmc_uw_any;

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A230B9_5CFE_7690_AA60_2140543E358E */
