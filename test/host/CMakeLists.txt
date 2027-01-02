# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Unit tests of the kernel logic that run on the PC, with no QEMU. The kernel
# sources are compiled unchanged. Everything that touches the machine goes
# through include/sys/interrupt.h and include/sys/ioport.h, and shadow/ holds
# stand-ins for both; it comes first on the include path. The one assembly
# routine task.c calls, __launch_task(), has a stand-in in fakes.c that fails
# the test. See fakes.h for what the fake machine can and cannot do.

FetchContent_MakeAvailable(Unity)

# The same generated types as the RISC-V build, in this build directory (the
# size checks are cached per build directory).
include(${PROJECT_SOURCE_DIR}/DetermineTypes.cmake)
configure_file(${PROJECT_SOURCE_DIR}/typedef.h.in
               ${CMAKE_BINARY_DIR}/include/tk/typedef.h @ONLY)

# Sanitizers. No recovery, so a finding stops the test and the exit status shows
# it.
set(HOST_SANITIZE -fsanitize=address,undefined -fno-sanitize-recover=all)

# The kernel sources the tests use. memcpy.c and memset.c are left out: their
# weak memcpy/memset aliases would fight with the C library's. memset.c is
# tested on its own through memset_under_test.c (see there), which also gives
# task.c the tkmc_memset() it calls, so host-tests must keep that file.
set(kernel_host_sources
    ${PROJECT_SOURCE_DIR}/kernel/context.c
    ${PROJECT_SOURCE_DIR}/kernel/task.c
    ${PROJECT_SOURCE_DIR}/kernel/task_event.c
    ${PROJECT_SOURCE_DIR}/kernel/task_exception.c
    ${PROJECT_SOURCE_DIR}/kernel/system.c
    ${PROJECT_SOURCE_DIR}/kernel/dsname.c
    ${PROJECT_SOURCE_DIR}/kernel/svc_hook_api.c
    ${PROJECT_SOURCE_DIR}/kernel/svc_trace.c
    ${PROJECT_SOURCE_DIR}/kernel/timer.c
    ${PROJECT_SOURCE_DIR}/kernel/semaphore.c
    ${PROJECT_SOURCE_DIR}/kernel/event_flag.c
    ${PROJECT_SOURCE_DIR}/kernel/mailbox.c
    ${PROJECT_SOURCE_DIR}/kernel/message_buffer.c
    ${PROJECT_SOURCE_DIR}/kernel/mutex.c
    ${PROJECT_SOURCE_DIR}/kernel/fixed_memory_pool.c
    ${PROJECT_SOURCE_DIR}/kernel/variable_memory_pool.c
    ${PROJECT_SOURCE_DIR}/kernel/mpl_best_fit.c
    ${PROJECT_SOURCE_DIR}/kernel/mpl_class_fit.c
    ${PROJECT_SOURCE_DIR}/kernel/cyclic.c
    ${PROJECT_SOURCE_DIR}/kernel/alarm.c
    ${PROJECT_SOURCE_DIR}/kernel/ptimer.c
    ${PROJECT_SOURCE_DIR}/kernel/subsystem.c
    ${PROJECT_SOURCE_DIR}/kernel/micro_wait.c
    ${PROJECT_SOURCE_DIR}/kernel/cache.c
    ${PROJECT_SOURCE_DIR}/kernel/power.c
    ${PROJECT_SOURCE_DIR}/kernel/sysconf.c
    ${PROJECT_SOURCE_DIR}/kernel/fastlock.c
    ${PROJECT_SOURCE_DIR}/kernel/fastmlock.c
    ${PROJECT_SOURCE_DIR}/kernel/kmalloc.c
    ${PROJECT_SOURCE_DIR}/kernel/device.c
    ${PROJECT_SOURCE_DIR}/kernel/deviceio.c
    ${PROJECT_SOURCE_DIR}/kernel/regops.c
    ${PROJECT_SOURCE_DIR}/kernel/intctl.c)

