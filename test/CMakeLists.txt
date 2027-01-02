# SPDX-FileCopyrightText: 2024 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# The tests of tsukumo-core. The top-level CMakeLists.txt adds this directory
# when TSUKUMO_CORE_BUILD_TESTS is on. A toolchain file makes it the RISC-V
# build, with a QEMU ELF for each suite; without one it is the PC build, which
# holds the unit tests of the kernel logic and of the kernel-free modules of the
# graphics demo and the example game (see the host preset).

include(unity.cmake)

if(NOT CMAKE_CROSSCOMPILING)
  add_subdirectory(host)
  # The PC unit tests of the graphics demo's kernel-free modules. They use the
  # Unity and the tk/typedef.h that host/ has made available.
  add_subdirectory(${PROJECT_SOURCE_DIR}/examples/taskballs/test
                   ${CMAKE_CURRENT_BINARY_DIR}/taskballs)
  # The PC unit tests of the example game's kernel-free modules. They use the
  # Unity and the tk/typedef.h that host/ has made available.
  add_subdirectory(${PROJECT_SOURCE_DIR}/examples/hoshifuri/test
                   ${CMAKE_CURRENT_BINARY_DIR}/hoshifuri)
  return()
endif()

# The suites keep addresses in a UW to compare and print them. The RAM of the
# board ends below 4 GiB, so the cast loses nothing on RV64. The kernel is built
# without these options.
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "riscv64")
  set(TEST_CAST_FLAGS -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast)
endif()

# add_bare_metal_executable(<name> SOURCES <files>...) adds a bare-metal
# executable that links the kernel library.
function(add_bare_metal_executable exec_name)
  cmake_parse_arguments(BARE "" "" "SOURCES" ${ARGN})
  add_executable(${exec_name} ${BARE_SOURCES})
  target_link_libraries(${exec_name} PRIVATE tsukumo-core-kernel)
  target_compile_options(
    ${exec_name} PRIVATE $<$<COMPILE_LANGUAGE:C>:${COMMON_FLAGS} -fstack-usage
                         ${TEST_CAST_FLAGS}>)
  target_compile_features(${exec_name} PRIVATE c_std_11)
  target_link_options(${exec_name} PRIVATE
                      LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld)
endfunction()

