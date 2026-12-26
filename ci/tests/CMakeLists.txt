# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause
cmake_minimum_required(VERSION 3.22)
project(SyncTERMCITests NONE)
include(CTest)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/reports")
if(BUILD_TESTING)
	add_test(NAME ci_package COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/package tests"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/package.cmake")
	find_program(SYNCTERM_NODE_EXECUTABLE NAMES node nodejs)
	if(SYNCTERM_NODE_EXECUTABLE)
		add_test(NAME ci_github_release COMMAND "${SYNCTERM_NODE_EXECUTABLE}"
			--test "${CMAKE_CURRENT_SOURCE_DIR}/github-release.test.cjs")
	endif()
	add_test(NAME ci_libdosbox_policy COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/libdosbox policy"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/libdosbox_policy.cmake")
	add_test(NAME ci_c_standard COMMAND "${CMAKE_COMMAND}"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/c_standard.cmake")
	add_test(NAME ci_c_capabilities COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/capability tests"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/capabilities.cmake")
	add_test(NAME ci_driver COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/driver tests"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/driver.cmake")
	set_tests_properties(ci_driver PROPERTIES TIMEOUT 1800)
	if(CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|FreeBSD)$")
		add_test(NAME ci_package_contract COMMAND "${CMAKE_COMMAND}"
			"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/package contract"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/package_contract.cmake")
		add_test(NAME ci_libraries COMMAND "${CMAKE_COMMAND}"
			"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/libraries"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/libraries.cmake")
		set_tests_properties(ci_libraries PROPERTIES TIMEOUT 3600)
	endif()
	if(NOT WIN32)
		add_test(NAME ci_mingw_toolchain COMMAND "${CMAKE_COMMAND}"
			"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/toolchain tests"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/toolchain.cmake")
		add_test(NAME ci_posix COMMAND "${CMAKE_COMMAND}"
			"-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/posix tests"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/posix.cmake")
		set_tests_properties(ci_posix PROPERTIES TIMEOUT 600)
	endif()
endif()
