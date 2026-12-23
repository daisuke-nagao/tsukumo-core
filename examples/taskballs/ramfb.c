/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "ramfb.h"

#include <sys/ioport.h>
#include <tk/errno.h>

// QEMU virt machine: fw_cfg at 0x10100000. Its registers are big-endian, so
// every number goes through __builtin_bswap, which the compiler open-codes
// (there is no compiler runtime to link).
enum {
  FW_CFG_BASE = 0x10100000,
  FW_CFG_DATA = FW_CFG_BASE,         // Reads the selected item byte by byte.
  FW_CFG_SELECTOR = FW_CFG_BASE + 8, // 16 bits.
  FW_CFG_DMA_HI = FW_CFG_BASE + 0x10,
  FW_CFG_DMA_LO = FW_CFG_BASE + 0x14, // Writing it starts the transfer.

  FW_CFG_FILE_DIR = 0x0019,
  FW_CFG_DMA_ERROR = 0x01,
  FW_CFG_DMA_SELECT = 0x08,
  FW_CFG_DMA_WRITE = 0x10,

  FOURCC_XR24 = 0x34325258, // 'XR24': XRGB8888.
  NAME_BYTES = 56
};

// A DMA request. QEMU clears control when it is done, or sets bit 0 on error.
typedef struct {
  volatile UW control;
  volatile UW length;
  volatile UW address_hi;
  volatile UW address_lo;
} __attribute__((aligned(16))) FwCfgDma;

// The device's configuration, 28 bytes, every field big-endian.
typedef struct {
  UW addr_hi, addr_lo;
  UW fourcc;
  UW flags;
  UW width;
  UW height;
  UW stride;
} __attribute__((packed)) RamfbCfg;

static void select_item(UH key) {
  out_h(FW_CFG_SELECTOR, __builtin_bswap16(key));
}

static UW read_be32(void) {
  UW v = 0;
  for (int i = 0; i < 4; i++) {
    v = v << 8 | in_b(FW_CFG_DATA);
  }
  return v;
}

static UH read_be16(void) {
  UH v = (UH)(in_b(FW_CFG_DATA) << 8);
  return (UH)(v | in_b(FW_CFG_DATA));
}

static BOOL is_ramfb(const char *name) {
  static const char want[] = "etc/ramfb";
  for (UINT i = 0; i < sizeof want; i++) {
    if (name[i] != want[i]) {
      return FALSE;
    }
  }
  return TRUE;
}

// Selects the file directory and returns the selector key of etc/ramfb, or 0.
static UH find_ramfb(void) {
  select_item(FW_CFG_FILE_DIR);
  UW count = read_be32();
  UH found = 0;
  for (UW i = 0; i < count && found == 0; i++) {
    char name[NAME_BYTES];
    (void)read_be32(); // size
    UH key = read_be16();
    (void)read_be16(); // reserved
    for (UINT j = 0; j < NAME_BYTES; j++) {
      name[j] = (char)in_b(FW_CFG_DATA);
    }
    if (name[NAME_BYTES - 1] == '\0' && is_ramfb(name)) {
      found = key;
    }
  }
  return found;
}

ER ramfb_setup(const UW *fb, UINT width, UINT height) {
  UH key = find_ramfb();
  if (key == 0) {
    return E_NOEXS;
  }

  static RamfbCfg cfg;
  static FwCfgDma dma;
  cfg.addr_hi = 0; // RV32: the buffer is below 4 GB.
  cfg.addr_lo = __builtin_bswap32((UW)(UINT)fb);
  cfg.fourcc = __builtin_bswap32(FOURCC_XR24);
  cfg.flags = 0;
  cfg.width = __builtin_bswap32(width);
  cfg.height = __builtin_bswap32(height);
  cfg.stride = __builtin_bswap32(width * 4);

  dma.length = __builtin_bswap32(sizeof cfg);
  dma.address_hi = 0;
  dma.address_lo = __builtin_bswap32((UW)(UINT)&cfg);
  dma.control =
      __builtin_bswap32((UW)key << 16 | FW_CFG_DMA_SELECT | FW_CFG_DMA_WRITE);
  __sync_synchronize();
  out_w(FW_CFG_DMA_HI, 0); // High word of the request's address.
  out_w(FW_CFG_DMA_LO, __builtin_bswap32((UW)(UINT)&dma));

  UW control;
  while ((control = __builtin_bswap32(dma.control)) != 0 &&
         (control & FW_CFG_DMA_ERROR) == 0) {
  }
  return control == 0 ? E_OK : E_IO;
}
