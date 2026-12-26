# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

cmake_minimum_required(VERSION 3.22)

if(POLICY CMP0156)
	cmake_policy(SET CMP0156 NEW)
	set(CMAKE_POLICY_DEFAULT_CMP0156 NEW)
endif()
if(POLICY CMP0179)
	cmake_policy(SET CMP0179 NEW)
	set(CMAKE_POLICY_DEFAULT_CMP0179 NEW)
endif()

project(SyncTERM LANGUAGES C)
include("${CMAKE_CURRENT_LIST_DIR}/cmake/SynctermCStandard.cmake")

option(SYNCTERM_BUILD_APPLICATION "Build SyncTERM and connected-session components" ON)
option(SYNCTERM_ENABLE_UNIFONT
	"Build and use SyncTERM Unicode (SIL OFL 1.1)" ON)

include(CTest)
include(cmake/SynctermPackages.cmake)
include("${CMAKE_CURRENT_LIST_DIR}/cmake/SynctermCheckC17Source.cmake")

if(WIN32)
	set(SYNCTERM_PLATFORM_WINDOWS TRUE)
	set(SYNCTERM_PLATFORM_POSIX FALSE)
else()
	set(SYNCTERM_PLATFORM_WINDOWS FALSE)
	set(SYNCTERM_PLATFORM_POSIX TRUE)
	if(SYNCTERM_BUILD_APPLICATION)
		include(GNUInstallDirs)
		install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" COMPONENT Documentation)
		install(FILES docs/syncterm.1 DESTINATION "${CMAKE_INSTALL_MANDIR}/man1"
			COMPONENT Documentation)
	endif()
endif()

syncterm_check_c17_source([=[
#include <sys/types.h>

int main(void)
{
	ssize_t value = (ssize_t)-1;
	return value < 0 ? 0 : 1;
}
]=] SYNCTERM_HAVE_SSIZE_T)

if(NOT SYNCTERM_HAVE_SSIZE_T AND SYNCTERM_PLATFORM_POSIX)
	message(FATAL_ERROR "The target POSIX platform does not provide ssize_t")
endif()

configure_file(src/syncterm_config.h.in syncterm_config.h @ONLY)

set(_syncterm_saved_required_includes ${CMAKE_REQUIRED_INCLUDES})
set(CMAKE_REQUIRED_INCLUDES
	"${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_CURRENT_BINARY_DIR}")
syncterm_check_c17_source([=[
#include "syncterm_types.h"

_Static_assert((ssize_t)-1 < (ssize_t)0, "ssize_t must be signed");

int main(void)
{
	ssize_t value = 0;
	return value != 0;
}
]=] SYNCTERM_TYPES_HEADER_VALID)
set(CMAKE_REQUIRED_INCLUDES ${_syncterm_saved_required_includes})
unset(_syncterm_saved_required_includes)

if(NOT SYNCTERM_TYPES_HEADER_VALID)
	message(FATAL_ERROR "syncterm_types.h is not usable with the target C17 toolchain")
endif()

add_subdirectory(src/base/io_error)
add_subdirectory(src/base/hex)
add_subdirectory(src/base/md5)
add_subdirectory(src/base/base64)
add_subdirectory(src/text/ascii)
add_subdirectory(src/text/utf8)
add_subdirectory(src/text/unicode_width)
add_subdirectory(src/text/unicode_normalization)
add_subdirectory(src/text/unicode_grapheme)
add_subdirectory(src/text/unicode_text)
add_subdirectory(src/text/unicode_compare)
add_subdirectory(src/text/codepage)
if(WIN32)
	add_subdirectory(src/text/windows_utf)
endif()
add_subdirectory(src/base/time)
add_subdirectory(src/io/path)
add_subdirectory(src/base/string_compat)
add_subdirectory(src/base/array_list)
add_subdirectory(src/base/value_convert)
add_subdirectory(src/base/str_list)
add_subdirectory(src/base/name_value_list)
add_subdirectory(src/io/filesystem)
add_subdirectory(src/io/file_map)
add_subdirectory(src/base/threads)
add_subdirectory(src/base/libc_random)
add_subdirectory(src/base/dynamic_library)
add_subdirectory(src/base/event)
add_subdirectory(src/config/ini)
if(SYNCTERM_BUILD_APPLICATION)
	add_subdirectory(src/base/language)
	add_subdirectory(src/config/app_paths)
	add_subdirectory(src/base/crypto)
	add_subdirectory(src/net/socket)
	set(ST_DMODEM AUTO CACHE STRING "D-Modem over SIP: AUTO, ON, OFF")
	set_property(CACHE ST_DMODEM PROPERTY STRINGS AUTO ON OFF)
	if(NOT ST_DMODEM MATCHES "^(AUTO|ON|OFF)$")
		message(FATAL_ERROR "Invalid ST_DMODEM=${ST_DMODEM}")
	endif()
	if(NOT ST_DMODEM STREQUAL "OFF")
		add_subdirectory(cmake/dmodem)
		if(TARGET dmodem_embed)
			# All consumers of the embedded modem need the C++ link rules.
			enable_language(CXX)
		endif()
	endif()
	# The first terminal test creates its shared runner, which needs the
	# modem's C++ link rules when it later links the session tests.
	add_subdirectory(src/text/emoji)
	add_subdirectory(src/config/consent_token)
	add_subdirectory(src/net/tcp_client)
