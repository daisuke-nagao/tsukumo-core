# SPDX-FileCopyrightText: 2024 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# RISC-V Bare-metal Toolchain File for Windows using Clang

# Set system name and processor
set(CMAKE_SYSTEM_NAME Generic)
if(NOT DEFINED CMAKE_SYSTEM_PROCESSOR)
  set(CMAKE_SYSTEM_PROCESSOR riscv32)
endif()

# Set Clang path (For Windows, adjust the path as appropriate)
set(CMAKE_C_COMPILER clang)
set(CMAKE_ASM_COMPILER clang)

# Explicitly set cross-compilation
set(CMAKE_CROSSCOMPILING TRUE)

# Specify RISC-V target (e.g., RV32IMAC). cmake/toolchain-fpu.cmake,
# cmake/toolchain-rv64.cmake and cmake/toolchain-rv64-fpu.cmake set what differs
# before they include this file.
if(NOT DEFINED TARGET_ARCH)
  set(TARGET_ARCH "riscv32-unknown-none-elf")
endif()
if(NOT DEFINED RISCV_MARCH)
  set(RISCV_MARCH "rv32imac")
endif()
if(NOT DEFINED RISCV_MABI)
  set(RISCV_MABI "ilp32")
endif()

# Initial setup of compilation flags
set(RISCV_COMPILE_OPTIONS
    "-target ${TARGET_ARCH} -march=${RISCV_MARCH} -mabi=${RISCV_MABI} -mcmodel=medany"
)
set(CMAKE_C_FLAGS_INIT "${RISCV_COMPILE_OPTIONS}")
set(CMAKE_ASM_FLAGS_INIT "${RISCV_COMPILE_OPTIONS}")

# Set linker flags. Use LLVM's lld explicitly so the Clang driver does not fall
# back to a system `ld` that may not exist or be executable in this
# Windows/RISC-V setup. The linker script is not set here: each executable
# chooses it (the board's linker.ld, see TSUKUMO_BOARD_DIR).
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld -nostdlib -nostartfiles")

# Set include and library paths (adjust as needed)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Set ASM file extensions
set(CMAKE_ASM_SOURCE_FILE_EXTENSIONS s;S;as)
