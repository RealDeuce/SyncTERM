# SPDX-License-Identifier: BSD-2-Clause
cmake_minimum_required(VERSION 3.22)
if(NOT IS_ABSOLUTE "${TEST_ROOT}")
	message(FATAL_ERROR "An absolute TEST_ROOT is required")
endif()
unset(ENV{DESTDIR})
set(source "${CMAKE_CURRENT_LIST_DIR}/package_contract")

function(configure name)
	execute_process(COMMAND "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/${name}"
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib ${ARGN} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

set(app "${TEST_ROOT}/application")
set(outside "${TEST_ROOT}/outside docs")
configure(application -DAPPLICATION=ON "-DCMAKE_INSTALL_DOCDIR=${outside}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "DESTDIR=${TEST_ROOT}/inherited"
	"${CMAKE_COMMAND}" -Dconfig=Release -Dcase=application -P "${app}/package-test.cmake"
	COMMAND_ERROR_IS_FATAL ANY)
if(EXISTS "${outside}" OR EXISTS "${TEST_ROOT}/inherited"
		OR NOT EXISTS "${app}/package-test/Release/moved sdk${outside}/LICENSE")
	message(FATAL_ERROR "Absolute documentation destination escaped application staging")
endif()

function(produce name linkage)
	configure("${name}" "-DLINKAGE=${linkage}" ${ARGN})
	execute_process(COMMAND "${CMAKE_COMMAND}" --build "${TEST_ROOT}/${name}"
		--config Release COMMAND_ERROR_IS_FATAL ANY)
	execute_process(COMMAND "${CMAKE_COMMAND}" --install "${TEST_ROOT}/${name}" --config Release
		--prefix "${TEST_ROOT}/${name}/sdk" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(reject name reason)
	execute_process(COMMAND "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/${name}"
		-DCONSUME=ON "-DCMAKE_PREFIX_PATH=${TEST_ROOT}/current/sdk" ${ARGN}
		RESULT_VARIABLE result ERROR_VARIABLE error)
	if(result EQUAL 0 OR NOT error MATCHES "${reason}")
		message(FATAL_ERROR "${name}: expected ${reason}, got ${result}: ${error}")
	endif()
endfunction()

produce(current SHARED)
configure(matching -DCONSUME=ON "-DCMAKE_PREFIX_PATH=${TEST_ROOT}/current/sdk")
produce(old SHARED -DLEGACY=ON)
reject(previous "STConsole::Console.*0.1.0" "-DPRELOAD=${TEST_ROOT}/old/sdk")
reject(direct "STConsole::Console.*0.1.0" "-DPRELOAD=${TEST_ROOT}/old/sdk" -DDIRECT=ON)
reject(unknown "STConsole::Console.*unknown" "-DPRELOAD=${TEST_ROOT}/old/sdk" -DUNVERSIONED=ON)
foreach(mode RUNTIME STATIC)
	produce("${mode}" "${mode}")
	reject("mismatch-${mode}" "ST_DEP_SDL2_LINKAGE=SHARED"
		"-DSTConsole_DIR=${TEST_ROOT}/${mode}/sdk/lib/cmake/STConsole")
endforeach()
