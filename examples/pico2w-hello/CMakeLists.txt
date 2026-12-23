# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# PICO2W-HELLO: the first program on the Raspberry Pi Pico 2 W, without the
# kernel. It runs on hart 0 of the RP2350 from SRAM and prints to UART0. The
# build makes pico2w-hello.elf and the UF2 file to copy to the board in BOOTSEL
# mode. Configure with a toolchain file (cmake/toolchain.cmake). The tests of
# this repository build it (pico2w-hello-* in test/CMakeLists.txt).
cmake_minimum_required(VERSION 3.22)
project(tsukumo-pico2w-hello LANGUAGES C ASM)

set(PICO2W_BOARD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../boards/pico2w)
# The IMAGE_DEF block and the UF2 tools are those of the program with the
# kernel.
set(PICO2W_TASKS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../pico2w-tasks)

add_executable(pico2w-hello.elf ${PICO2W_TASKS_DIR}/image_def.S start.S main.c)
target_compile_options(pico2w-hello.elf PRIVATE -ffreestanding)
target_compile_features(pico2w-hello.elf PRIVATE c_std_11)
target_link_options(pico2w-hello.elf PRIVATE
                    LINKER:-T,${PICO2W_BOARD_DIR}/linker.ld)
# The link command names the script but does not depend on it.
set_target_properties(pico2w-hello.elf PROPERTIES LINK_DEPENDS
                                                  ${PICO2W_BOARD_DIR}/linker.ld)

# picotool and uf2conv.py are not used: they would have to be fetched.
find_program(LLVM_OBJCOPY llvm-objcopy REQUIRED)
find_program(UV uv REQUIRED)
set(PICO2W_BIN ${CMAKE_CURRENT_BINARY_DIR}/pico2w-hello.bin)
set(PICO2W_UF2 ${CMAKE_CURRENT_BINARY_DIR}/pico2w-hello.uf2)
add_custom_command(
  OUTPUT ${PICO2W_BIN}
  COMMAND ${LLVM_OBJCOPY} -O binary $<TARGET_FILE:pico2w-hello.elf>
          ${PICO2W_BIN}
  DEPENDS pico2w-hello.elf
  VERBATIM)
add_custom_command(
  OUTPUT ${PICO2W_UF2}
  COMMAND ${UV} run --offline --no-project ${PICO2W_TASKS_DIR}/tools/uf2.py
          ${PICO2W_BIN} ${PICO2W_UF2}
  DEPENDS ${PICO2W_BIN} ${PICO2W_TASKS_DIR}/tools/uf2.py
  VERBATIM)
add_custom_target(pico2w-hello-uf2 ALL DEPENDS ${PICO2W_UF2})
