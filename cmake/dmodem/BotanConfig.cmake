# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
# libre uses CONFIG mode. The selected Botan may still be awaiting its build.
if(NOT TARGET botan::botan)
	add_library(botan::botan INTERFACE IMPORTED)
	target_link_libraries(botan::botan INTERFACE "${_st_crypto_dependency}")

	# Validate the requested modules once the provider's headers exist.
	add_library(st_dmodem_botan_check OBJECT "${CMAKE_CURRENT_LIST_DIR}/botan_modules.c")
	target_link_libraries(st_dmodem_botan_check PRIVATE "${_st_crypto_dependency}")
	set_target_properties(st_dmodem_botan_check PROPERTIES
		C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
	add_dependencies(botan::botan st_dmodem_botan_check)
endif()
