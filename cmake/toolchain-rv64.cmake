# SPDX-FileCopyrightText: 2027 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# The toolchain of cmake/toolchain.cmake for a 64-bit CPU (RV64IMAC, the ABI
# lp64). It is a file of its own, and not a variable of that one, because the
# projects that a test configures take over CMAKE_TOOLCHAIN_FILE alone.
set(CMAKE_SYSTEM_PROCESSOR riscv64)
set(TARGET_ARCH "riscv64-unknown-none-elf")
set(RISCV_MARCH "rv64imac")
set(RISCV_MABI "lp64")
include(${CMAKE_CURRENT_LIST_DIR}/toolchain.cmake)
