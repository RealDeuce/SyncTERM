# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
get_filename_component(modules "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${modules}/SynctermDependencies.cmake")
foreach(platform posix windows apple)
	set(WIN32 FALSE)
	set(APPLE FALSE)
	if(platform STREQUAL "windows")
		set(WIN32 TRUE)
	elseif(platform STREQUAL "apple")
		set(APPLE TRUE)
	endif()
	set(ST_DEP_POLICY_LINKAGE AUTO CACHE STRING "" FORCE)
	syncterm_dependency_options(POLICY RUNTIME)
	if(platform STREQUAL "posix")
		set(expected RUNTIME)
	else()
		set(expected STATIC)
	endif()
	if(NOT ST_DEP_POLICY_MODE STREQUAL expected)
		message(FATAL_ERROR "Wrong automatic ${platform} policy")
	endif()
	set(SYNCTERM_STATIC_DEPENDENCIES ON)
	syncterm_dependency_options(POLICY RUNTIME)
	if(NOT ST_DEP_POLICY_MODE STREQUAL "STATIC")
		message(FATAL_ERROR "Static preference lost on ${platform}")
	endif()
	syncterm_dependency_options(OPENSSL SHARED)
	if(platform STREQUAL "posix" AND NOT ST_DEP_OPENSSL_MODE STREQUAL "SHARED")
		message(FATAL_ERROR "Non-crypto policy changed the crypto provider")
	endif()
	foreach(mode STATIC SHARED RUNTIME)
		set(ST_DEP_POLICY_LINKAGE "${mode}" CACHE STRING "" FORCE)
		syncterm_dependency_options(POLICY RUNTIME)
		if(NOT ST_DEP_POLICY_MODE STREQUAL mode)
			message(FATAL_ERROR "Explicit linkage lost on ${platform}")
		endif()
	endforeach()
	set(SYNCTERM_STATIC_DEPENDENCIES OFF)
endforeach()
function(run label expect)
	execute_process(COMMAND ${ARGN} RESULT_VARIABLE result
		OUTPUT_FILE "${TEST_ROOT}/${label}.log" ERROR_FILE "${TEST_ROOT}/${label}.err")
	if((expect AND NOT result EQUAL 0) OR (NOT expect AND result EQUAL 0))
		message(FATAL_ERROR "Unexpected ${label} result ${result}; see ${TEST_ROOT}/${label}.log/.err")
	endif()
endfunction()
file(MAKE_DIRECTORY "${TEST_ROOT}")
set(source "${CMAKE_CURRENT_LIST_DIR}/dependency_fixture")
foreach(kind STATIC SHARED)
	run("provide-${kind}" TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/provide-${kind}"
		"-DPROVIDE=${kind}" "-DCMAKE_INSTALL_PREFIX=${TEST_ROOT}/prefix-${kind}")
	run("build-${kind}" TRUE "${CMAKE_COMMAND}" --build "${TEST_ROOT}/provide-${kind}" --target install)
