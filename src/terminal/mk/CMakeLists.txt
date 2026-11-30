# SPDX-License-Identifier: BSD-2-Clause
# Build from the unchanged shareware terminal archive. METAL.DAT is its self-extracting ZIP.
set(archive "${CMAKE_CURRENT_SOURCE_DIR}/assets/METAL83.ZIP")
set(embed "${CMAKE_CURRENT_SOURCE_DIR}/../../../cmake/EmbedTerminalResource.cmake")
set(resources INTRO.PIC FOND.PIC DATA.PIC ECRAN.PIC VILLE.PIC BASE.PIC PAIX.PIC TEMPLE.PIC FIN.PIC
	BOIS.PIC MINE.PIC PETROLE.PIC PTRLUSIN.PIC OR.PIC ORUSINE.PIC VILLE.DAT
	METAL.SND FRIC.SND CONQUETE.SND EXPLSN.SND FIN.SND FINTOUR.SND ETABLIR.SND PINPON.SND
	SPOUITCH.SND UNIVERS.SND)
add_custom_command(OUTPUT ${resources}
	COMMAND "${CMAKE_COMMAND}" -E tar xf "${archive}" METAL.DAT
	COMMAND "${CMAKE_COMMAND}" -E tar xf METAL.DAT ${resources}
	COMMAND "${CMAKE_COMMAND}" -E touch_nocreate ${resources}
	WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" DEPENDS "${archive}" BYPRODUCTS METAL.DAT VERBATIM)
set(stock_sources)
set(stock_entries "")
set(stock_declarations "")
foreach(resource IN LISTS resources)
	string(MAKE_C_IDENTIFIER "mk_${resource}" symbol)
	set(input "${CMAKE_CURRENT_BINARY_DIR}/${resource}")
	set(output "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.c")
	add_custom_command(OUTPUT "${output}" COMMAND "${CMAKE_COMMAND}" "-DINPUT=${input}"
		"-DOUTPUT=${output}" "-DSYMBOL=${symbol}" -DHEADER=mk_stock.h -DTYPE=mk_resource -P "${embed}"
		DEPENDS "${input}" "${embed}" VERBATIM)
	list(APPEND stock_sources "${output}")
	string(APPEND stock_declarations "extern const struct mk_resource ${symbol};\n")
	string(APPEND stock_entries "\t{\"${resource}\", &${symbol}},\n")
endforeach()
configure_file(mk_stock.c.in mk_stock.c @ONLY)
add_library(st_mk STATIC mk_wire.c mk_game.c mk_day.c mk_combat.c mk_world.c mk_assets.c mk_screen.c
	"${CMAKE_CURRENT_BINARY_DIR}/mk_stock.c" ${stock_sources})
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
	add_executable(st_mk_pan_test tests/pan.c)
	set_target_properties(st_mk_pan_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	target_link_libraries(st_mk_pan_test PRIVATE st_mk)
	add_test(NAME mk_map_pan COMMAND st_mk_pan_test)
	set_tests_properties(mk_map_pan PROPERTIES LABELS "terminal;conformance" TIMEOUT 15)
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
