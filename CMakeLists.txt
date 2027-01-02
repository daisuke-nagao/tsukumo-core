# SPDX-FileCopyrightText: 2024 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# CMakeLists.txt of the tsukumo-core kernel library. Another project takes the
# library in with add_subdirectory() (or FetchContent) and links
# tsukumo-core::kernel. The tests are in test/ and are built only when this is
# the top-level project (TSUKUMO_CORE_BUILD_TESTS).
cmake_minimum_required(VERSION 3.22)

# ASM is enabled below, for the RISC-V build only.
project(tsukumo-core LANGUAGES C)

option(TSUKUMO_CORE_BUILD_TESTS "Build the tests in test/"
       ${PROJECT_IS_TOP_LEVEL})
if(TSUKUMO_CORE_BUILD_TESTS)
  enable_testing()
endif()

# The board: a directory with tsukumo_board.h, which the kernel includes as
# <tsukumo_board.h> (the addresses of the timer, the software interrupt and the
# PLIC, the frequency of mtime), and linker.ld, the linker script that the
# application links with (-T). An application sets this before
# add_subdirectory(), or with -D, to use a board of its own; the default is the
# QEMU virt machine with a hart of the width that the toolchain compiles for. An
# RV64 kernel needs the larger stacks of its board. The library does not link
# with linker.ld itself: the linker script is a property of the executable.
if(NOT DEFINED TSUKUMO_BOARD_DIR)
  if(CMAKE_SYSTEM_PROCESSOR STREQUAL "riscv64")
    set(default_board qemu-virt-rv64)
  else()
    set(default_board qemu-virt)
  endif()
  set(TSUKUMO_BOARD_DIR
      ${CMAKE_CURRENT_SOURCE_DIR}/boards/${default_board}
      CACHE PATH "Directory of the board: tsukumo_board.h and linker.ld")
endif()
# The path must be absolute: the include path and the application's -T would
# read a relative one from different directories, and a variable made absolute
# in this directory scope would not reach the application's scope.
if(NOT IS_ABSOLUTE "${TSUKUMO_BOARD_DIR}")
  message(
    FATAL_ERROR
      "TSUKUMO_BOARD_DIR (${TSUKUMO_BOARD_DIR}) must be an absolute path")
endif()
if(NOT EXISTS ${TSUKUMO_BOARD_DIR}/tsukumo_board.h)
  message(
    FATAL_ERROR
      "TSUKUMO_BOARD_DIR (${TSUKUMO_BOARD_DIR}) has no tsukumo_board.h")
endif()

# The configuration: a directory with the tsukumo_config.h of the application,
# which sets the CFN_* values that differ from the defaults in include/sys/
# config.h. Optional. The kernel library puts it on the include path and defines
# TKM_HAS_CONFIG for everyone who links it, so that the kernel and the
# application read the same values. config.h includes the file on that
# definition and not on __has_include, which would read a tsukumo_config.h that
# happens to lie on an include path when no directory is given.
if(NOT DEFINED TSUKUMO_CONFIG_DIR)
  set(TSUKUMO_CONFIG_DIR
      ""
      CACHE PATH "Directory of tsukumo_config.h, the configuration (optional)")
endif()
if(TSUKUMO_CONFIG_DIR)
  if(NOT IS_ABSOLUTE "${TSUKUMO_CONFIG_DIR}")
    message(
      FATAL_ERROR
        "TSUKUMO_CONFIG_DIR (${TSUKUMO_CONFIG_DIR}) must be an absolute path")
  endif()
  if(NOT EXISTS ${TSUKUMO_CONFIG_DIR}/tsukumo_config.h)
    message(
      FATAL_ERROR
        "TSUKUMO_CONFIG_DIR (${TSUKUMO_CONFIG_DIR}) has no tsukumo_config.h")
  endif()
endif()

