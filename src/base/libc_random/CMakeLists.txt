# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

if(NOT TARGET syncterm_threads)
	add_subdirectory("../threads" "${CMAKE_CURRENT_BINARY_DIR}/threads")
endif()
add_library(st_libc_random STATIC st_libc_random.c)
target_include_directories(st_libc_random PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(st_libc_random PRIVATE syncterm_threads)
set_target_properties(st_libc_random PROPERTIES C_STANDARD ${SYNCTERM_C_STANDARD}
	C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_options(st_libc_random PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_libc_random PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
endif()
