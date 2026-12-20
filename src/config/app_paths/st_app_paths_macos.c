/* Native macOS application paths. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>

#include "filesystem.h"
#include "io_error.h"
#include "st_app_paths_internal.h"

/* Look up each file independently. An early 2.0 settings file can coexist
 * with a 1.x list. Never substitute a different file on a permission error. */
static char *
config_path(const char *home, const char *current, const char *legacy)
{
	struct fs_info info;
	char          *path = st_app_path_join(home, current);
	char          *previous;

	if (path == NULL || fs_get_link_info(&info, path) != IO_ERROR_NOT_FOUND)
		return path;
	previous = st_app_path_join(home, legacy);
	if (previous != NULL && fs_get_link_info(&info, previous) == IO_ERROR_NOT_FOUND) {
		free(previous);
		return path;
	}
	free(path);
	return previous;
}

int
st_app_paths_platform_init(struct st_app_paths *paths)
{
	const char *home = getenv("HOME");
	char       *support;

	if (home == NULL || home[0] == '\0')
		home = ".";
	support                   = st_app_path_join(home, "Library/Application Support/SyncTERM");
	paths->cache_directory    = st_app_path_join(home, "Library/Caches/SyncTERM");
	paths->download_directory = st_app_path_join(home, "Downloads");
	paths->shared_list        = config_path("/", "Library/Application Support/SyncTERM/syncterm.lst",
	    "Library/Preferences/SyncTERM/SyncTERM.lst");
	if (support == NULL || paths->cache_directory == NULL || paths->download_directory == NULL
	    || paths->shared_list == NULL) {
		free(support);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	paths->settings_file      = config_path(home, "Library/Application Support/SyncTERM/syncterm.ini",
	    "Library/Preferences/SyncTERM/SyncTERM.ini");
	paths->personal_list      = config_path(home, "Library/Application Support/SyncTERM/syncterm.lst",
	    "Library/Preferences/SyncTERM/SyncTERM.lst");
	/* The legacy cryptlib keyset cannot be used as a DeuceSSH key file. */
	paths->keys_file          = st_app_path_join(support, "syncterm.ssh");
	paths->scripts_directory  = st_app_path_join(support, "scripts");
	paths->script_data_directory = st_app_path_join(support, "script-data");
	paths->packages_directory = st_app_path_join(support, "packages");
	paths->scalers_directory  = st_app_path_join(support, "scalers");
	paths->themes_directory   = st_app_path_join(support, "themes");
	paths->dosbox_directory = st_app_path_join(support, "dosbox-x");
	paths->rip_data_directory = st_app_path_join(support, "RIP");
	free(support);
	if (paths->settings_file == NULL || paths->personal_list == NULL || paths->keys_file == NULL
	    || paths->packages_directory == NULL || paths->script_data_directory == NULL || paths->scripts_directory == NULL || paths->scalers_directory == NULL
	    || paths->themes_directory == NULL || paths->rip_data_directory == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	return 0;
}