# The test runner, shared by every suite ELF. kernel/ is on its include path
# because the runner reads task states from the kernel's task table.
add_library(test-runner OBJECT runner.c)
target_include_directories(test-runner BEFORE
                           PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(test-runner PRIVATE ${PROJECT_SOURCE_DIR}/kernel)
target_link_libraries(test-runner PUBLIC tsukumo-core-kernel unity::framework)
target_compile_options(
  test-runner PRIVATE $<$<COMPILE_LANGUAGE:C>:${COMMON_FLAGS} -fstack-usage
                      ${TEST_CAST_FLAGS}>)
target_compile_features(test-runner PRIVATE c_std_11)

# add_test_suite(<name> SOURCES <files>... [WRAP <symbols>...] [NEEDS
# <symbols>...] [ICOUNT_ONLY] [RTC_ON_GUEST_CLOCK] [NO_RUNNER] [EXPECT_FAIL
# OUTPUT_REGEX <regex> [FAIL_REGEX <regex>]])
#
# WRAP links the ELF with --wrap for each symbol, for a suite that replaces a
# kernel function with a test-only wrapper (__wrap_<symbol>).
#
# NEEDS links the ELF with -u for each symbol, which takes in the kernel module
# that defines it although the suite never calls it (see the optional modules
# below). The tests cost-suite-links-cyclic-* read tkmc_cyccbs as the sign that
# the strong tkmc_run_cyclic_handlers is linked, which holds because both are
# defined in kernel/cyclic.c; cost-suite-links-alarm-* read tkmc_almcbs for
# tkmc_run_alarm_handlers the same way, from kernel/alarm.c.
#
# NO_RUNNER does not link the test runner and Unity into the ELF. The runner
# calls tk_cre_mbx(), and an OBJECT library is linked whole, so a suite that
# needs an ELF without the mailbox module cannot link it.
#
# ICOUNT_ONLY is for a suite that reads minstret. QEMU counts instructions in
# minstret only under -icount; on the host clock it returns host timer ticks, a
# value that is not comparable. Such a suite gets no -hostclock ctest. A suite
# also reads instructions per guest time, which is 2^-shift of it, so it runs
# only for a number of 8 or less in QEMU_ICOUNT_SHIFT: with "auto" the ratio
# follows the host, and with a larger shift a spinning idle task would run too
# few instructions for idle-halt to tell it from a halted one.
#
# RTC_ON_GUEST_CLOCK runs the RTC of QEMU on the clock of mtime instead of the
# clock of the PC. Such a suite sets RTC alarms in the future and is
# ICOUNT_ONLY: on the host clock the RTC can be milliseconds late.
#
# Builds the suite ELF and registers its ctests in one place, so a suite can
# never be built without being run. A plain suite is one ctest, which fails on
# ":FAIL:" in the output. A plain suite may also give OUTPUT_REGEX: the output
# must then match it, which a suite that ends by itself (the panic suites)
# needs, because an exit status of 0 alone cannot tell it from a run that never
# did what the suite is about; ctest then ignores the exit status. With
# EXPECT_FAIL the suite must fail and gets a pair of ctests:
#
# * <name>-expectfail: WILL_FAIL, no regex. It also turns green when QEMU does
#   not start or the ELF is missing, so it is no proof on its own.
# * <name>-output: OUTPUT_REGEX has to match, which shows that the guest ran to
#   the summary. It is one regex because PASS_REGULAR_EXPRESSION entries are
#   alternatives, not a conjunction; chain the expected lines with ".*".
function(add_test_suite name)
  cmake_parse_arguments(
    SUITE "EXPECT_FAIL;ICOUNT_ONLY;RTC_ON_GUEST_CLOCK;NO_RUNNER"
    "OUTPUT_REGEX;FAIL_REGEX" "SOURCES;WRAP;NEEDS" ${ARGN})
  # An empty or misspelled OUTPUT_REGEX would register a -output test that
  # passes on any output, which is worse than no test.
  if(SUITE_UNPARSED_ARGUMENTS OR SUITE_KEYWORDS_MISSING_VALUES)
    message(FATAL_ERROR "add_test_suite(${name}): bad arguments")
  endif()
  if(SUITE_EXPECT_FAIL AND NOT SUITE_OUTPUT_REGEX)
    message(
      FATAL_ERROR "add_test_suite(${name}): EXPECT_FAIL needs OUTPUT_REGEX")
  endif()
  set(elf ${PROJECT_NAME}-test-${name}.elf)
  add_bare_metal_executable(${elf} SOURCES ${SUITE_SOURCES})
  if(NOT SUITE_NO_RUNNER)
    target_link_libraries(${elf} PRIVATE test-runner unity::framework)
  endif()
  # The shared test headers (runner.h, qemu_virt.h, ...), by bare name.
  target_include_directories(${elf} BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  # panic.h, for the suites that replace tkmc_panic().
  target_include_directories(${elf} PRIVATE ${PROJECT_SOURCE_DIR}/kernel)
  foreach(symbol IN LISTS SUITE_WRAP)
    target_link_options(${elf} PRIVATE LINKER:--wrap=${symbol})
  endforeach()
  foreach(symbol IN LISTS SUITE_NEEDS)
    target_link_options(${elf} PRIVATE LINKER:-u,${symbol})
  endforeach()

  if(NOT QEMU_EXECUTABLE)
    return()
  endif()
  if(SUITE_ICOUNT_ONLY AND NOT (QEMU_ICOUNT_SHIFT MATCHES "^[0-9]+$"
                                AND QEMU_ICOUNT_SHIFT LESS_EQUAL 8))
    message(
      WARNING
        "${name}: not run, it needs QEMU_ICOUNT_SHIFT to be a number of 8 or less"
    )
    return()
  endif()
  if(SUITE_RTC_ON_GUEST_CLOCK)
    set(rtc_args -rtc clock=vm)
  endif()
  set(qemu_command ${QEMU_EXECUTABLE} ${rtc_args} ${QEMU_RUN_ARGS}
                   $<TARGET_FILE:${elf}>)
  if(SUITE_EXPECT_FAIL)
    add_test(NAME qemu-${name}-expectfail COMMAND ${qemu_command})
    set_tests_properties(qemu-${name}-expectfail
                         PROPERTIES ${QEMU_TEST_PROPERTIES} WILL_FAIL TRUE)
    add_test(NAME qemu-${name}-output COMMAND ${qemu_command})
    set_tests_properties(
      qemu-${name}-output
      PROPERTIES ${QEMU_TEST_PROPERTIES} PASS_REGULAR_EXPRESSION
                 "${SUITE_OUTPUT_REGEX}")
    if(SUITE_FAIL_REGEX)
      set_property(TEST qemu-${name}-output PROPERTY FAIL_REGULAR_EXPRESSION
                                                     "${SUITE_FAIL_REGEX}")
    endif()
  else()
    add_test(NAME qemu-${name} COMMAND ${qemu_command})
    set_tests_properties(
      qemu-${name} PROPERTIES ${QEMU_TEST_PROPERTIES} FAIL_REGULAR_EXPRESSION
                              ":FAIL:")
    if(SUITE_OUTPUT_REGEX)
      set_property(TEST qemu-${name} PROPERTY PASS_REGULAR_EXPRESSION
                                              "${SUITE_OUTPUT_REGEX}")
    endif()
    if(QEMU_ICOUNT_SHIFT MATCHES "^[0-9]+$|^auto$" AND NOT SUITE_ICOUNT_ONLY)
      add_test(NAME qemu-${name}-hostclock
               COMMAND ${QEMU_EXECUTABLE} ${QEMU_HOST_CLOCK_ARGS}
                       $<TARGET_FILE:${elf}>)
      set_tests_properties(
        qemu-${name}-hostclock
        PROPERTIES RUN_SERIAL
                   TRUE
                   TIMEOUT
                   30
                   FAIL_REGULAR_EXPRESSION
                   ":FAIL:"
                   LABELS
                   host-clock)
      if(SUITE_OUTPUT_REGEX)
        set_property(TEST qemu-${name}-hostclock
                     PROPERTY PASS_REGULAR_EXPRESSION "${SUITE_OUTPUT_REGEX}")
      endif()
    endif()
  endif()
endfunction()

# Detect the QEMU executable. On Windows, QEMU might be installed in "C:/Program
# Files/qemu".
find_program(
  QEMU_EXECUTABLE
  NAMES qemu-system-${CMAKE_SYSTEM_PROCESSOR}.exe
        qemu-system-${CMAKE_SYSTEM_PROCESSOR}
  HINTS "C:/Program Files/qemu" ENV ProgramFiles)
if(NOT QEMU_EXECUTABLE)
  message(
    WARNING
      "qemu-system-${CMAKE_SYSTEM_PROCESSOR} not found. Please check PATH, CMAKE_PREFIX_PATH, or install QEMU."
  )
endif()
add_subdirectory(public_declarations)

# How ctest runs an ELF on QEMU. test_exit() in test/finish.h makes QEMU exit,
# so the exit status carries the verdict and TIMEOUT catches a hang.
#
# By default the guest clock follows the number of instructions the guest has
# run (-icount, one instruction takes 2^shift ns), not the host clock. The tests
# wait on timers, so on the host clock a stalled host stretched the guest's
# waits and made runs differ; with -icount the UART log is identical from run to
# run and a suite takes a fraction of the time. Larger shifts run faster but
# leave fewer instructions per 10 ms tick; 5 leaves about 300000. The kernel
# idle task halts in wfi, so sleep=off lets the guest clock jump to the next
# timer deadline while every task waits, instead of waiting for it in real time.
# Without sleep=off a wait of 100 ms would also last 100 ms of wall time.
#
# One fixed schedule can hide a race that only the host clock shows, so every
# passing suite also runs once on the host clock as <name>-hostclock, labeled
# host-clock (ctest -L host-clock runs just those, ctest -LE host-clock skips
# them). Those run one at a time (RUN_SERIAL), because a stalled host would
# otherwise cause spurious timeouts. -DQEMU_ICOUNT_SHIFT= (empty) puts every
# test on the host clock and registers no extra ones; "auto" lets QEMU follow
# the host clock, so it is not repeatable either and also runs serially.
set(QEMU_ICOUNT_SHIFT
    5
    CACHE STRING "-icount shift for the QEMU tests: a number, auto, or empty")
if(NOT QEMU_ICOUNT_SHIFT MATCHES "^([0-9]+|auto)?$")
  message(
    FATAL_ERROR
      "QEMU_ICOUNT_SHIFT must be a number, auto, or empty (host clock)")
endif()
# The CPU of the machine, for a build whose instruction set is not that of the
# default CPU: an instruction outside the set must trap in a test.
set(QEMU_CPU
    ""
    CACHE STRING "-cpu of the QEMU tests, or empty for the default CPU")
set(QEMU_RUN_ARGS -machine virt -bios none -nographic)
if(QEMU_CPU)
  list(APPEND QEMU_RUN_ARGS -cpu ${QEMU_CPU})
endif()
set(QEMU_HOST_CLOCK_ARGS ${QEMU_RUN_ARGS} -kernel)
if(QEMU_ICOUNT_SHIFT MATCHES "^[0-9]+$")
  list(APPEND QEMU_RUN_ARGS -icount shift=${QEMU_ICOUNT_SHIFT},sleep=off)
  set(QEMU_TEST_PROPERTIES TIMEOUT 30)
else()
  if(QEMU_ICOUNT_SHIFT STREQUAL "auto")
    list(APPEND QEMU_RUN_ARGS -icount shift=auto)
  endif()
  set(QEMU_TEST_PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
endif()
list(APPEND QEMU_RUN_ARGS -kernel)

# add_completion_trace(<test name> <suite> [<QEMU options>...]) runs the suite's
# ELF on QEMU under test/check_interrupt_completion.py, which checks the PLIC
# completions of each case against the set the script keeps for the suite.
if(QEMU_EXECUTABLE)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
endif()
function(add_completion_trace test_name suite)
  if(NOT QEMU_EXECUTABLE)
    return()
  endif()
  add_test(
    NAME ${test_name}
    COMMAND
      ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/check_interrupt_completion.py
      --expect=${suite} ${QEMU_EXECUTABLE} ${ARGN} ${QEMU_RUN_ARGS}
      $<TARGET_FILE:${PROJECT_NAME}-test-${suite}.elf>)
  set_tests_properties(${test_name} PROPERTIES ${QEMU_TEST_PROPERTIES})
endfunction()

# Self-tests of the test runner. Each ELF must fail, and the regex pins which
# cases failed and how many ran (Unity prints "<n> Tests <f> Failures").
add_test_suite(
  selftest-fail SOURCES suites/selftest_fail.c EXPECT_FAIL OUTPUT_REGEX
  ":fail_case:FAIL.*:abort_effective:PASS.*:pass_case:PASS.*3 Tests 1 Failures")
add_test_suite(
  selftest-child-fail
  SOURCES
  suites/selftest_child_fail.c
  EXPECT_FAIL
  OUTPUT_REGEX
  ":child_fail_case:FAIL.*:child_abort_effective:PASS.*:pass_case:PASS.*3 Tests 1 Failures"
)
# marker must not run: the timeout aborts the suite, so ":marker:" must not
# appear. hang_case must not also be concluded as a pass (a second conclude
# would add a ":hang_case:PASS" line).
add_test_suite(
  selftest-hang
  SOURCES
  suites/selftest_hang.c
  EXPECT_FAIL
  OUTPUT_REGEX
  "RUN hang_case.*:hang_case:FAIL: timeout.*2 Tests 1 Failures"
  FAIL_REGEX
  ":marker:|:hang_case:PASS")
add_test_suite(
  selftest-orphan SOURCES suites/selftest_orphan.c EXPECT_FAIL OUTPUT_REGEX
  ":orphan_case1:FAIL.*:orphan_case2:PASS.*2 Tests 1 Failures")
# A child that spins forever after its case has returned: the runner must still
# time the case out. Like selftest-hang, marker must not run.
add_test_suite(
  selftest-hang-child
  SOURCES
  suites/selftest_hang_child.c
  EXPECT_FAIL
  OUTPUT_REGEX
  "RUN hang_child_case.*:hang_child_case:FAIL: timeout.*2 Tests 1 Failures"
  FAIL_REGEX
  ":marker:|:hang_child_case:PASS")
# The only passing selftest: it shows that an all-green run exits with status 0
# and that test_join() really waits.
add_test_suite(selftest-pass SOURCES suites/selftest_pass.c)
# A child that ends without its checkpoint must fail test_join_expect().
add_test_suite(
  selftest-nocheck SOURCES suites/selftest_nocheck.c EXPECT_FAIL OUTPUT_REGEX
  ":no_checkpoint:FAIL.*:pass_case:PASS.*2 Tests 1 Failures")

# A fatal trap must stop the kernel and report its cause. These suites end in
# the replaced tkmc_panic() (test/panic_hook.c), which prints "PANIC OK" only if
# mcause, mepc and mtval are what the case caused. The suite is a ctest of its
# own because the machine stops at the trap, so one ELF can test one trap.
add_test_suite(panic-illegal SOURCES suites/panic_illegal.c panic_hook.c
               OUTPUT_REGEX "PANIC OK")
add_test_suite(panic-load-fault SOURCES suites/panic_load_fault.c panic_hook.c
               OUTPUT_REGEX "PANIC OK")
add_test_suite(panic-bad-stack SOURCES suites/panic_bad_stack.c panic_hook.c
               OUTPUT_REGEX "PANIC OK")
# A broken guard below the interrupt stack stops the system at the exit of the
# timer trap, software (switch request) trap, external interrupt trap and public
# assembly-handler return. Without the check these suites would only time out,
# so they exist only where the check does.
if(TKERNEL_CHECK_ISR_STACK)
  add_test_suite(
    panic-isr-stack-timer
    SOURCES
    suites/panic_isr_stack_timer.c
    panic_hook.c
    WRAP
    tkmc_timer_handler
    OUTPUT_REGEX
    "PANIC OK")
  add_test_suite(
    panic-isr-stack-software SOURCES suites/panic_isr_stack_software.c
    panic_hook.c OUTPUT_REGEX "PANIC OK")
  add_test_suite(
    panic-isr-stack-asm
    SOURCES
    suites/panic_isr_stack_asm.c
    suites/panic_isr_stack_asm_entry.S
    panic_hook.c
    OUTPUT_REGEX
    "PANIC OK")
  add_completion_trace(qemu-panic-isr-stack-asm-trace panic-isr-stack-asm)
  add_test_suite(panic-isr-stack-nested SOURCES suites/panic_isr_stack_nested.c
                 panic_hook.c OUTPUT_REGEX "PANIC OK")
endif()

# The floating-point instructions of an application run, each TA_FPU task has
# registers of its own, and no other code may use the FPU.
if(TKERNEL_SUPPORT_FPU)
  add_test_suite(fpu-smoke SOURCES suites/fpu_smoke.c)
  add_test_suite(fpu-switch SOURCES suites/fpu_switch.c spin_with_fpu.S)
  add_test_suite(fpu-exception SOURCES suites/fpu_exception.c spin_with_fpu.S)
  add_test_suite(fpu-interrupt SOURCES suites/fpu_interrupt.c spin_with_fpu.S
                 asm_interrupt_entries.S)
  add_completion_trace(qemu-fpu-interrupt-trace fpu-interrupt)
  add_test_suite(fpu-restart SOURCES suites/fpu_restart.c spin_with_fpu.S)
  add_test_suite(fpu-cost ICOUNT_ONLY SOURCES suites/fpu_cost.c)
  foreach(entry "task|0" "isr|1")
    string(REPLACE "|" ";" entry "${entry}")
    list(GET entry 0 fpu_user)
    list(GET entry 1 fpu_in_handler)
    add_test_suite(panic-fpu-${fpu_user} SOURCES suites/panic_fpu.c
                   panic_hook.c OUTPUT_REGEX "PANIC OK")
    target_compile_definitions(${PROJECT_NAME}-test-panic-fpu-${fpu_user}.elf
                               PRIVATE FPU_IN_HANDLER=${fpu_in_handler})
  endforeach()
endif()

# Each startup failure stops before the runner exists. Wrapping is confined to
# these ELFs; successful earlier calls still use the real task APIs.
foreach(
  entry
  "success|TKMC_STARTUP_NONE|0"
  "initial-create|TKMC_STARTUP_INITIAL_CREATE|0"
  "initial-start|TKMC_STARTUP_INITIAL_START|0"
  "idle-create|TKMC_STARTUP_IDLE_CREATE|0"
  "idle-start|TKMC_STARTUP_IDLE_START|0"
  "idle-start-mie|TKMC_STARTUP_IDLE_START|1")
  # <case>|<stage that fails>|<MIE on at the failure>
  string(REPLACE "|" ";" entry "${entry}")
  list(GET entry 0 startup_case)
  list(GET entry 1 startup_stage)
  list(GET entry 2 startup_mie)
  if(startup_stage STREQUAL "TKMC_STARTUP_NONE")
    set(startup_marker "STARTUP SUCCESS OK")
  else()
    set(startup_marker "STARTUP FAILURE OK stage=")
  endif()
  add_test_suite(
    startup-${startup_case}
    SOURCES
    suites/startup.c
    panic_fail.c
    WRAP
    tk_cre_tsk
    tk_sta_tsk
    tkmc_get_highest_priority_task
    tkmc_start_timer
    __launch_task
    OUTPUT_REGEX
    "${startup_marker}")
  target_compile_definitions(
    ${PROJECT_NAME}-test-startup-${startup_case}.elf
    PRIVATE STARTUP_FAIL_STAGE=${startup_stage}
            STARTUP_ENABLE_MIE=${startup_mie})
endforeach()

# Actual timer/dispatch entry and prelaunch/termination failures, not simulated
# ISR calls. Each fatal case needs its own boot; no production injection flags.
foreach(
  entry
  "isr|LIVE_ISR"
  "no-current-wait|NO_CURRENT_WAIT"
  "di-ext|DI_EXT"
  "di-exd|DI_EXD"
  "isr-ext|ISR_EXT"
  "isr-exd|ISR_EXD"
  "no-current-ext|NO_CURRENT_EXT"
  "no-current-exd|NO_CURRENT_EXD"
  "ret-task|RET_TASK"
  "ret-task-di|RET_TASK_DI"
  "ret-hlng|RET_HLNG"
  "ret-timer|RET_TIMER"
  "ret-software|RET_SOFTWARE"
  "ret-asm-task-di|RET_ASM_TASK_DI"
  "ret-no-current|RET_NO_CURRENT")
  # <case>|<mode in test/suites/task_context.c>
  string(REPLACE "|" ";" entry "${entry}")
  list(GET entry 0 context_case)
  list(GET entry 1 context_mode)
  if(context_mode STREQUAL "LIVE_ISR")
    set(context_marker "1 Tests 0 Failures")
  elseif(context_mode STREQUAL "NO_CURRENT_WAIT")
    set(context_marker "NO CURRENT WAIT OK")
  else()
    set(context_marker "CONTEXT STOP OK")
  endif()
  set(context_sources suites/task_context.c)
  if(context_mode STREQUAL "RET_ASM_TASK_DI")
    list(APPEND context_sources asm_task_di_ret.S)
  endif()
  add_test_suite(
    task-context-${context_case}
    SOURCES
    ${context_sources}
    WRAP
    tk_cre_tsk
    tkmc_timer_handler
    schedule
    OUTPUT_REGEX
    "${context_marker}")
  target_compile_definitions(
    ${PROJECT_NAME}-test-task-context-${context_case}.elf
    PRIVATE CONTEXT_TEST_MODE=${context_mode})
endforeach()

# tkmc_memset() is tested with the shift check on, trapping: an undefined shift
# in it would leave the bytes right, and only the check could tell. The options
# go on the file that includes kernel/memset.c, not on kernel/memset.c itself,
# because the options of a source file reach every target that uses it, the
# kernel library too. panic_hook.c turns the trap into a line that says what
# happened.
set_source_files_properties(
  suites/memset_under_test.c
  PROPERTIES COMPILE_OPTIONS "-fsanitize=shift;-fsanitize-trap=shift")
add_test_suite(memset SOURCES suites/memset.c suites/memset_under_test.c
               memset_matrix.c panic_hook.c)
# tkmc_memcpy() and tkmc_memset() of the kernel library itself, as callers get
# them, on bytes and on objects of other types.
add_test_suite(memcpy SOURCES suites/memcpy.c)
# The port access functions of sys/ioport.h, on RAM with guard bytes.
add_test_suite(ioport SOURCES suites/ioport.c)

# The word loops of tkmc_memcpy() and tkmc_memset() must access memory as a type
# that may alias any object (see kernel/uw_any.h). No test that runs can see a
# wrong alias assumption reliably, as it shows only where the optimizer inlines
# the function, so the IR clang makes is checked instead, with the flags of the
# RISC-V build. It is registered only where the QEMU suites are, so that a build
# without QEMU still has no tests and `ctest --no-tests=error` still fails.
separate_arguments(word_tbaa_flags NATIVE_COMMAND "${CMAKE_C_FLAGS}")
# The include directories and definitions come from the kernel library itself,
# so that a setting added to it reaches this check too. COMMON_FLAGS stays
# explicit: the library's compile options are wrapped in $<COMPILE_LANGUAGE:C>,
# which has no meaning in a test command.
set(kernel_includes
    "$<TARGET_PROPERTY:tsukumo-core-kernel,INCLUDE_DIRECTORIES>")
set(kernel_definitions
    "$<TARGET_PROPERTY:tsukumo-core-kernel,COMPILE_DEFINITIONS>")
# One element, so that a library without definitions leaves no empty argument.
list(
  APPEND
  word_tbaa_flags
  ${COMMON_FLAGS}
  "-I$<JOIN:${kernel_includes},;-I>$<$<BOOL:${kernel_definitions}>:;-D$<JOIN:${kernel_definitions},;-D>>"
)
if(QEMU_EXECUTABLE)
  add_test(
    NAME word-access-tbaa
    COMMAND
      ${CMAKE_COMMAND} -DCOMPILER=${CMAKE_C_COMPILER}
      "-DFLAGS=${word_tbaa_flags}" -DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}
      "-DSOURCES=${PROJECT_SOURCE_DIR}/kernel/memcpy.c;${PROJECT_SOURCE_DIR}/kernel/memset.c"
      -DREADERS=memcpy -P ${CMAKE_CURRENT_SOURCE_DIR}/check_word_tbaa.cmake)
endif()

# The kernel must clear .bss. bss_dirty_entry.S runs first and fills it with
# 0xa5, and the suite checks that no stretch of 0xa5 is left; QEMU starts with
# zeroed RAM, which would hide a kernel that does not clear it. The entry also
# leaves a value in a0, as boot code does, which must reach usermain.
add_test_suite(bss-clear SOURCES bss_dirty_entry.S suites/bss_clear.c
               OUTPUT_REGEX "BOOT ARG OK.*BSS OK")

# Kernel tests, one ELF and one ctest per feature.
add_test_suite(task-timer SOURCES suites/task_timer.c)
add_test_suite(task-restart SOURCES suites/task_restart.c)
add_test_suite(task-priority SOURCES suites/task_priority.c)
add_test_suite(task-create SOURCES suites/task_create.c)
add_test_suite(task-terminate SOURCES suites/task_terminate.c)
add_test_suite(task-suspend SOURCES suites/task_suspend.c)
add_test_suite(task-event SOURCES suites/task_event.c)
add_test_suite(task-exception SOURCES suites/task_exception.c
               spin_with_registers.S)
add_test_suite(subsystem SOURCES suites/subsystem.c)
add_test_suite(timer-wrap SOURCES suites/timer_wrap.c)
# tk_set_utc()/tk_get_utc()/tk_set_tim()/tk_get_tim()/tk_get_otm(); the wrap of
# tkmc_timer_handler() runs the calls in a real interrupt handler.
add_test_suite(system-time SOURCES suites/system_time.c WRAP tkmc_timer_handler)
add_test_suite(system-state SOURCES suites/system_state.c)
add_test_suite(wait-disable SOURCES suites/wait_disable.c)
add_test_suite(cyclic SOURCES suites/cyclic.c)
add_test_suite(alarm SOURCES suites/alarm.c)
add_test_suite(usec SOURCES suites/usec.c)
# The larger the shift, the more guest time an instruction takes: with 8 a debug
# build misses the time limits of the suite.
if(QEMU_ICOUNT_SHIFT MATCHES "^[0-6]$")
  add_test_suite(ptimer ICOUNT_ONLY RTC_ON_GUEST_CLOCK SOURCES suites/ptimer.c
                 panic_fail.c)
  add_completion_trace(qemu-ptimer-trace ptimer -rtc clock=vm)
endif()
add_test_suite(micro-wait SOURCES suites/micro_wait.c)
add_test_suite(cache SOURCES suites/cache.c)
add_test_suite(power SOURCES suites/power.c)
add_test_suite(sysconf SOURCES suites/sysconf.c)
add_test_suite(fastlock SOURCES suites/fastlock.c)
add_test_suite(kmalloc SOURCES suites/kmalloc.c)
add_test_suite(device SOURCES suites/device.c)
add_test_suite(deviceio SOURCES suites/deviceio.c)
add_test_suite(
  serial
  SOURCES
  suites/serial.c
  ../examples/serial/ser.c
  ../examples/serial/ns16550.c
  WRAP
  tk_clr_flg
  tk_wai_flg)
target_include_directories(${PROJECT_NAME}-test-serial.elf
                           PRIVATE ../examples/serial)
add_completion_trace(qemu-serial-trace serial)
add_test_suite(regops SOURCES suites/regops.c)
add_test_suite(int-level SOURCES suites/int_level.c)
add_completion_trace(qemu-int-level-trace int-level)
add_test_suite(event-flag SOURCES suites/event_flag.c)
add_test_suite(semaphore SOURCES suites/semaphore.c)
add_test_suite(semaphore-wait-release SOURCES suites/semaphore_wait_release.c)
add_test_suite(mailbox SOURCES suites/mailbox.c)
add_test_suite(message-buffer SOURCES suites/message_buffer.c)
add_test_suite(mutex SOURCES suites/mutex.c)
add_test_suite(fixed-memory-pool SOURCES suites/fixed_memory_pool.c)
add_test_suite(variable-memory-pool SOURCES suites/variable_memory_pool.c)
add_test_suite(wait-context SOURCES suites/wait_context.c)
add_test_suite(interrupt-state SOURCES suites/interrupt_state.c)
# External interrupts through the PLIC, and the stack the traps run on. The
# test-only link wraps of schedule() and tkmc_timer_handler() keep the mcause of
# the trap that switches to a task the handler woke, and where the C part of
# each trap ran; the wrap of tkmc_finish_external_interrupt() records whether
# mstatus.MIE is on when the completion of an interrupt starts and ends.
add_test_suite(
  interrupt
  SOURCES
  suites/interrupt.c
  panic_fail.c
  spin_with_registers.S
  asm_interrupt_entries.S
  WRAP
  schedule
  tkmc_timer_handler
  tkmc_finish_external_interrupt)
if(QEMU_EXECUTABLE)
  add_test(
    NAME interrupt-completion-trace-self-test
    COMMAND
      ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/check_interrupt_completion.py --self-test)
endif()
add_completion_trace(qemu-interrupt-completion-trace interrupt)
# TA_ASM task entry and termination. Its completion trace checks that no
# interrupt completes while the tasks run.
add_test_suite(asm-task SOURCES suites/asm_task.c asm_task_entries.S)
add_completion_trace(qemu-asm-task-trace asm-task)
# External interrupts nested 3 to 7 levels deep and the interrupt stack they
# take, one ELF per depth so that a depth that overflows the stack fails alone.
# Each depth also gets the PLIC completion trace check.
foreach(depth RANGE 3 7)
  set(suite interrupt-depth-${depth})
  add_test_suite(
    ${suite}
    SOURCES
    suites/interrupt_depth.c
    interrupt_depth_entries.S
    spin_with_registers.S
    WRAP
    schedule)
  target_compile_definitions(${PROJECT_NAME}-test-${suite}.elf
                             PRIVATE NEST_DEPTH=${depth})
  add_completion_trace(qemu-${suite}-trace ${suite})
endforeach()
add_test_suite(idle-halt ICOUNT_ONLY SOURCES suites/idle_halt.c)

# How long a mailbox call keeps interrupts disabled, from the guest's
# retired-instruction counter.
add_test_suite(mailbox-cost ICOUNT_ONLY SOURCES suites/mailbox_cost.c)

# How many instructions one call of an API takes, to compare the kernel before
# and after a change.
add_test_suite(api-cost ICOUNT_ONLY SOURCES suites/api_cost.c)

option(TSUKUMO_TEST_MEASURE_DI
       "Measure the interrupt-disabled sections of the kernel in api-cost" OFF)
if(TSUKUMO_TEST_MEASURE_DI)
  # SHELL: keeps this -include apart from the one that the kernel already has.
  # Without it CMake drops the second -include as a duplicate.
  target_compile_options(
    tsukumo-core-kernel
    PRIVATE
      "$<$<COMPILE_LANGUAGE:C>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/di_probe.h>"
  )
  target_compile_definitions(${PROJECT_NAME}-test-api-cost.elf
                             PRIVATE TEST_MEASURE_DI)
endif()

# How long a mutex call keeps interrupts disabled, from the guest's
# retired-instruction counter: the walk of priority inheritance along a chain of
# holders, a move in a wait queue, an unlock and a delete with many waiters. The
# test-only link wrap of the timer handler reads the counter around it on the
# trap path, for the time-outs of many mutex waiters that end in one tick.
add_test_suite(
  mutex-cost
  ICOUNT_ONLY
  SOURCES
  suites/mutex_cost.c
  WRAP
  tkmc_timer_handler
  NEEDS
  tk_ref_cyc
  tk_ref_alm)

# How long a message buffer send or receive keeps interrupts disabled, from the
# guest's retired-instruction counter, and how long the timer handler runs when
# time-outs of the first senders let the senders behind them send: the test-only
# link wrap reads the counter around the handler on the trap path.
add_test_suite(
  mbf-cost
  ICOUNT_ONLY
  SOURCES
  suites/mbf_cost.c
  WRAP
  tkmc_timer_handler
  NEEDS
  tk_ref_cyc
  tk_ref_alm)
# The 56 timer measurements in this sweep can exceed the generic 30-second host
# timeout on slow LTO builds.
if(TEST qemu-mbf-cost)
  set_tests_properties(qemu-mbf-cost PROPERTIES TIMEOUT 90)
endif()

# How long the timer interrupt handler runs when many timed waits end in one
# tick, from the guest's retired-instruction counter. The test-only link wrap
# reads the counter around the handler on the trap path.
add_test_suite(
  timer-cost
  ICOUNT_ONLY
  SOURCES
  suites/timer_cost.c
  WRAP
  tkmc_timer_handler
  NEEDS
  tk_ref_cyc
  tk_ref_alm)

# The same at the kernel's limit, every task but idle waiting, with no runner:
# the suite prints the marker itself when every check held.
add_test_suite(
  timer-cost-max
  ICOUNT_ONLY
  SOURCES
  suites/timer_cost_max.c
  OUTPUT_REGEX
  "TIMER COST MAX OK"
  WRAP
  tkmc_timer_handler
  NEEDS
  tk_ref_cyc
  tk_ref_alm)

# tk_wup_tsk() from the actual timer trap: the test-only link wrap runs the call
# on the trap path, in the task the trap interrupted.
add_test_suite(wakeup-context SOURCES suites/wakeup_context.c panic_fail.c WRAP
               tkmc_timer_handler)

# Which trap makes a task switch: the test-only link wrap of schedule() keeps
# the mcause of the trap that ran it.
add_test_suite(timer-switch SOURCES suites/timer_switch.c WRAP schedule)

# An application that uses task APIs only boots and runs; it has no test runner
# (the runner calls tk_cre_mbx()), so its ELF links only what the application
# refers to. The kernel modules it does not use must leave no symbol in that
# ELF. check_linked_symbols.cmake reads the symbols with llvm-nm, which has to
# come with the compiler: an unreadable ELF must fail the test, not pass it.
add_test_suite(
  minimal-app
  NO_RUNNER
  SOURCES
  suites/minimal_app.c
  suites/minimal_boot.S
  OUTPUT_REGEX
  "MINIMAL APP OK")
target_link_options(${PROJECT_NAME}-test-minimal-app.elf PRIVATE
                    LINKER:--entry=minimal_boot)

if(QEMU_EXECUTABLE)
  get_filename_component(compiler_dir "${CMAKE_C_COMPILER}" DIRECTORY)
  find_program(
    LLVM_NM llvm-nm
    HINTS "${compiler_dir}" "C:/Program Files/LLVM/bin"
    NO_CMAKE_FIND_ROOT_PATH)
  if(NOT LLVM_NM)
    message(
      FATAL_ERROR
        "llvm-nm not found. The tests minimal-app-symbols* read the symbols of "
        "the ELFs with it; put it in the directory of ${CMAKE_C_COMPILER} or "
        "pass -DLLVM_NM=<path>.")
  endif()

  # The symbols that the source file of an optional kernel module defines: its
  # API, its table and free list, and the private names that no other file
  # defines. An object file is linked whole, so one of them shows the module
  # linked. A ticket that makes another module optional adds its symbol list
  # here, to the list unused_module_symbols, which minimal-app-symbols reads.
  set(unused_module_symbols "")

  # The initializers (tkmc_init_*) are not listed: kernel/start.c defines an
  # empty weak one for each module, so an ELF has the name whether or not the
  # module is linked, as a local symbol under LTO.

  # kernel/event_flag.c
  list(
    APPEND
    unused_module_symbols
    tk_cre_flg
    tk_del_flg
    tk_ref_flg
    tk_set_flg
    tk_clr_flg
    tk_wai_flg
    tkmc_flgcbs
    tkmc_free_flgcb
    check_ptn)

  # kernel/mailbox.c
  list(
    APPEND
    unused_module_symbols
    tk_cre_mbx
    tk_del_mbx
    tk_snd_mbx
    tk_rcv_mbx
    tk_ref_mbx
    tkmc_mbxcbs
    tkmc_free_mbxcb
    insert_msg_fifo
    insert_msg_pri
    make_waiter_ready
    msg_from_link
    msg_link
    pop_waiting_receiver)

  # kernel/semaphore.c
  set(semaphore_symbols
      tk_cre_sem
      tk_del_sem
      tk_ref_sem
      tk_sig_sem
      tk_wai_sem
      tkmc_semcbs
      tkmc_free_semcb)
  list(APPEND unused_module_symbols ${semaphore_symbols})

  # kernel/message_buffer.c
  set(message_buffer_symbols
      tk_cre_mbf
      tk_del_mbf
      tk_rcv_mbf
      tk_ref_mbf
      tk_snd_mbf
      tkmc_mbfcbs
      tkmc_free_mbfcb
      copy_bytes
      fits
      may_send_at_once
      release_all
      ring_get
      ring_peek_size
      ring_put
      ring_read
      ring_write
      wait_to_receive)
  list(APPEND unused_module_symbols ${message_buffer_symbols})

  # kernel/mutex.c
  set(mutex_symbols
      tk_cre_mtx
      tk_del_mtx
      tk_loc_mtx
      tk_ref_mtx
      tk_unl_mtx
      tkmc_mtxcbs
      tkmc_free_mtxcb
      has_ceiling
      inherited_holder
      inherits
      lock
      unlock
      update_priority
      waits_by_priority)
  list(APPEND unused_module_symbols ${mutex_symbols})

  # kernel/cyclic.c
  list(
    APPEND
    unused_module_symbols
    tk_cre_cyc
    tk_del_cyc
    tk_ref_cyc
    tk_sta_cyc
    tk_stp_cyc
    tkmc_cyccbs
    call_handler
    call_handler_as_isr
    first_time_after)

  # kernel/alarm.c (its call_handler and call_handler_as_isr have the names of
  # the two above)
  list(
    APPEND
    unused_module_symbols
    tk_cre_alm
    tk_del_alm
    tk_ref_alm
    tk_sta_alm
    tk_stp_alm
    tkmc_almcbs)

  # kernel/ptimer.c
  set(ptimer_symbols
      StartPhysicalTimer
      StopPhysicalTimer
      GetPhysicalTimerCount
      DefinePhysicalTimerHandler
      GetPhysicalTimerConfig
      count_at
      end_period
      is_ptmrno
      read_time
      remainder_of
      request_at
      quiet
      s_timers)
  list(APPEND unused_module_symbols ${ptimer_symbols})

  # kernel/task_event.c
  list(APPEND unused_module_symbols tk_sig_tev tk_wai_tev)

  # kernel/task_exception.c
  list(
    APPEND
    unused_module_symbols
    tk_def_tex
    tk_ena_tex
    tk_dis_tex
    tk_ref_tex
    tk_ras_tex
    tk_end_tex
    tkmc_tex_restore
    tkmc_tex_run)

  # kernel/subsystem.c
  list(
    APPEND
    unused_module_symbols
    tk_def_ssy
    tk_evt_ssy
    tk_ref_ssy
    tkmc_ssycbs
    call_order_key
    call_all_event_functions)

  # kernel/micro_wait.c
  list(APPEND unused_module_symbols WaitUsec WaitNsec)

  # kernel/cache.c
  list(APPEND unused_module_symbols SetCacheMode ControlCache)

  # kernel/power.c
  list(APPEND unused_module_symbols tk_set_pow)

  # kernel/sysconf.c
  list(APPEND unused_module_symbols tk_get_cfn tk_get_cfs)

  # kernel/fastlock.c and kernel/fastmlock.c
  list(
    APPEND
    unused_module_symbols
    CreateLock
    DeleteLock
    Lock
    Unlock
    CreateMLock
    DeleteMLock
    MLock
    MLockTmo
    MLockTmo_u
    MUnlock)

  # kernel/kmalloc.c
  list(APPEND unused_module_symbols Kmalloc Kcalloc Krealloc Kfree)

  # kernel/device.c
  list(
    APPEND
    unused_module_symbols
    tk_def_dev
    tk_ref_idv
    tk_get_dev
    tk_ref_dev
    tk_oref_dev
    tk_lst_dev
    tkmc_devcbs
    tkmc_devlock
    tkmc_opncbs
    tkmc_split_device_name)

  # kernel/deviceio.c
  list(
    APPEND
    unused_module_symbols
    tk_opn_dev
    tk_cls_dev
    tk_rea_dev
    tk_srea_dev
    tk_wri_dev
    tk_swri_dev
    tk_wai_dev
    tk_rea_dev_du
    tk_srea_dev_d
    tk_wri_dev_du
    tk_swri_dev_d
    tk_wai_dev_u
    tk_sus_dev
    tk_evt_dev
    tkmc_reqcbs
    tkmc_dissus_count)

  # kernel/regops.c
  list(APPEND unused_module_symbols tk_get_reg tk_set_reg td_get_reg td_set_reg)

  # kernel/fpu_regops.c
  if(TKERNEL_SUPPORT_FPU)
    list(APPEND unused_module_symbols tk_get_cpr tk_set_cpr)
    set(fpu_control "fpu-switch|tk_get_cpr\\;tk_set_cpr")
  endif()

  # The ID lists of the debugger support, td_lst_*(), each in the file of the
  # objects it lists. td_lst_tsk is not listed: task.c is always linked, and a
  # debug build keeps all of it.
  list(
    APPEND
    unused_module_symbols
    td_lst_sem
    td_lst_flg
    td_lst_mbx
    td_lst_mtx
    td_lst_mbf
    td_lst_mpf
    td_lst_mpl
    td_lst_cyc
    td_lst_alm
    td_lst_ssy)

  # The state calls of the debugger support, td_ref_*(), likewise. td_ref_tsk is
  # not listed for the same reason as td_lst_tsk.
  list(
    APPEND
    unused_module_symbols
    td_ref_tex
    td_ref_sem
    td_ref_flg
    td_ref_mbx
    td_ref_mtx
    td_ref_mbf
    td_ref_mpf
    td_ref_mpl
    td_ref_cyc
    td_ref_cyc_u
    td_ref_alm
    td_ref_alm_u
    td_ref_sys
    td_ref_ssy)

  # The queue calls of the debugger support, td_*_que(), likewise. td_rdy_que is
  # not listed for the same reason as td_lst_tsk.
  list(
    APPEND
    unused_module_symbols
    td_sem_que
    td_flg_que
    td_mbx_que
    td_mtx_que
    td_smbf_que
    td_rmbf_que
    td_mpf_que
    td_mpl_que)

  # DS object names live in dsname.c and td_hok_svc() in svc_hook_api.c.
  # td_hok_dsp() is in task.c, which is always linked; td_hok_int() is listed
  # with the interrupt management module below.
  list(APPEND unused_module_symbols td_ref_dsname td_set_dsname td_hok_svc)

  # kernel/fixed_memory_pool.c
  set(fixed_memory_pool_symbols
      tk_cre_mpf
      tk_del_mpf
      tk_get_mpf
      tk_ref_mpf
      tk_rel_mpf
      tkmc_mpfcbs
      tkmc_free_mpfcb)
  list(APPEND unused_module_symbols ${fixed_memory_pool_symbols})

  # kernel/variable_memory_pool.c
  set(variable_memory_pool_symbols
      tk_cre_mpl
      tk_del_mpl
      tk_get_mpl
      tk_ref_mpl
      tk_rel_mpl
      tkmc_mplcbs
      tkmc_free_mplcb
      tkmc_mpl_max_block
      tkmc_mpl_make
      tkmc_mpl_take
      tkmc_mpl_give
      tkmc_mpl_trim
      tkmc_mpl_count
      area_size_for
      find_free_area
      first_area
      next_area
      use_area
      would_be_first)
  list(APPEND unused_module_symbols ${variable_memory_pool_symbols})

  # Both pool modules have a static can_hold_pool(). It is in neither list
  # above: the ELF of one pool module defines it, so the independence check of
  # that module would fail on the name of the other.
  list(APPEND unused_module_symbols can_hold_pool)

  # kernel/intctl.c with the header of its interrupt controller
  # (kernel/intctl_plic.h), and tk_ret_int of kernel/asm/rv32/ret_int.S, which
  # refers to it. The hooks that start.S calls (tkmc_prepare_external_interrupt,
  # tkmc_finish_external_interrupt and tkmc_invalid_ret_int) are listed: start.S
  # defines a weak default of each, which has the type W in the ELF even under
  # LTO, and the checker ignores weak symbols.
  set(intctl_symbols
      tk_def_int
      td_hok_int
      EnableInt
      DisableInt
      CheckInt
      ClearInt
      EndOfInt
      SetCtrlIntLevel
      GetCtrlIntLevel
      tkmc_active_interrupt_context
      tkmc_prepare_external_interrupt
      tkmc_finish_external_interrupt
      tkmc_invalid_ret_int
      tk_ret_int
      tkmc_ret_int_from_sp
      tkmc_complete_external_interrupt
      enable_at_level
      enter_handler
      init_controller
      is_enabled
      is_intno
      leave_interrupt
      s_handlers
      set_enabled
      take_interrupt)
  list(APPEND unused_module_symbols ${intctl_symbols})

  # The hooks that task.c, timer.c and start.c call into these modules
  # (tkmc_sem_serve_waiters, tkmc_mbf_send_waiting_messages,
  # tkmc_mpl_serve_waiters, tkmc_mtx_*, tkmc_run_cyclic_handlers,
  # tkmc_run_alarm_handlers and tkmc_resume_frame) are not listed, for the
  # reason the initializers are not: task.c and timer.c define a weak default of
  # each.

  # The ELFs are built by the normal build and these tests only read them, so
  # they take no RESOURCE_LOCK (that is for tests that run Ninja in the tree).
  add_test(
    NAME minimal-app-symbols
    COMMAND
      ${CMAKE_COMMAND}
      -DELF=$<TARGET_FILE:${PROJECT_NAME}-test-minimal-app.elf> -DNM=${LLVM_NM}
      -DMODE=absent "-DSYMBOLS=${unused_module_symbols}" -DREQUIRED=tk_cre_tsk
      -P ${CMAKE_CURRENT_SOURCE_DIR}/check_linked_symbols.cmake)
  # The control: the event-flag suite uses event flags and the runner uses
  # mailboxes, so these symbols are defined in its ELF. It shows that the absent
  # check above can see them, so that its pass is not a vacuous one.
  add_test(
    NAME minimal-app-symbols-control
    COMMAND
      ${CMAKE_COMMAND} -DELF=$<TARGET_FILE:${PROJECT_NAME}-test-event-flag.elf>
      -DNM=${LLVM_NM} -DMODE=present
      "-DSYMBOLS=tk_cre_flg;tkmc_flgcbs;tkmc_mbxcbs" -DREQUIRED=tk_cre_tsk -P
      ${CMAKE_CURRENT_SOURCE_DIR}/check_linked_symbols.cmake)
  # The same control for each module that the suite above does not link: the
  # suite of the module has the module's API in its ELF, and its table if it has
  # one.
  foreach(
    control IN
    ITEMS
      "semaphore|tk_cre_sem;tkmc_semcbs"
      "message-buffer|tk_cre_mbf;tkmc_mbfcbs"
      "mutex|tk_cre_mtx;tkmc_mtxcbs"
      "cyclic|tk_cre_cyc;tkmc_cyccbs"
      "alarm|tk_cre_alm;tkmc_almcbs"
      "ptimer|StartPhysicalTimer;StopPhysicalTimer;GetPhysicalTimerCount;DefinePhysicalTimerHandler;GetPhysicalTimerConfig;s_timers"
      "task-event|tk_sig_tev;tk_wai_tev"
      "task-exception|tk_def_tex;tk_ras_tex;tkmc_tex_run"
      "subsystem|tk_def_ssy;tk_evt_ssy;tk_ref_ssy;tkmc_ssycbs"
      "micro-wait|WaitUsec;WaitNsec"
      "cache|SetCacheMode;ControlCache"
      "power|tk_set_pow"
      "sysconf|tk_get_cfn;tk_get_cfs"
      "fastlock|CreateLock;DeleteLock;Lock;Unlock;CreateMLock;DeleteMLock;MLock;MLockTmo;MLockTmo_u;MUnlock"
      "kmalloc|Kmalloc;Kcalloc;Krealloc;Kfree"
      "device|tk_def_dev;tk_ref_idv;tk_get_dev;tk_ref_dev;tk_oref_dev;tk_lst_dev;tkmc_devcbs"
      "deviceio|tk_opn_dev;tk_cls_dev;tk_rea_dev;tk_srea_dev;tk_wri_dev;tk_swri_dev;tk_wai_dev;tk_rea_dev_du;tk_srea_dev_d;tk_wri_dev_du;tk_swri_dev_d;tk_wai_dev_u;tk_sus_dev;tk_evt_dev;tkmc_reqcbs;tkmc_dissus_count"
      "regops|tk_get_reg;tk_set_reg;td_get_reg;td_set_reg"
      "fixed-memory-pool|tk_cre_mpf;tkmc_mpfcbs"
      "variable-memory-pool|tk_cre_mpl;tkmc_mplcbs"
      "interrupt|tk_def_int;tkmc_prepare_external_interrupt;tkmc_active_interrupt_context"
      ${fpu_control})
    string(REPLACE "|" ";" control "${control}")
    list(GET control 0 control_suite)
    list(REMOVE_AT control 0)
    add_test(
      NAME minimal-app-symbols-control-${control_suite}
      COMMAND
        ${CMAKE_COMMAND}
        -DELF=$<TARGET_FILE:${PROJECT_NAME}-test-${control_suite}.elf>
        -DNM=${LLVM_NM} -DMODE=present "-DSYMBOLS=${control}"
        -DREQUIRED=tk_cre_tsk -P
        ${CMAKE_CURRENT_SOURCE_DIR}/check_linked_symbols.cmake)
  endforeach()
  # An application that uses one of these modules does not link the others, nor
  # the interrupt management module: the suite of a module calls the APIs of
  # that module only. (Every suite with the runner links mailboxes, so the
  # mailbox symbols are not checked here.)
  foreach(
    independence IN
    ITEMS
      "semaphore|message_buffer_symbols;mutex_symbols;fixed_memory_pool_symbols;variable_memory_pool_symbols;intctl_symbols"
      "message-buffer|semaphore_symbols;mutex_symbols;fixed_memory_pool_symbols;variable_memory_pool_symbols;intctl_symbols"
      "mutex|semaphore_symbols;message_buffer_symbols;fixed_memory_pool_symbols;variable_memory_pool_symbols;intctl_symbols"
      "fixed-memory-pool|semaphore_symbols;message_buffer_symbols;mutex_symbols;variable_memory_pool_symbols;intctl_symbols"
      "variable-memory-pool|semaphore_symbols;message_buffer_symbols;mutex_symbols;fixed_memory_pool_symbols;intctl_symbols"
  )
    string(REPLACE "|" ";" independence "${independence}")
    list(GET independence 0 independence_suite)
    list(REMOVE_AT independence 0)
    set(others "")
    foreach(list_name IN LISTS independence)
      list(APPEND others ${${list_name}})
    endforeach()
    add_test(
      NAME module-independence-${independence_suite}
      COMMAND
        ${CMAKE_COMMAND}
        -DELF=$<TARGET_FILE:${PROJECT_NAME}-test-${independence_suite}.elf>
        -DNM=${LLVM_NM} -DMODE=absent "-DSYMBOLS=${others}"
        -DREQUIRED=tk_cre_tsk -P
        ${CMAKE_CURRENT_SOURCE_DIR}/check_linked_symbols.cmake)
  endforeach()
  # The cost suites measure the timer handler against its budget, which has to
  # hold with the scan of the cyclic and alarm handler tables, so they link both
  # modules although they create no handler.
  foreach(cost_suite IN ITEMS mutex-cost mbf-cost timer-cost timer-cost-max)
    foreach(module IN ITEMS cyclic:tkmc_cyccbs alarm:tkmc_almcbs)
      string(REPLACE ":" ";" module "${module}")
      list(GET module 0 module_name)
      list(GET module 1 module_table)
      add_test(
        NAME cost-suite-links-${module_name}-${cost_suite}
        COMMAND
          ${CMAKE_COMMAND}
          -DELF=$<TARGET_FILE:${PROJECT_NAME}-test-${cost_suite}.elf>
          -DNM=${LLVM_NM} -DMODE=present -DSYMBOLS=${module_table}
          -DREQUIRED=tk_cre_tsk -P
          ${CMAKE_CURRENT_SOURCE_DIR}/check_linked_symbols.cmake)
    endforeach()
  endforeach()
endif()

# An application outside this build that takes the kernel in with
# add_subdirectory() and gives it a board of its own (test/consumer). It is a
# CMake project of its own, configured and built by these tests with the
# toolchain of this build, and run on QEMU like a suite. The tests depend on one
# another through a fixture, so a failed configure shows as one failed test and
# the rest are not run.
if(QEMU_EXECUTABLE)
  set(consumer_dir ${CMAKE_CURRENT_BINARY_DIR}/consumer)
  add_test(
    NAME consumer-configure
    COMMAND
      ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_SOURCE_DIR}/consumer -B
      ${consumer_dir} -G ${CMAKE_GENERATOR}
      -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
      -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE})
  add_test(NAME consumer-build COMMAND ${CMAKE_COMMAND} --build ${consumer_dir})
  add_test(NAME qemu-consumer COMMAND ${QEMU_EXECUTABLE} ${QEMU_RUN_ARGS}
                                      ${consumer_dir}/consumer.elf)
  set_tests_properties(consumer-configure PROPERTIES FIXTURES_SETUP
                                                     consumer-configured)
  set_tests_properties(
    consumer-build PROPERTIES FIXTURES_REQUIRED consumer-configured
                              FIXTURES_SETUP consumer-built)
  set_tests_properties(
    qemu-consumer
    PROPERTIES ${QEMU_TEST_PROPERTIES}
               FIXTURES_REQUIRED
               consumer-built
               PASS_REGULAR_EXPRESSION
               "CONSUMER OK"
               FAIL_REGULAR_EXPRESSION
               ":FAIL:")
  # The application calls td_ref_dsname(), which asks every kind of object for
  # its name. That must not link the tables of the kinds that the application
  # does not use.
  add_test(
    NAME consumer-symbols
    COMMAND
      ${CMAKE_COMMAND} -DELF=${consumer_dir}/consumer.elf -DNM=${LLVM_NM}
      -DMODE=absent
      "-DSYMBOLS=tkmc_semcbs;tkmc_flgcbs;tkmc_mbxcbs;tkmc_mtxcbs;tkmc_mbfcbs;tkmc_mpfcbs;tkmc_mplcbs;tkmc_almcbs"
      "-DREQUIRED=td_ref_dsname;tkmc_cyccbs" -P
      ${CMAKE_CURRENT_SOURCE_DIR}/check_linked_symbols.cmake)
  set_tests_properties(consumer-symbols PROPERTIES FIXTURES_REQUIRED
                                                   consumer-built)
