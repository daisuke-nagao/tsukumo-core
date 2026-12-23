/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D418_ADCF_7D12_8563_54D1920FF371
#define UUID_01A1D418_ADCF_7D12_8563_54D1920FF371

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// QEMU's ramfb display (-device ramfb): the guest tells QEMU, through the
// fw_cfg file "etc/ramfb", where a framebuffer in guest RAM is, and QEMU shows
// it from then on. QEMU virt machine only.

/// Shows fb, width by height pixels of XRGB8888 (stride width * 4), on the
/// ramfb display. Returns E_OK, E_NOEXS if QEMU has no ramfb device, or E_IO if
/// fw_cfg reports an error for the transfer. Call it from one task only.
ER ramfb_setup(const UW *fb, UINT width, UINT height);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D418_ADCF_7D12_8563_54D1920FF371 */
