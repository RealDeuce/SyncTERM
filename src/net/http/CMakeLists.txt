# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

foreach(component IN ITEMS base/io_error base/string_compat text/ascii)
	get_filename_component(name "${component}" NAME)
	if(name STREQUAL "ascii")
		set(name string_util)
	endif()
	if(NOT TARGET syncterm_${name})
		add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../${component}" "${CMAKE_CURRENT_BINARY_DIR}/${name}")
	endif()
endforeach()

add_library(st_http STATIC st_http.c)
target_include_directories(st_http PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(st_http PRIVATE syncterm_io_error syncterm_string_compat syncterm_string_util)
set_target_properties(st_http PROPERTIES C_STANDARD ${SYNCTERM_C_STANDARD}
	C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_options(st_http PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_http PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
endif()
