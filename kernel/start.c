/*
 * SPDX-FileCopyrightText: 2024 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

/* Interrupt handlers and the kernel do not save the f registers, so kernel code
 * must not change them. With the F extension the compiler may use them in any
 * function. */
#ifdef __riscv_flen
#error "Compile the kernel without the F extension (see RISCV_KERNEL_MARCH)"
#endif

#include "alarm.h"
#include "cyclic.h"
#include "dispatch.h"
#include "event_flag.h"
#include "fixed_memory_pool.h"
#include "fpu.h"
#include "idl_tsk.h"
#include "ini_tsk.h"
#include "intctl.h"
#include "mailbox.h"
#include "memset.h"
#include "message_buffer.h"
#include "mutex.h"
#include "panic.h"
#include "semaphore.h"
#include "task.h"
#include "timer.h"
#include "variable_memory_pool.h"

/*
 * Empty weak definitions of the initializers of the optional modules. The
 * linker takes an object file out of a static library only to define a symbol
 * that is still undefined, so these definitions do not link the modules. If the
 * application calls an API of a module, the linker takes in the module's object
 * file, and its strong definition replaces the empty one: the module is linked,
 * and initialized below, only if the application uses it. An application that
 * uses none of them carries none of their code and control blocks.
 *
 * Do not make these definitions strong: an application that uses a module
 * would then fail to link, with a duplicate symbol.
 */
__attribute__((weak)) void tkmc_init_flgcb(void) {}
__attribute__((weak)) void tkmc_init_mbxcb(void) {}
__attribute__((weak)) void tkmc_init_semcb(void) {}
__attribute__((weak)) void tkmc_init_mbfcb(void) {}
__attribute__((weak)) void tkmc_init_mtxcb(void) {}
__attribute__((weak)) void tkmc_init_mpfcb(void) {}
__attribute__((weak)) void tkmc_init_mplcb(void) {}
__attribute__((weak)) void tkmc_init_cyccb(void) {}
__attribute__((weak)) void tkmc_init_almcb(void) {}
__attribute__((weak)) void tkmc_init_intctl(void) {}

/*
 * Clears the .bss section by setting all memory within the section to zero.
 * This ensures that uninitialized global and static variables are set to their
 * default values.
 */
static void clear_bss(void);

/*
 * Stack for the initial task (ini_tsk).
 * Aligned to 16 bytes to meet the alignment requirements of the RISC-V
 * architecture. 128 registers (512 bytes on RV32, 1024 on RV64): usermain runs
 * on it, and every interrupt puts its frame of 32 registers on top (the handler
 * runs on the interrupt stack), so a usermain that does more than start tasks
 * should run its work in a task of its own.
 */
static tkm_ureg ini_tsk_stack[128] __attribute__((aligned(16)));
static tkm_ureg idl_tsk_stack[128] __attribute__((aligned(16)));

/*
 * Kernel entry point.
 * This function initializes the system, creates the initial task, and starts
 * the scheduler.
 *
 * Parameters:
 * - a0: Argument passed to the initial task.
 * - dtb: Device tree address supplied by the QEMU virt boot code. Ignored.
 */
