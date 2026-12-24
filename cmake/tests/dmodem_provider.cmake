# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
# Reconfigure the same tree. A cached upstream backend or source path must
# never override the provider and source trees selected by SyncTERM.
foreach(case OpenSSL Botan-static Botan-shared OpenSSL none)
	string(REGEX REPLACE "-.*" "" provider "${case}")
	if(case STREQUAL "Botan-static")
		set(linkage STATIC)
	else()
		set(linkage SHARED)
	endif()
	execute_process(COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_LIST_DIR}/dmodem_provider"
		-B "${TEST_ROOT}" "-DPROVIDER=${provider}" "-DLINKAGE=${linkage}" -DDMODEM_CRYPTO=mbedtls
		-DDMODEM_LIBRE_SOURCE_DIR=unused -DSYNCTERM_DEPENDENCY_DOWNLOADS=OFF
		RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
	if(provider STREQUAL "none")
		if(result EQUAL 0 OR NOT "${error}" MATCHES "requires OpenSSL or Botan")
			message(FATAL_ERROR "Expected rejection of disabled crypto: ${output}\n${error}")
		endif()
	elseif(NOT result EQUAL 0)
		message(FATAL_ERROR "${provider} configuration failed: ${output}\n${error}")
	endif()
endforeach()
