# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Applications for a board without a PLIC, which take tsukumo-core in as a
# subdirectory. By default the board is the Raspberry Pi Pico 2 W. No QEMU runs
# that machine, so the tests only build for it (pico2w-kernel-* in
# test/CMakeLists.txt). With NO_PLIC_ON_QEMU the board is QEMU virt with its
# PLIC left out of tsukumo_board.h, so it has no interrupt controller that the
# kernel supports, and the tests run app.elf there (no-plic-*). With
# XH3IRQ_ON_QEMU the board is QEMU virt with a model of the Pico's Xh3irq, and
# the project builds the suites xh3irq and xh3irq-depth only (qemu-xh3irq and
# qemu-xh3irq-depth).
cmake_minimum_required(VERSION 3.22)
project(tsukumo-pico2w-kernel LANGUAGES C ASM)

option(NO_PLIC_ON_QEMU "Build for QEMU virt without its PLIC" OFF)
option(XH3IRQ_ON_QEMU "Build for QEMU virt with a model of Xh3irq" OFF)

set(TSUKUMO_CORE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
if(NO_PLIC_ON_QEMU)
  set(TSUKUMO_BOARD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/qemu-no-plic)
  set(linker_script ${TSUKUMO_CORE_SOURCE_DIR}/boards/qemu-virt/linker.ld)
elseif(XH3IRQ_ON_QEMU)
  set(TSUKUMO_BOARD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/qemu-xh3irq)
  set(linker_script ${TSUKUMO_BOARD_DIR}/linker.ld)
else()
  set(TSUKUMO_BOARD_DIR ${TSUKUMO_CORE_SOURCE_DIR}/boards/pico2w)
  set(linker_script ${TSUKUMO_BOARD_DIR}/linker.ld)
endif()
add_subdirectory(${TSUKUMO_CORE_SOURCE_DIR} tsukumo-core)

# Gives a target that holds a suite what the sources of a suite need.
function(set_suite_options target)
  target_link_libraries(${target} PRIVATE tsukumo-core::kernel unity::framework)
  target_include_directories(
    ${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..
                      ${TSUKUMO_CORE_SOURCE_DIR}/kernel)
  target_compile_options(
    ${target} PRIVATE $<$<COMPILE_LANGUAGE:C>:-ffreestanding -nostdinc>)
  target_compile_features(${target} PRIVATE c_std_11)
endfunction()

# add_suite(<name> <files>...) makes <name>.elf, a suite on the test runner of
# the QEMU suites, with the sources of the machine that it runs on.
function(add_suite name)
  include(${CMAKE_CURRENT_SOURCE_DIR}/../unity.cmake)
  add_executable(${name}.elf ../runner.c ../panic_fail.c startup_fail.c ${ARGN})
  set_suite_options(${name}.elf)
endfunction()

# add_regression_suite(<file>) adds a suite to regression.elf, with its
# usermain() renamed. The suite has a library of its own, because the new name
# must reach no other program that has the same source file.
function(add_regression_suite source)
  get_filename_component(suite ${source} NAME_WE)
  add_library(regression-${suite} OBJECT ${source})
  set_suite_options(regression-${suite})
  target_compile_definitions(regression-${suite}
                             PRIVATE TEST_BOARD_HOOKS usermain=suite_${suite})
  target_link_libraries(regression.elf PRIVATE regression-${suite})
endfunction()

# add_regression(<files>...) makes regression.elf, which runs the suites below
# one after another (regression.c), with the sources of the machine that it runs
# on. They are the suites that a difference in the CPU or in the clock can
# break. The functions that system_time and timer_switch wrap are wrapped for
# all the suites, and pass the call on for the others.
function(add_regression)
  set(suites
      system_time
      task_timer
      timer_switch
      idle_halt
      semaphore
      semaphore_wait_release
      task_priority
      task_event
      task_suspend
      task_exception
      cyclic
      alarm
      usec
      micro_wait
      fastlock
      mutex
      event_flag
      regops
      interrupt_state
      memcpy
      cache wait_context)
  list(TRANSFORM suites PREPEND ../suites/)
  list(TRANSFORM suites APPEND .c)
  add_suite(regression regression.c ../spin_with_registers.S ${ARGN})
  target_compile_definitions(regression.elf PRIVATE TEST_BOARD_HOOKS)
  target_link_options(
    regression.elf
    PRIVATE
    LINKER:--wrap=schedule
    LINKER:--wrap=tkmc_timer_handler
    LINKER:--build-id=sha1
    LINKER:-T,${CMAKE_CURRENT_SOURCE_DIR}/build_id.ld
    LINKER:-Map=${CMAKE_CURRENT_BINARY_DIR}/regression.map)
  foreach(suite IN LISTS suites)
    add_regression_suite(${suite})
  endforeach()
endfunction()

if(XH3IRQ_ON_QEMU)
  add_suite(xh3irq xh3irq.c ../spin_with_registers.S)
  add_suite(xh3irq-depth xh3irq_depth.c)
  # Every CSR instruction of the kernel runs the model. Without optimization an
  # interrupt then takes longer than the limit of 1 ms of the suite.
  set_source_files_properties(xh3irq_qemu.c ../xh3irq_model.c
                              PROPERTIES COMPILE_OPTIONS -O2)
  foreach(suite xh3irq xh3irq-depth)
    target_sources(${suite}.elf PRIVATE xh3irq_entries.S xh3irq_qemu.c
                                        xh3irq_trap.S ../xh3irq_model.c)
    target_compile_definitions(${suite}.elf PRIVATE XH3IRQ_ON_QEMU)
    target_link_options(${suite}.elf PRIVATE LINKER:-T,${linker_script}
                        LINKER:--wrap=tkmc_init_tcb)
    set_target_properties(${suite}.elf PROPERTIES LINK_DEPENDS ${linker_script})
  endforeach()
  return()
endif()

# app.elf uses what the board supports and has to link, and so has
# available.elf, which refers to every API of the interrupt management. Without
# an interrupt controller the same source must fail to link as unavailable.elf,
# so only check_undefined_symbols.cmake builds it.
add_executable(app.elf app.c)
if(NO_PLIC_ON_QEMU)
  set(every_api unavailable.elf)
  add_executable(${every_api} EXCLUDE_FROM_ALL unavailable.c)
else()
  set(every_api available.elf)
  add_executable(${every_api} unavailable.c)
endif()
foreach(target app.elf ${every_api})
  target_link_libraries(${target} PRIVATE tsukumo-core::kernel)
  # The shared headers of the QEMU tests (putstring.h, finish.h), which include
  # a header of the kernel's own directory.
  target_include_directories(
    ${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..
                      ${TSUKUMO_CORE_SOURCE_DIR}/kernel)
  target_compile_options(${target} PRIVATE -ffreestanding -nostdinc)
  target_compile_features(${target} PRIVATE c_std_11)
  target_link_options(${target} PRIVATE LINKER:-T,${linker_script})
endforeach()

# The two translation units of test/public_declarations, in its three include
# forms, against this board's headers. They take only the include directories of
# the kernel library, because its TKERNEL_CHECK_CONST follows the preset. They
# do not run: a wrong declaration or profile stops the build.
set(public_declarations_dir ${CMAKE_CURRENT_SOURCE_DIR}/../public_declarations)
foreach(form direct umbrella-off umbrella-on)
  set(target public-declarations-${form})
  add_executable(${target} ${public_declarations_dir}/definitions.c
                           ${public_declarations_dir}/consumer.c)
  target_include_directories(
    ${target}
    PRIVATE
      $<TARGET_PROPERTY:tsukumo-core::kernel,INTERFACE_INCLUDE_DIRECTORIES>)
  target_compile_features(${target} PRIVATE c_std_11)
  target_compile_options(${target} PRIVATE -fno-common -Wno-macro-redefined)
  target_link_options(${target} PRIVATE LINKER:-T,${linker_script})
endforeach()
target_compile_definitions(public-declarations-umbrella-off
                           PRIVATE PUBLIC_DECLARATIONS_UMBRELLA)
target_compile_definitions(
  public-declarations-umbrella-on PRIVATE PUBLIC_DECLARATIONS_UMBRELLA
                                          TKERNEL_CHECK_CONST)

# The tasks and the log of examples/pico2w-tasks, which do not touch the RP2350,
# with board functions for QEMU virt (tasks_board.c). tasks-disturbed.elf is the
# same program on a board that makes its checks fail. On the boards of the last
# two the serial port cannot be registered or opened.
if(NO_PLIC_ON_QEMU)
  set(tasks_example_dir ${TSUKUMO_CORE_SOURCE_DIR}/examples/pico2w-tasks)
  foreach(target tasks.elf tasks-disturbed.elf tasks-register-error.elf
                 tasks-open-error.elf)
    add_executable(${target} ${tasks_example_dir}/main.c tasks_board.c)
    target_link_libraries(${target} PRIVATE tsukumo-core::kernel)
    target_include_directories(
      ${target}
      PRIVATE ${tasks_example_dir} ${tasks_example_dir}/../serial
              ${CMAKE_CURRENT_SOURCE_DIR}/.. ${TSUKUMO_CORE_SOURCE_DIR}/kernel)
    target_compile_options(${target} PRIVATE -ffreestanding -nostdinc)
    target_compile_features(${target} PRIVATE c_std_11)
    target_link_options(${target} PRIVATE LINKER:-T,${linker_script})
  endforeach()
  target_compile_definitions(tasks-disturbed.elf PRIVATE TASKS_BOARD_DISTURBS)
  target_compile_definitions(tasks-register-error.elf
                             PRIVATE TASKS_BOARD_REGISTER_ERROR)
  target_compile_definitions(tasks-open-error.elf
                             PRIVATE TASKS_BOARD_OPEN_ERROR)

  add_regression(suite_board_qemu.c)
  target_link_options(regression.elf PRIVATE LINKER:-T,${linker_script})
  set_property(
    TARGET regression.elf
    APPEND
    PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/build_id.ld)
  return()
endif()

# regression.uf2 is the file to copy to the board. It holds the suites xh3irq
# and ptimer too, which also have a file each, to look into one of them.
# xh3irq-depth has a file of its own only, because run_regression.py takes no
# line of a kind that it does not know. The Flash image is for an emulator that
# loads no SRAM image and whose Xh3irq is not that of the RP2350
# (docs/developer/notes/pico2w-bringup.md), so regression.elf leaves the two out
# there.
include(
  ${TSUKUMO_CORE_SOURCE_DIR}/examples/pico2w-tasks/tools/pico2w_image.cmake)
add_suite(xh3irq xh3irq.c xh3irq_entries.S xh3irq_rp2350.c
          ../spin_with_registers.S)
add_suite(xh3irq-depth xh3irq_depth.c xh3irq_entries.S xh3irq_rp2350.c)
add_suite(ptimer ../suites/ptimer.c ptimer_rp2350.c)
if(PICO2W_BOOT STREQUAL "flash")
  add_regression()
else()
  add_regression(xh3irq_entries.S xh3irq_rp2350.c ptimer_rp2350.c)
  add_regression_suite(xh3irq.c)
  add_regression_suite(../suites/ptimer.c)
  target_compile_definitions(regression.elf
                             PRIVATE REGRESSION_WITH_RP2350_SUITES)
endif()
foreach(suite xh3irq xh3irq-depth ptimer regression)
  target_sources(
    ${suite}.elf
    PRIVATE suite_board.c
            ${TSUKUMO_CORE_SOURCE_DIR}/examples/pico2w-tasks/board.c)
  target_include_directories(
    ${suite}.elf PRIVATE ${TSUKUMO_CORE_SOURCE_DIR}/examples/pico2w-tasks)
  target_compile_definitions(${suite}.elf PRIVATE TEST_BOARD_HOOKS)
  add_pico2w_image(${suite})
endforeach()
set_property(
  TARGET regression.elf
  APPEND
  PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/build_id.ld)