# The kernel for the board whose tsukumo_board.h is in board_dir.
function(add_host_kernel name board_dir)
  add_library(${name} STATIC ${kernel_host_sources})
  target_include_directories(
    ${name}
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/shadow ${PROJECT_SOURCE_DIR}/include
           ${board_dir} ${CMAKE_BINARY_DIR}/include
           ${PROJECT_SOURCE_DIR}/kernel)
  # A maker code and a product ID that differ from the defaults (0), so that
  # test_system_state.c sees whether tk_ref_ver() reports the configured values.
  target_compile_definitions(
    ${name} PUBLIC TKERNEL_CHECK_CONST TKM_VER_MAKER=0x1234 TKM_VER_PRID=0x5678)
  target_compile_features(${name} PUBLIC c_std_11)
  target_compile_options(
    ${name}
    PUBLIC ${HOST_SANITIZE} -g
    PRIVATE # The kernel keeps 32 bit addresses in plain integers and the PC has
            # wider pointers, and typedef.h defines NULL itself; none of that
            # matters here.
            -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast
            -Wno-macro-redefined -include
            ${PROJECT_SOURCE_DIR}/kernel/svc_trace_rename.h)
  target_link_options(${name} PUBLIC ${HOST_SANITIZE})
endfunction()
add_host_kernel(kernel-host ${TSUKUMO_BOARD_DIR})

add_executable(
  host-tests
  main.c
  fakes.c
  fakes_plic.c
  fakes_goldfish_rtc.c
  test_alarm.c
  test_clock_frequency.c
  test_cyclic.c
  memset_under_test.c
  noreturn_order.c
  test_errno.c
  test_event_flag.c
  test_fixed_memory_pool.c
  test_fixture.c
  test_intctl.c
  test_asm_interrupt.c
  test_pending_int.c
  test_interrupt_state.c
  test_isr_context.c
  test_list.c
  test_mailbox.c
  test_message_buffer.c
  test_micro_wait.c
  test_cache.c
  test_power.c
  test_ptimer.c
  test_ready_queue.c
  test_sysconf.c
  test_fastlock.c
  test_kmalloc.c
  test_objname.c
  test_regops.c
  test_dbgspt_list.c
  test_dbgspt_ref.c
  test_dbgspt_que.c
  test_dbgspt_time.c
  test_dbgspt_name.c
  test_dbgspt_hook.c
  test_device.c
  test_deviceinfo.c
  test_devicelarge.c
  test_deviceio.c
  test_mutex.c
  test_memset.c
  test_object_id.c
  test_semaphore.c
  test_subsystem.c
  test_system_state.c
  test_system_time.c
  test_task.c
  test_task_event.c
  test_task_exception.c
  test_task_priority.c
  test_task_ref.c
  test_task_suspend.c
  test_task_terminate.c
  test_timeout_ticks.c
  test_timer.c
  test_usec_clock.c
  test_usec_timers.c
  test_usec_wait.c
  test_variable_memory_pool.c
  test_wait.c
  test_wait_context.c
  test_wait_disable.c
  ${PROJECT_SOURCE_DIR}/test/memset_matrix.c)
target_link_libraries(host-tests PRIVATE kernel-host unity::framework)
target_compile_options(host-tests PRIVATE -Wno-macro-redefined
                                          -Wno-pointer-to-int-cast)
# -fno-builtin: an optimizing build could turn the byte loops of memset.c into
# calls to the C library's memset, and the test would then check the library.
set_source_files_properties(memset_under_test.c PROPERTIES COMPILE_OPTIONS
                                                           -fno-builtin)
# Warnings would let a dropped noreturn attribute through; see noreturn_order.c.
set_source_files_properties(
  noreturn_order.c PROPERTIES COMPILE_OPTIONS
                              "-Werror=unknown-attributes;-Werror=return-type")