endif()

# The tests below configure projects of their own, which do not differ with the
# FPU: the presets without it run them.
if(TKERNEL_SUPPORT_FPU)
  return()
endif()

# An RV64 build leaves them out too:
#
# * xh3irq-model and pico2w-*: Xh3irq and the RP2350 exist with RV32 cores only.
# * no-plic: the only board without a PLIC is the Pico 2 W.
# * taskballs, hoshifuri and lwip: the example programs are for RV32.
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "riscv64")
  return()
endif()

# The kernel on the two kinds of board without a PLIC (test/pico2w-kernel),
# built like the consumer, with the options of this build's preset: the
# Raspberry Pi Pico 2 W, whose interrupt controller is Xh3irq, and QEMU virt
# with the PLIC left out of the board header, which has none. For both an
# application that uses what every board supports must link. One that refers to
# every API of the interrupt management must link for the Pico 2 W, and must not
# for the board without a controller, for each of these APIs. The first
# application also runs on the QEMU board. A third build has the suites for
# Xh3irq, for QEMU virt with a model of it. The tests that run no QEMU are
# registered only with the QEMU tests, for the reason given at word-access-tbaa.
function(add_no_plic_build name)
  set(build_dir ${CMAKE_CURRENT_BINARY_DIR}/${name})
  add_test(
    NAME ${name}-configure
    COMMAND
      ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_SOURCE_DIR}/pico2w-kernel -B
      ${build_dir} -G ${CMAKE_GENERATOR}
      -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
      -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
      -DTKERNEL_CHECK_CONST=${TKERNEL_CHECK_CONST}
      -DTKERNEL_CHECK_ISR_STACK=${TKERNEL_CHECK_ISR_STACK}
      -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=${CMAKE_INTERPROCEDURAL_OPTIMIZATION}
      -DCMAKE_COMPILE_WARNING_AS_ERROR=${CMAKE_COMPILE_WARNING_AS_ERROR}
      ${ARGN})
  add_test(NAME ${name}-build COMMAND ${CMAKE_COMMAND} --build ${build_dir})
  set_tests_properties(${name}-configure PROPERTIES FIXTURES_SETUP
                                                    ${name}-configured)
  set_tests_properties(
    ${name}-build PROPERTIES FIXTURES_REQUIRED ${name}-configured
                             FIXTURES_SETUP ${name}-built)
