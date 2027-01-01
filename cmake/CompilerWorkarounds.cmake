# SPDX-License-Identifier: MIT
# Copyright (c) 2026 openswx contributors

# Since version 12, GCC can drop variables that a lambda captures by reference,
# so that algorithms such as std::any_of() silently give wrong results. See
# https://gcc.gnu.org/bugzilla/show_bug.cgi?id=115033. GCC 14.2 still has the
# bug. Without this analysis the code is right.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
   AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 12)
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-ipa-modref>)
endif()
