# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Plays HOSHIFURI on QEMU with the bytes of a file as the keyboard and checks
# what the terminal would show. Run with -DQEMU=<qemu-system-riscv32>,
# -DELF=<hoshifuri.elf>, -DKEYS=<the key bytes> and -DINPUT=<file to put them
# in>. The keys are written here, not kept in a file of the repository, where
# the end-of-file fixer would add a newline, which the game reads as START.
#
# QEMU runs on the host clock (no -icount) because the game takes its clock from
# the host through the RTC. Only the game ends the run with exit status 0: it
# does so on Q, after printing the BYE line.

file(WRITE ${INPUT} "${KEYS}")

execute_process(
  COMMAND ${QEMU} -machine virt -bios none -nographic -kernel ${ELF}
  INPUT_FILE ${INPUT}
  OUTPUT_VARIABLE screen
  ERROR_VARIABLE errors
  RESULT_VARIABLE status
  TIMEOUT 20)

# What the screen must show: a description and a regular expression each. The
# clock's year must be the host's (or the next one, which JST reaches first on
# 31 December), so that an RTC value read at the wrong scale, which still lands
# in some 20xx year, does not pass. TIMESTAMP gives SOURCE_DATE_EPOCH instead of
# the time when it is set, as in a reproducible build, which would make the
# check fail.
unset(ENV{SOURCE_DATE_EPOCH})
string(TIMESTAMP year "%Y" UTC)
math(EXPR next_year "${year} + 1")
set(expect_title "the title screen" "H O S H I F U R I")
set(expect_clock
    "the JST clock line from the RTC, in this year"
    "HOSHIFURI[^\n]*(${year}|${next_year})-[01][0-9]-[0-3][0-9] [0-2][0-9]:[0-5][0-9]:[0-5][0-9] JST"
)
set(expect_bye "the BYE line of a round with no points" "BYE  score=0 best=0")

set(problems "")
if(NOT status STREQUAL "0")
  string(APPEND problems "\n- QEMU did not exit with status 0 (got: ${status})")
endif()
foreach(expectation IN ITEMS expect_title expect_clock expect_bye)
  list(GET ${expectation} 0 what)
  list(GET ${expectation} 1 pattern)
  if(NOT screen MATCHES "${pattern}")
    string(APPEND problems "\n- missing ${what}: ${pattern}")
  endif()
endforeach()

if(problems)
  message(FATAL_ERROR "hoshifuri play failed:${problems}\n"
                      "--- stdout ---\n${screen}\n--- stderr ---\n${errors}")
endif()