# Only a toolchain file makes this the RISC-V build (it sets
# CMAKE_CROSSCOMPILING). Without one this is the PC build, which holds only unit
# tests (see the host preset), so the kernel library is not defined.
if(CMAKE_CROSSCOMPILING)
  enable_language(ASM)

  # Set common flags for bare-metal
  set(COMMON_FLAGS -ffreestanding -nostdlib -nostdinc)

  # Create static library for kernel components
  add_library(
    tsukumo-core-kernel STATIC
    kernel/asm/rv32/start.S
    kernel/asm/rv32/idl_tsk.S
    kernel/asm/rv32/ret_int.S
    kernel/start.c
    kernel/context.c
    kernel/task.c
    kernel/task_event.c
    kernel/task_exception.c
    kernel/system.c
    kernel/dsname.c
    kernel/svc_hook_api.c
    kernel/svc_trace.c
    kernel/ini_tsk.c
    kernel/memcpy.c
    kernel/memset.c
    kernel/timer.c
    kernel/event_flag.c
    kernel/semaphore.c
    kernel/mailbox.c
    kernel/message_buffer.c
    kernel/mutex.c
    kernel/fixed_memory_pool.c
    kernel/variable_memory_pool.c
    kernel/mpl_best_fit.c
    kernel/mpl_class_fit.c
    kernel/cyclic.c
    kernel/alarm.c
    kernel/ptimer.c
    kernel/subsystem.c
    kernel/micro_wait.c
    kernel/cache.c
    kernel/power.c
    kernel/low_pow.c
    kernel/sysconf.c
    kernel/fastlock.c
    kernel/fastmlock.c
    kernel/kmalloc.c
    kernel/device.c
    kernel/deviceio.c
    kernel/regops.c
    kernel/intctl.c
    kernel/panic.c)

  # Set include paths for the kernel library
  target_include_directories(
    tsukumo-core-kernel PUBLIC include ${TSUKUMO_BOARD_DIR}
                               ${CMAKE_CURRENT_BINARY_DIR}/include/)

  if(TSUKUMO_CONFIG_DIR)
    target_include_directories(tsukumo-core-kernel PUBLIC ${TSUKUMO_CONFIG_DIR})
    target_compile_definitions(tsukumo-core-kernel PUBLIC TKM_HAS_CONFIG)
  endif()

  # Set compile options for the kernel library
  target_compile_options(
    tsukumo-core-kernel
    PRIVATE
      $<$<COMPILE_LANGUAGE:C>:${COMMON_FLAGS}
      -fstack-usage>
      $<$<COMPILE_LANGUAGE:C>:-include>
      $<$<COMPILE_LANGUAGE:C>:${CMAKE_CURRENT_SOURCE_DIR}/kernel/svc_trace_rename.h>
      $<$<COMPILE_LANGUAGE:ASM>:-x
      assembler-with-cpp>)

  # With an FPU toolchain file the kernel is compiled for its own instruction
  # set, without the F extension. Of two -march options clang takes the last
  # one, so this one goes after the one in CMAKE_C_FLAGS.
  if(DEFINED RISCV_KERNEL_MARCH)
    target_compile_options(tsukumo-core-kernel
                           PRIVATE -march=${RISCV_KERNEL_MARCH})
  endif()

  # Set required language standard for the kernel library
  target_compile_features(tsukumo-core-kernel PRIVATE c_std_11)

  # CONST in the system call prototypes is const when TKERNEL_CHECK_CONST is
  # defined (include/tk/tkernel.h). PUBLIC on the kernel library, so that the
  # kernel and everything that links it read the same prototypes. Not defined
  # per executable: the kernel was then compiled without it and the option did
  # nothing. Both values are supported: the debug-const-off preset builds with
  # it off and treats warnings as errors, so a test that passes a const packet
  # to a CONST parameter fails there.
  option(TKERNEL_CHECK_CONST
         "Define CONST as const in the system call prototypes" ON)
  if(TKERNEL_CHECK_CONST)
    target_compile_definitions(tsukumo-core-kernel PUBLIC TKERNEL_CHECK_CONST)
  endif()

  set_source_files_properties(kernel/start.c PROPERTIES COMPILE_DEFINITIONS
                                                        TKMC_SVC_NO_RENAME)

  # With TKERNEL_CHECK_ISR_STACK the start code fills the guard below the
  # interrupt stack, and every trap exit that goes back to a task checks it and
  # stops the system if an overflow wrote over it. Propagate the option to
  # assembly handlers that expand the public direct-return macro.
  option(TKERNEL_CHECK_ISR_STACK
         "Check the guard below the interrupt stack on each trap exit" ON)
  if(TKERNEL_CHECK_ISR_STACK)
    target_compile_definitions(tsukumo-core-kernel
                               PUBLIC TKERNEL_CHECK_ISR_STACK)
  endif()

  # The applications need the F extension for it, so a toolchain file without F
  # is refused here and not by an assembler message in the middle of the build.
  # TKERNEL_FPU_FLEN is the width of an f register, which the kernel saves: 64
  # bits with the D extension, which "g" stands for too, and 32 without it. The
  # kernel cannot ask the compiler, as it is compiled without both. An
  # application can: include/sys/profile.h compares the two, for the extensions
  # that include D under another name. The patterns stop at "s", "x" and "z",
  # which begin the long names: the "f" of rv32imaczifencei is not F.
  option(TKERNEL_SUPPORT_FPU "Let tasks created with TA_FPU use the FPU" OFF)
  if(TKERNEL_SUPPORT_FPU)
    if("${RISCV_MARCH}" MATCHES "^rv(32|64)[a-rt-wy]*[dg]")
      set(fpu_flen 64)
    elseif("${RISCV_MARCH}" MATCHES "^rv(32|64)[a-rt-wy]*f")
      set(fpu_flen 32)
    else()
      message(
        FATAL_ERROR
          "TKERNEL_SUPPORT_FPU needs the F extension in RISCV_MARCH "
          "(${RISCV_MARCH}). Use cmake/toolchain-fpu.cmake or "
          "cmake/toolchain-rv64-fpu.cmake.")
    endif()
    target_compile_definitions(
      tsukumo-core-kernel PUBLIC TKERNEL_SUPPORT_FPU
                                 TKERNEL_FPU_FLEN=${fpu_flen})
    target_sources(tsukumo-core-kernel PRIVATE kernel/asm/rv32/fpu.S
                                               kernel/fpu.c kernel/fpu_regops.c)
  endif()

  add_library(tsukumo-core::kernel ALIAS tsukumo-core-kernel)

  # Include external script for type determination
  include(DetermineTypes.cmake)

  # Generate typedef.h from template
  configure_file(typedef.h.in ${CMAKE_CURRENT_BINARY_DIR}/include/tk/typedef.h
                 @ONLY)
endif()

if(TSUKUMO_CORE_BUILD_TESTS)
  add_subdirectory(test)
endif()
