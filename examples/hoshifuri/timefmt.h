/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D3E9_F278_7FC3_945E_0BAC730618A1
#define UUID_01A1D3E9_F278_7FC3_945E_0BAC730618A1

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// 64-bit time arithmetic for a 32-bit target without a compiler runtime: the
// RISC-V build links no library that provides 64-bit division.

/// Divides the 64-bit value *hi:*lo in place by divisor, which must be 1 to
/// 0xFFFFFF, and returns the remainder.
UW tf_div64(UW *hi, UW *lo, UW divisor);

/// Writes utc, in milliseconds since 1970-01-01 00:00:00 UTC, as Japan
/// Standard Time (UTC+9) in the form "YYYY-MM-DD HH:MM:SS" with a terminating
/// NUL. utc must be from 1970 to 2105: the seconds of JST must fit in 32 bits.
void tf_format_jst(const SYSTIM *utc, char out[20]);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D3E9_F278_7FC3_945E_0BAC730618A1 */
