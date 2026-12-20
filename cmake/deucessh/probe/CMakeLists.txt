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
		# The 1.0 version alone identifies neither the public-key signature nor GCM support.
		include(CheckCSourceCompiles)
		set(CMAKE_REQUIRED_LIBRARIES ${target})
		set(CMAKE_C_STANDARD_REQUIRED YES)
		set(CMAKE_C_EXTENSIONS NO)
		check_c_source_compiles([=[
			#include <deucessh-algorithms.h>
			#include <deucessh-auth.h>
			int main(void)
			{
				int (*register_gcm)(void) = dssh_register_aead_aes_256_gcm;
				return register_gcm() || dssh_auth_publickey(0, "user", "ssh-ed25519",
				    DSSH_AUTH_PUBLICKEY_PROBE_FIRST);
			}
		]=] ST_DEUCESSH_HAS_REQUIRED_API)
		if(NOT ST_DEUCESSH_HAS_REQUIRED_API)
			message(FATAL_ERROR "SyncTERM requires DeuceSSH with public-key probe and AES-256-GCM support")
		endif()
		return()
	endif()
endforeach()
message(FATAL_ERROR "Installed DeuceSSH does not provide ${ST_DEP_DEUCESSH_LINKAGE} linkage")
