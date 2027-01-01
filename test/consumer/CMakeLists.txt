# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# An application that takes tsukumo-core in as a subdirectory, the way another
# project does, and gives it a board of its own. The tests build and run it (see
# consumer-* in test/CMakeLists.txt), which checks that the kernel can be taken
# in from outside the repository's own build. It is a project of its own and
# shares nothing with the tests of the kernel except the headers of the QEMU
# virt machine in test/.
cmake_minimum_required(VERSION 3.22)
project(tsukumo-consumer LANGUAGES C)

# The board of this application: the tsukumo_board.h and linker.ld of QEMU virt,
# for the RV32 or the RV64 machine, with a marker added to each. The files are
# made from the templates in board/ in the build directory, as a board kept in
# another repository would be.
set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "riscv64")
  set(CONSUMER_BASE_BOARD qemu-virt-rv64)
else()
  set(CONSUMER_BASE_BOARD qemu-virt)
endif()
configure_file(board/tsukumo_board.h.in
               ${CMAKE_CURRENT_BINARY_DIR}/board/tsukumo_board.h @ONLY)
configure_file(board/linker.ld.in ${CMAKE_CURRENT_BINARY_DIR}/board/linker.ld
               @ONLY)
set(TSUKUMO_BOARD_DIR ${CMAKE_CURRENT_BINARY_DIR}/board)

# The configuration of the kernel: a tsukumo_config.h that sets the CFN_* values
# that differ from the defaults.
set(TSUKUMO_CONFIG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/config)

add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

add_executable(consumer.elf main.c)
target_link_libraries(consumer.elf PRIVATE tsukumo-core::kernel)
# The shared headers of the QEMU tests (putstring.h, finish.h), which include a
# header of the kernel's own directory.
target_include_directories(
  consumer.elf PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..
                       ${TSUKUMO_CORE_SOURCE_DIR}/kernel)
target_compile_options(consumer.elf PRIVATE -ffreestanding -nostdinc)
target_compile_features(consumer.elf PRIVATE c_std_11)
# The kernel library does not choose a linker script; the application does.
target_link_options(consumer.elf PRIVATE
                    LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld)
