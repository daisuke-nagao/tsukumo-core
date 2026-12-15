# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Checks which symbols an ELF defines, to show that a kernel module is linked
# into an application or is not. The linker drops an object file of a static
# library that no symbol of the application refers to, so a module that the
# application does not use must leave no symbol in its ELF.
#
# Usage: cmake -DELF=<path> -DNM=<llvm-nm> -DMODE=absent|present
# -DSYMBOLS=<;-list> [-DREQUIRED=<;-list>] -P check_linked_symbols.cmake
#
# The symbols are those that `llvm-nm --defined-only` lists for the ELF, of any
# type but weak (W, w, V, v), compared by name without the ".<suffix>" that the
# compiler may append. A weak symbol is no proof that a module is linked:
# kernel/start.c defines an empty weak initializer for each optional module, and
# the module's own strong definition replaces it. A function that the link-time
# optimizer inlines everywhere leaves no symbol, so list a symbol that stays (a
# table, an initializer) when a module has to be shown present.
#
# MODE=absent fails if the ELF defines any symbol of SYMBOLS; MODE=present fails
# if it lacks any of them. Both list every offender. Every symbol of REQUIRED
# must be defined in either mode. It names symbols that the ELF has for certain,
# so a symbol table that the script reads wrongly (or an ELF stripped of its
# symbols) fails here instead of passing the "absent" check for nothing.

cmake_minimum_required(VERSION 3.22) # if(IN_LIST) in script mode

foreach(var ELF NM MODE SYMBOLS)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "check_linked_symbols: ${var} is not set")
  endif()
endforeach()
if(NOT MODE STREQUAL "absent" AND NOT MODE STREQUAL "present")
  message(
    FATAL_ERROR
      "check_linked_symbols: MODE is \"${MODE}\", not \"absent\" or \"present\""
  )
endif()
if(NOT SYMBOLS)
  message(
    FATAL_ERROR
      "check_linked_symbols: SYMBOLS is empty, so the check would pass for nothing"
  )
endif()
if(NOT EXISTS "${ELF}")
  message(FATAL_ERROR "check_linked_symbols: ${ELF} does not exist")
endif()

execute_process(
  COMMAND "${NM}" --defined-only "${ELF}"
  RESULT_VARIABLE status
  OUTPUT_VARIABLE listing
  ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
  message(
    FATAL_ERROR
      "check_linked_symbols: ${NM} failed on ${ELF} (${status}):\n${errors}")
endif()

# A line is "<address> <type letter> <name>"; the name is the last field. The
# compiler appends ".<suffix>" to some names: the link-time optimizer renames a
# static variable to "tkmc_free_flgcb.llvm.<hash>", and a static local variable
# is "tk_cre_flg.VALID_FLGATR". A C identifier has no dot, so the part before
# the first dot is the name the source gives.
set(defined "")
string(REGEX MATCHALL "[^\r\n]+" lines "${listing}")
foreach(line IN LISTS lines)
  # The two patterns are not joined with AND: a MATCHES in a condition
  # overwrites CMAKE_MATCH_n.
  if(line MATCHES "^[0-9a-fA-F]+ ([A-Za-z]) ([^ ]+)$")
    set(type "${CMAKE_MATCH_1}")
    set(symbol "${CMAKE_MATCH_2}")
    if(NOT type MATCHES "[WwVv]")
      string(REGEX REPLACE "\\..*$" "" name "${symbol}")
      list(APPEND defined "${name}")
    endif()
  endif()
endforeach()
list(LENGTH defined count)
if(count EQUAL 0)
  message(FATAL_ERROR "check_linked_symbols: ${ELF} defines no symbol")
endif()

set(missing_required "")
foreach(symbol IN LISTS REQUIRED)
  if(NOT symbol IN_LIST defined)
    list(APPEND missing_required "${symbol}")
  endif()
endforeach()
if(missing_required)
  message(
    FATAL_ERROR
      "check_linked_symbols: ${ELF}: required symbols are not defined, so the "
      "symbol table was not read correctly: ${missing_required}")
endif()

set(found "")
set(absent "")
foreach(symbol IN LISTS SYMBOLS)
  if(symbol IN_LIST defined)
    list(APPEND found "${symbol}")
  else()
    list(APPEND absent "${symbol}")
  endif()
endforeach()

if(MODE STREQUAL "absent")
  if(found)
    string(REPLACE ";" "\n  " found_lines "${found}")
    message(
      FATAL_ERROR
        "check_linked_symbols: ${ELF} defines symbols that it must not "
        "(an unused module is linked):\n  ${found_lines}")
  endif()
  message(STATUS "check_linked_symbols: ${ELF}: none of the symbols is defined")
else()
  if(absent)
    string(REPLACE ";" "\n  " absent_lines "${absent}")
    message(
      FATAL_ERROR
        "check_linked_symbols: ${ELF} does not define symbols that it must:\n"
        "  ${absent_lines}")
  endif()
  message(STATUS "check_linked_symbols: ${ELF}: all the symbols are defined")
endif()
