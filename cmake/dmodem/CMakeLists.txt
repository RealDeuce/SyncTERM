# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
include(FetchContent)

get_property(provider TARGET st_crypto PROPERTY ST_CRYPTO_PROVIDER)
get_property(_st_crypto_dependency TARGET st_crypto PROPERTY ST_CRYPTO_DEPENDENCY)
if(provider STREQUAL "Botan")
	set(DMODEM_CRYPTO botan3 CACHE INTERNAL "SyncTERM crypto provider for libre" FORCE)
	set(Botan_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
elseif(provider STREQUAL "OpenSSL")
	set(DMODEM_CRYPTO openssl CACHE INTERNAL "SyncTERM crypto provider for libre" FORCE)
	set(CMAKE_FIND_PACKAGE_PREFER_CONFIG OFF)
	list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}")
elseif(ST_DMODEM STREQUAL "AUTO")
	return()
else()
	message(FATAL_ERROR "ST_DMODEM requires OpenSSL or Botan")
endif()

# Populate only. D-Modem adds libre itself, and we want only the embedded
# library from D-Modem, without its executable or install rules.
if(POLICY CMP0135)
	cmake_policy(SET CMP0135 NEW)
endif()
get_filename_component(lock_file "${CMAKE_CURRENT_SOURCE_DIR}/../dependencies/lock.json" ABSOLUTE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${lock_file}")
file(READ "${lock_file}" lock)
foreach(name LIBRE DMODEM)
	set(ST_DEP_${name}_ARCHIVE "" CACHE FILEPATH "Local copy of the pinned ${name} source archive")
	foreach(field version url sha256)
		string(JSON ${field} GET "${lock}" dependencies ${name} ${field})
	endforeach()
	set(archive "${name}-${version}.tar")
	if(ST_DEP_${name}_ARCHIVE)
		set(url "${ST_DEP_${name}_ARCHIVE}")
	elseif(NOT SYNCTERM_DEPENDENCY_DOWNLOADS)
		set(url "${SYNCTERM_DEPENDENCY_CACHE}/${archive}")
	endif()
	if(ST_DMODEM STREQUAL "AUTO" AND NOT FETCHCONTENT_SOURCE_DIR_${name})
		string(TOLOWER "${name}" lower)
		if(FETCHCONTENT_FULLY_DISCONNECTED)
			if(NOT EXISTS "${FETCHCONTENT_BASE_DIR}/${lower}-src/CMakeLists.txt")
				return()
			endif()
		elseif(NOT SYNCTERM_DEPENDENCY_DOWNLOADS AND NOT EXISTS "${url}")
			return()
		endif()
	endif()
	FetchContent_Declare(${name} SOURCE_SUBDIR syncterm-populate-only
		DOWNLOAD_DIR "${SYNCTERM_DEPENDENCY_CACHE}" DOWNLOAD_NAME "${archive}"
		URL "${url}" URL_HASH "SHA256=${sha256}" TLS_VERIFY ON)
endforeach()
FetchContent_MakeAvailable(libre dmodem)

# An empty source path would let D-Modem fall back to its own downloads.
if(NOT EXISTS "${libre_SOURCE_DIR}/CMakeLists.txt" OR NOT EXISTS "${dmodem_SOURCE_DIR}/CMakeLists.txt")
	message(FATAL_ERROR "ST_DMODEM requires populated libre and D-Modem source directories")
endif()
set(DMODEM_LIBRE_SOURCE_DIR "${libre_SOURCE_DIR}" CACHE INTERNAL "SyncTERM libre source" FORCE)
set(DMODEM_PREFER_CLANG OFF)
set(DMODEM_DMODEMD ON)
set(DMODEM_EMBED ON)
set(DMODEM_TESTS OFF)
set(DMODEM_USB OFF)
set(DMODEM_ASTERISK OFF)
set(DMODEM_FREESWITCH OFF)
set(DMODEM_ARI OFF)
set(DMODEM_DPBX OFF)
# Do not pull host USB or ALSA line drivers into the SIP library.
set(CMAKE_DISABLE_FIND_PACKAGE_PkgConfig ON)
add_subdirectory("${dmodem_SOURCE_DIR}" "${dmodem_BINARY_DIR}" EXCLUDE_FROM_ALL)
# D-Modem selects its ptsname() fallback by OS. Test the interface
# directly so systems without ptsname_r (including OpenBSD) use it too.
if(SYNCTERM_PLATFORM_POSIX AND TARGET dmodem_front)
	enable_language(CXX)
	include(CheckCXXSourceCompiles)
	check_cxx_source_compiles([=[
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <cstdlib>
#include <unistd.h>
int main() { char name[128]; return ptsname_r(0, name, sizeof(name)); }
]=] ST_DMODEM_HAVE_PTSNAME_R)
	if(NOT ST_DMODEM_HAVE_PTSNAME_R)
		set(pty_dir "${dmodem_SOURCE_DIR}/frontend/dmodemd")
		file(READ "${pty_dir}/pty.cpp" pty_src)
		string(REPLACE "#if defined(__HAIKU__) || (defined(__APPLE__) &&"
			"#if 1 || (defined(__APPLE__) &&" pty_src "${pty_src}")
		file(CONFIGURE OUTPUT pty.cpp CONTENT "${pty_src}" @ONLY)
		get_target_property(front_sources dmodem_front SOURCES)
		list(REMOVE_ITEM front_sources "${pty_dir}/pty.cpp")
		set_property(TARGET dmodem_front PROPERTY SOURCES "${front_sources}")
		target_sources(dmodem_front PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/pty.cpp")
		target_include_directories(dmodem_front PRIVATE "${pty_dir}")
	endif()
endif()
# Some targets provide SOCK_CLOEXEC and MSG_NOSIGNAL but lack POLLRDHUP.
# Use the same peer-close check in all consumers of D-Modem's portable.h.
if(SYNCTERM_PLATFORM_POSIX AND NOT SYNCTERM_SOCKET_HAVE_POLLRDHUP)
	foreach(part dmodem_front dmodem_sip dmodem_embed)
		target_compile_definitions(${part} PRIVATE DMODEM_PORTABLE_FALLBACKS)
	endforeach()
endif()
# libre defines HAVE_ROUTE_LIST on Unix even when it did not select a
# route backend (e.g. NetBSD). Let net/rt.c supply its fallback there.
if(NOT WIN32)
	get_target_property(route_sources re-objs SOURCES)
	list(FILTER route_sources INCLUDE REGEX "src/net/(bsd/brt|linux/rt)[.]c$")
	if(NOT route_sources)
		get_target_property(libre_definitions re-objs COMPILE_DEFINITIONS)
		list(REMOVE_ITEM libre_definitions HAVE_ROUTE_LIST)
		set_property(TARGET re-objs PROPERTY COMPILE_DEFINITIONS "${libre_definitions}")
	endif()
endif()
# D-Modem force-includes its POSIX shims in nested projects on MSVC.
# libre already supplies ssize_t from SSIZE_T, which differs from the
# shim's intptr_t on 32-bit Windows.
get_target_property(libre_options re-objs COMPILE_OPTIONS)
if(libre_options)
	list(FILTER libre_options EXCLUDE REGEX "^/FI.*/dmodem_msvc[.]h$")
	set_property(TARGET re-objs PROPERTY COMPILE_OPTIONS "${libre_options}")
endif()
if(MSVC AND TARGET dmodem_sip)
	# sip.cpp imports libre's ssize_t into scope. Use the existing guard in
	# dmodem_msvc.h to omit the competing global typedef in this file only.
	set_property(SOURCE "${dmodem_SOURCE_DIR}/frontend/dmodemd/sip.cpp"
		TARGET_DIRECTORY dmodem_sip APPEND PROPERTY COMPILE_DEFINITIONS _SSIZE_T_DEFINED)
	# The standalone modem defaults to /MT. Match the consuming DLL's CRT
	# for every object that goes into the two archives and libre.
	foreach(part dmodem_embed dmodem_sip dmodem_front dmodem_core dmodem_dsp
			dmodem_link dmodem_t30 re-objs re)
		if(TARGET ${part})
			set_property(TARGET ${part} PROPERTY MSVC_RUNTIME_LIBRARY ${CMAKE_MSVC_RUNTIME_LIBRARY})
		endif()
	endforeach()
endif()
if(provider STREQUAL "Botan")
	# libre includes botan/ffi.h directly from C. Its MSVC fallback assumes
	# dllimport unless BOTAN_DLL is defined, even for static archives.
	get_property(botan_linkage TARGET "${_st_crypto_dependency}" PROPERTY ST_DEP_LINKAGE)
	if(botan_linkage STREQUAL "STATIC")
		target_compile_definitions(re-objs PRIVATE BOTAN_DLL=)
	endif()
	# The package adapter cannot inspect a pending Botan build at configure time.
	target_sources(re-objs PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/botan_modules.c")
else()
	# libre normally uses only OPENSSL_INCLUDE_DIR when compiling its objects.
	# The selected provider also carries the build order for generated headers.
	target_link_libraries(re-objs PRIVATE "${_st_crypto_dependency}")
endif()
# Only the embedding API is public to SyncTERM. In particular, the
# dmodemd include directory contains a C++ pty.h that hides the system
# header used by connection_shell_posix.c.
add_library(st_dmodem_api INTERFACE)
target_include_directories(st_dmodem_api INTERFACE "${dmodem_SOURCE_DIR}/frontend/embed")
target_link_libraries(st_dmodem_api INTERFACE "$<LINK_ONLY:dmodem_embed>")
add_custom_target(st_dmodem DEPENDS dmodem_embed)
set_property(TARGET dmodem_embed PROPERTY ST_DMODEM_SOURCE "${dmodem_SOURCE_DIR}")
set_property(TARGET dmodem_embed PROPERTY ST_LIBRE_SOURCE "${libre_SOURCE_DIR}")

if(BUILD_TESTING)
	enable_language(CXX)
	add_executable(st_dmodem_link_test ../tests/dmodem_link.c)
	target_link_libraries(st_dmodem_link_test PRIVATE st_dmodem_api)
	set_target_properties(st_dmodem_link_test PROPERTIES C_STANDARD ${SYNCTERM_C_STANDARD}
		C_STANDARD_REQUIRED YES C_EXTENSIONS NO LINKER_LANGUAGE CXX)
	add_test(NAME dmodem_link COMMAND st_dmodem_link_test)
endif()