endfunction()
if(QEMU_EXECUTABLE)
  # The UF2 files of the suites need uv, and there are none without it.
  find_program(UV uv)
  if(UV)
    set(uv_option -DUV=${UV})
  endif()
  add_no_plic_build(pico2w-kernel ${uv_option}
                    -DFETCHCONTENT_SOURCE_DIR_UNITY=${unity_SOURCE_DIR})
  add_no_plic_build(no-plic -DNO_PLIC_ON_QEMU=ON
                    -DFETCHCONTENT_SOURCE_DIR_UNITY=${unity_SOURCE_DIR})
  add_no_plic_build(xh3irq-model -DXH3IRQ_ON_QEMU=ON
                    -DFETCHCONTENT_SOURCE_DIR_UNITY=${unity_SOURCE_DIR})
  # tk_ret_int() is there on every board, but the function it goes to is not.
  set(unavailable
      tkmc_ret_int_from_sp
      SetCtrlIntLevel
      GetCtrlIntLevel
      tk_def_int
      EnableInt
      DisableInt
      CheckInt
      ClearInt
      EndOfInt
      StartPhysicalTimer
      StopPhysicalTimer
      GetPhysicalTimerCount
      DefinePhysicalTimerHandler
      GetPhysicalTimerConfig)
  add_test(
    NAME no-plic-unavailable
    COMMAND
      ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}/no-plic
      -DTARGET=unavailable.elf "-DSYMBOLS=${unavailable}" -P
      ${CMAKE_CURRENT_SOURCE_DIR}/check_undefined_symbols.cmake)
  set_tests_properties(no-plic-unavailable PROPERTIES FIXTURES_REQUIRED
                                                      no-plic-built)
  add_test(NAME qemu-no-plic
           COMMAND ${QEMU_EXECUTABLE} ${QEMU_RUN_ARGS}
                   ${CMAKE_CURRENT_BINARY_DIR}/no-plic/app.elf)
  set_tests_properties(
    qemu-no-plic
    PROPERTIES ${QEMU_TEST_PROPERTIES}
               FIXTURES_REQUIRED
               no-plic-built
               PASS_REGULAR_EXPRESSION
               "NO PLIC APP OK"
               FAIL_REGULAR_EXPRESSION
               ":FAIL:")
  # The suite for the Pico 2 W on a model of Xh3irq, whose interrupts come from
  # the RTC on the clock of mtime. Not on the host clock: there the RTC of QEMU
  # is up to milliseconds late, and the suite has limits of 1 ms and 2 ms. Every
  # access to the model costs guest time, and from a shift of 7 on it costs more
  # than the limits allow in a debug build.
  if(QEMU_ICOUNT_SHIFT MATCHES "^[0-6]$")
    foreach(suite_and_count "xh3irq;33" "xh3irq-depth;5")
      list(GET suite_and_count 0 suite)
      list(GET suite_and_count 1 count)
      add_test(NAME qemu-${suite}
               COMMAND ${QEMU_EXECUTABLE} -rtc clock=vm ${QEMU_RUN_ARGS}
                       ${CMAKE_CURRENT_BINARY_DIR}/xh3irq-model/${suite}.elf)
      set_tests_properties(
        qemu-${suite}
        PROPERTIES ${QEMU_TEST_PROPERTIES}
                   FIXTURES_REQUIRED
                   xh3irq-model-built
                   PASS_REGULAR_EXPRESSION
                   "${count} Tests 0 Failures 0 Ignored"
                   FAIL_REGULAR_EXPRESSION
                   ":FAIL:")
    endforeach()
  else()
    message(STATUS "qemu-xh3irq and qemu-xh3irq-depth: not run, they need "
                   "QEMU_ICOUNT_SHIFT to be from 0 to 6")
  endif()
  # The program for the Pico 2 W (examples/pico2w-tasks) on this board: the log
  # that a run on the hardware is judged by. The disturbed program must count a
  # late first wake, a late later one, a sleep that did not time out and each
  # wake without work, keep the count, and report a trap. What was typed comes
  # back after a line, at most 32 bytes at a time, and in the disturbed program
  # nothing was typed.
  set(eol "[\r\n]+")
  set(work "work=\\+[1-9][0-9]*")
  string(
    CONCAT tasks_log
           "tsukumo pico2w tasks${eol}"
           "task=hi seq=1 t=1000 wakes=20 ${work} bad=0${eol}"
           "rx=0123456789abcdefghijklmnopqrstuv${eol}"
           "task=hi seq=2 t=2000 wakes=40 ${work} bad=0${eol}"
           "rx=wxyzABCD${eol}"
           "task=hi seq=3 t=3000 wakes=60 ${work} bad=0${eol}")
  string(
    CONCAT disturbed_log
           "seq=1 t=1060 wakes=20 ${work} bad=1${eol}"
           "task=hi seq=2 t=2120 wakes=40 ${work} bad=2${eol}"
           "task=hi seq=3 t=3120 wakes=60 ${work} bad=3${eol}"
           "task=hi seq=4 t=4120 wakes=80 work=\\+0 bad=23${eol}"
           "trap mcause=0x00000002 mepc=0x8[0-9a-f]+ mtval=0x")
  foreach(program IN ITEMS tasks tasks-disturbed tasks-register-error
                           tasks-open-error)
    add_test(NAME qemu-pico2w-${program}
             COMMAND ${QEMU_EXECUTABLE} ${QEMU_RUN_ARGS}
                     ${CMAKE_CURRENT_BINARY_DIR}/no-plic/${program}.elf)
    set_tests_properties(
      qemu-pico2w-${program} PROPERTIES ${QEMU_TEST_PROPERTIES}
                                        FIXTURES_REQUIRED no-plic-built)
  endforeach()
  set_tests_properties(qemu-pico2w-tasks PROPERTIES PASS_REGULAR_EXPRESSION
                                                    "${tasks_log}")
  set_tests_properties(qemu-pico2w-tasks-disturbed
                       PROPERTIES PASS_REGULAR_EXPRESSION "${disturbed_log}")
  set_tests_properties(
    qemu-pico2w-tasks-register-error
    PROPERTIES PASS_REGULAR_EXPRESSION
               "^serial port not registered error=0xffde0000${eol}")
  set_tests_properties(
    qemu-pico2w-tasks-open-error
    PROPERTIES PASS_REGULAR_EXPRESSION
               "^serial port not opened error=0xffc70000${eol}")
  # The kernel suites for the Pico 2 W in one image, without those that need the
  # RP2350, judged by the script that judges a run on the hardware. Its suite
  # idle-halt reads minstret, so it has the condition of ICOUNT_ONLY.
  if(UV
     AND QEMU_ICOUNT_SHIFT MATCHES "^[0-9]+$"
     AND QEMU_ICOUNT_SHIFT LESS_EQUAL 8)
    add_test(
      NAME qemu-pico2w-regression
      COMMAND
        ${UV} run --offline --no-project
        ${CMAKE_CURRENT_SOURCE_DIR}/pico2w-kernel/run_regression.py --elf
        ${CMAKE_CURRENT_BINARY_DIR}/no-plic/regression.elf --run
        ${QEMU_EXECUTABLE} ${QEMU_RUN_ARGS}
        ${CMAKE_CURRENT_BINARY_DIR}/no-plic/regression.elf)
    set_tests_properties(
      qemu-pico2w-regression PROPERTIES ${QEMU_TEST_PROPERTIES}
                                        FIXTURES_REQUIRED no-plic-built)
  else()
    message(WARNING "qemu-pico2w-regression: not run, it needs uv and "
                    "QEMU_ICOUNT_SHIFT to be a number of 8 or less")
  endif()