endforeach()
# Configure only. An empty prefix forces the pinned fallback without fetching it.
if(NOT CMAKE_HOST_WIN32 AND NOT CMAKE_HOST_APPLE)
	set(botan "${CMAKE_COMMAND}" -S "${source}" "-DPROJECT_MODULES=${modules}"
		-DDEPENDENCY_NAME=BOTAN -DSYNCTERM_DEPENDENCY_DOWNLOADS=OFF
		"-DST_DEP_BOTAN_ARCHIVE=${TEST_ROOT}/unused.tar")
	run(botan-installed TRUE ${botan} -B "${TEST_ROOT}/botan-installed"
		-DST_DEP_BOTAN_SOURCE=AUTO "-DST_DEP_BOTAN_ROOT=${TEST_ROOT}/prefix-SHARED" -DEXPECTED=SHARED)
	run(botan-fallback TRUE ${botan} -B "${TEST_ROOT}/botan-fallback"
		-DST_DEP_BOTAN_SOURCE=AUTO "-DST_DEP_BOTAN_ROOT=${TEST_ROOT}/empty" -DEXPECTED=STATIC)
	run(botan-shared TRUE ${botan} -B "${TEST_ROOT}/botan-shared"
		-DST_DEP_BOTAN_SOURCE=BUNDLED -DST_DEP_BOTAN_LINKAGE=SHARED -DEXPECTED=SHARED)

	# Probe both missing headers and a runtime SDK with no linkable shared library.
	set(sdl "${CMAKE_COMMAND}" -S "${source}" "-DPROJECT_MODULES=${modules}"
		-DDEPENDENCY_NAME=SDL2 -DSYNCTERM_DEPENDENCY_DOWNLOADS=OFF
		"-DST_DEP_SDL2_ARCHIVE=${TEST_ROOT}/unused.tar")
	run(sdl-fallback TRUE ${sdl} -B "${TEST_ROOT}/sdl-fallback" -DEXERCISE_BUNDLED_LINK=ON
		-DST_DEP_SDL2_SOURCE=AUTO "-DST_DEP_SDL2_ROOT=${TEST_ROOT}/empty" -DEXPECTED=STATIC)
	run(sdl-link-first TRUE ${sdl} -B "${TEST_ROOT}/sdl-link-first" -DLINK_FIRST=ON
		-DST_DEP_SDL2_SOURCE=AUTO "-DST_DEP_SDL2_ROOT=${TEST_ROOT}/empty" -DEXPECTED=STATIC)
	run(sdl-transitive TRUE ${sdl} -B "${TEST_ROOT}/sdl-transitive" -DEXERCISE_BUNDLED_LINK=ON
		-DST_DEP_SDL2_SOURCE=AUTO "-DST_DEP_SDL2_ROOT=${TEST_ROOT}/prefix-STATIC" -DEXPECTED=RUNTIME)
	run(sdl-runtime FALSE ${sdl} -B "${TEST_ROOT}/sdl-runtime"
		-DST_DEP_SDL2_SOURCE=BUNDLED -DST_DEP_SDL2_LINKAGE=RUNTIME -DEXPECTED=RUNTIME)
	file(READ "${TEST_ROOT}/sdl-runtime.err" error)
	if(NOT error MATCHES "RUNTIME needs installed development headers")
		message(FATAL_ERROR "Expected rejection of bundled RUNTIME linkage")
	endif()
	run(pipewire-auto FALSE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/pipewire-auto"
		"-DPROJECT_MODULES=${modules}" -DDEPENDENCY_NAME=PIPEWIRE -DST_DEP_PIPEWIRE_SOURCE=BUNDLED
		-DSYNCTERM_DEPENDENCY_DOWNLOADS=OFF)
	file(READ "${TEST_ROOT}/pipewire-auto.err" error)
	if(NOT error MATCHES "Pinned PipeWire requires SHARED")
		message(FATAL_ERROR "Bundled PipeWire must require explicit shared linkage")
	endif()
endif()
# The static SDL2 SDK exports its link dependencies as a
# CMake target. Its Windows headers rename the entry point by default.
set(sdl_fixture "${TEST_ROOT}/sdl-sdk")
file(MAKE_DIRECTORY "${sdl_fixture}")
file(WRITE "${sdl_fixture}/fixture.h" [=[
#ifndef SDL_MAIN_HANDLED
#define main SDL_main
#endif
int st_fixture(void);
]=])
file(WRITE "${sdl_fixture}/SDL2Config.cmake" [=[
find_library(archive NAMES fixture PATHS "${CMAKE_CURRENT_LIST_DIR}/../prefix-STATIC/lib" NO_DEFAULT_PATH REQUIRED)
add_library(SDL2::SDL2-static STATIC IMPORTED)
set_target_properties(SDL2::SDL2-static PROPERTIES IMPORTED_LOCATION "${archive}")
]=])
run(sdl-package TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/sdl-package"
	"-DPROJECT_MODULES=${modules}" -DDEPENDENCY_NAME=SDL2 -DEXPECTED=STATIC
	-DST_DEP_SDL2_LINKAGE=STATIC -DST_DEP_SDL2_LIBRARIES=SDL2::SDL2-static
	"-DSDL2_DIR=${sdl_fixture}" "-DST_DEP_SDL2_INCLUDE_DIR=${sdl_fixture}")
