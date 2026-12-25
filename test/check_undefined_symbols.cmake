# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Builds a target that must fail to link, and checks that the symbols the linker
# reports as undefined are exactly the expected ones. The failure alone would
# prove nothing: a compile error or a missing linker script fails too.
#
# Usage: cmake -DBUILD_DIR=<dir> -DTARGET=<target> -DSYMBOLS=<;-list> -P
# check_undefined_symbols.cmake

cmake_minimum_required(VERSION 3.22)

foreach(var BUILD_DIR TARGET SYMBOLS)
  if(NOT ${var})
    message(FATAL_ERROR "check_undefined_symbols: ${var} is not set")
  endif()
endforeach()

execute_process(
  COMMAND ${CMAKE_COMMAND} --build ${BUILD_DIR} --target ${TARGET}
  RESULT_VARIABLE status
  OUTPUT_VARIABLE output
  ERROR_VARIABLE output)
if(status EQUAL 0)
  message(FATAL_ERROR "check_undefined_symbols: ${TARGET} links")
endif()

# The message of lld: "ld.lld: error: undefined symbol: <name>".
string(REGEX MATCHALL "undefined symbol: [A-Za-z0-9_]+" reported "${output}")
list(TRANSFORM reported REPLACE "undefined symbol: " "")
list(REMOVE_DUPLICATES reported)
list(SORT reported)
list(SORT SYMBOLS)
if(NOT reported STREQUAL SYMBOLS)
  message(
    FATAL_ERROR
      "check_undefined_symbols: ${TARGET}: the linker reports\n  ${reported}\n"
      "as undefined, not\n  ${SYMBOLS}\nOutput of the build:\n${output}")
endif()
