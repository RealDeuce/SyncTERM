/* Native macOS application paths. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "filesystem.h"
#include "io_error.h"
#include "st_app_paths_internal.h"

#ifndef ST_MACOS_SYSTEM_ROOT
 #define ST_MACOS_SYSTEM_ROOT "/"
#endif

/* Publish only a complete copy. Another instance may create the destination
 * between the initial lookup and publication. */
static int
copy_legacy(const char *root, const char *name, const char *destination, bool shared)
{
	struct fs_info info;
	struct stat    source;
	FILE          *input, *output;
	char          *temporary;
	int            status = fs_get_link_info(&info, destination);
	if (status != IO_ERROR_NOT_FOUND)
		return status;

	char *path = st_app_path_join(root, name);
	if (path == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	status = fs_get_info(&info, path);
	if (status == 0)
		status = info.kind == FS_ENTRY_FILE ? fs_open(&input, path, "rb") : IO_ERROR_IO;
	free(path);
	if (status != 0)
		return status == IO_ERROR_NOT_FOUND ? 0 : status;

	status = fs_create_parent_directories(destination);
	if (status == 0)
		status = fs_create_key_temp(&temporary, &output, destination);
	if (status != 0) {
		fclose(input);
		return status;
	}
	if (fstat(fileno(input), &source) != 0 || !S_ISREG(source.st_mode)
	    || fchmod(fileno(output), shared ? source.st_mode & 0666 : 0600) != 0)
		status = IO_ERROR_IO;
	while (status == 0) {
		unsigned char buffer[8192];
		size_t        n = fread(buffer, 1, sizeof(buffer), input);
		if (ferror(input) || fwrite(buffer, 1, n, output) != n)
			status = IO_ERROR_IO;
		if (n < sizeof(buffer))
			break;
	}
	if (fclose(input) != 0)
		status = IO_ERROR_IO;
	if (fclose(output) != 0)
		status = IO_ERROR_IO;
	if (status == 0)
		status = fs_publish_new_file(temporary, destination);
	if (status != 0)
		(void)fs_remove_file(temporary);
	free(temporary);
	return status == IO_ERROR_ALREADY_EXISTS ? 0 : status;
}

int
st_app_paths_platform_init(struct st_app_paths *paths, const struct st_app_path_overrides *overrides)
{
	const char *home = getenv("HOME");
	char       *support;

	if (home == NULL || home[0] == '\0')
		home = ".";
	support                   = st_app_path_join(home, "Library/Application Support/SyncTERM");
	paths->cache_directory    = st_app_path_join(home, "Library/Caches/SyncTERM");
	paths->download_directory = st_app_path_join(home, "Downloads");
	paths->shared_list =
	    st_app_path_join(ST_MACOS_SYSTEM_ROOT, "Library/Application Support/SyncTERM/syncterm.lst");
	if (support == NULL || paths->cache_directory == NULL || paths->download_directory == NULL
	    || paths->shared_list == NULL) {
		free(support);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	paths->settings_file         = st_app_path_join(support, "syncterm.ini");
	paths->personal_list         = st_app_path_join(support, "syncterm.lst");
	paths->keys_file             = st_app_path_join(support, "syncterm.ssh");
	paths->scripts_directory     = st_app_path_join(support, "scripts");
	paths->script_data_directory = st_app_path_join(support, "script-data");
	paths->packages_directory    = st_app_path_join(support, "packages");
	paths->scalers_directory     = st_app_path_join(support, "scalers");
	paths->themes_directory      = st_app_path_join(support, "themes");
	paths->dosbox_directory      = st_app_path_join(support, "dosbox-x");
	paths->rip_data_directory    = st_app_path_join(support, "RIP");
	free(support);
	if (paths->settings_file == NULL || paths->personal_list == NULL || paths->keys_file == NULL
	    || paths->packages_directory == NULL || paths->script_data_directory == NULL
	    || paths->scripts_directory == NULL || paths->scalers_directory == NULL
	    || paths->themes_directory == NULL || paths->rip_data_directory == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	/* A failed personal copy must not be masked by writing fresh defaults
	 * or generating a replacement SSH identity on this launch. */
	int status = 0;
	if (!overrides || !overrides->settings_file)
		status =
		    copy_legacy(home, "Library/Preferences/SyncTERM/SyncTERM.ini", paths->settings_file, false);
	if (status == 0 && (!overrides || !overrides->personal_list))
		status =
		    copy_legacy(home, "Library/Preferences/SyncTERM/SyncTERM.lst", paths->personal_list, false);
	if (status == 0 && (!overrides || !overrides->keys_file))
		status = copy_legacy(home, "Library/Preferences/SyncTERM/SyncTERM.ssh", paths->keys_file, false);
	/* The system list is optional and /Library may require an administrator. */
	if (!overrides || !overrides->shared_list)
		(void)copy_legacy(ST_MACOS_SYSTEM_ROOT, "Library/Preferences/SyncTERM/SyncTERM.lst",
		    paths->shared_list, true);
	return status;
}
