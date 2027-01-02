# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# HOSHIFURI, a terminal game for QEMU's virt machine. An application that takes
# the kernel in as a subdirectory, the way another project does, with the
# default board (QEMU virt) and the default kernel limits. Configure with a
# toolchain file (cmake/toolchain.cmake). The tests of this repository build and
# run it (hoshifuri-* in test/CMakeLists.txt); the PC unit tests of its
# kernel-free modules are in test/.
cmake_minimum_required(VERSION 3.22)
project(tsukumo-hoshifuri LANGUAGES C)

set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

add_executable(
  hoshifuri.elf
  main.c
  game.c
  keys.c
  render.c
  timefmt.c
  ../serial/ser.c
  ../serial/ns16550.c)
target_include_directories(hoshifuri.elf PRIVATE ../serial)
target_link_libraries(hoshifuri.elf PRIVATE tsukumo-core::kernel)
target_compile_options(hoshifuri.elf PRIVATE -ffreestanding -nostdinc)
target_compile_features(hoshifuri.elf PRIVATE c_std_11)
# The kernel library does not choose a linker script; the application does.
target_link_options(hoshifuri.elf PRIVATE
                    LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld)
