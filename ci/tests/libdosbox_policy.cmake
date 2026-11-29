# Exercise discovery without relying on the runner's installed DOS package.
cmake_minimum_required(VERSION 3.22)
file(MAKE_DIRECTORY "${TEST_ROOT}/source" "${TEST_ROOT}/incompatible/include/libdosbox")
# A linkable v1 package could run guests with its own SDL clock.
file(WRITE "${TEST_ROOT}/incompatible/include/libdosbox/libdosbox.h" [=[
#define LIBDOSBOX_ABI_V1 1u
typedef struct { void *context; } libdosbox_text;
typedef struct { const libdosbox_text *text; } libdosbox_launch;
typedef struct { int (*run)(const libdosbox_launch *, void *); } libdosbox_api_v1;
static inline const libdosbox_api_v1 *libdosbox_get_api(unsigned abi) {
	static const libdosbox_api_v1 api = {0};
	return abi == LIBDOSBOX_ABI_V1 ? &api : 0;
}
]=])
file(WRITE "${TEST_ROOT}/incompatible/libdosboxConfig.cmake" [=[
add_library(libdosbox::libdosbox_static INTERFACE IMPORTED)
set_target_properties(libdosbox::libdosbox_static PROPERTIES
	INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/include")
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
check(required-old "links with ABI v2" -DST_LIBDOSBOX=ON ${old})
check(invalid "must be AUTO, ON, or OFF" -DST_LIBDOSBOX=OTHER)