endif()

# The program for the Raspberry Pi Pico 2 W (examples/pico2w-tasks), built like
# the consumer, with the options of this build's preset. No QEMU runs it: it
# needs the RP2350, so the test checks the UF2 file the build makes against what
# the boot ROM requires (tools/check_image.py). The SRAM and Flash image tests
# each use their own configure and build fixtures.
find_program(UV uv)
if(UV)
  set(pico2w_example_dir ${PROJECT_SOURCE_DIR}/examples/pico2w-tasks)
  function(add_pico2w_image name)
    if(ARGC GREATER 1)
      set(boot_option -DPICO2W_BOOT=${ARGV1})
      set(checker_option --boot ${ARGV1})
    endif()
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/${name})
    add_test(
      NAME ${name}-configure
      COMMAND
        ${CMAKE_COMMAND} -S ${pico2w_example_dir} -B ${dir} -G
        ${CMAKE_GENERATOR} -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
        -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} -DUV=${UV} ${boot_option}
        -DTKERNEL_CHECK_CONST=${TKERNEL_CHECK_CONST}
        -DTKERNEL_CHECK_ISR_STACK=${TKERNEL_CHECK_ISR_STACK}
        -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=${CMAKE_INTERPROCEDURAL_OPTIMIZATION}
        -DCMAKE_COMPILE_WARNING_AS_ERROR=${CMAKE_COMPILE_WARNING_AS_ERROR})
    add_test(NAME ${name}-build COMMAND ${CMAKE_COMMAND} --build ${dir})
    add_test(
      NAME ${name}-image
      COMMAND
        ${UV} run --offline --no-project
        ${pico2w_example_dir}/tools/check_image.py ${checker_option}
        ${dir}/pico2w-tasks.elf ${dir}/pico2w-tasks.uf2)
    set_tests_properties(${name}-configure PROPERTIES FIXTURES_SETUP
                                                      ${name}-configured)
    set_tests_properties(
      ${name}-build PROPERTIES FIXTURES_REQUIRED ${name}-configured
                               FIXTURES_SETUP ${name}-built)
    set_tests_properties(${name}-image PROPERTIES FIXTURES_REQUIRED
                                                  ${name}-built)
  endfunction()

  # The images of suites that run on the board (test/pico2w-kernel).
  if(QEMU_EXECUTABLE)
    foreach(suite IN ITEMS xh3irq xh3irq-depth ptimer regression)
      set(image ${CMAKE_CURRENT_BINARY_DIR}/pico2w-kernel/${suite})
      add_test(
        NAME pico2w-${suite}-image
        COMMAND
          ${UV} run --offline --no-project
          ${pico2w_example_dir}/tools/check_image.py ${image}.elf ${image}.uf2)
      set_tests_properties(pico2w-${suite}-image PROPERTIES FIXTURES_REQUIRED
                                                            pico2w-kernel-built)
    endforeach()
  endif()

  add_pico2w_image(pico2w-tasks)
  add_pico2w_image(pico2w-tasks-flash flash)
