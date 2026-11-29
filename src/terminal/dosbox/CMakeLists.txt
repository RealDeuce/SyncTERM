option(ST_LIBDOSBOX "Enable the static libdosbox DOS emulator when available" ON)
if(NOT ST_LIBDOSBOX)
	return()
endif()
find_package(libdosbox CONFIG QUIET COMPONENTS static)
if(NOT TARGET libdosbox::libdosbox_static)
	return()
endif()
include("${PROJECT_SOURCE_DIR}/cmake/SynctermCheckC17Source.cmake")
set(CMAKE_REQUIRED_LIBRARIES libdosbox::libdosbox_static)
unset(ST_DOSBOX_ABI_LINKS CACHE)
syncterm_check_c17_source([=[
#include <libdosbox/libdosbox.h>
int main(void) {
	libdosbox_launch launch = {0};
	libdosbox_text text = {0};
	launch.text = &text;
	const libdosbox_api_v1 *api = libdosbox_get_api(LIBDOSBOX_ABI_V1);
	return !api || !api->run || !launch.text;
}
]=] ST_DOSBOX_ABI_LINKS)
if(NOT ST_DOSBOX_ABI_LINKS)
	return()
endif()
add_library(st_dosbox STATIC st_dosbox.c st_dos_text.c)
set_target_properties(st_dosbox PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(APPLE)
	target_compile_definitions(st_dosbox PRIVATE DOS_COMMAND_MODIFIER=ST_CONSOLE_MODIFIER_GUI)
else()
	target_compile_definitions(st_dosbox PRIVATE DOS_COMMAND_MODIFIER=ST_CONSOLE_MODIFIER_ALT)
endif()
if(MSVC)
	target_compile_options(st_dosbox PRIVATE /W4)
else()
	target_compile_options(st_dosbox PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_include_directories(st_dosbox PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(st_dosbox PRIVATE libdosbox::libdosbox_static st_term st_app_paths st_music st_audio st_ddofx
	st_settings st_fonts st_codepage st_utf8 syncterm_array_list syncterm_path syncterm_filesystem)
set(ST_LITERM_DIRECTORY "" CACHE PATH "LI-TERM directory containing runtime files to embed on Z:")
if(ST_LITERM_DIRECTORY)
	set(inputs)
	foreach(name DPMI16BI.OVL LTERM.DLL RTM.EXE)
		list(APPEND inputs "${ST_LITERM_DIRECTORY}/${name}")
	endforeach()
	add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/literm.inc"
		COMMAND "${CMAKE_COMMAND}" "-DINPUT=${ST_LITERM_DIRECTORY}"
			"-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/literm.inc" -P "${CMAKE_CURRENT_SOURCE_DIR}/EmbedRuntime.cmake"
		DEPENDS ${inputs} EmbedRuntime.cmake VERBATIM)
	target_sources(st_dosbox PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/literm.inc")
	target_compile_definitions(st_dosbox PRIVATE ST_HAVE_LITERM)
endif()
