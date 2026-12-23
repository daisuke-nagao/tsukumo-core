# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# PC unit tests of the TASKBALLS modules that know nothing of the kernel: the
# ball motion and the drawing. The PC build of test/host has already made Unity
# available and generated tk/typedef.h in this build directory.

set(TASKBALLS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/..)
# The same sanitizers as test/host, whose variable is not visible here.
set(HOST_SANITIZE -fsanitize=address,undefined -fno-sanitize-recover=all)

if(WIN32)
  # The AddressSanitizer runtime is a DLL next to the compiler's libraries,
  # which is not on PATH (as in test/host).
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} -print-resource-dir
    OUTPUT_VARIABLE clang_resource_dir
    OUTPUT_STRIP_TRAILING_WHITESPACE)
endif()

foreach(module ball draw)
  set(exe taskballs-${module}-tests)
  add_executable(${exe} test_${module}.c ${TASKBALLS_DIR}/${module}.c)
  target_include_directories(
    ${exe} PRIVATE ${TASKBALLS_DIR} ${PROJECT_SOURCE_DIR}/include
                   ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${exe} PRIVATE unity::framework)
  target_compile_features(${exe} PRIVATE c_std_11)
  target_compile_options(${exe} PRIVATE ${HOST_SANITIZE} -g
                                        -Wno-macro-redefined)
  target_link_options(${exe} PRIVATE ${HOST_SANITIZE})
  add_test(NAME ${exe} COMMAND ${exe})
  if(WIN32)
    set_tests_properties(
      ${exe}
      PROPERTIES ENVIRONMENT_MODIFICATION
                 "PATH=path_list_prepend:${clang_resource_dir}/lib/windows")
  endif()
endforeach()
