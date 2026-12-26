# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

cmake_minimum_required(VERSION 3.22)

# One driver for POSIX and Windows: native-command failures must not be hidden
# by shell pipelines or PowerShell's handling of nonzero native exit codes.
get_filename_component(_project "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
foreach(_setting IN ITEMS SOURCE_DIR BUILD_DIR PROFILE BUILD_TYPE PACKAGE_NAME)
	if(NOT DEFINED CI_${_setting} AND NOT "$ENV{CI_${_setting}}" STREQUAL "")
		set(CI_${_setting} "$ENV{CI_${_setting}}")
	endif()
endforeach()
if(NOT DEFINED SYNCTERM_CI_MODE)
	if(NOT "$ENV{SYNCTERM_CI_MODE}" STREQUAL "")
		set(SYNCTERM_CI_MODE "$ENV{SYNCTERM_CI_MODE}")
	else()
		set(SYNCTERM_CI_MODE build)
	endif()
endif()
if(NOT SYNCTERM_CI_MODE STREQUAL build AND NOT SYNCTERM_CI_MODE STREQUAL full-test)
	message(FATAL_ERROR "Unknown SYNCTERM_CI_MODE: ${SYNCTERM_CI_MODE}")
endif()
if(NOT DEFINED CI_SOURCE_DIR)
	set(CI_SOURCE_DIR "${_project}")
endif()
if(NOT DEFINED CI_BUILD_DIR)
	set(CI_BUILD_DIR "${_project}/build-ci")
endif()
if(NOT DEFINED CI_PROFILE)
	set(CI_PROFILE native)
endif()
if(NOT DEFINED CI_BUILD_TYPE)
	set(CI_BUILD_TYPE RelWithDebInfo)
endif()
get_filename_component(CI_SOURCE_DIR "${CI_SOURCE_DIR}" ABSOLUTE)
get_filename_component(CI_BUILD_DIR "${CI_BUILD_DIR}" ABSOLUTE)
if(CI_SOURCE_DIR STREQUAL CI_BUILD_DIR)
	message(FATAL_ERROR "CI requires an out-of-source build")
endif()
set(_reports "${CI_BUILD_DIR}/reports")
file(MAKE_DIRECTORY "${_reports}")
# Do not publish results or binaries left by an earlier attempt in this tree.
file(REMOVE "${_reports}/junit.xml" "${_reports}/execution.txt"
	"${_reports}/libdosbox-configure.log" "${_reports}/libdosbox-build.log"
	"${_reports}/capabilities.txt" "${_reports}/build.log" "${_reports}/test.log"
	"${_reports}/artifact-configure.log" "${_reports}/artifact-build.log"
	"${_reports}/artifact-configuration.txt"
	"${_reports}/package.log"
	"${_reports}/CMakeConfigureLog.yaml" "${_reports}/CMakeError.log"
	"${_reports}/CMakeOutput.log")
file(GLOB _old_sanitizer_reports "${_reports}/asan.*" "${_reports}/ubsan.*"
	"${_reports}/loader.*")
if(_old_sanitizer_reports)
	file(REMOVE ${_old_sanitizer_reports})
endif()
file(GLOB _old_apps "${CI_BUILD_DIR}/artifacts/syncterm*"
	"${CI_BUILD_DIR}/artifacts/SyncTERM.app" "${CI_BUILD_DIR}/artifacts/libgcc_s_*.dll"
	"${CI_BUILD_DIR}/artifacts/libstdc++-*.dll" "${CI_BUILD_DIR}/artifacts/libwinpthread-*.dll")
if(_old_apps)
	file(REMOVE_RECURSE ${_old_apps})
endif()
file(GLOB _old_packages "${CI_BUILD_DIR}/packages/syncterm-*.zip")
if(_old_packages)
	file(REMOVE ${_old_packages})
endif()
file(WRITE "${_reports}/environment.txt"
	"Host: ${CMAKE_HOST_SYSTEM_NAME} ${CMAKE_HOST_SYSTEM_VERSION}\n"
	"CMake: ${CMAKE_VERSION}\nProfile: ${CI_PROFILE}\nMode: ${SYNCTERM_CI_MODE}\n"
	"CC: $ENV{CC}\nCXX: $ENV{CXX}\nDISPLAY: $ENV{DISPLAY}\n"
	"WAYLAND_DISPLAY: $ENV{WAYLAND_DISPLAY}\n")
file(APPEND "${_reports}/environment.txt"
	"TERM: $ENV{TERM}\nTERMINFO: $ENV{TERMINFO}\n"
	"XDG_RUNTIME_DIR: $ENV{XDG_RUNTIME_DIR}\n")

function(ci_command name)
	message(STATUS "CI ${name}")
	if(CMAKE_HOST_WIN32)
		execute_process(COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass
			-File "${_project}/ci/log.ps1" "${_reports}/${name}.log" ${ARGN}
			WORKING_DIRECTORY "${CI_SOURCE_DIR}" RESULT_VARIABLE _results)
	else()
		find_program(_sh sh REQUIRED)
		find_program(_tee tee REQUIRED)
		# Arguments are positional, never interpolated into shell code. Both
		# pipeline statuses matter: tee must not hide compiler/test failures.
		execute_process(COMMAND "${_sh}" -c [=[exec "$@" 2>&1]=] ci-log ${ARGN}
			COMMAND "${_tee}" "${_reports}/${name}.log"
			WORKING_DIRECTORY "${CI_SOURCE_DIR}" RESULTS_VARIABLE _results)
	endif()
	foreach(_result IN LISTS _results)
		if(NOT "${_result}" STREQUAL "0")
			if(name STREQUAL configure OR name STREQUAL artifact-configure)
				# CMake moved probe diagnostics to YAML in 3.26. Keep either
				# format even when configure fails before capabilities exist.
				foreach(_log IN ITEMS CMakeConfigureLog.yaml CMakeError.log CMakeOutput.log)
					if(EXISTS "${CI_BUILD_DIR}/CMakeFiles/${_log}")
						file(COPY "${CI_BUILD_DIR}/CMakeFiles/${_log}" DESTINATION "${_reports}")
					endif()
				endforeach()
			endif()
			message(FATAL_ERROR "CI ${name} failed (${_result})")
		endif()
	endforeach()
endfunction()

if("$ENV{CMAKE_BUILD_PARALLEL_LEVEL}" STREQUAL "")
	set(ENV{CMAKE_BUILD_PARALLEL_LEVEL} 4)
endif()
set(_options -DST_CTERM_TEST_EXTERNAL_ASSETS=OFF)
set(_test_build OFF)
if(SYNCTERM_CI_MODE STREQUAL full-test)
	set(_test_build ON)
endif()
set(_cross FALSE)
if(CI_PROFILE STREQUAL minimal)
	list(APPEND _options -DCRYPTO_BACKEND=none -DSYNCTERM_ENABLE_UNIFONT=OFF
		-DST_CONSOLE_X11=OFF -DST_CONSOLE_WAYLAND=OFF -DST_CONSOLE_SDL=OFF
		-DST_AUDIO_FILE_SNDFILE=OFF -DST_PIXEL_IMAGE_JXL=OFF)
	foreach(_backend IN ITEMS ALSA OSS PORTAUDIO PULSE_AUDIO PIPEWIRE SDL CORE_AUDIO WASAPI)
		list(APPEND _options "-DST_AUDIO_${_backend}=OFF")
	endforeach()
elseif(CI_PROFILE STREQUAL sanitizers)
	set(CI_BUILD_TYPE Debug)
	list(APPEND _options -C "${CMAKE_CURRENT_LIST_DIR}/sanitizers.cmake")
elseif(CI_PROFILE STREQUAL mixed-linkage)
	# Keep the usual runtime backends, build a pinned static decoder with its
	# independently selected prerequisites, and directly link the image decoder.
	list(APPEND _options -DST_DEP_SNDFILE_LINKAGE=STATIC -DST_DEP_SNDFILE_SOURCE=BUNDLED
		-DST_DEP_JXL_LINKAGE=SHARED -DST_PIXEL_IMAGE_JXL=ON)
elseif(CI_PROFILE MATCHES "^macos-(x86_64|universal)$")
	set(_architectures x86_64)
	if(CI_PROFILE STREQUAL macos-universal)
		set(_architectures "arm64;x86_64")
	endif()
	# A cache script preserves the architecture list through command wrappers.
	file(WRITE "${_reports}/macos-architectures.cmake"
		"set(CMAKE_OSX_ARCHITECTURES [==[${_architectures}]==] CACHE STRING \"macOS target architectures\" FORCE)\n")
	set(_dos_toolchain -C "${_reports}/macos-architectures.cmake")
	list(APPEND _options ${_dos_toolchain})
	set(_test_build OFF)
elseif(CI_PROFILE MATCHES "^mingw(32|64)-cross$")
	set(_cross TRUE)
	set(CI_MINGW_BITS "${CMAKE_MATCH_1}")
	set(_dos_toolchain "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_CURRENT_LIST_DIR}/mingw.cmake"
		"-DCI_MINGW_BITS=${CI_MINGW_BITS}")
	list(APPEND _options ${_dos_toolchain} -DCRYPTO_BACKEND=none)
elseif(NOT CI_PROFILE MATCHES "^(native|libdosbox)$")
	message(FATAL_ERROR "Unknown CI_PROFILE: ${CI_PROFILE}")
endif()
if(CI_PROFILE STREQUAL libdosbox OR _dos_toolchain)
	set(_dos_build "${CI_BUILD_DIR}/libdosbox")
	ci_command(libdosbox-configure "${CMAKE_COMMAND}" -S "${CI_SOURCE_DIR}/ci/libdosbox" -B "${_dos_build}" ${_dos_toolchain})
	file(READ "${_dos_build}/prefix.txt" _dos_prefix)
	ci_command(libdosbox-build "${CMAKE_COMMAND}" --build "${_dos_build}" --config MinSizeRel)
	set(_dos_options -DST_LIBDOSBOX=ON "-Dlibdosbox_DIR=${_dos_prefix}/lib/cmake/libdosbox" -DST_LIBZIP=ON)
	if(CMAKE_HOST_WIN32)
		if("$ENV{CI_CACHE_DEPENDENCY_INSTALLS}" STREQUAL "1")
			# GitLab restores before CMake detects the actual compiler and SDK.
			# The libdosbox prefix already fingerprints both and the workspace.
			execute_process(COMMAND git ls-files --stage -- cmake/dependencies
				"cmake/SynctermDepend*.cmake" ci/mingw-toolchains.json ci/windows.ps1 ci/run.cmake
				WORKING_DIRECTORY "${CI_SOURCE_DIR}" OUTPUT_VARIABLE _inputs
				COMMAND_ERROR_IS_FATAL ANY)
			string(SHA256 _key "${_inputs}|${_dos_prefix}|${CMAKE_VERSION}|${CI_BUILD_TYPE}|$ENV{CI_EXTRA_CMAKE_ARGS}|$ENV{CL}|$ENV{_CL_}|$ENV{LINK}|$ENV{RUSTFLAGS}")
			list(APPEND _options "-DSYNCTERM_CI_DEPENDENCY_KEY=${_key}")
			if("$ENV{CMAKE_GENERATOR}" MATCHES "^Visual Studio")
				list(APPEND _options "-DCMAKE_CONFIGURATION_TYPES=${CI_BUILD_TYPE}")
			endif()
		endif()
		# The installed release archives use the release MSVC runtime.
		list(APPEND _dos_options "-DCMAKE_TRY_COMPILE_CONFIGURATION=${CI_BUILD_TYPE}")
	endif()
	if(CI_PROFILE STREQUAL libdosbox)
		if(NOT CMAKE_HOST_WIN32)
			find_program(_pkg_config NAMES pkg-config pkgconf REQUIRED)
			execute_process(COMMAND "${_pkg_config}" --exists libzip RESULT_VARIABLE _missing_zip)
			if(_missing_zip)
				list(APPEND _dos_options -DST_DEP_LIBZIP_LINKAGE=STATIC)
			endif()
		endif()
	endif()
else()
	set(_dos_options -DST_LIBDOSBOX=OFF)
endif()
if((CMAKE_HOST_WIN32 OR CMAKE_HOST_APPLE OR _cross) AND NOT CI_PROFILE STREQUAL minimal)
	# Distribution builds include these adapters even on a clean SDK.
	list(APPEND _options -DST_TRACKER_OPENMPT=ON -DST_LIBZIP=ON -DST_CONTROLLER_USE_HIDAPI=ON
		-DST_AUDIO_FILE_SNDFILE=ON -DST_PIXEL_IMAGE_JPEG=ON -DST_PIXEL_IMAGE_JXL=ON)
	if(CMAKE_HOST_WIN32 OR _cross)
		list(APPEND _options -DST_AUDIO_WASAPI=ON)
	elseif(CMAKE_HOST_APPLE)
		list(APPEND _options -DST_CONTROLLER_USE_LIBUSB=ON)
	endif()
endif()
list(APPEND _options "-DCMAKE_BUILD_TYPE=${CI_BUILD_TYPE}")
# Absolute compiler filenames may contain spaces on Windows. Pass those as
# individual CMake arguments; leave command-with-flags CC/CXX values alone.
foreach(_language IN ITEMS C CXX)
	if(_language STREQUAL C)
		set(_environment_compiler "$ENV{CC}")
	else()
		set(_environment_compiler "$ENV{CXX}")
	endif()
	if(IS_ABSOLUTE "${_environment_compiler}" AND EXISTS "${_environment_compiler}")
		file(TO_CMAKE_PATH "${_environment_compiler}" _compiler)
		list(APPEND _options "-DCMAKE_${_language}_COMPILER=${_compiler}")
	endif()
endforeach()
# A CMake list, not shell text: paths containing spaces remain one argument.
list(APPEND _options $ENV{CI_EXTRA_CMAKE_ARGS})
list(APPEND _options ${_dos_options})
if(_test_build)
	list(APPEND _options -DST_CONSOLE_TEST=ON -DBUILD_TESTING=ON)
else()
	list(APPEND _options -DST_CONSOLE_TEST=OFF -DBUILD_TESTING=OFF)
endif()

# Installed consumers are independent projects and do not inherit sanitizer flags.
set(_packages OFF)
if(_test_build AND NOT CI_PROFILE STREQUAL sanitizers)
	set(_packages ON)
endif()
list(APPEND _options "-DSYNCTERM_INSTALL_LIBRARIES=${_packages}")

ci_command(configure "${CMAKE_COMMAND}" -S "${CI_SOURCE_DIR}"
	-B "${CI_BUILD_DIR}" ${_options})
file(STRINGS "${CI_BUILD_DIR}/CMakeCache.txt" _testing REGEX "^BUILD_TESTING:[^=]+=")
string(REGEX REPLACE "^[^=]*=" "" _testing "${_testing}")
if(_test_build AND NOT _testing)
	message(FATAL_ERROR "CI requires BUILD_TESTING=ON")
endif()
file(STRINGS "${CI_BUILD_DIR}/CMakeCache.txt" _capabilities REGEX
	"^(ST_|SYNCTERM_|CRYPTO_BACKEND:|CMAKE_(C|CXX|OBJC)_COMPILER[:_]|CMAKE_SYSTEM_)")
string(REPLACE ";" "\n" _capabilities "${_capabilities}")
file(WRITE "${_reports}/capabilities.txt" "${_capabilities}\n")
file(STRINGS "${_reports}/configure.log" _provider REGEX "crypto provider:")
file(APPEND "${_reports}/capabilities.txt" "${_provider}\n")
if(EXISTS "${CI_BUILD_DIR}/syncterm-configuration.txt")
	file(READ "${CI_BUILD_DIR}/syncterm-configuration.txt" _summary)
	file(APPEND "${_reports}/capabilities.txt" "\n${_summary}")
endif()
file(GLOB _configs "${CI_BUILD_DIR}/*/*config.h")
foreach(_header IN LISTS _configs)
	file(STRINGS "${_header}" _defines REGEX "^#define (ST_|SYNCTERM_)")
	string(REPLACE ";" "\n" _defines "${_defines}")
	get_filename_component(_name "${_header}" NAME)
	file(APPEND "${_reports}/capabilities.txt" "\n${_name}:\n${_defines}\n")
endforeach()
ci_command(build "${CMAKE_COMMAND}" --build "${CI_BUILD_DIR}"
	--config "${CI_BUILD_TYPE}" --parallel "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")

if(NOT _test_build)
	file(WRITE "${_reports}/execution.txt"
		"Build and artifacts only: test targets disabled; no tests executed.\n")
elseif(_cross)
	# These tests run host CMake, compile and link target consumers, then stop.
	get_filename_component(_cmake_bin "${CMAKE_COMMAND}" DIRECTORY)
	find_program(_ctest NAMES ctest HINTS "${_cmake_bin}" REQUIRED)
	ci_command(test "${_ctest}" --test-dir "${CI_BUILD_DIR}" -C "${CI_BUILD_TYPE}"
		-R "^package_" --no-tests=error --output-on-failure --output-junit "${_reports}/junit.xml")
	file(WRITE "${_reports}/execution.txt"
		"Cross-compilation only: application and test targets built; no target tests executed.\n")
	message(STATUS "Cross-build complete; target tests were NOT executed")
else()
	file(WRITE "${_reports}/execution.txt" "Native test execution\n")
	get_filename_component(_cmake_bin "${CMAKE_COMMAND}" DIRECTORY)
	find_program(_ctest NAMES ctest HINTS "${_cmake_bin}" REQUIRED)
	if("$ENV{CTEST_PARALLEL_LEVEL}" STREQUAL "")
		set(ENV{CTEST_PARALLEL_LEVEL} 1)
	endif()
	set(_saved_ld_debug "$ENV{LD_DEBUG}")
	set(_saved_ld_debug_output "$ENV{LD_DEBUG_OUTPUT}")
	if(CI_PROFILE STREQUAL sanitizers AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
		# Record module bases for allocation frames in runtime-loaded libraries,
		# including tentative loads rejected after symbol resolution fails.
		# This optional diagnostic does not alter library lifetime.
		set(ENV{LD_DEBUG} files)
		set(ENV{LD_DEBUG_OUTPUT} "${_reports}/loader")
	endif()
	ci_command(test "${_ctest}" --test-dir "${CI_BUILD_DIR}"
		-C "${CI_BUILD_TYPE}" --parallel "$ENV{CTEST_PARALLEL_LEVEL}"
		--output-on-failure --no-tests=error --output-junit "${_reports}/junit.xml")
	set(ENV{LD_DEBUG} "${_saved_ld_debug}")
	set(ENV{LD_DEBUG_OUTPUT} "${_saved_ld_debug_output}")
endif()

# Reuse the configured dependency/toolchain choices, but rebuild the products
# without test targets or instrumentation before collecting downloadable files.
if(_test_build)
	ci_command(artifact-configure "${CMAKE_COMMAND}" -S "${CI_SOURCE_DIR}"
		-B "${CI_BUILD_DIR}" -DST_CONSOLE_TEST=OFF -DBUILD_TESTING=OFF -DSYNCTERM_INSTALL_LIBRARIES=OFF)
endif()
foreach(_option IN ITEMS ST_CONSOLE_TEST BUILD_TESTING SYNCTERM_INSTALL_LIBRARIES)
	file(STRINGS "${CI_BUILD_DIR}/CMakeCache.txt" _value REGEX "^${_option}:[^=]+=")
	string(REGEX REPLACE "^[^=]*=" "" _value "${_value}")
	if(_value)
		message(FATAL_ERROR "CI artifacts require ${_option}=OFF")
	endif()
endforeach()
if(EXISTS "${CI_BUILD_DIR}/syncterm-configuration.txt")
	file(COPY_FILE "${CI_BUILD_DIR}/syncterm-configuration.txt"
		"${_reports}/artifact-configuration.txt")
endif()
if(_test_build)
	ci_command(artifact-build "${CMAKE_COMMAND}" --build "${CI_BUILD_DIR}"
		--config "${CI_BUILD_TYPE}" --parallel "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
endif()

set(_manifest "${CI_BUILD_DIR}/syncterm-artifacts-${CI_BUILD_TYPE}.txt")
if(NOT EXISTS "${_manifest}")
	message(FATAL_ERROR "CI artifacts failed: missing application manifest: ${_manifest}")
endif()
file(STRINGS "${_manifest}" _products)
if(CMAKE_HOST_WIN32)
	file(GLOB _dependency_dlls "${CI_BUILD_DIR}/bin/*.dll" "${CI_BUILD_DIR}/bin/${CI_BUILD_TYPE}/*.dll")
	list(APPEND _products ${_dependency_dlls})
	list(REMOVE_DUPLICATES _products)
endif()
if(_dos_build AND EXISTS "${_dos_build}/mingw-runtime.cmake")
	include("${_dos_build}/mingw-runtime.cmake")
	ci_mingw_runtime_dlls(_runtime "${_products}")
	list(APPEND _products ${_runtime})
endif()
if(NOT _products)
	message(FATAL_ERROR "CI artifacts failed: empty application manifest: ${_manifest}")
endif()
# Validate the whole set before publishing any product.
foreach(_product IN LISTS _products)
	if(IS_DIRECTORY "${_product}" AND _product MATCHES "[.]app$")
		# The manifest names the whole bundle, not just its executable.
		if(NOT EXISTS "${_product}/Contents/Info.plist"
		    OR NOT EXISTS "${_product}/Contents/MacOS/SyncTERM"
		    OR NOT EXISTS "${_product}/Contents/Resources/SyncTERM.icns")
			message(FATAL_ERROR "CI artifacts failed: incomplete application bundle: ${_product}")
		endif()
	elseif(NOT EXISTS "${_product}" OR IS_DIRECTORY "${_product}")
		message(FATAL_ERROR "CI artifacts failed: application product was not built: ${_product}")
	endif()
endforeach()
file(MAKE_DIRECTORY "${CI_BUILD_DIR}/artifacts")
foreach(_product IN LISTS _products)
	file(COPY "${_product}" DESTINATION "${CI_BUILD_DIR}/artifacts")
endforeach()
if(DEFINED CI_PACKAGE_NAME AND NOT CI_PACKAGE_NAME STREQUAL "")
	ci_command(package "${CMAKE_COMMAND}" "-DCI_BUILD_DIR=${CI_BUILD_DIR}"
		"-DPACKAGE_NAME=${CI_PACKAGE_NAME}" -P "${_project}/ci/package.cmake")
endif()
