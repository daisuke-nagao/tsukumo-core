/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "timefmt.h"

enum { JST_OFFSET_S = 9 * 3600, SECONDS_PER_DAY = 86400 };

// Long division one byte at a time: with divisor < 2^24 the remainder stays
// below 2^24, so (rem << 8) | byte fits in 32 bits and no 64-bit division
// (which the target has no runtime for) is needed.
UW tf_div64(UW *hi, UW *lo, UW divisor) {
  UW rem = 0;
  UW *word[2] = {hi, lo};
  for (int w = 0; w < 2; w++) {
    UW v = *word[w], q = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
      rem = (rem << 8) | ((v >> shift) & 0xFF);
      q = (q << 8) | (rem / divisor);
      rem %= divisor;
    }
    *word[w] = q;
  }
  return rem;
}

static void put_digits(char *p, UW v, int n) {
  while (n-- > 0) {
    p[n] = (char)('0' + v % 10);
    v /= 10;
  }
}

void tf_format_jst(const SYSTIM *utc, char out[20]) {
  UW hi = (UW)utc->hi, lo = utc->lo;
  tf_div64(&hi, &lo, 1000);
  UW s = lo + JST_OFFSET_S;
  UW days = s / SECONDS_PER_DAY;
  UW sod = s % SECONDS_PER_DAY;

  // civil_from_days by Howard Hinnant, with the epoch moved to 0000-03-01 so
  // that the leap day is the last day of the year. days is never negative.
  UW z = days + 719468;
  UW era = z / 146097;
  UW doe = z % 146097;
  UW yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  UW doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  UW mp = (5 * doy + 2) / 153;
  UW d = doy - (153 * mp + 2) / 5 + 1;
  UW m = mp < 10 ? mp + 3 : mp - 9;
  UW y = yoe + era * 400 + (m <= 2);

  put_digits(out, y, 4);
  out[4] = '-';
  put_digits(out + 5, m, 2);
  out[7] = '-';
  put_digits(out + 8, d, 2);
  out[10] = ' ';
  put_digits(out + 11, sod / 3600, 2);
  out[13] = ':';
  put_digits(out + 14, sod / 60 % 60, 2);
  out[16] = ':';
  put_digits(out + 17, sod % 60, 2);
  out[19] = '\0';
}
