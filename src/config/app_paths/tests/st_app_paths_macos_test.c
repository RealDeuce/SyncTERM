/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "filesystem.h"
#include "st_app_paths.h"

#define SUPPORT ST_MACOS_TEST_HOME "/Library/Application Support/SyncTERM"
#define PREFS   ST_MACOS_TEST_HOME "/Library/Preferences/SyncTERM"

#define CHECK(expression)                                                                        \
	do {                                                                                     \
		if (!(expression)) {                                                             \
			fprintf(stderr, "failed: %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                                \
		}                                                                                \
	} while (0)

#define SYSTEM_OLD ST_MACOS_SYSTEM_ROOT "/Library/Preferences/SyncTERM/SyncTERM.lst"
#define SYSTEM_NEW ST_MACOS_SYSTEM_ROOT "/Library/Application Support/SyncTERM/syncterm.lst"

static bool
matches(const char *path, const char *data, size_t length)
{
	char  buffer[64];
	FILE *file;
	if (fs_open(&file, path, "rb") != 0)
		return false;
	bool ok = fread(buffer, 1, sizeof(buffer), file) == length && feof(file) && !memcmp(data, buffer, length);
	return fclose(file) == 0 && ok;
}

int
main(void)
{
	struct st_app_paths paths = {0};
	struct fs_info      info;
	const char         *home = getenv("HOME");

	CHECK(home != NULL && !strcmp(home, ST_MACOS_TEST_HOME));

	/* Allow rerunning an interrupted test in its private home. */
	(void)fs_remove_file(SYSTEM_NEW);
	(void)fs_remove_file(SYSTEM_OLD);
	(void)fs_remove_file(SUPPORT "/syncterm.ssh");
	(void)fs_remove_file(SUPPORT "/syncterm.lst");
	(void)fs_remove_file(SUPPORT "/syncterm.ini");
	(void)fs_remove_file(PREFS "/SyncTERM.ini");
	(void)fs_remove_file(PREFS "/SyncTERM.lst");
	(void)fs_remove_file(PREFS "/SyncTERM.ssh");
	(void)fs_remove_directory(PREFS "/SyncTERM.ssh");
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
	CHECK(fs_replace_file(PREFS "/SyncTERM.ssh", "a\0b", 3) == 0);
	CHECK(fs_create_parent_directories(SYSTEM_OLD) == 0);
	CHECK(fs_replace_file(SYSTEM_OLD, "shared", 6) == 0);
	struct st_app_path_overrides overrides = {
	    .settings_file = "custom.ini",
	    .personal_list = "custom.lst",
	    .keys_file     = "custom.ssh",
	    .shared_list   = "shared.lst",
	};
	CHECK(st_app_paths_init(&paths, &overrides) == 0);
	CHECK(!strcmp(paths.settings_file, "custom.ini"));
	CHECK(!strcmp(paths.personal_list, "custom.lst"));
	CHECK(fs_get_info(&info, SUPPORT) == IO_ERROR_NOT_FOUND);
	CHECK(fs_get_info(&info, SYSTEM_NEW) == IO_ERROR_NOT_FOUND);
	st_app_paths_dispose(&paths);

	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(!strcmp(paths.settings_file, SUPPORT "/syncterm.ini"));
	CHECK(!strcmp(paths.personal_list, SUPPORT "/syncterm.lst"));
	CHECK(!strcmp(paths.keys_file, SUPPORT "/syncterm.ssh"));
	CHECK(!strcmp(paths.shared_list, SYSTEM_NEW));
	CHECK(matches(paths.settings_file, "[SyncTERM]\n", 11));
	CHECK(matches(paths.personal_list, "[Old]\n", 6));
	CHECK(matches(paths.keys_file, "a\0b", 3));
	CHECK(matches(paths.shared_list, "shared", 6));
	struct stat st;
	CHECK(stat(paths.keys_file, &st) == 0 && (st.st_mode & 0777) == 0600);
	CHECK(stat(paths.personal_list, &st) == 0 && (st.st_mode & 0777) == 0600);
	st_app_paths_dispose(&paths);

	/* Each file migrates independently. Even empty and invalid files win. */
	CHECK(fs_replace_file(SUPPORT "/syncterm.ini", NULL, 0) == 0);
	CHECK(fs_replace_file(SUPPORT "/syncterm.ssh", "bad", 3) == 0);
	CHECK(fs_remove_file(SUPPORT "/syncterm.lst") == 0);
	CHECK(fs_replace_file(SYSTEM_NEW, "current", 7) == 0);
	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(matches(paths.settings_file, "", 0));
	CHECK(matches(paths.personal_list, "[Old]\n", 6));
	CHECK(matches(paths.keys_file, "bad", 3));
	CHECK(matches(paths.shared_list, "current", 7));
	CHECK(matches(PREFS "/SyncTERM.ini", "[SyncTERM]\n", 11));
	CHECK(matches(PREFS "/SyncTERM.ssh", "a\0b", 3));
	CHECK(matches(PREFS "/SyncTERM.lst", "[Old]\n", 6));
	st_app_paths_dispose(&paths);

	/* A dangling destination is still an existing directory entry. */
	CHECK(fs_remove_file(SUPPORT "/syncterm.ssh") == 0);
	CHECK(symlink("absent", SUPPORT "/syncterm.ssh") == 0);
	CHECK(st_app_paths_init(&paths, NULL) == 0);
	CHECK(fs_get_link_info(&info, paths.keys_file) == 0 && info.kind == FS_ENTRY_LINK);
	st_app_paths_dispose(&paths);
	CHECK(fs_remove_file(SUPPORT "/syncterm.ssh") == 0);

	/* A failed personal copy must leave the destination available for retry. */
	CHECK(fs_remove_file(PREFS "/SyncTERM.ssh") == 0);
	CHECK(fs_create_directory(PREFS "/SyncTERM.ssh") == 0);
	CHECK(st_app_paths_init(&paths, NULL) < 0);
	CHECK(fs_get_info(&info, SUPPORT "/syncterm.ssh") == IO_ERROR_NOT_FOUND);
	CHECK(fs_remove_directory(PREFS "/SyncTERM.ssh") == 0);

	CHECK(fs_remove_file(SYSTEM_NEW) == 0);
	CHECK(fs_remove_file(SYSTEM_OLD) == 0);
	CHECK(fs_remove_directory(ST_MACOS_SYSTEM_ROOT "/Library/Preferences/SyncTERM") == 0);
	CHECK(fs_remove_directory(ST_MACOS_SYSTEM_ROOT "/Library/Preferences") == 0);
	CHECK(fs_remove_directory(ST_MACOS_SYSTEM_ROOT "/Library/Application Support/SyncTERM") == 0);
	CHECK(fs_remove_directory(ST_MACOS_SYSTEM_ROOT "/Library/Application Support") == 0);
	CHECK(fs_remove_directory(ST_MACOS_SYSTEM_ROOT "/Library") == 0);
	CHECK(fs_remove_directory(ST_MACOS_SYSTEM_ROOT) == 0);
	CHECK(fs_remove_file(SUPPORT "/syncterm.lst") == 0);
	CHECK(fs_remove_file(SUPPORT "/syncterm.ini") == 0);
	CHECK(fs_remove_file(PREFS "/SyncTERM.ini") == 0);
	CHECK(fs_remove_file(PREFS "/SyncTERM.lst") == 0);
	CHECK(fs_remove_directory(SUPPORT) == 0);
	CHECK(fs_remove_directory(PREFS) == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME "/Library/Application Support") == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME "/Library/Preferences") == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME "/Library") == 0);
	CHECK(fs_remove_directory(ST_MACOS_TEST_HOME) == 0);
	return 0;
}
