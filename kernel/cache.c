/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

/*
 * The target has no cache, so there is nothing to flush, invalidate or switch
 * on, and nothing to protect: both calls take no lock, touch no state and work
 * in any context.
 */

// Whether the area of len bytes at addr lies inside the 32-bit address space
// of the target. The check takes the low 32 bits of addr.
static BOOL area_is_valid(const void *addr, SZ len) {
  return len > 0 && (UW)len - 1 <= __UINT32_MAX__ - (UW)(__UINTPTR_TYPE__)addr;
}

/**
 * @brief Set the cache mode of an area. Only CM_OFF is available.
 *
 * @param addr The first address of the area.
 * @param len The size of the area in bytes, 1 or more.
 * @param mode CM_OFF, with CM_CONT if wanted.
 * @return The size of the area that was set, which is len, or an error code:
 *   E_PAR for a len below 1, an area that passes the end of the address space,
 *   or CM_WB and CM_WT together; E_NOSPT for CM_WB or CM_WT alone and for any
 *   other mode bit. The area is checked first and an unknown bit second.
 */
SZ SetCacheMode(void *addr, SZ len, UINT mode) {
  if (!area_is_valid(addr, len)) {
    return E_PAR;
  }
  if ((mode & ~(UINT)(CM_WB | CM_WT | CM_CONT)) != 0) {
    return E_NOSPT;
  }
  switch (mode & (CM_WB | CM_WT)) {
  case CM_OFF:
    return len;
  case CM_WB | CM_WT:
    return E_PAR;
  default:
    return E_NOSPT;
  }
}

/**
 * @brief Flush or invalidate the cache of an area. Does nothing, as the target
 *   has no cache.
 *
 * @param addr The first address of the area.
 * @param len The size of the area in bytes.
 * @param mode CC_FLUSH, CC_INVALIDATE or both.
 * @return The size of the area that was handled, which is len, or an error
 *   code: E_PAR for a len below 1, an area that passes the end of the address
 *   space, or a mode of 0; E_NOSPT for any mode bit but CC_FLUSH and
 *   CC_INVALIDATE.
 */
SZ ControlCache(void *addr, SZ len, UINT mode) {
  if (!area_is_valid(addr, len)) {
    return E_PAR;
  }
  if ((mode & ~(UINT)(CC_FLUSH | CC_INVALIDATE)) != 0) {
    return E_NOSPT;
  }
  return mode == 0 ? E_PAR : len;
}
