# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# PICO2W-TASKS: the kernel with two tasks on the Raspberry Pi Pico 2 W. It runs
# on hart 0 of the RP2350 and prints one line a second to UART0. SRAM boot is
# the default; Flash/XIP boot is available with PICO2W_BOOT=flash. An
# application that takes the kernel in as a subdirectory, with the board
# boards/pico2w. The build makes pico2w-tasks.elf and the UF2 file to copy to
# the board in BOOTSEL mode. Configure with a toolchain file
# (cmake/toolchain.cmake). The tests of this repository build it (pico2w-tasks-*
# in test/CMakeLists.txt), and run main.c on QEMU with other board functions
# (qemu-pico2w-tasks*).
cmake_minimum_required(VERSION 3.22)
project(tsukumo-pico2w-tasks LANGUAGES C ASM)

set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(TSUKUMO_BOARD_DIR ${TSUKUMO_CORE_SOURCE_DIR}/boards/pico2w)
add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

find_program(LLVM_OBJCOPY llvm-objcopy REQUIRED)
find_program(UV uv REQUIRED)
include(tools/pico2w_image.cmake)

add_executable(pico2w-tasks.elf main.c board.c ../serial/ser.c
                                ../serial/pl011.c)
target_link_libraries(pico2w-tasks.elf PRIVATE tsukumo-core::kernel)
# panic.h, for the reports of fatal errors that main.c replaces.
target_include_directories(pico2w-tasks.elf
                           PRIVATE ../serial ${TSUKUMO_CORE_SOURCE_DIR}/kernel)
target_compile_options(pico2w-tasks.elf PRIVATE -ffreestanding -nostdinc)
target_compile_features(pico2w-tasks.elf PRIVATE c_std_11)
add_pico2w_image(pico2w-tasks)
