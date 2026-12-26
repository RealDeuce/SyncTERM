# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

add_library(st_history STATIC st_history.c)
target_include_directories(st_history PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(st_history PUBLIC st_console
	PRIVATE syncterm_io_error)
set_target_properties(st_history PROPERTIES
	C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_options(st_history PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_history PRIVATE
		-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
endif()