# Packaged librashader headers can live in a subdirectory of the include root.
set(rashader_prefix "${TEST_ROOT}/rashader-prefix")
file(MAKE_DIRECTORY "${rashader_prefix}/include/librashader")
file(COPY "${TEST_ROOT}/prefix-SHARED/include/fixture.h" DESTINATION "${rashader_prefix}/include/librashader")
run(rashader-headers TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/rashader-headers"
	"-DPROJECT_MODULES=${modules}" -DDEPENDENCY_NAME=LIBRASHADER -DEXPECTED=RUNTIME
	-DST_DEP_LIBRASHADER_LINKAGE=RUNTIME "-DST_DEP_LIBRASHADER_ROOT=${rashader_prefix}")
# The signed macOS packager supplies FindOpenSSL hints for its cached archives.
run(openssl-hints TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/openssl-hints"
	"-DPROJECT_MODULES=${modules}" -DDEPENDENCY_NAME=OPENSSL -DEXPECTED=STATIC
	"-DOPENSSL_ROOT_DIR=${TEST_ROOT}/prefix-STATIC" -DOPENSSL_USE_STATIC_LIBS=TRUE)
run(openssl-overrides TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/openssl-overrides"
	"-DPROJECT_MODULES=${modules}" -DDEPENDENCY_NAME=OPENSSL
	"-DOPENSSL_ROOT_DIR=${TEST_ROOT}/prefix-STATIC" -DOPENSSL_USE_STATIC_LIBS=TRUE
	"-DST_DEP_OPENSSL_ROOT=${TEST_ROOT}/prefix-SHARED" -DST_DEP_OPENSSL_LINKAGE=SHARED
	-DEXPECTED=SHARED)
foreach(mode STATIC SHARED RUNTIME)
	foreach(kind STATIC SHARED)
		set(success FALSE)
		if(mode STREQUAL kind OR mode STREQUAL "RUNTIME")
			set(success TRUE)
		endif()
		run("select-${mode}-${kind}" "${success}" "${CMAKE_COMMAND}" -S "${source}"
			-B "${TEST_ROOT}/select-${mode}-${kind}" "-DPROJECT_MODULES=${modules}"
			"-DST_DEP_FIXTURE_LINKAGE=${mode}" "-DST_DEP_FIXTURE_ROOT=${TEST_ROOT}/prefix-${kind}"
			"-DEXPECTED=${mode}")
	endforeach()
endforeach()
# Change linkage in an existing cache: a previous success must not hide failure.
run(reconfigure FALSE "${CMAKE_COMMAND}" -S "${source}"
	-B "${TEST_ROOT}/select-RUNTIME-SHARED" "-DST_DEP_FIXTURE_LINKAGE=STATIC")
run(transitive TRUE "${CMAKE_COMMAND}" -S "${source}"
	-B "${TEST_ROOT}/transitive" "-DPROJECT_MODULES=${modules}"
	-DST_DEP_FIXTURE_LINKAGE=RUNTIME "-DST_DEP_FIXTURE_ROOT=${TEST_ROOT}/prefix-SHARED"
	-DEXPECTED=RUNTIME -DEXERCISE_TRANSITIVE=ON)
run(transitive-build TRUE "${CMAKE_COMMAND}" --build "${TEST_ROOT}/transitive")
run(provide-cxx TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/provide-cxx"
	-DPROVIDE=STATIC -DPROVIDE_CXX=ON "-DCMAKE_INSTALL_PREFIX=${TEST_ROOT}/prefix-cxx")
run(build-cxx TRUE "${CMAKE_COMMAND}" --build "${TEST_ROOT}/provide-cxx" --target install)
run(select-cxx TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/select-cxx"
	"-DPROJECT_MODULES=${modules}" -DST_DEP_FIXTURE_LINKAGE=STATIC
	"-DST_DEP_FIXTURE_ROOT=${TEST_ROOT}/prefix-cxx" -DEXPECTED=STATIC -DEXERCISE_CXX=ON)
