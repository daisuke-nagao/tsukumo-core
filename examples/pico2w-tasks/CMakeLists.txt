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

set(PICO2W_BOOT
    "sram"
    CACHE STRING "Pico 2 W boot mode (sram or flash)")
set_property(CACHE PICO2W_BOOT PROPERTY STRINGS sram flash)

set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(TSUKUMO_BOARD_DIR ${TSUKUMO_CORE_SOURCE_DIR}/boards/pico2w)
add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

if(PICO2W_BOOT STREQUAL "sram")
  set(PICO2W_LINKER_SCRIPT ${TSUKUMO_BOARD_DIR}/linker.ld)
  set(PICO2W_STARTUP_SOURCE)
  set(PICO2W_UF2_BASE_ARG)
elseif(PICO2W_BOOT STREQUAL "flash")
  set(PICO2W_LINKER_SCRIPT ${TSUKUMO_BOARD_DIR}/linker_flash.ld)
  set(PICO2W_STARTUP_SOURCE flash_start.S)
  set(PICO2W_UF2_BASE_ARG --base 0x10000000)
else()
  message(FATAL_ERROR "PICO2W_BOOT must be sram or flash, got '${PICO2W_BOOT}'")
endif()

add_executable(pico2w-tasks.elf image_def.S ${PICO2W_STARTUP_SOURCE} main.c
                                board.c)
target_link_libraries(pico2w-tasks.elf PRIVATE tsukumo-core::kernel)
# panic.h, for the reports of fatal errors that main.c replaces.
target_include_directories(pico2w-tasks.elf
                           PRIVATE ${TSUKUMO_CORE_SOURCE_DIR}/kernel)
target_compile_options(pico2w-tasks.elf PRIVATE -ffreestanding -nostdinc)
target_compile_features(pico2w-tasks.elf PRIVATE c_std_11)
if(PICO2W_BOOT STREQUAL "flash")
  target_compile_definitions(pico2w-tasks.elf PRIVATE PICO2W_BOOT_FLASH)
endif()
target_link_options(pico2w-tasks.elf PRIVATE LINKER:-T,${PICO2W_LINKER_SCRIPT})
# The link command names the script but does not depend on it.
set_target_properties(pico2w-tasks.elf PROPERTIES LINK_DEPENDS
                                                  ${PICO2W_LINKER_SCRIPT})

# picotool and uf2conv.py are not used: they would have to be fetched.
find_program(LLVM_OBJCOPY llvm-objcopy REQUIRED)
find_program(UV uv REQUIRED)
set(PICO2W_BIN ${CMAKE_CURRENT_BINARY_DIR}/pico2w-tasks.bin)
set(PICO2W_UF2 ${CMAKE_CURRENT_BINARY_DIR}/pico2w-tasks.uf2)
add_custom_command(
  OUTPUT ${PICO2W_BIN}
  COMMAND ${LLVM_OBJCOPY} -O binary $<TARGET_FILE:pico2w-tasks.elf>
          ${PICO2W_BIN}
  DEPENDS pico2w-tasks.elf
  VERBATIM)
add_custom_command(
  OUTPUT ${PICO2W_UF2}
  COMMAND
    ${UV} run --offline --no-project ${CMAKE_CURRENT_SOURCE_DIR}/tools/uf2.py
    ${PICO2W_BIN} ${PICO2W_UF2} ${PICO2W_UF2_BASE_ARG}
  DEPENDS ${PICO2W_BIN} ${CMAKE_CURRENT_SOURCE_DIR}/tools/uf2.py
  VERBATIM)
add_custom_target(pico2w-tasks-uf2 ALL DEPENDS ${PICO2W_UF2})
