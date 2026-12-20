/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

enum { MAX_VALUES = 1 };

typedef struct {
  const char *name;
  const char *text; /* NULL for a numeric entry. */
  INT count;
  W values[MAX_VALUES];
} sysconf_entry_t;

/* TTimPeriod is the tick in milliseconds; the tick is fixed at 10 ms
 * (TICK_COUNTS in timer.c). */
static const sysconf_entry_t entries[] = {
    {"TSysName", "tsukumo-core", 0, {0}},
    {"TMaxTskId", NULL, 1, {CFN_MAX_TSKID}},
    {"TMaxSemId", NULL, 1, {CFN_MAX_SEMID}},
    {"TMaxFlgId", NULL, 1, {CFN_MAX_FLGID}},
    {"TMaxMbxId", NULL, 1, {CFN_MAX_MBXID}},
    {"TMaxMtxId", NULL, 1, {CFN_MAX_MTXID}},
    {"TMaxMbfId", NULL, 1, {CFN_MAX_MBFID}},
    {"TMaxMpfId", NULL, 1, {CFN_MAX_MPFID}},
    {"TMaxMplId", NULL, 1, {CFN_MAX_MPLID}},
    {"TMaxCycId", NULL, 1, {CFN_MAX_CYCID}},
    {"TMaxAlmId", NULL, 1, {CFN_MAX_ALMID}},
    {"TMaxSsyId", NULL, 1, {CFN_MAX_SSYID}},
    {"TMaxSsyPri", NULL, 1, {CFN_MAX_SSYPRI}},
    {"TMaxRegDev", NULL, 1, {CFN_MAX_REGDEV}},
    {"TMaxOpnDev", NULL, 1, {CFN_MAX_OPNDEV}},
    {"TMaxReqDev", NULL, 1, {CFN_MAX_REQDEV}},
    {"TTimPeriod", NULL, 1, {10}},
};

static const sysconf_entry_t *find_entry(const UB *name, BOOL numeric) {
  if (name == NULL) {
    return NULL;
  }
  for (UINT i = 0; i < sizeof entries / sizeof entries[0]; ++i) {
    const sysconf_entry_t *entry = &entries[i];
    if ((entry->text == NULL) != numeric) {
      continue;
    }
    const char *a = entry->name;
    const UB *b = name;
    while (*a != '\0' && *a == (char)*b) {
      ++a;
      ++b;
    }
    if (*a == '\0' && *b == '\0') {
      return entry;
    }
  }
  return NULL;
}

/**
 * @brief Get the numeric values of a system configuration entry.
 *
 * The entries are constant, so the call works in every context. A name that
 * is not defined, or that names a string, is E_NOEXS. A negative max or a NULL
 * val stores nothing, as a max of 0 does.
 *
 * @param name Entry name.
 * @param val Array that receives up to max values.
 * @param max Capacity of val.
 * @return The number of values the entry has, even if it exceeds max;
 *   E_NOEXS.
 */
INT tk_get_cfn(CONST UB *name, W *val, INT max) {
  const sysconf_entry_t *entry = find_entry(name, TRUE);
  if (entry == NULL) {
    return E_NOEXS;
  }
  if (val != NULL) {
    for (INT i = 0; i < max && i < entry->count; ++i) {
      val[i] = entry->values[i];
    }
  }
  return entry->count;
}

/**
 * @brief Get the string of a system configuration entry.
 *
 * The call works in every context. A name that is not defined, or that names
 * numbers, is E_NOEXS. A negative max or a NULL buf stores nothing. A '\0'
 * follows the string only if the string is shorter than max.
 *
 * @param name Entry name.
 * @param buf Buffer that receives up to max characters.
 * @param max Capacity of buf.
 * @return The length of the whole string, even if it exceeds max; E_NOEXS.
 */
INT tk_get_cfs(CONST UB *name, UB *buf, INT max) {
  const sysconf_entry_t *entry = find_entry(name, FALSE);
  if (entry == NULL) {
    return E_NOEXS;
  }
  INT length = 0;
  while (entry->text[length] != '\0') {
    ++length;
  }
  if (buf != NULL) {
    for (INT i = 0; i < max && i <= length; ++i) {
      buf[i] = (UB)entry->text[i];
    }
  }
  return length;
}

// The standalone configuration-limits test links this file by itself.
#ifdef tk_get_cfn
#define TKMC_SVC_WRAP_SYSCONF
#include "svc_trace_wrappers.h"
#endif