else()
  message(
    WARNING "uv not found: the Pico 2 W program is not built by the tests.")
endif()

# The graphics demo (examples/taskballs), built like the consumer and played on
# QEMU with the ramfb display by its test/play.py, which checks the screen and
# the move rates. The rates are real-time rates, so the play runs on the host
# clock, carries the host-clock label and runs alone, like the other host-clock
# tests. The demo is built with the options of this build's preset (constness
# check, interrupt stack check, LTO, warnings as errors), so that each preset
# checks it as it checks the suites.
if(QEMU_EXECUTABLE)
  set(taskballs_example_dir ${CMAKE_CURRENT_SOURCE_DIR}/../examples/taskballs)
  set(taskballs_dir ${CMAKE_CURRENT_BINARY_DIR}/taskballs)
  add_test(
    NAME taskballs-configure
    COMMAND
      ${CMAKE_COMMAND} -S ${taskballs_example_dir} -B ${taskballs_dir} -G
      ${CMAKE_GENERATOR} -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
      -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
      -DTKERNEL_CHECK_CONST=${TKERNEL_CHECK_CONST}
      -DTKERNEL_CHECK_ISR_STACK=${TKERNEL_CHECK_ISR_STACK}
      -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=${CMAKE_INTERPROCEDURAL_OPTIMIZATION}
      -DCMAKE_COMPILE_WARNING_AS_ERROR=${CMAKE_COMPILE_WARNING_AS_ERROR})
  add_test(NAME taskballs-build COMMAND ${CMAKE_COMMAND} --build
                                        ${taskballs_dir})
  add_test(
    NAME taskballs-play
    COMMAND ${Python3_EXECUTABLE} ${taskballs_example_dir}/test/play.py
            ${QEMU_EXECUTABLE} ${taskballs_dir}/taskballs.elf ${taskballs_dir})
  set_tests_properties(taskballs-configure PROPERTIES FIXTURES_SETUP
                                                      taskballs-configured)
  set_tests_properties(
    taskballs-build PROPERTIES FIXTURES_REQUIRED taskballs-configured
                               FIXTURES_SETUP taskballs-built)
  set_tests_properties(
    taskballs-play
    PROPERTIES FIXTURES_REQUIRED
               taskballs-built
               TIMEOUT
               90
               RUN_SERIAL
               TRUE
               LABELS
               host-clock)
