/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>

#include "dsname.h"
#include "object_id.h"
#include "task.h"

#if TKM_USE_DSNAME

// A module is linked only when the application calls one of its APIs, and its
// definition then replaces the default here. Without the module no object of
// its kind exists. The defaults must be in the file that calls them (see the
// weak definitions in task.c).
__attribute__((weak)) ER tkmc_sem_dsname(ID semid, UB **name) {
  (void)semid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_flg_dsname(ID flgid, UB **name) {
  (void)flgid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_mbx_dsname(ID mbxid, UB **name) {
  (void)mbxid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_mtx_dsname(ID mtxid, UB **name) {
  (void)mtxid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_mbf_dsname(ID mbfid, UB **name) {
  (void)mbfid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_mpf_dsname(ID mpfid, UB **name) {
  (void)mpfid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_mpl_dsname(ID mplid, UB **name) {
  (void)mplid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_cyc_dsname(ID cycid, UB **name) {
  (void)cycid;
  (void)name;
  return E_NOEXS;
}

__attribute__((weak)) ER tkmc_alm_dsname(ID almid, UB **name) {
  (void)almid;
  (void)name;
  return E_NOEXS;
}

// The kinds of objects that can have a name, by their type. The numbers that
// name no kind have no find.
static const struct {
  ID max;
  ER (*find)(ID id, UB **name);
} s_kinds[] = {
    [TN_TSK] = {CFN_MAX_TSKID, tkmc_tsk_dsname},
    [TN_SEM] = {CFN_MAX_SEMID, tkmc_sem_dsname},
    [TN_FLG] = {CFN_MAX_FLGID, tkmc_flg_dsname},
    [TN_MBX] = {CFN_MAX_MBXID, tkmc_mbx_dsname},
    [TN_MTX] = {CFN_MAX_MTXID, tkmc_mtx_dsname},
    [TN_MBF] = {CFN_MAX_MBFID, tkmc_mbf_dsname},
    [TN_MPF] = {CFN_MAX_MPFID, tkmc_mpf_dsname},
    [TN_MPL] = {CFN_MAX_MPLID, tkmc_mpl_dsname},
    [TN_CYC] = {CFN_MAX_CYCID, tkmc_cyc_dsname},
    [TN_ALM] = {CFN_MAX_ALMID, tkmc_alm_dsname},
};

// Checks the type and then the ID, and replaces TSK_SELF by the ID of the
// calling task.
static ER check_object(UINT type, ID *id) {
  if (type > TN_ALM || s_kinds[type].find == NULL) {
    return E_PAR;
  }
  if (type == TN_TSK && *id == TSK_SELF &&
      tkmc_check_tskid_or_self(TSK_SELF) == E_OK) {
    *id = current->tskid;
  }
  return tkmc_id_in_range(*id, s_kinds[type].max) ? E_OK : E_ID;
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
 * @return E_OK; E_PAR for a type that is not in the specification; E_ID for an
 *         ID out of range; E_PAR for a NULL dsname; E_NOEXS for an object that
 *         does not exist; or E_OBJ for one that was created without TA_DSNAME.
 *         The checks are in this order, and dsname is written only with E_OK.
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
  ercd = s_kinds[type].find(id, &name);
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
  ercd = s_kinds[type].find(id, &name);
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
