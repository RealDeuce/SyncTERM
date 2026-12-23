# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
set(resources PIT.GLF INSTRUCT.GLF PIT.MNU PITFNT.NDF PITPCX.NDF PITFAC.NDF
	PITICN.NDF PITMSL.NDF PITCRD.NDF PITBAR.NDF PITVOC.NDF ROULETTE.NDF
	01.ans)
set(embed "${CMAKE_CURRENT_SOURCE_DIR}/../../../cmake/EmbedTerminalResource.cmake")
set(packed)
foreach(resource IN LISTS resources)
	string(MAKE_C_IDENTIFIER "pit_${resource}" symbol)
	set(output "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.c")
	add_custom_command(OUTPUT "${output}"
		COMMAND "${CMAKE_COMMAND}" "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/assets/${resource}"
			"-DOUTPUT=${output}" "-DSYMBOL=${symbol}"
			-DHEADER=pit_resources.h -DTYPE=pit_data -P "${embed}"
		DEPENDS "assets/${resource}" "${embed}" VERBATIM)
	list(APPEND packed "${output}")
endforeach()
add_library(st_pit STATIC pit_chat.c pit_audio.c pit_tavern.c pit_arena.c pit_client.c pit_village.c pit_gambling.c pit_wire.c pit_screen.c ${packed})
target_include_directories(st_pit PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(st_pit PRIVATE st_time syncterm_io_error)
set_target_properties(st_pit PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_options(st_pit PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_pit PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
endif()
if(BUILD_TESTING)
	add_executable(st_pit_formats_test tests/formats.c)
	target_link_libraries(st_pit_formats_test PRIVATE st_pit st_time syncterm_io_error)
	set_target_properties(st_pit_formats_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	add_test(NAME st_pit_formats COMMAND st_pit_formats_test)
	set_tests_properties(st_pit_formats PROPERTIES LABELS "terminal;conformance")
	add_executable(st_pit_replay tests/replay.c)
	target_link_libraries(st_pit_replay PRIVATE st_pit syncterm_io_error)
	set_target_properties(st_pit_replay PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	find_package(Python3 QUIET COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		add_test(NAME st_pit_display COMMAND Python3::Interpreter -B
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/display.py" $<TARGET_FILE:st_pit_replay>)
		set_tests_properties(st_pit_display PROPERTIES LABELS "terminal;conformance")
		add_test(NAME st_pit_receive_context COMMAND Python3::Interpreter -B
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/receive_context.py" $<TARGET_FILE:st_pit_replay>)
		set_tests_properties(st_pit_receive_context PROPERTIES LABELS "terminal;conformance")
		add_test(NAME st_pit_audio COMMAND Python3::Interpreter -B
			"${CMAKE_CURRENT_SOURCE_DIR}/tests/audio.py" $<TARGET_FILE:st_pit_replay>)
		set_tests_properties(st_pit_audio PROPERTIES LABELS "terminal;conformance")
		foreach(capture arena arena-item-turn arena-victory bbs-handoff-arena-save offline-probe-victory tavern-probe-hire
		    gambling-poker-settlement roulette-wager-reedit village-bank-guards raw-amount-clock-chat
		    arena-ranged-native-depletion arena-ranged-native-adjacent arena-ranged-native-no-weapon
		    arena-exit-native-mercy arena-exit-native-retreat
		    arena-level-cutoff-native-terminate-missing arena-level-cutoff-probe-terminate-existing
		    pit418-arena-kill-promotion arena-level-50-attacks pit418-tavern-repeat-hire
		    multiline-challenge-control-node1 multiline-challenge-control-node2
		    multiline-checkpoints-village multiline-checkpoints-arena
		    multiline-checkpoints-weapon multiline-checkpoints-magic
		    multiline-checkpoints-tavern multiline-checkpoints-tavern-poor
		    multiline-checkpoints-ranks-log multiline-checkpoints-gambling
		    multiline-checkpoints-gambling-probe multiline-checkpoints-pending-log
		    battle-log-seek-native battle-log-absent-next-probe
		    multiline-combat-node1 multiline-combat-node2 multiline-weapon-shop
		    equipment-shop-native-sell equipment-shop-native-hands equipment-shop-native-projectiles equipment-shop-native-buy)
			add_test(NAME st_pit_${capture} COMMAND Python3::Interpreter -B
				"${CMAKE_CURRENT_SOURCE_DIR}/tests/replay.py" $<TARGET_FILE:st_pit_replay>
				"${CMAKE_CURRENT_SOURCE_DIR}/tests/${capture}.jsonl")
			set_tests_properties(st_pit_${capture} PROPERTIES LABELS "terminal;conformance")
		endforeach()
	endif()
endif()
