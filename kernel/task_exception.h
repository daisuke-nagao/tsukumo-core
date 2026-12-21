/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_81DC_7F62_98FA_82654B3B9B79
#define UUID_01A28A39_81DC_7F62_98FA_82654B3B9B79

#include <tk/tkernel.h>

#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// What a task exception handler may overwrite of the task that it interrupts,
// and has to give back when it returns. A handler starts when the task is about
// to run, which may be in the tail of a wait call: the wait has ended, and the
// call has yet to read its result from the TCB. A wait of the handler would
// replace the result. 16 byte aligned, so that the stack pointer stays so.
typedef struct TexSavedWait {
  ER wupcause;
  WaitInfo winfo;
} __attribute__((aligned(16))) TexSavedWait;

// The first code of a handler, entered through the frame that
// tkmc_resume_frame() builds, which holds the code, the handler and the record
// in a0 to a2. It calls the handler, and once that returns, puts the record
// back and resumes the frame the task was interrupted at. It does not return.
// It leaves the state of the handler as it is: only tk_end_tex() ends it.
extern void tkmc_tex_run(INT texcd, FP texhdr, TexSavedWait *saved);

// Gives the running task back what the handler may have overwritten, and sets
// its saved stack pointer to the frame it was interrupted at, which lies above
// the record. Interrupts must be disabled.
extern void tkmc_tex_restore(TexSavedWait *saved);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_81DC_7F62_98FA_82654B3B9B79 */
