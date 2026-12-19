# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/SynctermTestRunner.cmake")

add_library(st_term STATIC st_term.c st_term_pit.c st_term_lod.c st_term_mk.c
	../rip3/st_term_rip3.c ../rip3/st_term_rip3_view.c ../rip3/st_term_rip3_pick_list.c)
target_include_directories(st_term PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(st_term PUBLIC st_controller st_musicomm st_connection st_cterm st_font_catalog st_transfer
	st_session_history st_skypix st_rip154 st_igs_terminal PRIVATE st_turbo56k st_pit st_lod st_mk syncterm_value_convert st_tracker st_thieves_guild st_ddofx st_file_lock syncterm_string_util st_graphics_input st_rip3_native_window st_big_terminal st_audio st_ooii st_unicode_text st_utf8 st_time
	st_rip3_commands st_rip3_storage st_pixel_image st_fonts st_unicode_compare
	syncterm_filesystem syncterm_path
	syncterm_threads syncterm_array_list
	syncterm_io_error)
set_target_properties(st_term PROPERTIES C_STANDARD ${SYNCTERM_C_STANDARD}
	C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	# Use the portable C runtime APIs, not Microsoft-only _s replacements.
	target_compile_definitions(st_term PRIVATE _CRT_SECURE_NO_WARNINGS)
	target_compile_options(st_term PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_term PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
endif()

if(BUILD_TESTING)
	add_executable(st_term_audio_startup_test tests/st_term_audio_startup_test.c)
	target_link_libraries(st_term_audio_startup_test PRIVATE st_term syncterm_threads)
	set_target_properties(st_term_audio_startup_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	add_test(NAME term_audio_startup COMMAND st_term_audio_startup_test)
	set_tests_properties(term_audio_startup PROPERTIES TIMEOUT 15)

	syncterm_add_test_case(st_terminal_tests st_term_pit_audio_test tests/st_term_pit_audio_test.c)
	target_link_libraries(st_term_pit_audio_test PRIVATE st_term st_audio syncterm_array_list)
	set_target_properties(st_term_pit_audio_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	add_test(NAME pit_effect_overlap COMMAND st_terminal_tests st_term_pit_audio_test)

	add_executable(st_term_rip3_view_test ../rip3/tests/st_term_rip3_view_test.c)
	target_link_libraries(st_term_rip3_view_test PRIVATE st_term st_rip3 syncterm_array_list)
	syncterm_target_atomics(st_term_rip3_view_test)
	set_target_properties(st_term_rip3_view_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_options(st_term_rip3_view_test PRIVATE /W4)
	else()
		target_compile_options(st_term_rip3_view_test PRIVATE -Wall -Wextra -Wpedantic)
	endif()
	add_test(NAME term_rip3_view COMMAND st_term_rip3_view_test)
	if(NOT WIN32)
		add_executable(st_term_ddofx_audio_test tests/st_term_ddofx_audio_test.c)
		target_link_libraries(st_term_ddofx_audio_test PRIVATE st_term st_audio st_time)
		set_target_properties(st_term_ddofx_audio_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
		target_compile_options(st_term_ddofx_audio_test PRIVATE -Wall -Wextra -Wpedantic)
		add_test(NAME ddofx_session_audio COMMAND st_term_ddofx_audio_test "${CMAKE_CURRENT_SOURCE_DIR}/../ddofx/tests")
		set_tests_properties(ddofx_session_audio PROPERTIES TIMEOUT 15)
		if(TARGET st_dep_openmpt)
			add_test(NAME ddofx_tracker_orders COMMAND st_term_ddofx_audio_test "${CMAKE_CURRENT_SOURCE_DIR}/../ddofx/tests" orders)
			set_tests_properties(ddofx_tracker_orders PROPERTIES TIMEOUT 15)
		endif()
		target_compile_definitions(st_term_ddofx_audio_test PRIVATE ST_TEST_OPENMPT=$<TARGET_EXISTS:st_dep_openmpt>)
		find_package(Python3 QUIET COMPONENTS Interpreter)
		if(Python3_Interpreter_FOUND)
			if(TARGET st_dep_libzip)
				add_test(NAME ddofx_package_audio COMMAND "${Python3_EXECUTABLE}" -B
					"${CMAKE_CURRENT_SOURCE_DIR}/../../tests/st_ddofx_package_test.py"
					"$<TARGET_FILE:st_term_ddofx_audio_test>")
				set_tests_properties(ddofx_package_audio PROPERTIES TIMEOUT 15)
			endif()
			add_test(NAME ddofx_term_theme COMMAND "${Python3_EXECUTABLE}" -B
				"${CMAKE_CURRENT_SOURCE_DIR}/../../tests/st_ddofx_package_test.py"
				"$<TARGET_FILE:st_term_ddofx_audio_test>" --theme)
			set_tests_properties(ddofx_term_theme PROPERTIES TIMEOUT 30)
			add_test(NAME ddofx_sample_banks COMMAND "${Python3_EXECUTABLE}" -B
				"${CMAKE_CURRENT_SOURCE_DIR}/../../tests/st_ddofx_package_test.py"
				"$<TARGET_FILE:st_term_ddofx_audio_test>" --samples)
			set_tests_properties(ddofx_sample_banks PROPERTIES TIMEOUT 15)
		endif()

		add_executable(st_term_big_pacing_test tests/st_term_big_pacing_test.c)
		target_link_libraries(st_term_big_pacing_test PRIVATE st_term st_big_terminal)
		set_target_properties(st_term_big_pacing_test PROPERTIES
			C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
		target_compile_options(st_term_big_pacing_test PRIVATE -Wall -Wextra -Wpedantic)
		add_test(NAME big_session_pacing COMMAND st_term_big_pacing_test)
		set_tests_properties(big_session_pacing PROPERTIES TIMEOUT 30)
	endif()
	syncterm_add_test_case(st_terminal_tests st_term_rip_encoding_consistency ARGS
		tests/st_term_rip_encoding_consistency.c)
	target_link_libraries(st_term_rip_encoding_consistency PRIVATE st_term)
	set_target_properties(st_term_rip_encoding_consistency PROPERTIES C_STANDARD ${SYNCTERM_C_STANDARD}
		C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_term_rip_encoding_consistency PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_term_rip_encoding_consistency PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_term_rip_encoding_consistency PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME term_rip_encoding_consistency
		COMMAND st_terminal_tests st_term_rip_encoding_consistency)

	syncterm_add_test_case(st_terminal_tests st_term_key_forward_test tests/st_term_key_forward_test.c)
	target_link_libraries(st_term_key_forward_test PRIVATE st_term syncterm_array_list)
	syncterm_target_atomics(st_term_key_forward_test)
	set_target_properties(st_term_key_forward_test PROPERTIES
		C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_options(st_term_key_forward_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_term_key_forward_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME term_key_forward COMMAND st_terminal_tests st_term_key_forward_test)

	syncterm_add_test_case(st_terminal_tests st_term_test tests/st_term_test.c)
	target_link_libraries(st_term_test PRIVATE st_term)
	target_compile_definitions(st_term_test PRIVATE
		ST_TERM_APC_TEST_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}/apc-test-cache")
	set_target_properties(st_term_test PROPERTIES C_STANDARD ${SYNCTERM_C_STANDARD}
		C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	if(MSVC)
		target_compile_definitions(st_term_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		target_compile_options(st_term_test PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
	else()
		target_compile_options(st_term_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
	endif()
	add_test(NAME term COMMAND st_terminal_tests st_term_test)
	configure_file(tests/term-fixture.sh term-fixture.sh @ONLY)

	if(NOT WIN32
		AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../rip154/tests/data/legacy_surfer1.rip"
		AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../rip154/tests/data/v110a_surfer1_expected.h")
		# Byte-exact v1.10a pixels through the connection and term boundary.
		syncterm_add_test_case(st_terminal_tests st_term_rip_historical_wire_test
			tests/st_term_rip_historical_wire_test.c)
		target_link_libraries(st_term_rip_historical_wire_test PRIVATE st_term)
		target_compile_definitions(st_term_rip_historical_wire_test PRIVATE
			RIP_SURFER1_PATH="${CMAKE_CURRENT_LIST_DIR}/../rip154/tests/data/legacy_surfer1.rip")
		set_target_properties(st_term_rip_historical_wire_test PROPERTIES
			C_STANDARD ${SYNCTERM_C_STANDARD} C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
		target_compile_options(st_term_rip_historical_wire_test PRIVATE
			-Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
		add_test(NAME term_rip_v110a_wire
			COMMAND st_terminal_tests st_term_rip_historical_wire_test)
	endif()
endif()
