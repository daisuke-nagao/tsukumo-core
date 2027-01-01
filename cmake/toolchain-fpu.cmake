# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# The toolchain of cmake/toolchain.cmake for a CPU with the F extension
# (single-precision floating point). The application is compiled for it. The
# kernel is compiled without it (RISCV_KERNEL_MARCH), so that the compiler never
# puts a floating-point instruction into kernel code. The ABI of both stays
# ilp32, because objects of different ABIs do not link.
set(RISCV_MARCH "rv32imafc")
set(RISCV_KERNEL_MARCH "rv32imac")
include(${CMAKE_CURRENT_LIST_DIR}/toolchain.cmake)
