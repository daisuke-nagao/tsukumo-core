/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// kernel/memset.c, compiled unchanged into the PC tests. Its weak alias
// `memset` is not wanted here: the C library has one, and the PC tests use it.
// The headers come first, so that the two macros reach only the source file and
// the uw_any.h it includes: the first empties the attribute that makes the
// alias, the second renames the declaration that is left, so it cannot clash
// with the library's. uw_any.h uses neither `alias` nor `memset` as an
// identifier, so the macros leave it unchanged.
#include <tk/tkernel.h>

#include "memset.h"

#define alias(name)
#define memset unused_memset_alias

#include "../../kernel/memset.c"
