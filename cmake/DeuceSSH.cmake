# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause

get_property(_st_crypto_dependency TARGET st_crypto PROPERTY ST_CRYPTO_DEPENDENCY)

# An installed DeuceSSH package pins the crypto backend it was built against and
# does not export that provenance. It is therefore consumed as-is: the backend
# the package is already linked to is authoritative for SSH and need not match
# the provider SyncTERM selected for its own crypto and TLS. The pinned source
# build below is compiled against that selected provider instead.
set(ST_DEP_DEUCESSH_SOURCE AUTO CACHE STRING
	"DeuceSSH source: AUTO, INSTALLED, BUNDLED")
set_property(CACHE ST_DEP_DEUCESSH_SOURCE PROPERTY STRINGS AUTO INSTALLED BUNDLED)
set(ST_DEP_DEUCESSH_ARCHIVE "" CACHE FILEPATH "Local copy of the pinned DeuceSSH source archive")
set(ST_DEP_DEUCESSH_LINKAGE AUTO CACHE STRING
	"DeuceSSH linkage: AUTO, STATIC, SHARED")
set_property(CACHE ST_DEP_DEUCESSH_LINKAGE PROPERTY STRINGS AUTO STATIC SHARED)
if(NOT "${ST_DEP_DEUCESSH_SOURCE}" MATCHES "^(AUTO|INSTALLED|BUNDLED)$")
	message(FATAL_ERROR "Invalid ST_DEP_DEUCESSH_SOURCE=${ST_DEP_DEUCESSH_SOURCE}")
endif()
if(NOT "${ST_DEP_DEUCESSH_LINKAGE}" MATCHES "^(AUTO|STATIC|SHARED)$")
	message(FATAL_ERROR "Invalid ST_DEP_DEUCESSH_LINKAGE=${ST_DEP_DEUCESSH_LINKAGE}")
endif()

