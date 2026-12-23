# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# PC unit tests of the HOSHIFURI modules that know nothing of the kernel: the
# game rules, the key decoder, the renderer and the time formatting. Each module
# has its own test executable and ctest. The PC build of test/host has already
# made Unity available and generated tk/typedef.h in this build directory.

set(HOSHIFURI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)
# The same sanitizers as test/host, whose variable is not visible here.
set(HOST_SANITIZE -fsanitize=address,undefined -fno-sanitize-recover=all)

# The module each test covers, and the other modules it needs.
set(hoshifuri_game_sources ${HOSHIFURI_DIR}/game.c)
set(hoshifuri_keys_sources ${HOSHIFURI_DIR}/keys.c)
set(hoshifuri_render_sources ${HOSHIFURI_DIR}/render.c)
set(hoshifuri_timefmt_sources ${HOSHIFURI_DIR}/timefmt.c)

foreach(module game keys render timefmt)
  set(exe hoshifuri-${module}-tests)
  add_executable(${exe} test_${module}.c ${hoshifuri_${module}_sources})
  target_include_directories(
    ${exe} PRIVATE ${HOSHIFURI_DIR} ${PROJECT_SOURCE_DIR}/include
                   ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${exe} PRIVATE unity::framework)
  target_compile_features(${exe} PRIVATE c_std_11)
  target_compile_options(${exe} PRIVATE ${HOST_SANITIZE} -g
                                        -Wno-macro-redefined)
  target_link_options(${exe} PRIVATE ${HOST_SANITIZE})
  add_test(NAME ${exe} COMMAND ${exe})
endforeach()

# On Windows the AddressSanitizer runtime is a DLL next to the compiler's
# libraries, which is not on PATH (as in test/host, whose variables are not
# visible here).
if(WIN32)
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} -print-resource-dir
    OUTPUT_VARIABLE clang_resource_dir
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  foreach(module game keys render timefmt)
    set_tests_properties(
      hoshifuri-${module}-tests
      PROPERTIES ENVIRONMENT_MODIFICATION
                 "PATH=path_list_prepend:${clang_resource_dir}/lib/windows")
  endforeach()
endif()
