cmake_minimum_required(VERSION 3.22)
project(console_example LANGUAGES C)

if(NOT TARGET STConsole::Console)
	find_package(STConsole CONFIG REQUIRED)
endif()

add_executable(console_example main.c)
target_link_libraries(console_example PRIVATE STConsole::Console)
set_target_properties(console_example PROPERTIES
	C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

# Each public header must compile without help from earlier includes.
foreach(header st_console st_pixels st_controller_event io_error)
	set(unit "${CMAKE_CURRENT_BINARY_DIR}/${header}.c")
	file(GENERATE OUTPUT "${unit}" CONTENT "#include <${header}.h>\n")
	target_sources(console_example PRIVATE "${unit}")
endforeach()

if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
	enable_testing()
	add_test(NAME console_example COMMAND console_example)
endif()

# Link the optional desktop entry point without opening a window in CTest.
if(TARGET STConsole::Main)
	add_executable(console_desktop main.c)
	target_link_libraries(console_desktop PRIVATE STConsole::Main)
	set_target_properties(console_desktop PROPERTIES
		C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
endif()