# An installed config may call a dependency lookup with REQUIRED. Probe in
# a child configure so that failure can disqualify the package in AUTO mode.
function(_st_deucessh_probe_package out)
	set(probe "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/deucessh-package")
	set(args -G "${CMAKE_GENERATOR}")
	if(SYNCTERM_C_STANDARD)
		list(APPEND args "-DCMAKE_C_STANDARD=${SYNCTERM_C_STANDARD}")
	endif()
	if(CMAKE_GENERATOR_PLATFORM)
		list(APPEND args -A "${CMAKE_GENERATOR_PLATFORM}")
	endif()
	if(CMAKE_GENERATOR_TOOLSET)
		list(APPEND args -T "${CMAKE_GENERATOR_TOOLSET}")
	endif()
	get_cmake_property(variables VARIABLES)
	list(REMOVE_ITEM variables CMAKE_FIND_PACKAGE_REDIRECTS_DIR)
	foreach(var IN LISTS variables)
		if(var MATCHES "^(deucessh_(DIR|ROOT)|DEUCESSH_ROOT|ST_DEP_DEUCESSH_LINKAGE)$"
			OR var MATCHES "^(CMAKE_(DISABLE|REQUIRE)_FIND_PACKAGE_|(OPENSSL|OpenSSL|PKG_CONFIG|PkgConfig|THREADS|CMAKE_THREAD)_).*"
			OR var MATCHES "^CMAKE_(FIND_|OSX_|C_FLAGS)"
			OR var MATCHES "^CMAKE_(SYSROOT(|_COMPILE|_LINK)|C_COMPILER(|_ARG1|_TARGET|_EXTERNAL_TOOLCHAIN|_LAUNCHER))$"
			OR (CMAKE_CROSSCOMPILING AND var MATCHES "^CMAKE_SYSTEM_(NAME|VERSION|PROCESSOR)$")
			OR var MATCHES "^CMAKE_(MAKE_PROGRAM|TOOLCHAIN_FILE|GENERATOR_INSTANCE|BUILD_TYPE|CONFIGURATION_TYPES|MODULE_PATH|PREFIX_PATH|INCLUDE_PATH|LIBRARY_PATH|FRAMEWORK_PATH|APPBUNDLE_PATH|INSTALL_PREFIX|STAGING_PREFIX)$"
			OR var IN_LIST CMAKE_TRY_COMPILE_PLATFORM_VARIABLES)
			# Preserve lists when expanding the command arguments below.
			string(REPLACE ";" "\;" argument "-D${var}=${${var}}")
			list(APPEND args "${argument}")
		endif()
	endforeach()
	file(REMOVE_RECURSE "${probe}")
	execute_process(COMMAND "${CMAKE_COMMAND}" ${args}
		-S "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/deucessh/probe" -B "${probe}"
		RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
	if(result STREQUAL "0")
		set(${out} TRUE PARENT_SCOPE)
	elseif(ST_DEP_DEUCESSH_SOURCE STREQUAL "INSTALLED")
		message(FATAL_ERROR "DeuceSSH package probe failed:\n${output}${error}")
	else()
		message(VERBOSE "DeuceSSH package probe failed:\n${output}${error}")
		set(${out} FALSE PARENT_SCOPE)
	endif()
endfunction()

function(_st_deucessh_declare)
	if(POLICY CMP0135)
		cmake_policy(SET CMP0135 NEW)
	endif()
	set(lock_file "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/dependencies/lock.json")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lock_file}")
	file(READ "${lock_file}" lock)
	foreach(field IN ITEMS version url sha256)
		string(JSON ${field} GET "${lock}" dependencies DEUCESSH ${field})
	endforeach()
	set(archive "DEUCESSH-${version}.tar")
	if(ST_DEP_DEUCESSH_ARCHIVE)
		set(url "${ST_DEP_DEUCESSH_ARCHIVE}")
	elseif(NOT SYNCTERM_DEPENDENCY_DOWNLOADS)
		set(url "${SYNCTERM_DEPENDENCY_CACHE}/${archive}")
	endif()
	# Keep extraction away from older Git checkouts and their local stashes.
	FetchContent_Declare(deucessh
		SOURCE_DIR "${FETCHCONTENT_BASE_DIR}/deucessh-archive-src"
		DOWNLOAD_DIR "${SYNCTERM_DEPENDENCY_CACHE}" DOWNLOAD_NAME "${archive}"
		URL "${url}" URL_HASH "SHA256=${sha256}" TLS_VERIFY ON)
endfunction()

set(_st_deucessh_installed FALSE)
if(NOT ST_DEP_DEUCESSH_SOURCE STREQUAL "BUNDLED")
	_st_deucessh_probe_package(_st_deucessh_installed)
	if(_st_deucessh_installed)
		find_package(deucessh 1.0 CONFIG REQUIRED)
	endif()
endif()

if(_st_deucessh_installed)
	if(ST_DEP_DEUCESSH_LINKAGE STREQUAL "STATIC")
		if(NOT TARGET deucessh::deucessh_static)
			message(FATAL_ERROR "DeuceSSH: ST_DEP_DEUCESSH_LINKAGE=STATIC but the installed package has no static library")
		endif()
		set(ST_DEUCESSH_TARGET deucessh::deucessh_static)
	elseif(TARGET deucessh::deucessh_shared)
		set(ST_DEUCESSH_TARGET deucessh::deucessh_shared)
	elseif(ST_DEP_DEUCESSH_LINKAGE STREQUAL "SHARED")
		message(FATAL_ERROR "DeuceSSH: ST_DEP_DEUCESSH_LINKAGE=SHARED but the installed package has no shared library")
	elseif(TARGET deucessh::deucessh_static)
		set(ST_DEUCESSH_TARGET deucessh::deucessh_static)
	else()
		message(FATAL_ERROR "DeuceSSH: the installed package has no supported library target")
	endif()
	# The package fixes its own backend; say which one this build of SSH runs
	# on when the export names it.
	set(_st_deucessh_backend "")
	foreach(_st_deucessh_probe IN ITEMS
			deucessh::deucessh_static deucessh::deucessh_shared)
		if(TARGET ${_st_deucessh_probe})
			get_property(_st_deucessh_probe_libs TARGET ${_st_deucessh_probe}
				PROPERTY INTERFACE_LINK_LIBRARIES)
			string(TOUPPER "${_st_deucessh_probe_libs}" _st_deucessh_probe_libs)
			if(_st_deucessh_probe_libs MATCHES "BOTAN")
				set(_st_deucessh_backend Botan)
			elseif(_st_deucessh_probe_libs MATCHES "OPENSSL")
				set(_st_deucessh_backend OpenSSL)
			endif()
		endif()
	endforeach()
	unset(_st_deucessh_probe)
	unset(_st_deucessh_probe_libs)
	if(NOT _st_deucessh_backend)
		set(_st_deucessh_backend "backend not exported")
	elseif(NOT _st_deucessh_backend STREQUAL ST_TLS_PROVIDER)
		string(APPEND _st_deucessh_backend
			", not the selected ${ST_TLS_PROVIDER} provider")
	endif()
	message(STATUS "DeuceSSH: using installed ${deucessh_VERSION} (${ST_DEUCESSH_TARGET}; ${_st_deucessh_backend})")
	unset(_st_deucessh_backend)