endif()
add_subdirectory(src/terminal/hyperlink)
if(SYNCTERM_BUILD_APPLICATION)
	add_subdirectory(src/terminal/graphics_protocol)
	add_subdirectory(src/io/file_lock)
	add_subdirectory(src/net/tls)
	add_subdirectory(src/config/profile)
	add_subdirectory(src/config/settings)
	add_subdirectory(src/config/list_crypto)
	add_subdirectory(src/net/webget)
	add_subdirectory(src/config/theme)
	add_subdirectory(src/config/bbs_list)
	add_subdirectory(src/io/serial)
	add_subdirectory(src/config/password)
	add_subdirectory(src/base/semaphore)
endif()
add_subdirectory(src/audio/mixer)
add_subdirectory(src/audio)
if(SYNCTERM_BUILD_APPLICATION)
	add_subdirectory(src/audio/opl2)
	add_subdirectory(src/audio/sid)
	add_subdirectory(src/audio/atari_st)
endif()
add_subdirectory(src/audio/music)
add_subdirectory(src/audio/file)
add_subdirectory(src/audio/tracker)
add_subdirectory(src/graphics/pixels)
add_subdirectory(src/graphics/image)
if(SYNCTERM_BUILD_APPLICATION)
	add_subdirectory(src/audio/cmf)
	add_subdirectory(src/terminal/rip3)
	add_subdirectory(src/terminal/igs)
	add_subdirectory(src/terminal/bgi)
	add_subdirectory(src/terminal/big)
	add_subdirectory(src/input/controller)
endif()
add_subdirectory(src/console)
add_subdirectory(src/terminal/history)
if(SYNCTERM_BUILD_APPLICATION)
	add_subdirectory(src/terminal/screen_mode)
	add_subdirectory(src/terminal/session_history)
endif()
add_subdirectory(src/fonts/builtin)
add_subdirectory(src/fonts/amiga)
add_subdirectory(src/fonts/catalog)
add_subdirectory(src/terminal/cterm)
st_package_tests()
if(NOT SYNCTERM_BUILD_APPLICATION)
	return()
endif()

add_subdirectory(src/terminal/rip154)
add_subdirectory(src/terminal/skypix)
include(cmake/SynctermLibzip.cmake)
add_subdirectory(src/terminal/ddofx)
add_subdirectory(src/terminal/ooii)
add_subdirectory(src/terminal/musicomm)
add_subdirectory(src/terminal/thieves_guild)
add_subdirectory(src/terminal/lod)
add_subdirectory(src/terminal/mk)
add_subdirectory(src/terminal/pit)
if(SYNCTERM_ENABLE_UNIFONT)
	add_subdirectory(src/fonts/unifont)
endif()
add_subdirectory(src/net/connection)
add_subdirectory(src/net/transfer)
add_subdirectory(src/terminal/turbo56k)
add_subdirectory(src/terminal/session)
add_subdirectory(src/terminal/dosbox)
add_subdirectory(src/scripting/wren_vm)
add_subdirectory(src/scripting/re1)
add_subdirectory(src/scripting/wren_host)
# Dependencies may enable C++ in their own directories. Make its link rules
# available to the application without requiring it for C-only configurations.
get_property(_syncterm_languages GLOBAL PROPERTY ENABLED_LANGUAGES)
if(CXX IN_LIST _syncterm_languages)
	enable_language(CXX)
endif()
unset(_syncterm_languages)
add_subdirectory(src)

syncterm_print_configuration()
if(BUILD_TESTING)
	add_test(NAME build_test_runner COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${PROJECT_BINARY_DIR}/test-runner-check"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/test_runner.cmake")
	add_test(NAME build_configuration_summary COMMAND "${CMAKE_COMMAND}"
		"-DBUILD_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/build_features.cmake")
	add_test(NAME dependency_policy COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${PROJECT_BINARY_DIR}/dependency-policy-tests"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_policy.cmake")
	add_test(NAME dmodem_provider COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${PROJECT_BINARY_DIR}/dmodem-provider-tests"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dmodem_provider.cmake")
	find_package(Python3 QUIET COMPONENTS Interpreter)
	if(Python3_Interpreter_FOUND)
		add_test(NAME rip3_builtin_inventory COMMAND "${Python3_EXECUTABLE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/tools/audit/test_rip3_builtin_catalog.py"
			"$<TARGET_FILE:st_rip3_builtin_catalog_test>")
		add_test(NAME rip3_contract COMMAND "${Python3_EXECUTABLE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/tools/audit/rip3_compliance.py")
		add_test(NAME rip3_contract_checks COMMAND "${Python3_EXECUTABLE}"
			-B "${CMAKE_CURRENT_SOURCE_DIR}/tools/audit/test_rip3_compliance.py")
		add_test(NAME dependency_parallel COMMAND "${Python3_EXECUTABLE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_parallel.py"
			"${CMAKE_COMMAND}" "${PROJECT_BINARY_DIR}/dependency-parallel-tests")
		add_test(NAME build_macos_bundle COMMAND "${Python3_EXECUTABLE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/macos_bundle.py"
			"${CMAKE_COMMAND}" "${PROJECT_BINARY_DIR}/macos-bundle-tests")
		add_test(NAME wren_api_accounting_checks COMMAND "${Python3_EXECUTABLE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/tools/audit/test_wren_c_api_coverage.py"
			"${PROJECT_BINARY_DIR}/wren-api-check-tests")
		add_test(NAME dependency_sources COMMAND "${Python3_EXECUTABLE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_sources.py"
			"${CMAKE_COMMAND}" "${PROJECT_BINARY_DIR}/dependency-source-tests")
	else()
		add_test(NAME dependency_sources COMMAND "${CMAKE_COMMAND}"
			"-DTEST_ROOT=${PROJECT_BINARY_DIR}/dependency-source-tests"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/dependency_sources.cmake")
	endif()
endif()
