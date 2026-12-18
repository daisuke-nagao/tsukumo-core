/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A181E4_EB43_7002_85F2_320A83B5B7DF
#define UUID_01A181E4_EB43_7002_85F2_320A83B5B7DF

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/*
 * The ID of a control block that is not created carries this bit. The IDs of
 * created objects are 1 to CFN_MAX_xxxID, so each such limit must be less
 * than this bit; the file that owns each table checks its limit.
 */
#define TKMC_NOEXS_MASK 0x80000000u

/**
 * @brief Tell whether id is a valid ID of a kind whose largest ID is max.
 *
 * @return TRUE if 1 <= id <= max, FALSE otherwise. A call that gets FALSE must
 *         return E_ID before it forms the address of a table entry from id.
 */
static inline BOOL tkmc_id_in_range(ID id, ID max) {
  return (id >= 1 && id <= max) ? TRUE : FALSE;
}

/**
 * @brief Tell whether a td_lst_xxx() call may write to list: a NULL list has
 *        room for no entry, so it is good only when nent is 0 or less.
 */
static inline BOOL tkmc_id_list_valid(const ID *list, INT nent) {
  return (list != NULL || nent <= 0) ? TRUE : FALSE;
}

/**
 * @brief Count id for a td_lst_xxx() call, and store it if the list has room.
 *
 * The caller counts every object that exists, so that the result tells how many
 * there are when the list was too short.
 */
static inline void tkmc_id_list_add(ID list[], INT nent, INT *count, ID id) {
  if (*count < nent) {
    list[*count] = id;
  }
  *count += 1;
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A181E4_EB43_7002_85F2_320A83B5B7DF */
