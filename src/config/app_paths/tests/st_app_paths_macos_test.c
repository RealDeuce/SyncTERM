/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "st_app_paths.h"

#define SUPPORT ST_MACOS_TEST_HOME "/Library/Application Support/SyncTERM"
#define PREFS   ST_MACOS_TEST_HOME "/Library/Preferences/SyncTERM"

#define CHECK(expression) do { \
	if (!(expression)) { \
		fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #expression); \
		return 1; \
	} \
} while (0)

int
main(void)
{
	struct st_app_paths paths = {0};
	struct fs_info      info;
	const char         *home = getenv("HOME");

	CHECK(home != NULL && !strcmp(home, ST_MACOS_TEST_HOME));

	/* Allow rerunning an interrupted test in its private home. */
	(void)fs_remove_file(SUPPORT "/syncterm.lst");
	(void)fs_remove_file(SUPPORT "/syncterm.ini");
	(void)fs_remove_file(PREFS "/SyncTERM.ini");
	(void)fs_remove_file(PREFS "/SyncTERM.lst");
	(void)fs_remove_file(PREFS "/SyncTERM.ssh");
	(void)fs_remove_directory(SUPPORT);
	(void)fs_remove_directory(PREFS);

	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(!strcmp(paths.settings_file, SUPPORT "/syncterm.ini"));
	CHECK(!strcmp(paths.personal_list, SUPPORT "/syncterm.lst"));
	CHECK(fs_get_info(&info, SUPPORT) == IO_ERROR_NOT_FOUND);
	CHECK(fs_get_info(&info, PREFS) == IO_ERROR_NOT_FOUND);
	st_app_paths_dispose(&paths);

	/* v1.8 and v1.9 used these exact names on case-sensitive volumes. */
	CHECK(fs_create_directories(PREFS) == 0);
	CHECK(fs_replace_file(PREFS "/SyncTERM.ini", "[SyncTERM]\n", 11) == 0);
	CHECK(fs_replace_file(PREFS "/SyncTERM.lst", "[Old]\n", 6) == 0);
	CHECK(fs_replace_file(PREFS "/SyncTERM.ssh", "old", 3) == 0);
	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(!strcmp(paths.settings_file, PREFS "/SyncTERM.ini"));
	CHECK(!strcmp(paths.personal_list, PREFS "/SyncTERM.lst"));
	CHECK(!strcmp(paths.keys_file, SUPPORT "/syncterm.ssh"));
	CHECK(!strcmp(paths.scripts_directory, SUPPORT "/scripts"));
	CHECK(!strcmp(paths.cache_directory, ST_MACOS_TEST_HOME "/Library/Caches/SyncTERM"));
	CHECK(fs_get_info(&info, SUPPORT) == IO_ERROR_NOT_FOUND);
	st_app_paths_dispose(&paths);

	/* Saving settings in an earlier 2.0 build must not hide the old list. */
	CHECK(fs_create_directories(SUPPORT) == 0);
	CHECK(fs_replace_file(SUPPORT "/syncterm.ini", NULL, 0) == 0);
	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(!strcmp(paths.settings_file, SUPPORT "/syncterm.ini"));
	CHECK(!strcmp(paths.personal_list, PREFS "/SyncTERM.lst"));
	st_app_paths_dispose(&paths);
	struct st_app_path_overrides overrides = {
	    .settings_file = "custom.ini",
	    .personal_list = "custom.lst",
	};
	CHECK(st_app_paths_init(&paths, &overrides) == 0);
	CHECK(!strcmp(paths.settings_file, "custom.ini"));
	CHECK(!strcmp(paths.personal_list, "custom.lst"));
	st_app_paths_dispose(&paths);

	CHECK(fs_replace_file(SUPPORT "/syncterm.lst", "[New]\n", 6) == 0);
	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(!strcmp(paths.personal_list, SUPPORT "/syncterm.lst"));
	st_app_paths_dispose(&paths);

	CHECK(fs_remove_file(SUPPORT "/syncterm.lst") == 0);
	CHECK(fs_remove_file(SUPPORT "/syncterm.ini") == 0);
	CHECK(fs_remove_file(PREFS "/SyncTERM.ini") == 0);
	CHECK(fs_remove_file(PREFS "/SyncTERM.lst") == 0);
	CHECK(fs_remove_file(PREFS "/SyncTERM.ssh") == 0);
	CHECK(fs_remove_directory(SUPPORT) == 0);
	CHECK(fs_remove_directory(PREFS) == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME "/Library/Application Support") == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME "/Library/Preferences") == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME "/Library") == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME) == 0);
	return 0;
}
