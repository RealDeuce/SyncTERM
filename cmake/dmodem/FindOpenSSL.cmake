# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
# libre consumes both imported targets and the legacy include variable.
foreach(component SSL Crypto)
	if(NOT TARGET OpenSSL::${component})
		add_library(OpenSSL::${component} INTERFACE IMPORTED)
		target_link_libraries(OpenSSL::${component} INTERFACE "${_st_crypto_dependency}")
	endif()
endforeach()
get_property(OPENSSL_INCLUDE_DIR TARGET "${_st_crypto_dependency}" PROPERTY INTERFACE_INCLUDE_DIRECTORIES)
set(OPENSSL_FOUND TRUE)
set(OpenSSL_FOUND TRUE)
