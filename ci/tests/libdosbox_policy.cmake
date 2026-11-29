# Exercise discovery without relying on the runner's installed DOS package.
cmake_minimum_required(VERSION 3.22)
file(MAKE_DIRECTORY "${TEST_ROOT}/source" "${TEST_ROOT}/incompatible")
file(WRITE "${TEST_ROOT}/incompatible/libdosboxConfig.cmake" [=[
add_library(libdosbox::libdosbox_static INTERFACE IMPORTED)
set_target_properties(libdosbox::libdosbox_static PROPERTIES
	INTERFACE_COMPILE_DEFINITIONS "libdosbox_launch=missing_launch_type")
]=])
file(WRITE "${TEST_ROOT}/source/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(DosPolicy C)
set(SYNCTERM_C_STANDARD 17)
add_subdirectory("${adapter}" dosbox)
if(TARGET st_dosbox)
	message(FATAL_ERROR "Unexpected emulator target")
endif()
]=])

function(check name expected_error)
	execute_process(COMMAND "${CMAKE_COMMAND}" -S "${TEST_ROOT}/source" -B "${TEST_ROOT}/${name}"
		"-Dadapter=${CMAKE_CURRENT_LIST_DIR}/../../src/terminal/dosbox" ${ARGN}
		RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
	if(expected_error STREQUAL "")
		if(NOT result EQUAL 0)
			message(FATAL_ERROR "${name}: ${out}\n${err}")
		endif()
	elseif(result EQUAL 0 OR NOT err MATCHES "${expected_error}")
		message(FATAL_ERROR "${name}: expected '${expected_error}': ${out}\n${err}")
	endif()
endfunction()

set(missing -DCMAKE_DISABLE_FIND_PACKAGE_libdosbox=ON)
set(old "-Dlibdosbox_DIR=${TEST_ROOT}/incompatible")
check(default "" ${missing})
check(off "" -DST_LIBDOSBOX=OFF ${old})
check(required "requires the libdosbox static" -DST_LIBDOSBOX=ON ${missing})
check(auto-old "" -DST_LIBDOSBOX=AUTO ${old})
check(required-old "links with ABI v1" -DST_LIBDOSBOX=ON ${old})
check(invalid "must be AUTO, ON, or OFF" -DST_LIBDOSBOX=OTHER)
