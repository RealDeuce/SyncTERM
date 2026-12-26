# SPDX-License-Identifier: BSD-2-Clause
enable_language(CXX)
add_library(leaf STATIC leaf.cpp)
set_target_properties(leaf PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
