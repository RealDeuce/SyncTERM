# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
cmake_minimum_required(VERSION 3.22)
project(DModemProviderFixture C)
add_library(selected_provider INTERFACE)
target_include_directories(selected_provider INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
add_library(st_crypto INTERFACE)
set_target_properties(st_crypto PROPERTIES ST_CRYPTO_PROVIDER "${PROVIDER}"
	ST_CRYPTO_DEPENDENCY selected_provider)
set(FETCHCONTENT_SOURCE_DIR_LIBRE "${CMAKE_CURRENT_SOURCE_DIR}/libre")
set(FETCHCONTENT_SOURCE_DIR_DMODEM "${CMAKE_CURRENT_SOURCE_DIR}/dmodem")
add_subdirectory(../../dmodem provider)
if(NOT TARGET dmodem_embed OR TARGET botan::botan OR TARGET OpenSSL::SSL)
	message(FATAL_ERROR "Missing embedded modem or leaked crypto package targets")
endif()
