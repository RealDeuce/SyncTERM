cmake_minimum_required(VERSION 3.22)
project(cterm_example LANGUAGES C)

if(NOT TARGET STCTerm::CTerm)
	find_package(STCTerm CONFIG REQUIRED)
endif()

add_executable(cterm_example main.c)
target_link_libraries(cterm_example PRIVATE STCTerm::CTerm)
set_target_properties(cterm_example PROPERTIES
	C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

# Each public header must compile without help from earlier includes.
foreach(header st_cterm st_font_catalog st_amiga_font st_codepage st_hyperlink st_audio_runtime audio
		st_history st_utf8 st_music)
	set(unit "${CMAKE_CURRENT_BINARY_DIR}/${header}.c")
	file(GENERATE OUTPUT "${unit}" CONTENT "#include <${header}.h>\n")
	target_sources(cterm_example PRIVATE "${unit}")
endforeach()

if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
	enable_testing()
	add_test(NAME cterm_example COMMAND cterm_example)
endif()
