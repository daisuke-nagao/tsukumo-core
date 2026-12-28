# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# add_pico2w_image(<name>) makes the executable <name>.elf an image that the
# boot ROM of the RP2350 starts, and adds <name>.uf2 to the build, the file to
# copy to the board in BOOTSEL mode. The option PICO2W_BOOT selects where the
# image runs. Without uv there is no UF2 file; a project that cannot do without
# it looks for uv with REQUIRED before the call. The project needs the languages
# C and ASM.

set(PICO2W_BOOT
    "sram"
    CACHE STRING "Pico 2 W boot mode (sram or flash)")
set_property(CACHE PICO2W_BOOT PROPERTY STRINGS sram flash)
if(NOT PICO2W_BOOT MATCHES "^(sram|flash)$")
  message(FATAL_ERROR "PICO2W_BOOT must be sram or flash, got '${PICO2W_BOOT}'")
endif()

set(PICO2W_EXAMPLE_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
find_program(UV uv)
find_program(LLVM_OBJCOPY llvm-objcopy)

function(add_pico2w_image name)
  set(elf ${name}.elf)
  set(board_dir ${PICO2W_EXAMPLE_DIR}/../../boards/pico2w)
  target_sources(${elf} PRIVATE ${PICO2W_EXAMPLE_DIR}/image_def.S)
  if(PICO2W_BOOT STREQUAL "flash")
    set(linker_script ${board_dir}/linker_flash.ld)
    set(base_option --base 0x10000000)
    target_sources(${elf} PRIVATE ${PICO2W_EXAMPLE_DIR}/flash_start.S)
    target_compile_definitions(${elf} PRIVATE PICO2W_BOOT_FLASH)
  else()
    set(linker_script ${board_dir}/linker.ld)
    set(base_option)
  endif()
  target_link_options(${elf} PRIVATE LINKER:-T,${linker_script})
  # The link command names the script but does not depend on it.
  set_target_properties(${elf} PROPERTIES LINK_DEPENDS ${linker_script})

  if(NOT UV)
    return()
  endif()
  if(NOT LLVM_OBJCOPY)
    message(FATAL_ERROR "llvm-objcopy not found: it makes ${name}.bin")
  endif()
  # picotool and uf2conv.py are not used: they would have to be fetched.
  set(bin ${CMAKE_CURRENT_BINARY_DIR}/${name}.bin)
  set(uf2 ${CMAKE_CURRENT_BINARY_DIR}/${name}.uf2)
  add_custom_command(
    OUTPUT ${bin}
    COMMAND ${LLVM_OBJCOPY} -O binary $<TARGET_FILE:${elf}> ${bin}
    DEPENDS ${elf}
    VERBATIM)
  add_custom_command(
    OUTPUT ${uf2}
    COMMAND ${UV} run --offline --no-project ${PICO2W_EXAMPLE_DIR}/tools/uf2.py
            ${bin} ${uf2} ${base_option}
    DEPENDS ${bin} ${PICO2W_EXAMPLE_DIR}/tools/uf2.py
    VERBATIM)
  add_custom_target(${name}-uf2 ALL DEPENDS ${uf2})
endfunction()
