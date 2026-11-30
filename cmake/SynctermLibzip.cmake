# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
include("${CMAKE_CURRENT_LIST_DIR}/SynctermDependencies.cmake")

# Seed older build caches. Without FORCE an explicit ST_LIBZIP takes precedence.
if(DEFINED ST_DDOFX_LIBZIP)
	set(ST_LIBZIP "${ST_DDOFX_LIBZIP}" CACHE STRING "libzip support: AUTO, ON, OFF")
endif()

syncterm_dependency(NAME LIBZIP PACKAGE libzip HEADER zip.h LIBRARIES zip DEFAULT RUNTIME FEATURE ST_LIBZIP PROBE [=[
#include <zip.h>
int main(void) {
	zip_t *zip = zip_open("test.zip", ZIP_RDONLY | ZIP_CHECKCONS, 0);
	int (*volatile attributes)(zip_t *, zip_uint64_t, zip_flags_t, zip_uint8_t *, zip_uint32_t *)
		= zip_file_get_external_attributes;
	if (zip) zip_discard(zip);
	return attributes == 0;
}
]=])