add_test(NAME host-tests COMMAND host-tests)

# The interrupt management on Xh3irq, with the board header of the Raspberry Pi
# Pico 2 W, the clock conversions at its 1 MHz, and the physical timers on its
# TIMER1. The rest of the kernel does not depend on the board, so host-tests
# alone tests it. cfn_max_intno.c, ptimer_count_0.c and ptimer_small_intno.c
# check constants and run nothing.
set(xh3irq_board_dir ${PROJECT_SOURCE_DIR}/boards/pico2w)
add_host_kernel(kernel-host-xh3irq ${xh3irq_board_dir})
add_executable(
  host-xh3irq-tests
  main_xh3irq.c
  fakes.c
  fakes_xh3irq.c
  fakes_rp2350_timer.c
  ../xh3irq_model.c
  test_xh3irq.c
  test_clock_frequency.c
  test_ptimer.c
  cfn_max_intno.c
  ptimer_count_0.c
  ptimer_small_intno.c
  memset_under_test.c)
target_include_directories(host-xh3irq-tests PRIVATE ${PROJECT_SOURCE_DIR}/test)
target_link_libraries(host-xh3irq-tests PRIVATE kernel-host-xh3irq
                                                unity::framework)
target_compile_options(host-xh3irq-tests PRIVATE -Wno-macro-redefined
                                                 -Wno-pointer-to-int-cast)
add_test(NAME host-xh3irq-tests COMMAND host-xh3irq-tests)
set_tests_properties(host-xh3irq-tests PROPERTIES TIMEOUT 60)

# The clock conversions at a frequency that does not divide 10^9, which no board
# of the repository has.
add_host_kernel(kernel-host-clock-general
                ${CMAKE_CURRENT_SOURCE_DIR}/clock-general)
add_executable(
  host-clock-general-tests
  main_clock_general.c fakes.c fakes_plic.c fakes_goldfish_rtc.c
  test_clock_frequency.c memset_under_test.c)
target_link_libraries(host-clock-general-tests PRIVATE kernel-host-clock-general
                                                       unity::framework)
target_compile_options(host-clock-general-tests
                       PRIVATE -Wno-macro-redefined -Wno-pointer-to-int-cast)
add_test(NAME host-clock-general-tests COMMAND host-clock-general-tests)
set_tests_properties(host-clock-general-tests PROPERTIES TIMEOUT 60)

# The physical timers with settings of the application.
add_host_kernel(kernel-host-ptimer-settings ${xh3irq_board_dir})
target_compile_definitions(kernel-host-ptimer-settings
                           PUBLIC TKM_PTIMER_COUNT=2 TKM_PTIMER_LEVEL=15)
add_executable(
  host-ptimer-settings-tests
  test_ptimer_settings.c fakes.c fakes_xh3irq.c fakes_rp2350_timer.c
  ../xh3irq_model.c memset_under_test.c)
target_include_directories(host-ptimer-settings-tests
                           PRIVATE ${PROJECT_SOURCE_DIR}/test)
target_link_libraries(host-ptimer-settings-tests
                      PRIVATE kernel-host-ptimer-settings unity::framework)
target_compile_options(host-ptimer-settings-tests
                       PRIVATE -Wno-macro-redefined -Wno-pointer-to-int-cast)
add_test(NAME host-ptimer-settings-tests COMMAND host-ptimer-settings-tests)
set_tests_properties(host-ptimer-settings-tests PROPERTIES TIMEOUT 60)

# The part of the example serial port driver for the UART of the RP2350.
add_executable(host-pl011-tests test_pl011.c
                                ${PROJECT_SOURCE_DIR}/examples/serial/pl011.c)
target_include_directories(host-pl011-tests
                           PRIVATE ${PROJECT_SOURCE_DIR}/examples/serial)
