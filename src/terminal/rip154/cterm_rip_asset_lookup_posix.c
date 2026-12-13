/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdbool.h>
#include <unistd.h>

#include "cterm_rip_asset_lookup.h"

bool
cterm_rip_asset_path_readable(const char *path)
{
	return access(path, R_OK) == 0;
}
