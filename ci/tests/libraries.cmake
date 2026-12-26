# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause
cmake_minimum_required(VERSION 3.22)
if(NOT IS_ABSOLUTE "${TEST_ROOT}")
	message(FATAL_ERROR "An absolute TEST_ROOT is required")
endif()
unset(ENV{DESTDIR})
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(options -DCMAKE_BUILD_TYPE=Release -DSYNCTERM_INSTALL_LIBRARIES=ON
	-DSYNCTERM_DEPENDENCY_DOWNLOADS=OFF)

function(run)
	execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

# Build a consumer against an independent console with different optional
# backends and no test instrumentation or application dependencies.
set(console "${TEST_ROOT}/console")
set(prefix "${TEST_ROOT}/standalone sdk")
set(libs "${TEST_ROOT}/libs")
run("${CMAKE_COMMAND}" -S "${source}/src/console" -B "${console}" ${options}
	-DBUILD_TESTING=OFF -DST_CONSOLE_SLANG=OFF -DST_CONSOLE_SDL=OFF
	-DST_CONSOLE_X11=OFF -DST_CONSOLE_WAYLAND=OFF)
run("${CMAKE_COMMAND}" --build "${console}" --config Release --parallel 3)
run("${CMAKE_COMMAND}" --install "${console}" --config Release --prefix "${prefix}" --component Development)
run("${CMAKE_COMMAND}" -S "${source}" -B "${libs}" ${options}
	-DBUILD_TESTING=ON -DSYNCTERM_BUILD_APPLICATION=OFF)
run("${CMAKE_COMMAND}" --build "${libs}" --config Release --parallel 3)
run("${CMAKE_CTEST_COMMAND}" --test-dir "${libs}" -C Release -R "^package_"
	--no-tests=error --output-on-failure)
run("${CMAKE_COMMAND}" -Dconfig=Release -Dcase=separate "-Dconsole_prefix=${prefix}"
	-P "${libs}/package-test.cmake")

# Install both configurations into one prefix. A C-only host must inherit
# the C++ link requirement through the second SDK archive.
find_program(ninja ninja)
if(ninja)
	set(fixture "${source}/cmake/tests/package_static")
	set(multi "${TEST_ROOT}/multi")
	set(generator -G "Ninja Multi-Config")
	run("${CMAKE_COMMAND}" -S "${fixture}" -B "${multi}" ${generator} -DTEST_CXX=ON)
	foreach(config Debug Release)
		run("${CMAKE_COMMAND}" --build "${multi}" --config "${config}")
		run("${CMAKE_COMMAND}" --install "${multi}" --config "${config}"
			--component SDK --prefix "${multi}/external/${config}")
		run("${CMAKE_COMMAND}" --install "${multi}" --config "${config}"
			--component Development --prefix "${multi}/package")
	endforeach()
	run("${CMAKE_COMMAND}" -S "${fixture}" -B "${multi}/caller" ${generator}
		-DCONSUME=ON -DTEST_CXX=ON -DTEST_BOTH=ON "-DCMAKE_PREFIX_PATH=${multi}/package"
		"-DArchiveOrder_LIBRARY_DIRS_DEBUG=${multi}/external/Debug/lib"
		"-DArchiveOrder_LIBRARY_DIRS_RELEASE=${multi}/external/Release/lib")
	foreach(config Debug Release)
		run("${CMAKE_COMMAND}" --build "${multi}/caller" --config "${config}")
		run("${CMAKE_CTEST_COMMAND}" --test-dir "${multi}/caller" -C "${config}"
			--no-tests=error --output-on-failure)
	endforeach()
endif()