void tkmc_start(int a0, const void *dtb) {
  (void)dtb;

  /* Clear the .bss section to initialize uninitialized variables to zero. */
  clear_bss();

  /* Initialize the Task Control Block (TCB) system. */
  tkmc_init_tcb();
  tkmc_init_flgcb();
  tkmc_init_semcb();
  tkmc_init_timer();
  tkmc_init_mbxcb();
  tkmc_init_mbfcb();
  tkmc_init_mtxcb();
  tkmc_init_mpfcb();
  tkmc_init_mplcb();
  tkmc_init_cyccb();
  tkmc_init_almcb();
  tkmc_init_intctl();

  /* create tkmc_ini_tsk */
  {
    /* Define the attributes for the initial task (ini_tsk). */
    T_CTSK pk_ctsk = {
        .exinf = NULL,                  // No extended information
        .tskatr = TA_USERBUF,           // Task uses a user-provided buffer
        .task = (FP)tkmc_ini_tsk,       // Entry point of the initial task
        .itskpri = 1,                   // Highest priority
        .stksz = sizeof(ini_tsk_stack), // Stack size
        .bufptr = ini_tsk_stack,        // Pointer to the stack buffer
    };

    /* Create the initial task and retrieve its task ID. */
    ID ini_tsk_id = tk_cre_tsk(&pk_ctsk);
    if (ini_tsk_id <= 0) {
      tkmc_fatal_startup(TKMC_STARTUP_INITIAL_CREATE, ini_tsk_id);
    }

    /* Start the initial task with the argument a0. */
    ER error = tk_sta_tsk(ini_tsk_id, a0);
    if (error != E_OK) {
      tkmc_fatal_startup(TKMC_STARTUP_INITIAL_START, error);
    }
  }

  /* create tkmc_idl_tsk */
  {
    /* Define the attributes for the idle task (idl_tsk). */
    T_CTSK pk_ctsk = {
        .exinf = NULL,                  // No extended information
        .tskatr = TA_USERBUF,           // Task uses a user-provided buffer
        .task = (FP)tkmc_idl_tsk,       // Entry point of the idle task
        .itskpri = CFN_MAX_PRI,         // Lowest priority
        .stksz = sizeof(idl_tsk_stack), // Stack size
        .bufptr = idl_tsk_stack,        // Pointer to the stack buffer
    };

    /* Create the idle task and retrieve its task ID. */
    ID idl_tsk_id = tk_cre_tsk(&pk_ctsk);
    if (idl_tsk_id <= 0) {
      tkmc_fatal_startup(TKMC_STARTUP_IDLE_CREATE, idl_tsk_id);
    }

    /* Start the idle task. It gets a0 too, and does not read it. */
    tkmc_idle_id = idl_tsk_id;
    ER error = tk_sta_tsk(idl_tsk_id, a0);
    if (error != E_OK) {
      tkmc_fatal_startup(TKMC_STARTUP_IDLE_START, error);
    }
  }

  /* The highest-priority task is the initial task. */
  next = tkmc_get_highest_priority_task();

  /* Start the system timer for task scheduling. */
  tkmc_start_timer();

  /* Interrupts are still off from reset: the initial task turns them on as it
     starts, so no trap comes before a task is running. */
  tkmc_force_dispatch();
}

/*
 * Clears the .bss section by setting all memory within the section to zero.
 * This function is typically called during system initialization.
 */
static void clear_bss(void) {
  // The linker defines these symbols as addresses, so they are declared as
  // arrays: the name of an array is the address. Declared as `int *` variables,
  // the code would read the memory at the symbol and use that value as the
  // boundary, which is 0 on QEMU, where RAM starts zeroed, and hides the error.
  extern unsigned char _bss_start[]; // Start address of the .bss section
  extern unsigned char _bss_end[];   // End address of the .bss section
  tkmc_memset(_bss_start, 0, _bss_end - _bss_start);
}

/*
 * Scheduler function.
 * This function is called during a context switch to determine the next task to
 * run.
 *
 * Parameters:
 * - sp: Stack pointer of the currently running task.
 *
 * Returns:
 * - The saved stack pointer of the next task to run: the address of the frame
 *   the trap exit restores. The trap entries move it into sp as it is. While
 *   dispatch is disabled, sp itself: the interrupted task goes on. In both
 *   cases, tkmc_resume_frame() may replace it with the frame of code that has
 *   to run in that task first.
 */
void *schedule(void *sp) {
  /*
   * A switch that was asked for before tk_dis_dsp() can still be pending: a
   * call made with interrupts disabled asks for it, and the trap that serves
   * it comes when they are enabled again, which may be after tk_dis_dsp(). The
   * trap entries have cleared the request, and tk_ena_dsp() asks again.
   */
  if (tkmc_dispatch_disabled) {
    return tkmc_resume_frame(current, sp);
  }

  /* Save the stack pointer of the current task. */
  TCB *tmp = current;
  tmp->sp = sp;

  /* Update the state of the current task. */
  if (current->tskstat == TTS_RUN) {
    current->tskstat =
        TTS_RDY; // Move the current task back to the TTS_RDY state
  }
  next->tskstat = TTS_RUN; // Mark the next task as running

  /* Update the current task pointer to the next task. */
  current = next;

  if (tmp != next) {
    tkmc_run_dispatch_hooks(tmp, next);
    tkmc_fpu_switch(tmp, next);
  }

  /* Return the stack pointer of the next task. */
  return tkmc_resume_frame(current, current->sp);
}
