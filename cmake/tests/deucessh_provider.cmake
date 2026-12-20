# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
file(MAKE_DIRECTORY "${TEST_ROOT}")
function(run)
	execute_process(COMMAND ${ARGV}
		RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "DeuceSSH provider command failed: ${ARGV}\n${output}\n${error}")
	endif()
endfunction()

# Exercise pin changes in one build tree without contacting the network.
set(source "${TEST_ROOT}/dependency")
file(MAKE_DIRECTORY "${source}" "${TEST_ROOT}/modules/dependencies" "${TEST_ROOT}/cache")
set(fixture "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider/dependency")
file(COPY "${fixture}/consumer.c" DESTINATION "${source}")
file(READ "${fixture}/CMakeLists.txt" project)
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../DeuceSSH.cmake"
	"${CMAKE_CURRENT_LIST_DIR}/../deucessh" DESTINATION "${TEST_ROOT}/modules")
foreach(revision first second)
	file(WRITE "${source}/CMakeLists.txt" "${project}" "\n# ${revision} revision\n")
	set(archive "${TEST_ROOT}/cache/DEUCESSH-${revision}.tar")
	execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${archive}" -- dependency
		WORKING_DIRECTORY "${TEST_ROOT}" COMMAND_ERROR_IS_FATAL ANY)
	file(SHA256 "${archive}" hash)
	file(WRITE "${TEST_ROOT}/modules/dependencies/lock.json"
		"{\"dependencies\":{\"DEUCESSH\":{\"version\":\"${revision}\",\"url\":\"${TEST_ROOT}/missing.tar\",\"sha256\":\"${hash}\"}}}")
	file(REMOVE "${TEST_ROOT}/build/provider-include/provider.h")
	run("${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider"
		-B "${TEST_ROOT}/build" "-DMODULES=${TEST_ROOT}/modules"
		"-DSYNCTERM_DEPENDENCY_CACHE=${TEST_ROOT}/cache" -DSYNCTERM_DEPENDENCY_DOWNLOADS=OFF
		-DST_DEP_DEUCESSH_SOURCE=BUNDLED -DEXPECTED_TARGET=deucessh_static)
	run("${CMAKE_COMMAND}" --build "${TEST_ROOT}/build" --config Debug)
	foreach(file CMakeLists.txt consumer.c)
		run("${CMAKE_COMMAND}" -E compare_files "${source}/${file}"
			"${TEST_ROOT}/build/_deps/deucessh-archive-src/${file}")
	endforeach()
endforeach()

# The previous archive is valid, but must fail the current pin even when
# explicitly supplied by the user.
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider"
	-B "${TEST_ROOT}/wrong-pin" "-DMODULES=${TEST_ROOT}/modules"
	-DST_DEP_DEUCESSH_SOURCE=BUNDLED -DEXPECTED_TARGET=deucessh_static
	"-DST_DEP_DEUCESSH_ARCHIVE=${TEST_ROOT}/cache/DEUCESSH-first.tar"
	RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(result EQUAL 0 OR NOT "${output}${error}" MATCHES "${hash}")
	message(FATAL_ERROR "Expected a DeuceSSH archive hash mismatch: ${output}\n${error}")
endif()

# An installed config may fail fatally while resolving its own dependencies.
# AUTO must still reach the pinned source and honor explicit shared linkage.
set(package "${TEST_ROOT}/package")
file(MAKE_DIRECTORY "${package}")
file(WRITE "${package}/deucesshConfigVersion.cmake" [=[
set(PACKAGE_VERSION "1.0.0")
set(PACKAGE_VERSION_COMPATIBLE TRUE)
]=])
file(WRITE "${package}/deucesshConfig.cmake" [=[
message(FATAL_ERROR "Installed DeuceSSH fixture has a missing crypto dependency")
]=])
run("${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider"
	-B "${TEST_ROOT}/auto-shared" "-DMODULES=${TEST_ROOT}/modules"
	"-DST_DEP_DEUCESSH_ARCHIVE=${archive}"
	"-Ddeucessh_DIR=${package}" -DST_DEP_DEUCESSH_LINKAGE=SHARED
	-DEXPECTED_TARGET=deucessh_shared)
run("${CMAKE_COMMAND}" --build "${TEST_ROOT}/auto-shared" --config Debug)

file(WRITE "${package}/deucesshConfig.cmake" [=[
add_library(OpenSSL::Crypto INTERFACE IMPORTED)
add_library(deucessh::deucessh_static INTERFACE IMPORTED)
set_property(TARGET deucessh::deucessh_static PROPERTY
	INTERFACE_LINK_LIBRARIES OpenSSL::Crypto)
set_property(TARGET deucessh::deucessh_static PROPERTY
	INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}")
]=])

# Both signatures shipped under the same package version.
set(gcm_api "static inline int dssh_register_aead_aes_256_gcm(void) { return 0; }\n")
file(WRITE "${package}/deucessh-algorithms.h" "${gcm_api}")
file(WRITE "${package}/deucessh-auth.h" [=[
int dssh_auth_publickey(void *session, const char *user, const char *algorithm);
]=])
run("${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider"
	-B "${TEST_ROOT}/old-api" "-DMODULES=${TEST_ROOT}/modules"
	"-DST_DEP_DEUCESSH_ARCHIVE=${archive}"
	"-Ddeucessh_DIR=${package}" -DST_DEP_DEUCESSH_LINKAGE=STATIC
	-DEXPECTED_TARGET=deucessh_static)

file(WRITE "${package}/deucessh-auth.h" [=[
#include <stdbool.h>
#define DSSH_AUTH_PUBLICKEY_PROBE_FIRST true
static inline int dssh_auth_publickey(void *session, const char *user, const char *algorithm, bool probe_first)
{
	return 0;
}
]=])
# The 1.0.0 release supports unsigned offers but predates AES-256-GCM.
file(WRITE "${package}/deucessh-algorithms.h" "")
run("${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider"
	-B "${TEST_ROOT}/no-gcm" "-DMODULES=${TEST_ROOT}/modules"
	"-DST_DEP_DEUCESSH_ARCHIVE=${archive}"
	"-Ddeucessh_DIR=${package}" -DST_DEP_DEUCESSH_LINKAGE=STATIC
	-DEXPECTED_TARGET=deucessh_static)

file(WRITE "${package}/deucessh-algorithms.h" "${gcm_api}")
foreach(source AUTO INSTALLED)
	run("${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/deucessh_provider"
		-B "${TEST_ROOT}/installed-${source}" "-DMODULES=${TEST_ROOT}/modules"
		"-Ddeucessh_DIR=${package}" "-DST_DEP_DEUCESSH_SOURCE=${source}"
		-DST_DEP_DEUCESSH_LINKAGE=STATIC "-DEXPECTED_TARGET=deucessh::deucessh_static")
endforeach()
