# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermDependencies.cmake")
syncterm_dependency_options(OPENMPT RUNTIME)
if(NOT ST_DEP_OPENMPT_MODE STREQUAL "RUNTIME")
	set(_st_openmpt_cxx CXX)
endif()
syncterm_dependency(NAME OPENMPT PACKAGE libopenmpt HEADER libopenmpt/libopenmpt.h
	LIBRARIES openmpt DEFAULT RUNTIME FEATURE ST_TRACKER_OPENMPT ${_st_openmpt_cxx} PROBE [=[
#include <libopenmpt/libopenmpt.h>
#include <libopenmpt/libopenmpt_stream_callbacks_buffer.h>
#include <libopenmpt/libopenmpt_stream_callbacks_file.h>
int main(void) {
	openmpt_stream_buffer2 buffer;
	openmpt_stream_buffer_init2(&buffer, 0, 0);
	(void)openmpt_stream_get_buffer_callbacks2();
	(void)sizeof(&openmpt_module_is_order_stop_entry);
	openmpt_module *mod = openmpt_module_create2(openmpt_stream_get_file_callbacks2(), 0, openmpt_log_func_silent, 0, 0, 0, 0, 0, 0);
	if (mod) {
		if (!openmpt_module_is_order_stop_entry(mod, 0))
			openmpt_module_set_position_order_row(mod, 0, 0);
		openmpt_module_read_interleaved_stereo(mod, 44100, 0, 0);
		openmpt_module_destroy(mod);
	}
	return 0;
}
]=])
add_library(st_tracker STATIC)
if(ST_DEP_OPENMPT_TARGET)
	target_sources(st_tracker PRIVATE st_tracker.c)
else()
	target_sources(st_tracker PRIVATE st_tracker_unavailable.c)
endif()
syncterm_target_atomics(st_tracker)
target_include_directories(st_tracker PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(st_tracker PUBLIC st_audio PRIVATE ${ST_DEP_OPENMPT_TARGET} syncterm_dynamic_library syncterm_threads)
target_compile_definitions(st_tracker PRIVATE ST_DEP_OPENMPT_LINKED=$<NOT:$<STREQUAL:${ST_DEP_OPENMPT_MODE},RUNTIME>>)
set_target_properties(st_tracker PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

if(BUILD_TESTING AND ST_DEP_OPENMPT_TARGET AND ST_DEP_OPENMPT_MODE STREQUAL "RUNTIME" AND CMAKE_EXECUTABLE_FORMAT STREQUAL "ELF")
	add_library(st_tracker_incomplete_openmpt SHARED ../../base/dynamic_library/tests/dynamic_library_fixture.c)
	set_target_properties(st_tracker_incomplete_openmpt PROPERTIES OUTPUT_NAME openmpt SOVERSION 0
		LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/incomplete"
		C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
endif()