target_link_libraries(host-pl011-tests PRIVATE kernel-host unity::framework)
target_compile_options(host-pl011-tests PRIVATE -Wno-macro-redefined)
add_test(NAME host-pl011-tests COMMAND host-pl011-tests)
set_tests_properties(host-pl011-tests PROPERTIES TIMEOUT 60)

# The kernel with DS object names, which are off by default.
add_host_kernel(kernel-host-dsname ${TSUKUMO_BOARD_DIR})
target_compile_definitions(kernel-host-dsname PUBLIC TKM_USE_DSNAME=1)
add_executable(host-dsname-tests test_dsname.c fakes.c fakes_plic.c
                                 fakes_goldfish_rtc.c memset_under_test.c)
target_include_directories(host-dsname-tests PRIVATE ${PROJECT_SOURCE_DIR}/test)
target_link_libraries(host-dsname-tests PRIVATE kernel-host-dsname
                                                unity::framework)
target_compile_options(host-dsname-tests PRIVATE -Wno-macro-redefined
                                                 -Wno-pointer-to-int-cast)
add_test(NAME host-dsname-tests COMMAND host-dsname-tests)
set_tests_properties(host-dsname-tests PROPERTIES TIMEOUT 60)

# The variable-size memory pool with each method of TKM_MPL_ALLOCATOR.
function(add_host_mpl_tests name method)
  add_host_kernel(kernel-${name} ${TSUKUMO_BOARD_DIR})
  target_compile_definitions(kernel-${name} PUBLIC TKM_MPL_ALLOCATOR=${method})
  add_executable(${name}-tests test_mpl_methods.c fakes.c fakes_plic.c
                               fakes_goldfish_rtc.c memset_under_test.c)
  target_include_directories(${name}-tests PRIVATE ${PROJECT_SOURCE_DIR}/test)
  target_link_libraries(${name}-tests PRIVATE kernel-${name} unity::framework)
  target_compile_options(${name}-tests PRIVATE -Wno-macro-redefined
                                               -Wno-pointer-to-int-cast)
  add_test(NAME ${name}-tests COMMAND ${name}-tests)
  set_tests_properties(${name}-tests PROPERTIES TIMEOUT 60)
endfunction()
add_host_mpl_tests(host-mpl-best-fit TKM_MPL_BEST_FIT)
add_host_mpl_tests(host-mpl-half-fit TKM_MPL_HALF_FIT)
add_host_mpl_tests(host-mpl-tlsf TKM_MPL_TLSF)
add_host_mpl_tests(host-mpl-o1heap TKM_MPL_O1HEAP)
add_host_mpl_tests(host-mpl-sys-heap TKM_MPL_SYS_HEAP)

# Programs that print how much memory each method needs; see mpl_usage.c. They
# are not tests, and only the target mpl-usage builds them.
add_custom_target(mpl-usage)
foreach(method BEST_FIT HALF_FIT TLSF O1HEAP SYS_HEAP)
  add_executable(
    mpl-usage-${method} EXCLUDE_FROM_ALL
    mpl_usage.c ${PROJECT_SOURCE_DIR}/kernel/mpl_best_fit.c
    ${PROJECT_SOURCE_DIR}/kernel/mpl_class_fit.c)
  target_include_directories(
    mpl-usage-${method}
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/shadow ${PROJECT_SOURCE_DIR}/include
            ${TSUKUMO_BOARD_DIR} ${CMAKE_BINARY_DIR}/include
            ${PROJECT_SOURCE_DIR}/kernel)
  target_compile_definitions(mpl-usage-${method}
                             PRIVATE TKM_MPL_ALLOCATOR=TKM_MPL_${method})
  target_compile_options(mpl-usage-${method} PRIVATE -O2 -Wno-macro-redefined)
  add_custom_command(
    TARGET mpl-usage
    POST_BUILD
    COMMAND mpl-usage-${method})
  add_dependencies(mpl-usage mpl-usage-${method})
endforeach()

