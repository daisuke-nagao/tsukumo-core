# SPDX-FileCopyrightText: 2027 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# The toolchain of cmake/toolchain-rv64.cmake for a CPU with the F and D
# extensions (single- and double-precision floating point). As in
# cmake/toolchain-fpu.cmake, the kernel is compiled without them, and the ABI of
# both stays the one without floating-point registers.
set(CMAKE_SYSTEM_PROCESSOR riscv64)
set(TARGET_ARCH "riscv64-unknown-none-elf")
set(RISCV_MARCH "rv64imafdc")
set(RISCV_KERNEL_MARCH "rv64imac")
set(RISCV_MABI "lp64")
include(${CMAKE_CURRENT_LIST_DIR}/toolchain.cmake)