else()
	include(FetchContent)
	if(ST_DEP_DEUCESSH_LINKAGE STREQUAL "SHARED")
		set(DEUCESSH_BUILD_STATIC OFF)
		set(DEUCESSH_BUILD_SHARED ON)
		set(ST_DEUCESSH_TARGET deucessh_shared)
	else()
		set(DEUCESSH_BUILD_STATIC ON)
		set(DEUCESSH_BUILD_SHARED OFF)
		set(ST_DEUCESSH_TARGET deucessh_static)
	endif()
	set(DEUCESSH_BUILD_TESTS OFF)
	set(DEUCESSH_CRYPTO_BACKEND "${ST_TLS_PROVIDER}")
	if(ST_TLS_PROVIDER STREQUAL "Botan")
		set(BOTAN3_VENDORED_TARGET "${_st_crypto_dependency}")
		set(BOTAN3_VENDORED_BUILD_TARGET "${_st_crypto_dependency}")
	endif()
	_st_deucessh_declare()
	# DeuceSSH's OpenSSL package lookup must consume our resolved provider,
	# including when its headers and libraries will only exist at build time.
	set(_st_deucessh_module_path "${CMAKE_MODULE_PATH}")
	list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/deucessh")
	FetchContent_MakeAvailable(deucessh)
	set(CMAKE_MODULE_PATH "${_st_deucessh_module_path}")
	unset(_st_deucessh_module_path)
	# Build-interface linkage supplies both pending generated headers and their
	# configuration-specific build dependency, without exporting a parent-owned
	# target in DeuceSSH's installed package.
	target_link_libraries(${ST_DEUCESSH_TARGET} PRIVATE "$<BUILD_INTERFACE:${_st_crypto_dependency}>")
	set_target_properties(${ST_DEUCESSH_TARGET} PROPERTIES C_EXTENSIONS NO)
endif()

add_library(st_deucessh INTERFACE)
target_link_libraries(st_deucessh INTERFACE ${ST_DEUCESSH_TARGET})
if(NOT _st_deucessh_installed)
	target_link_libraries(st_deucessh INTERFACE ${_st_crypto_dependency})
	if(ST_TLS_PROVIDER STREQUAL "Botan" AND ST_DEUCESSH_TARGET STREQUAL "deucessh_static")
		# A C-only consumer of the bundled Botan archive needs the C++ runtime.
		enable_language(CXX)
		target_link_libraries(st_deucessh INTERFACE ${CMAKE_CXX_IMPLICIT_LINK_LIBRARIES})
		target_link_directories(st_deucessh INTERFACE ${CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES})
	endif()
endif()
set(ST_DEUCESSH_TARGET st_deucessh)

if(BUILD_TESTING)
	add_test(NAME deucessh_provider COMMAND "${CMAKE_COMMAND}"
		"-DTEST_ROOT=${PROJECT_BINARY_DIR}/deucessh-provider-tests"
		-P "${CMAKE_CURRENT_LIST_DIR}/tests/deucessh_provider.cmake")
endif()
