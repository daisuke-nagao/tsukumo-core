/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * The only floating-point instructions of the kernel. The rest of it is
 * compiled without the F and D extensions (see RISCV_KERNEL_MARCH in
 * CMakeLists.txt), so this file turns on the one it needs. TKERNEL_FPU_FLEN is
 * the width of an f register. A CPU with the D extension needs its stores and
 * loads for a float too: fsw leaves out the upper half, and flw then fills it
 * with ones.
 */
#if TKERNEL_FPU_FLEN == 64
  .option arch, +d
#define FPU_S fsd
#define FPU_L fld
#define FPU_BYTES 8
#else
  .option arch, +f
#define FPU_S fsw
#define FPU_L flw
#define FPU_BYTES 4
#endif

#define MSTATUS_FS (3 << 13)
#define CONTEXT_FCSR (32 * FPU_BYTES)

  .macro EACH_REGISTER op
  .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, \
          20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  \op f\n, \n*FPU_BYTES(a0)
  .endr
  .endm

/* void tkmc_fpu_save(FpuContext *context): see kernel/fpu.h. */
  .text
  .global tkmc_fpu_save, @function
  .balign 4
tkmc_fpu_save:
  li t0, MSTATUS_FS
  csrs mstatus, t0
  EACH_REGISTER FPU_S
  csrr t1, fcsr
  sw t1, CONTEXT_FCSR(a0)
  csrc mstatus, t0
  ret

/* void tkmc_fpu_restore(const FpuContext *context): see kernel/fpu.h. */
  .global tkmc_fpu_restore, @function
  .balign 4
tkmc_fpu_restore:
  li t0, MSTATUS_FS
  csrs mstatus, t0
  EACH_REGISTER FPU_L
  lw t1, CONTEXT_FCSR(a0)
  csrw fcsr, t1
  csrc mstatus, t0
  ret

/* UW tkmc_fpu_disable(void): see kernel/fpu.h. */
  .global tkmc_fpu_disable, @function
  .balign 4
tkmc_fpu_disable:
  li t0, MSTATUS_FS
  csrrc a0, mstatus, t0
  and a0, a0, t0
  ret

/* void tkmc_fpu_enable(UW fs): see kernel/fpu.h. */
  .global tkmc_fpu_enable, @function
  .balign 4
tkmc_fpu_enable:
  csrs mstatus, a0
  ret
