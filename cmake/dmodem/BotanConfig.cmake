# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
# libre uses CONFIG mode. The selected Botan may still be awaiting its build.
if(NOT TARGET botan::botan)
	add_library(botan::botan INTERFACE IMPORTED)
	target_link_libraries(botan::botan INTERFACE "${_st_crypto_dependency}")
endif()
