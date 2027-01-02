# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# TASKBALLS, a graphics demo for QEMU's virt machine: each ball on the ramfb
# display is a task of its own. An application that takes the kernel in as a
# subdirectory, the way another project does, with the default board (QEMU virt)
# and the default kernel limits. Configure with a toolchain file
# (cmake/toolchain.cmake). The tests of this repository build and run it
# (taskballs-* in test/CMakeLists.txt); the PC unit tests of its kernel-free
# modules are in test/.
cmake_minimum_required(VERSION 3.22)
project(tsukumo-taskballs LANGUAGES C)

set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

add_executable(taskballs.elf main.c ball.c draw.c ramfb.c ../serial/ser.c
                             ../serial/ns16550.c)
target_include_directories(taskballs.elf PRIVATE ../serial)
target_link_libraries(taskballs.elf PRIVATE tsukumo-core::kernel)
target_compile_options(taskballs.elf PRIVATE -ffreestanding -nostdinc)
target_compile_features(taskballs.elf PRIVATE c_std_11)
# The kernel library does not choose a linker script; the application does: the
# board's, and framebuffer.ld, which adds the memory of the framebuffer to it.
target_link_options(
  taskballs.elf PRIVATE LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld
  LINKER:-T,${CMAKE_CURRENT_SOURCE_DIR}/framebuffer.ld)
