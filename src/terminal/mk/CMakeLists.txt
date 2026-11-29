# SPDX-License-Identifier: BSD-2-Clause
add_library(st_mk STATIC mk_wire.c mk_game.c mk_day.c mk_combat.c mk_world.c mk_assets.c mk_screen.c)
target_link_libraries(st_mk PUBLIC st_console PRIVATE syncterm_filesystem syncterm_path)
target_include_directories(st_mk PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(st_mk PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_definitions(st_mk PRIVATE _CRT_SECURE_NO_WARNINGS)
	target_compile_options(st_mk PRIVATE /W4)
else()
	target_compile_options(st_mk PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
	add_executable(st_mk_research_test tests/research.c)
	set_target_properties(st_mk_research_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	target_link_libraries(st_mk_research_test PRIVATE st_mk)
	add_test(NAME mk_university_orders COMMAND st_mk_research_test)
	set_tests_properties(mk_university_orders PROPERTIES LABELS "terminal;conformance" TIMEOUT 15)
	find_package(Python3 QUIET COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		add_executable(st_mk_sound_test tests/sound.c)
		set_target_properties(st_mk_sound_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
		target_link_libraries(st_mk_sound_test PRIVATE st_mk)
		add_test(NAME mk_sound COMMAND Python3::Interpreter
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/sound.py" $<TARGET_FILE:st_mk_sound_test>)
		add_executable(st_mk_turn_test tests/turn.c)
		set_target_properties(st_mk_turn_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
		target_link_libraries(st_mk_turn_test PRIVATE st_mk)
		if(MSVC)
			target_compile_definitions(st_mk_turn_test PRIVATE _CRT_SECURE_NO_WARNINGS)
			target_compile_definitions(st_mk_sound_test PRIVATE _CRT_SECURE_NO_WARNINGS)
		endif()
		add_test(NAME mk_original_turn COMMAND Python3::Interpreter
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/replay.py" $<TARGET_FILE:st_mk_turn_test>
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/turn.trace")
		add_test(NAME mk_recorded_turns COMMAND Python3::Interpreter
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/replay.py" $<TARGET_FILE:st_mk_turn_test>
			"${CMAKE_CURRENT_SOURCE_DIR}/tests")
		add_test(NAME mk_recovery COMMAND Python3::Interpreter -B
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/recovery.py" $<TARGET_FILE:st_mk_turn_test>)
		set_tests_properties(mk_original_turn mk_recorded_turns mk_recovery mk_sound PROPERTIES LABELS "terminal;conformance" TIMEOUT 15)
	endif()
endif()