# The kernel with tasks that use the FPU, which are off by default: with
# registers of 32 bits (host-fpu-tests) and of 64 (host-fpu64-tests).
function(add_host_fpu_tests name flen)
  add_host_kernel(kernel-${name} ${TSUKUMO_BOARD_DIR})
  target_compile_definitions(kernel-${name} PUBLIC TKERNEL_SUPPORT_FPU
                                                   TKERNEL_FPU_FLEN=${flen})
  target_sources(
    kernel-${name} PRIVATE ${PROJECT_SOURCE_DIR}/kernel/fpu.c
                           ${PROJECT_SOURCE_DIR}/kernel/fpu_regops.c)
  add_executable(${name}-tests test_fpu.c fakes.c fakes_plic.c
                               fakes_goldfish_rtc.c memset_under_test.c)
  target_include_directories(${name}-tests PRIVATE ${PROJECT_SOURCE_DIR}/test)
  target_link_libraries(${name}-tests PRIVATE kernel-${name} unity::framework)
  target_compile_options(${name}-tests PRIVATE -Wno-macro-redefined
                                               -Wno-pointer-to-int-cast)
  add_test(NAME ${name}-tests COMMAND ${name}-tests)
  set_tests_properties(${name}-tests PROPERTIES TIMEOUT 60)
endfunction()
add_host_fpu_tests(host-fpu 32)
add_host_fpu_tests(host-fpu64 64)

# The device I/O with more requests than the default, and more than 32.
add_host_kernel(kernel-host-reqdev-33 ${TSUKUMO_BOARD_DIR})
target_compile_definitions(kernel-host-reqdev-33 PUBLIC CFN_MAX_REQDEV=33)
add_executable(
  host-reqdev-33-tests main_reqdev_33.c test_deviceio.c fakes.c fakes_plic.c
                       fakes_goldfish_rtc.c memset_under_test.c)
target_link_libraries(host-reqdev-33-tests PRIVATE kernel-host-reqdev-33
                                                   unity::framework)
target_compile_options(host-reqdev-33-tests PRIVATE -Wno-macro-redefined
                                                    -Wno-pointer-to-int-cast)
add_test(NAME host-reqdev-33-tests COMMAND host-reqdev-33-tests)
set_tests_properties(host-reqdev-33-tests PROPERTIES TIMEOUT 60)

# The ready queues with more priorities than the default, and more than 32.
add_host_kernel(kernel-host-pri-33 ${TSUKUMO_BOARD_DIR})
target_compile_definitions(kernel-host-pri-33 PUBLIC CFN_MAX_PRI=33)
add_executable(
  host-pri-33-tests
  main_pri_33.c
  test_ready_queue.c
  test_task_priority.c
  fakes.c
  fakes_plic.c
  fakes_goldfish_rtc.c
  memset_under_test.c)
target_link_libraries(host-pri-33-tests PRIVATE kernel-host-pri-33
                                                unity::framework)
target_compile_options(host-pri-33-tests PRIVATE -Wno-macro-redefined
                                                 -Wno-pointer-to-int-cast)
add_test(NAME host-pri-33-tests COMMAND host-pri-33-tests)
set_tests_properties(host-pri-33-tests PROPERTIES TIMEOUT 60)

# Configurations that must not compile. The message is what passes the test,
# because a compiler that fails for another reason fails too.
function(add_compile_error_test name board_dir source message)
  add_test(
    NAME ${name}
    COMMAND
      ${CMAKE_C_COMPILER} -std=c11 -fsyntax-only -w
      -I${CMAKE_CURRENT_SOURCE_DIR}/shadow -I${PROJECT_SOURCE_DIR}/include
      -I${board_dir} -I${CMAKE_BINARY_DIR}/include
      -I${PROJECT_SOURCE_DIR}/kernel ${ARGN} ${source})
  set_tests_properties(${name} PROPERTIES PASS_REGULAR_EXPRESSION
                                          "error: .*${message}")
