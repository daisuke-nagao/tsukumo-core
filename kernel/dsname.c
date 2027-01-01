/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>

// The kernel has no DS object names (TK_SUPPORT_DSNAME is false), so no object
// has one to refer to or set. Both calls give E_NOSPT before they look at the
// arguments, as the reference implementation does without object names. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_dsname(UINT type, ID id, UB *dsname) {
  (void)type;
  (void)id;
  (void)dsname;
  return E_NOSPT;
}
ER td_set_dsname(UINT type, ID id, CONST UB *dsname) {
  (void)type;
  (void)id;
  (void)dsname;
  return E_NOSPT;
}
