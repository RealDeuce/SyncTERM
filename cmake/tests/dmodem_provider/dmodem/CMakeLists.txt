# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
cmake_minimum_required(VERSION 3.16)
project(dmodem C)
set(DMODEM_CRYPTO mbedtls CACHE STRING "")
set(DMODEM_LIBRE_SOURCE_DIR "" CACHE PATH "")
if(DMODEM_USB OR DMODEM_TESTS OR NOT DMODEM_EMBED OR NOT DMODEM_DMODEMD)
	message(FATAL_ERROR "Unexpected D-Modem build options")
endif()
# Model the forced include inherited by the nested libre project on MSVC.
add_compile_options(/FIexample/platforms/windows/msvc/dmodem_msvc.h /FIkeep.h)
add_subdirectory("${DMODEM_LIBRE_SOURCE_DIR}" libre)
add_library(dmodem_embed INTERFACE)