endif()

# The example game (examples/hoshifuri), built like the consumer and played on
# QEMU with scripted keyboard input by its test/play.cmake. The play runs on the
# host clock (the game reads the RTC), so it carries the host-clock label and
# runs alone, like the other host-clock tests. The game is built with the
# options of this build's preset (constness check, interrupt stack check, LTO,
# warnings as errors), so that each preset checks it as it checks the suites.
if(QEMU_EXECUTABLE)
  set(hoshifuri_example_dir ${CMAKE_CURRENT_SOURCE_DIR}/../examples/hoshifuri)
  set(hoshifuri_dir ${CMAKE_CURRENT_BINARY_DIR}/hoshifuri)
  add_test(
    NAME hoshifuri-configure
    COMMAND
      ${CMAKE_COMMAND} -S ${hoshifuri_example_dir} -B ${hoshifuri_dir} -G
      ${CMAKE_GENERATOR} -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
      -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
      -DTKERNEL_CHECK_CONST=${TKERNEL_CHECK_CONST}
      -DTKERNEL_CHECK_ISR_STACK=${TKERNEL_CHECK_ISR_STACK}
      -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=${CMAKE_INTERPROCEDURAL_OPTIMIZATION}
      -DCMAKE_COMPILE_WARNING_AS_ERROR=${CMAKE_COMPILE_WARNING_AS_ERROR})
  add_test(NAME hoshifuri-build COMMAND ${CMAKE_COMMAND} --build
                                        ${hoshifuri_dir})
  add_test(
    NAME hoshifuri-quit-from-title
    COMMAND
      ${CMAKE_COMMAND} -DQEMU=${QEMU_EXECUTABLE}
      -DELF=${hoshifuri_dir}/hoshifuri.elf -DKEYS=q
      -DINPUT=${hoshifuri_dir}/quit-keys.txt -P
      ${hoshifuri_example_dir}/test/play.cmake)
  set_tests_properties(hoshifuri-configure PROPERTIES FIXTURES_SETUP
                                                      hoshifuri-configured)
  set_tests_properties(
    hoshifuri-build PROPERTIES FIXTURES_REQUIRED hoshifuri-configured
                               FIXTURES_SETUP hoshifuri-built)
  set_tests_properties(
    hoshifuri-quit-from-title
    PROPERTIES FIXTURES_REQUIRED
               hoshifuri-built
               TIMEOUT
               30
               RUN_SERIAL
               TRUE
               LABELS
               host-clock)
