# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
get_property(PACKAGE_VERSION TARGET "${_st_crypto_dependency}" PROPERTY ST_DEP_VERSION)
if(NOT PACKAGE_VERSION)
	# A manually supplied provider passed st_crypto's minimum API check.
	set(PACKAGE_VERSION 3.13.0)
endif()
if(PACKAGE_FIND_VERSION_MAJOR EQUAL 3 AND PACKAGE_FIND_VERSION VERSION_LESS_EQUAL PACKAGE_VERSION)
	set(PACKAGE_VERSION_COMPATIBLE TRUE)
endif()
