/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>

#include "dsname.h"
#include "task.h"

#if TKM_USE_DSNAME

// Checks the type and then the ID, and replaces TSK_SELF by the ID of the
// calling task.
static ER check_object(UINT type, ID *id) {
  if (type < TN_TSK || type > TN_ALM || type == TN_POR) {
    return E_PAR;
  }
  if (type != TN_TSK) {
    return E_NOSPT;
  }
  const ER ercd = tkmc_check_tskid_or_self(*id);
  if (ercd == E_OK && *id == TSK_SELF) {
    *id = current->tskid;
  }
  return ercd;
}

/**
 * @brief Read the DS object name of an object.
 *
 * It may be called from an ISR, too.
 *
 * @param type The kind of the object (TN_xxx).
 * @param id The object. TSK_SELF names the calling task, but not from an ISR.
 * @param dsname Where the name goes: 9 bytes, of which the last one is always
 *        '\0'. A shorter name is filled with '\0'.
 * @return E_OK; E_PAR for a type that is not in the specification; E_NOSPT for
 *         an object other than a task; E_ID for an ID out of range; E_PAR for
 *         a NULL dsname; E_NOEXS for an object that does not exist; or E_OBJ
 *         for one that was created without TA_DSNAME. The checks are in this
 *         order, and dsname is written only with E_OK.
 */
ER td_ref_dsname(UINT type, ID id, UB *dsname) {
  ER ercd = check_object(type, &id);
  if (ercd != E_OK) {
    return ercd;
  }
  if (dsname == NULL) {
    return E_PAR;
  }
  UB *name;
  UINT intsts = 0;
  DI(intsts);
  ercd = tkmc_tsk_dsname(id, &name);
  if (ercd == E_OK) {
    tkmc_copy_dsname(dsname, name);
    dsname[8] = '\0';
  }
  EI(intsts);
  return ercd;
}

/**
 * @brief Change the DS object name of an object.
 *
 * @param dsname The new name: 8 characters, or fewer and a '\0', after which
 *        nothing is read.
 * @return As td_ref_dsname(). The name changes only with E_OK.
 */
ER td_set_dsname(UINT type, ID id, CONST UB *dsname) {
  ER ercd = check_object(type, &id);
  if (ercd != E_OK) {
    return ercd;
  }
  if (dsname == NULL) {
    return E_PAR;
  }
  UB *name;
  UINT intsts = 0;
  DI(intsts);
  ercd = tkmc_tsk_dsname(id, &name);
  if (ercd == E_OK) {
    tkmc_copy_dsname(name, dsname);
  }
  EI(intsts);
  return ercd;
}

#else

// No object has a name to refer to or set. Both calls give E_NOSPT before they
// look at the arguments, as the reference implementation does without object
// names.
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

#endif
