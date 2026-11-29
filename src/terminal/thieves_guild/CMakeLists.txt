# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tg_assets.inc"
	COMMAND "${CMAKE_COMMAND}" "-DASSETS=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/tg_assets.inc"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/Embed.cmake"
	DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Embed.cmake" "${CMAKE_CURRENT_SOURCE_DIR}/scenes.dat" "${CMAKE_CURRENT_SOURCE_DIR}/TG_ENEMY.DAT"
		"${CMAKE_CURRENT_SOURCE_DIR}/TG_TITLE.DAT" "${CMAKE_CURRENT_SOURCE_DIR}/FRAMES.NEO" "${CMAKE_CURRENT_SOURCE_DIR}/TG_SOUND.SND" "${CMAKE_CURRENT_SOURCE_DIR}/ym-volumes.bin" VERBATIM)

add_library(st_thieves_guild STATIC st_thieves_guild.c "${CMAKE_CURRENT_BINARY_DIR}/tg_assets.inc")
target_include_directories(st_thieves_guild PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(st_thieves_guild PUBLIC st_cterm PRIVATE st_atari_st_audio st_fonts st_screen_mode syncterm_io_error)
set_target_properties(st_thieves_guild PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
	target_compile_options(st_thieves_guild PRIVATE /W4 $<$<CONFIG:Debug>:/WX>)
else()
	target_compile_options(st_thieves_guild PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Debug>:-Werror>)
endif()

if(BUILD_TESTING)
	add_executable(st_thieves_guild_test st_thieves_guild_test.c)
	target_link_libraries(st_thieves_guild_test PRIVATE st_thieves_guild)
	set_target_properties(st_thieves_guild_test PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	add_test(NAME thieves_guild COMMAND st_thieves_guild_test)
endif()
