/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_434F_7902_AE51_07F46D894407
#define UUID_01A28A39_434F_7902_AE51_07F46D894407

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/* The specification names these modes but gives no values. */

/* SetCacheMode(): the cache mode, and CM_CONT as a flag with it. */
#define CM_OFF 0x0000U  /* Cache off */
#define CM_WB 0x0001U   /* Cache on, write-back */
#define CM_WT 0x0002U   /* Cache on, write-through */
#define CM_CONT 0x0010U /* Set only the part with contiguous addresses */

/* ControlCache(): the control, as flags that may be combined. */
#define CC_FLUSH 0x0001U      /* Write back the cache */
#define CC_INVALIDATE 0x0002U /* Invalidate the cache */

// The kernel controls no cache: ControlCache() does nothing, and SetCacheMode()
// accepts CM_OFF only. Both return the size of the area they handled. They
// succeed for Flash on the RP2350 too, but leave its XIP cache as it is.
extern SZ SetCacheMode(void *addr, SZ len, UINT mode);
extern SZ ControlCache(void *addr, SZ len, UINT mode);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_434F_7902_AE51_07F46D894407 */
