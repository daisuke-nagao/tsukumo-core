# SPDX-FileCopyrightText: 2024 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

# Unity, the unit test framework, for this directory and for test/pico2w-kernel,
# which is a CMake project of its own: the tests configure that one with
# FETCHCONTENT_SOURCE_DIR_UNITY, so it uses the copy that this build has.

include(FetchContent)
FetchContent_Declare(
  Unity
  GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
  GIT_TAG v2.6.1)

# The PC build makes Unity available by itself (test/host), without the settings
# below.
if(CMAKE_CROSSCOMPILING)
  FetchContent_MakeAvailable(Unity)

  # UNITY_INCLUDE_CONFIG_H makes unity.h include test/unity_config.h, so every
  # target that includes unity.h needs test/ on its include path. Unity, the
  # test runner and each suite add it themselves (BEFORE keeps it first, where
  # the directory-wide setting used to put it); a new target that links Unity
  # must add it too.
  target_compile_definitions(unity PUBLIC UNITY_INCLUDE_CONFIG_H)
  target_include_directories(unity BEFORE PRIVATE ${CMAKE_CURRENT_LIST_DIR})

  # unity.c calls test_abort_hook (see test/unity_config.h), and unity.c is
  # compiled once for every ELF, so the definition travels with the library.
  target_sources(unity PRIVATE ${CMAKE_CURRENT_LIST_DIR}/abort_hook.c)
endif()