endif()

# The lwIP example (examples/lwip), built like the consumer and run on QEMU with
# user-mode networking by test/echo.py of the example. lwIP is not part of this
# repository: the tests exist only if LWIP_DIR names a clone of it (and QEMU is
# found, which also finds Python for the script). The run is in real time (a
# network has no instruction counter), so it takes the host clock and runs
# alone, like the tests that carry the host-clock label.
set(LWIP_DIR
    ""
    CACHE PATH
          "A clone of lwIP: with it, the lwip-* tests of examples/lwip run")
if(LWIP_DIR AND NOT QEMU_EXECUTABLE)
  message(WARNING "LWIP_DIR is set, but QEMU is not found: no lwip-* tests.")
endif()
if(QEMU_EXECUTABLE AND LWIP_DIR)
  set(lwip_example_dir ${CMAKE_CURRENT_SOURCE_DIR}/../examples/lwip)
  set(lwip_dir ${CMAKE_CURRENT_BINARY_DIR}/lwip)
  add_test(
    NAME lwip-configure
    COMMAND
      ${CMAKE_COMMAND} -S ${lwip_example_dir} -B ${lwip_dir} -G
      ${CMAKE_GENERATOR} -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
      -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} -DLWIP_DIR=${LWIP_DIR})
  add_test(NAME lwip-build COMMAND ${CMAKE_COMMAND} --build ${lwip_dir})
  add_test(NAME qemu-lwip
           COMMAND ${Python3_EXECUTABLE} ${lwip_example_dir}/test/echo.py
                   ${QEMU_EXECUTABLE} ${lwip_dir}/lwip.elf)
  set_tests_properties(lwip-configure PROPERTIES FIXTURES_SETUP lwip-configured)
  set_tests_properties(lwip-build PROPERTIES FIXTURES_REQUIRED lwip-configured
                                             FIXTURES_SETUP lwip-built)
  set_tests_properties(
    qemu-lwip
    PROPERTIES FIXTURES_REQUIRED
               lwip-built
               RUN_SERIAL
               TRUE
               TIMEOUT
               90
               LABELS
               host-clock
               FAIL_REGULAR_EXPRESSION
               ":FAIL:")
endif()
