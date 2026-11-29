# SPDX-License-Identifier: BSD-2-Clause
set(embed "${CMAKE_CURRENT_SOURCE_DIR}/../../../cmake/EmbedTerminalResource.cmake")
set(stock_sources)
foreach(resource IN ITEMS BMPSTD.RES BMPBIG.RES BMPBIG1.RES BMPBIG2.RES ANSI.DEF LODVGA.PAL
		FONT8X8.FNT FONT8X12.FNT FONT8X14.FNT ACCURSED.GDM COLDWIND.GDM CPU.GDM DEATH.GDM
		EEEE.GDM ETERNAL.GDM FATE.GDM FIRE.GDM KILL-INC.GDM MYSTERY2.GDM TALAMASC.GDM WITCHING.GDM)
	string(MAKE_C_IDENTIFIER "lod_${resource}" symbol)
	set(output "${CMAKE_CURRENT_BINARY_DIR}/${symbol}.c")
	add_custom_command(OUTPUT "${output}"
		COMMAND "${CMAKE_COMMAND}" "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/assets/${resource}"
			"-DOUTPUT=${output}" "-DSYMBOL=${symbol}"
			-DHEADER=lod_stock.h -DTYPE=lod_resource -P "${embed}"
		DEPENDS "assets/${resource}" "${embed}" VERBATIM)
	list(APPEND stock_sources "${output}")
endforeach()
add_library(st_lod STATIC lod.c lod_assets.c lod_music.c lod_screen.c ${stock_sources})
target_include_directories(st_lod PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(st_lod PUBLIC st_console st_tracker PRIVATE syncterm_filesystem syncterm_path)
set_target_properties(st_lod PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_definitions(st_lod PRIVATE _CRT_SECURE_NO_WARNINGS)
	target_compile_options(st_lod PRIVATE /W4)
else()
	target_compile_options(st_lod PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(BUILD_TESTING)
	add_executable(st_lod_music_test tests/music.c)
	target_link_libraries(st_lod_music_test PRIVATE st_lod)
	set_target_properties(st_lod_music_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	set(music_test_cache "${CMAKE_CURRENT_BINARY_DIR}/music-test-cache")
	file(MAKE_DIRECTORY "${music_test_cache}")
	add_test(NAME lod_music COMMAND st_lod_music_test "${music_test_cache}" "${music_test_cache}/FIRE.GDM")
	set_tests_properties(lod_music PROPERTIES SKIP_RETURN_CODE 77 LABELS "terminal;conformance;audio")
	add_executable(st_lod_wire_test tests/wire.c)
	target_link_libraries(st_lod_wire_test PRIVATE st_lod)
	set_target_properties(st_lod_wire_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	add_test(NAME lod_wire COMMAND st_lod_wire_test)
	set_tests_properties(lod_wire PROPERTIES LABELS "terminal;conformance")
endif()
