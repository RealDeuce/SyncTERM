# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
cmake_minimum_required(VERSION 3.22)
project(DeuceSSHPackageProbe LANGUAGES C)

find_package(deucessh 1.0 CONFIG REQUIRED)
if(ST_DEP_DEUCESSH_LINKAGE STREQUAL "STATIC")
	set(targets deucessh::deucessh_static)
elseif(ST_DEP_DEUCESSH_LINKAGE STREQUAL "SHARED")
	set(targets deucessh::deucessh_shared)
else()
	set(targets deucessh::deucessh_shared deucessh::deucessh_static)
endif()
foreach(target IN LISTS targets)
	if(TARGET ${target})
		# Older 1.0 packages use the same symbol with only three arguments.
		include(CheckCSourceCompiles)
		set(CMAKE_REQUIRED_LIBRARIES ${target})
		set(CMAKE_C_STANDARD_REQUIRED YES)
		set(CMAKE_C_EXTENSIONS NO)
		check_c_source_compiles([=[
			#include <deucessh-auth.h>
			int main(void)
			{
				return dssh_auth_publickey(0, "user", "ssh-ed25519", DSSH_AUTH_PUBLICKEY_PROBE_FIRST);
			}
		]=] ST_DEUCESSH_HAS_PUBLICKEY_PROBE)
		if(NOT ST_DEUCESSH_HAS_PUBLICKEY_PROBE)
			message(FATAL_ERROR "SyncTERM requires DeuceSSH with public-key probe support")
		endif()
		return()
	endif()
endforeach()
message(FATAL_ERROR "Installed DeuceSSH does not provide ${ST_DEP_DEUCESSH_LINKAGE} linkage")