run(link-cxx TRUE "${CMAKE_COMMAND}" --build "${TEST_ROOT}/select-cxx")
file(READ "${TEST_ROOT}/select-cxx/consumer-language.txt" language)
if(NOT language STREQUAL CXX)
	message(FATAL_ERROR "Installed C++ archives must select the C++ link driver")
endif()
run(provide-api TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/provide-api"
	-DPROVIDE=STATIC -DPROVIDE_RECIPE_API=ON "-DCMAKE_INSTALL_PREFIX=${TEST_ROOT}/prefix-api")
run(build-api TRUE "${CMAKE_COMMAND}" --build "${TEST_ROOT}/provide-api" --target install)
foreach(recipe BROTLI LCMS2)
	foreach(kind complete missing)
		set(prefix "${TEST_ROOT}/prefix-api")
		set(success TRUE)
		if(kind STREQUAL missing)
			set(prefix "${TEST_ROOT}/prefix-STATIC")
			set(success FALSE)
		endif()
		run("probe-${recipe}-${kind}" ${success} "${CMAKE_COMMAND}" -S "${source}"
			-B "${TEST_ROOT}/probe-${recipe}-${kind}" "-DPROJECT_MODULES=${modules}"
			-DST_DEP_FIXTURE_LINKAGE=STATIC "-DST_DEP_FIXTURE_ROOT=${prefix}"
			-DEXPECTED=STATIC "-DEXERCISE_RECIPE_PROBE=${recipe}")
	endforeach()
endforeach()
if(CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|FreeBSD)$")
	# Model an arm64-only Homebrew archive on a host with a native linker.
	file(WRITE "${TEST_ROOT}/lipo" [=[#!/bin/sh
test -f "$1" && test "$2" = -verify_arch && test "$#" = 3 && test "$3" = arm64
]=])
	file(CHMOD "${TEST_ROOT}/lipo" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
	foreach(archs arm64 x86_64 arm64,x86_64)
		set(success FALSE)
		if(archs STREQUAL "arm64")
			set(success TRUE)
		endif()
		run("archive-${archs}" ${success} "${CMAKE_COMMAND}" -S "${source}"
			-B "${TEST_ROOT}/archive-${archs}" "-DPROJECT_MODULES=${modules}"
			"-DST_DEP_FIXTURE_ROOT=${TEST_ROOT}/prefix-STATIC" -DEXPECTED=STATIC
			"-Dlipo=${TEST_ROOT}/lipo" "-DEXERCISE_ARCHS=${archs}")
	endforeach()
	set(sdk "${TEST_ROOT}/native-sdk")
	file(MAKE_DIRECTORY "${sdk}/usr")
	file(COPY "${TEST_ROOT}/prefix-SHARED/" DESTINATION "${sdk}/usr")
	run(native-sdk TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/native-default"
		"-DPROJECT_MODULES=${modules}" -DEXERCISE_NATIVE_SDK=ON "-DNATIVE_SDK=${sdk}"
		-DST_DEP_FIXTURE_LINKAGE=AUTO -DEXPECTED=SHARED)
	run(native-explicit TRUE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/native-explicit"
		"-DPROJECT_MODULES=${modules}" -DEXERCISE_NATIVE_SDK=ON "-DNATIVE_SDK=${sdk}"
		-DST_DEP_FIXTURE_LINKAGE=STATIC "-DST_DEP_FIXTURE_ROOT=${TEST_ROOT}/prefix-STATIC"
		-DEXPECTED=STATIC)
	file(MAKE_DIRECTORY "${TEST_ROOT}/missing-sdk")
	run(native-absent FALSE "${CMAKE_COMMAND}" -S "${source}" -B "${TEST_ROOT}/native-absent"
		"-DPROJECT_MODULES=${modules}" -DEXERCISE_NATIVE_SDK=ON
		"-DNATIVE_SDK=${TEST_ROOT}/missing-sdk" -DST_DEP_FIXTURE_LINKAGE=AUTO -DEXPECTED=SHARED)
endif()
