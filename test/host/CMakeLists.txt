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
add_library(
  kernel-host STATIC
  ${PROJECT_SOURCE_DIR}/kernel/context.c
  ${PROJECT_SOURCE_DIR}/kernel/task.c
  ${PROJECT_SOURCE_DIR}/kernel/task_event.c
  ${PROJECT_SOURCE_DIR}/kernel/task_exception.c
  ${PROJECT_SOURCE_DIR}/kernel/system.c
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
  ${PROJECT_SOURCE_DIR}/kernel/cyclic.c
  ${PROJECT_SOURCE_DIR}/kernel/alarm.c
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
target_include_directories(
  kernel-host
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/shadow ${PROJECT_SOURCE_DIR}/include
         ${TSUKUMO_BOARD_DIR} ${CMAKE_BINARY_DIR}/include
         ${PROJECT_SOURCE_DIR}/kernel)
# A maker code and a product ID that differ from the defaults (0), so that
# test_system_state.c sees whether tk_ref_ver() reports the configured values.
target_compile_definitions(
  kernel-host PUBLIC TKERNEL_CHECK_CONST TKM_VER_MAKER=0x1234
                     TKM_VER_PRID=0x5678)
target_compile_features(kernel-host PUBLIC c_std_11)
target_compile_options(
  kernel-host
  PUBLIC ${HOST_SANITIZE} -g
  PRIVATE # The kernel keeps 32 bit addresses in plain integers and the PC has
          # wider pointers, and typedef.h defines NULL itself; none of that
          # matters here.
          -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast
          -Wno-macro-redefined -include
          ${PROJECT_SOURCE_DIR}/kernel/svc_trace_rename.h)
target_link_options(kernel-host PUBLIC ${HOST_SANITIZE})

add_executable(
  host-tests
  main.c
  fakes.c
  test_alarm.c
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
    host-tests sysconf-limits-test
    PROPERTIES ENVIRONMENT
               "PATH=${clang_resource_dir}/lib/windows\;${host_path}")
endif()

# The Python tools of the Pico 2 W programs (examples/pico2w-tasks) check
# themselves with the PC build: the UF2 converter, and the checker that the
# RISC-V build runs on the UF2 file it makes.
find_program(UV uv)
if(UV)
  foreach(tool uf2 check_image)
    add_test(
      NAME pico2w-${tool}-self-test
      COMMAND
        ${UV} run --offline --no-project
        ${PROJECT_SOURCE_DIR}/examples/pico2w-tasks/tools/${tool}.py
        --self-test)
  endforeach()
else()
  message(WARNING "uv not found: the Pico 2 W tools are not tested.")
endif()
