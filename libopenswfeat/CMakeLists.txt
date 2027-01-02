# SPDX-License-Identifier: MIT
# Copyright (c) 2026 openswx contributors

cmake_minimum_required(VERSION 3.20)
project(openswfeat VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/CompilerWorkarounds.cmake")

# ── libopenswx — bring in the SolidWorks parser ───────────────────────────────
if(NOT TARGET openswx)
  add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx
                   ${CMAKE_CURRENT_BINARY_DIR}/openswx-build)
endif()

# ── openswfeat static library ───────────────────────────────────────────────────
add_library(openswfeat STATIC
  src/affected_component_stream.cc
  src/body_operation_stream.cc
  src/body_stream.cc
  src/class_numbers.cc
  src/class_proof.cc
  src/configuration_states.cc
  src/component_stream.cc
  src/component_chain.cc
  src/changed_bodies.cc
  src/component_pattern_stream.cc
  src/contour_stream.cc
  src/coordinate_system_stream.cc
  src/dimension_stream.cc
  src/drawing_dimension.cc
  src/edge_stream.cc
  src/equation_stream.cc
  src/extrusion_stream.cc
  src/face_numbers.cc
  src/face_reader.cc
  src/fillet_stream.cc
  src/hole_specification.cc
  src/hole_stream.cc
  src/sweep_stream.cc
  src/thin_wall_stream.cc
  src/thread_copies.cc
  src/thread_stream.cc
  src/visual_properties.cc
  src/object_search.cc
  src/parent_stream.cc
  src/pattern_parts.cc
  src/pattern_settings_stream.cc
  src/pattern_stream.cc
  src/reference_geometry_stream.cc
  src/reference_stream.cc
  src/revolution_stream.cc
  src/sheet_metal_stream.cc
  src/form_tool_stream.cc
  src/helix_stream.cc
  src/point_curve_stream.cc
  src/scale_stream.cc
  src/closed_corner_stream.cc
  src/rip_stream.cc
  src/corner_break_stream.cc
  src/wrap_stream.cc
  src/shell_stream.cc
  src/simple_hole.cc
  src/sketch_curve_stream.cc
  src/sketch_relation_stream.cc
  src/sketch_block_stream.cc
  src/sketch_stream.cc
  src/sketch_use.cc
  src/face_history.cc
  src/feature_numbers.cc
  src/feature_stream.cc
  src/feature_tree.cc
  src/fill_pattern_stream.cc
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
  find_package(nlohmann_json CONFIG REQUIRED)
  add_executable(swx_features
    tools/document_json.cc
    tools/feature_json.cc
    tools/options.cc
    tools/part_faces.cc
    tools/swx_features.cc
  )
  target_link_libraries(swx_features PRIVATE
    openswfeat
    openparasolid
    nlohmann_json::nlohmann_json   # only for --json
  )
  install(TARGETS swx_features RUNTIME DESTINATION bin)
endif()

# ── Tests ─────────────────────────────────────────────────────────────────────
if(BUILD_TESTING)
  if(NOT TARGET GTest::gtest_main)
    find_package(GTest REQUIRED)
  endif()
  find_package(ZLIB REQUIRED)
  add_executable(libopenswfeat_tests
    tests/affected_component_test.cc
    tests/changed_bodies_test.cc
    tests/component_reference_test.cc
    tests/body_operation_test.cc
    tests/body_test.cc
    tests/class_proof_test.cc
    tests/component_pattern_test.cc
    tests/contour_test.cc
    tests/dimension_test.cc
    tests/drawing_dimension_test.cc
    tests/edge_test.cc
    tests/equation_test.cc
    tests/extrusion_test.cc
    tests/face_history_test.cc
    tests/face_numbers_test.cc
    tests/fillet_test.cc
    tests/feature_tree_test.cc
    tests/fill_pattern_test.cc
    tests/hole_specification_test.cc
    tests/hole_test.cc
    tests/sweep_test.cc
    tests/thread_test.cc
    tests/visual_properties_test.cc
    tests/moved_feature_test.cc
    tests/options_test.cc
    tests/parent_test.cc
    tests/pattern_settings_test.cc
    tests/pattern_test.cc
    tests/reference_geometry_test.cc
    tests/revolution_test.cc
    tests/sheet_metal_test.cc
    tests/form_tool_test.cc
    tests/helix_test.cc
    tests/point_curve_test.cc
    tests/scale_test.cc
    tests/closed_corner_test.cc
    tests/rip_test.cc
    tests/corner_break_test.cc
    tests/wrap_test.cc
    tests/shell_test.cc
    tests/simple_hole_test.cc
    tests/sketch_curve_test.cc
    tests/sketch_relation_test.cc
    tests/sketch_block_test.cc
    tests/sketch_test.cc
    tests/sketch_use_test.cc
    tests/spatial_sketch_test.cc
    tools/options.cc
  )
  target_include_directories(libopenswfeat_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tools
    ${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx/src
    # Builders for SolidWorks files
    ${CMAKE_CURRENT_SOURCE_DIR}/../libopenswx/tests
  )
  target_link_libraries(libopenswfeat_tests PRIVATE
    openswfeat
    GTest::gtest_main
    ZLIB::ZLIB
  )
  if(OPENSWFEAT_BUILD_TOOLS)
    target_sources(libopenswfeat_tests PRIVATE
      tests/feature_json_test.cc
      tools/document_json.cc
      tools/feature_json.cc
    )
    target_link_libraries(libopenswfeat_tests PRIVATE
      nlohmann_json::nlohmann_json)
  endif()
  include(GoogleTest)
  gtest_discover_tests(libopenswfeat_tests)
  if(OPENSWFEAT_BUILD_TOOLS)
    add_test(NAME swx_features_smoke COMMAND swx_features --help)
    set_tests_properties(swx_features_smoke PROPERTIES
      PASS_REGULAR_EXPRESSION "Usage: swx_features")
    add_test(NAME swx_features_missing_file COMMAND swx_features missing.SLDPRT)
    set_tests_properties(swx_features_missing_file PROPERTIES
      PASS_REGULAR_EXPRESSION "Error: missing.SLDPRT: ")
  endif()
endif()

# ── Optional: install ─────────────────────────────────────────────────────────
install(TARGETS openswfeat EXPORT openswfeatTargets ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
