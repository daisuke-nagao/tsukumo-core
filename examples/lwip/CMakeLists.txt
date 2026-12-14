# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# lwIP on tsukumo-core, for QEMU's virt machine. An application that takes the
# kernel in as a subdirectory, the way another project does; the lwIP sources
# are not part of this repository, LWIP_DIR names a clone of them. Configure
# with a toolchain file (cmake/toolchain.cmake) and -DLWIP_DIR=<clone>.
cmake_minimum_required(VERSION 3.22)
project(tsukumo-lwip LANGUAGES C)

set(LWIP_DIR
    ""
    CACHE PATH "A clone of lwIP (https://github.com/lwip-tcpip/lwip), 2.2.1")
if(NOT EXISTS ${LWIP_DIR}/src/Filelists.cmake)
  message(FATAL_ERROR "LWIP_DIR (${LWIP_DIR}) is not a clone of lwIP")
endif()

# The kernel with the limits that lwIP needs (more semaphores than the default).
set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(TSUKUMO_CONFIG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/config)
add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

# lwIP as a library: the core, the IPv4 part, the sequential and socket APIs and
# Ethernet. The file lists come from lwIP itself; lwipopts.h and arch/ of this
# directory are its port. TCP, DHCP and DNS are off (lwipopts.h), so their
# sources compile to nothing. Filelists.cmake also generates two files in the
# lwIP clone (src/include/lwip/init.h and doc/doxygen/lwip.Doxyfile) at
# configure time. Unlike the kernel, lwIP and this directory are built without
# -nostdinc: they include the compiler's <stddef.h>, <stdint.h> and <limits.h>.
include(${LWIP_DIR}/src/Filelists.cmake)
add_library(lwip STATIC ${lwipcore_SRCS} ${lwipcore4_SRCS} ${lwipapi_SRCS}
                        ${LWIP_DIR}/src/netif/ethernet.c)
target_include_directories(
  lwip PUBLIC ${LWIP_DIR}/src/include ${CMAKE_CURRENT_SOURCE_DIR}
              ${CMAKE_CURRENT_SOURCE_DIR}/libc)
target_compile_options(lwip PRIVATE -ffreestanding)
target_compile_features(lwip PRIVATE c_std_11)

add_executable(lwip.elf main.c sys_arch.c virtio_net.c libc_min.c)
target_link_libraries(lwip.elf PRIVATE lwip tsukumo-core::kernel)
target_compile_options(lwip.elf PRIVATE -ffreestanding -Wall -Wextra)
target_compile_features(lwip.elf PRIVATE c_std_11)
# The functions of libc_min.c must stay plain loops: the compiler would turn
# them into calls to themselves.
set_source_files_properties(libc_min.c PROPERTIES COMPILE_OPTIONS -fno-builtin)
# The kernel library does not choose a linker script; the application does.
target_link_options(lwip.elf PRIVATE LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld)
