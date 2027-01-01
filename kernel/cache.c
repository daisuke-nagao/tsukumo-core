/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>
#include <tsukumo_board.h>

/*
 * The RAM of the boards has no cache, so there is nothing to flush, invalidate
 * or switch on, and nothing to protect: both calls take no lock, touch no state
 * and work in any context. The XIP cache of the RP2350, which is for its Flash,
 * is left to the program that writes the Flash.
 */

// Whether the area of len bytes at addr lies inside the first 4 GiB, which is
// the address space of RV32 and holds the RAM and the devices of every board.
// The check takes the low 32 bits of addr. On the PC they stand for the
// address.
static BOOL area_is_valid(const void *addr, SZ len) {
#if defined(__riscv) && __riscv_xlen == 64
  if ((tkm_ureg)addr > __UINT32_MAX__) {
    return FALSE;
  }
#endif
  return len > 0 && (UW)len - 1 <= __UINT32_MAX__ - (UW)(__UINTPTR_TYPE__)addr;
}

// The size of the area that CM_CONT sets: the part of the area of len bytes at
// addr that lies in the RAM of the board, which is the only block of contiguous
// memory the kernel knows (it has no memory map). It is 0 for an address
// outside the RAM, where the specification allows a size or an error.
static SZ contiguous_size(const void *addr, SZ len) {
  const UW offset = (UW)(__UINTPTR_TYPE__)addr - (UW)TKM_BOARD_RAM_BASE_ADDRESS;
  if (offset >= (UW)TKM_BOARD_RAM_SIZE) {
    return 0;
  }
  const UW left = (UW)TKM_BOARD_RAM_SIZE - offset;
  return (UW)len < left ? len : (SZ)left;
}

/**
 * @brief Set the cache mode of an area. Only CM_OFF is available.
 *
 * @param addr The first address of the area.
 * @param len The size of the area in bytes, 1 or more.
 * @param mode CM_OFF, with CM_CONT if wanted. With CM_CONT only the part of the
 *   area inside the RAM of the board (TKM_BOARD_RAM_BASE_ADDRESS and
 *   TKM_BOARD_RAM_SIZE) is set, as the kernel knows no other memory.
 * @return The size of the area that was set, which is len (with CM_CONT, the
 *   size from addr to the end of the RAM if that is less, and 0 if addr is
 *   outside the RAM), or an error code:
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
    return (mode & CM_CONT) != 0 ? contiguous_size(addr, len) : len;
  case CM_WB | CM_WT:
    return E_PAR;
  default:
    return E_NOSPT;
  }
}

/**
 * @brief Flush or invalidate the cache of an area. Does nothing, as the kernel
 *   controls no cache. The XIP cache of the RP2350 keeps its contents.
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
