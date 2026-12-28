# SPDX-License-Identifier: MIT
# Copyright (c) 2026 openswx contributors

cmake_minimum_required(VERSION 3.20)
project(openswfeat VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── libopenswx — bring in the SolidWorks parser ───────────────────────────────
if(NOT TARGET openswx)
  add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx
                   ${CMAKE_CURRENT_BINARY_DIR}/openswx-build)
endif()

# ── openswfeat static library ───────────────────────────────────────────────────
add_library(openswfeat STATIC
  src/configuration_states.cc
  src/feature_stream.cc
  src/feature_tree.cc
)

target_include_directories(openswfeat
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    # Readers that openswx does not install
    ${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx/src
)

target_link_libraries(openswfeat
  PUBLIC
    openswx                        # Result<T> and openswx types appear in the public API
)

target_compile_options(openswfeat PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow>
  $<$<CXX_COMPILER_ID:MSVC>:
    /W4 /permissive- /utf-8>
)

# ── Command-line tool ─────────────────────────────────────────────────────────
option(OPENSWFEAT_BUILD_TOOLS "Build the swx_features command-line tool" ON)
if(OPENSWFEAT_BUILD_TOOLS)
  add_executable(swx_features tools/swx_features.cc)
  target_link_libraries(swx_features PRIVATE openswfeat)
  install(TARGETS swx_features RUNTIME DESTINATION bin)
endif()

# ── Tests ─────────────────────────────────────────────────────────────────────
if(BUILD_TESTING)
  if(NOT TARGET GTest::gtest_main)
    find_package(GTest REQUIRED)
  endif()
  find_package(ZLIB REQUIRED)
  add_executable(libopenswfeat_tests tests/feature_tree_test.cc)
  target_include_directories(libopenswfeat_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx/src
    # Builders for SolidWorks files
    ${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx/tests
  )
  target_link_libraries(libopenswfeat_tests PRIVATE
    openswfeat
    GTest::gtest_main
    ZLIB::ZLIB
  )
  include(GoogleTest)
  gtest_discover_tests(libopenswfeat_tests)
endif()

# ── Optional: install ─────────────────────────────────────────────────────────
install(TARGETS openswfeat EXPORT openswfeatTargets ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