endfunction()
add_compile_error_test(
  xh3irq-and-plic-compile-error
  ${xh3irq_board_dir}
  ${CMAKE_CURRENT_SOURCE_DIR}/cfn_max_intno.c
  "a board has a PLIC or Xh3irq, not both"
  -DTKM_BOARD_PLIC_BASE_ADDRESS=0xC000000)
add_compile_error_test(
  xh3irq-max-intno-compile-error ${xh3irq_board_dir}
  ${PROJECT_SOURCE_DIR}/kernel/intctl.c
  "CFN_MAX_INTNO must not exceed the IRQs of the board" -DCFN_MAX_INTNO=53)
# An application whose f registers are wider than what the kernel saves. The
# compiler sets __riscv_flen to 64 for every spelling of a set with the D
# extension.
add_compile_error_test(
  fpu-d-extension-compile-error
  ${TSUKUMO_BOARD_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/test_fpu.c
  "TKERNEL_FPU_FLEN must be the width of the f registers of the CPU"
  -DTKERNEL_SUPPORT_FPU
  -DTKERNEL_FPU_FLEN=32
  -D__riscv_flen=64)
# One more physical timer than each board has, and one less than none.
set(ptimer_source ${PROJECT_SOURCE_DIR}/kernel/ptimer.c)
set(count_message "TKM_PTIMER_COUNT must be from 0")
add_compile_error_test(
  ptimer-count-above-rp2350-compile-error ${xh3irq_board_dir} ${ptimer_source}
  "${count_message}" -DTKM_PTIMER_COUNT=5)
add_compile_error_test(
  ptimer-count-above-qemu-compile-error ${TSUKUMO_BOARD_DIR} ${ptimer_source}
  "${count_message}" -DTKM_PTIMER_COUNT=2)
add_compile_error_test(
  ptimer-count-below-0-compile-error ${TSUKUMO_BOARD_DIR} ${ptimer_source}
  "${count_message}" -DTKM_PTIMER_COUNT=-1)
# The levels on both sides of what each interrupt controller has.
set(level_message "TKM_PTIMER_LEVEL must be a level of EnableInt")
add_compile_error_test(ptimer-level-0-compile-error ${TSUKUMO_BOARD_DIR}
                       ${ptimer_source} "${level_message}" -DTKM_PTIMER_LEVEL=0)
add_compile_error_test(
  ptimer-level-above-plic-compile-error ${TSUKUMO_BOARD_DIR} ${ptimer_source}
  "${level_message}" -DTKM_PTIMER_LEVEL=8)
add_compile_error_test(
  ptimer-level-above-xh3irq-compile-error ${xh3irq_board_dir} ${ptimer_source}
  "${level_message}" -DTKM_PTIMER_LEVEL=16)
add_compile_error_test(
  ptimer-max-intno-compile-error ${TSUKUMO_BOARD_DIR} ${ptimer_source}
  "CFN_MAX_INTNO must cover" -DTKM_PTIMER_COUNT=1 -DCFN_MAX_INTNO=11)

# The number after the last method.
add_compile_error_test(
  mpl-allocator-unknown-compile-error ${TSUKUMO_BOARD_DIR}
  ${PROJECT_SOURCE_DIR}/kernel/mpl_best_fit.c
  "TKM_MPL_ALLOCATOR must be one of the methods" -DTKM_MPL_ALLOCATOR=5)
add_compile_error_test(
  mpl-allocator-kmalloc-size-compile-error
  ${TSUKUMO_BOARD_DIR}
  ${PROJECT_SOURCE_DIR}/kernel/kmalloc.c
  "TKM_KMALLOC_SIZE must be at least 128"
  -DTKM_MPL_ALLOCATOR=TKM_MPL_HALF_FIT
  -DTKM_KMALLOC_SIZE=120)

# kernel/sysconf.c again, built with a different limit for every object: the
# default limits repeat, so host-tests cannot tell a name that reports the limit
# of another object. The limits are all different, and CFN_MAX_SSYPRI stays at
# 16 or more as config.h requires.
add_executable(sysconf-limits-test test_sysconf_limits.c
                                   ${PROJECT_SOURCE_DIR}/kernel/sysconf.c)
target_link_libraries(sysconf-limits-test PRIVATE unity::framework)
target_include_directories(
  sysconf-limits-test
  PRIVATE $<TARGET_PROPERTY:kernel-host,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(
  sysconf-limits-test
  PRIVATE TKERNEL_CHECK_CONST
          CFN_MAX_TSKID=31
          CFN_MAX_SEMID=11
          CFN_MAX_FLGID=12
          CFN_MAX_MBXID=13
          CFN_MAX_MTXID=14
          CFN_MAX_MBFID=15
          CFN_MAX_MPFID=21
          CFN_MAX_MPLID=20
          CFN_MAX_CYCID=18
          CFN_MAX_ALMID=19
          CFN_MAX_SSYID=22
          CFN_MAX_SSYPRI=23
          CFN_MAX_REGDEV=24
          CFN_MAX_OPNDEV=25
          CFN_MAX_REQDEV=26)
target_compile_features(sysconf-limits-test PRIVATE c_std_11)
target_compile_options(
  sysconf-limits-test PRIVATE ${HOST_SANITIZE} -g -Wno-pointer-to-int-cast
                              -Wno-int-to-pointer-cast -Wno-macro-redefined)
target_link_options(sysconf-limits-test PRIVATE ${HOST_SANITIZE})
add_test(NAME sysconf-limits-test COMMAND sysconf-limits-test)
set_tests_properties(sysconf-limits-test PROPERTIES TIMEOUT 60)
# A kernel bug that corrupts a queue can make a test loop forever; ctest has no
# time limit of its own.
set_tests_properties(host-tests PROPERTIES TIMEOUT 60)

add_subdirectory(${PROJECT_SOURCE_DIR}/test/public_declarations
                 ${CMAKE_CURRENT_BINARY_DIR}/public-declarations)

# On Windows the AddressSanitizer runtime is a DLL next to the compiler's
# libraries, which is not on PATH.
if(WIN32)
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} -print-resource-dir
    OUTPUT_VARIABLE clang_resource_dir
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  # PATH holds semicolons, which separate the items of the ENVIRONMENT list, so
  # they are escaped.
  string(REPLACE ";" "\;" host_path "$ENV{PATH}")
  set_tests_properties(
    host-tests
    host-xh3irq-tests
    host-clock-general-tests
    host-ptimer-settings-tests
    host-dsname-tests
    host-fpu-tests
    host-fpu64-tests
    host-mpl-best-fit-tests
    host-mpl-half-fit-tests
    host-mpl-tlsf-tests
    host-mpl-o1heap-tests
    host-mpl-sys-heap-tests
    host-reqdev-33-tests
    host-pri-33-tests
    sysconf-limits-test
    PROPERTIES ENVIRONMENT
               "PATH=${clang_resource_dir}/lib/windows\;${host_path}")
endif()

# The Python tools for the Pico 2 W check themselves with the PC build: the UF2
# converter, the checker that the RISC-V build runs on the UF2 file it makes,
# and the script that judges the log of the regression image.
find_program(UV uv)
if(UV)
  foreach(
    tool
    examples/pico2w-tasks/tools/uf2 examples/pico2w-tasks/tools/check_image
    test/pico2w-kernel/run_regression)
    get_filename_component(tool_name ${tool} NAME)
    add_test(NAME pico2w-${tool_name}-self-test
             COMMAND ${UV} run --offline --no-project
                     ${PROJECT_SOURCE_DIR}/${tool}.py --self-test)
  endforeach()
else()
  message(WARNING "uv not found: the Pico 2 W tools are not tested.")
endif()
