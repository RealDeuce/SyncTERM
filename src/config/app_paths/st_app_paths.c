/* SyncTERM application path ownership and lazy directory creation. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "io_error.h"
#include "path.h"
#include "st_app_paths_internal.h"
#include "string_compat.h"

char *
st_app_path_copy(const char *path)
{
	return path == NULL ? NULL : strdup(path);
}

char *
st_app_path_join(const char *directory, const char *name)
{
	char *result = NULL;

	return path_join_alloc(&result, directory, name) == 0 ? result : NULL;
}

void
st_app_paths_dispose(struct st_app_paths *paths)
{
	if (paths == NULL)
		return;
	free(paths->settings_file);
	free(paths->personal_list);
	free(paths->shared_list);
	free(paths->cache_directory);
	free(paths->dosbox_directory);
	free(paths->rip_data_directory);
	free(paths->system_cache_directory);
	free(paths->cached_system_list);
	free(paths->download_directory);
	free(paths->keys_file);
	free(paths->scripts_directory);
	free(paths->script_data_directory);
	free(paths->packages_directory);
	free(paths->scalers_directory);
	free(paths->themes_directory);
	memset(paths, 0, sizeof(*paths));
}

static int
replace_path(char **path, const char *replacement)
{
	char *copy;

	if (replacement == NULL)
		return 0;
	copy = strdup(replacement);
	if (copy == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	free(*path);
	*path = copy;
	return 0;
}

int
st_app_paths_init(struct st_app_paths *paths, const struct st_app_path_overrides *overrides)
{
	struct st_app_paths value = {0};
	int                 status;

	if (paths == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	status = st_app_paths_platform_init(&value, overrides);
	if (status < 0)
		goto fail;
	if (overrides != NULL) {
		status = replace_path(&value.settings_file, overrides->settings_file);
		if (status == 0)
			status = replace_path(&value.personal_list, overrides->personal_list);
		if (status == 0)
			status = replace_path(&value.shared_list, overrides->shared_list);
		if (status == 0)
			status = replace_path(&value.cache_directory, overrides->cache_directory);
		if (status == 0)
			status = replace_path(&value.dosbox_directory, overrides->dosbox_directory);
		if (status == 0)
			status = replace_path(&value.rip_data_directory, overrides->rip_data_directory);
		if (status == 0)
			status = replace_path(&value.download_directory, overrides->download_directory);
		if (status == 0)
			status = replace_path(&value.keys_file, overrides->keys_file);
		if (status == 0)
			status = replace_path(&value.scripts_directory, overrides->scripts_directory);
		if (status == 0)
			status = replace_path(&value.script_data_directory, overrides->script_data_directory);
		if (status == 0)
			status = replace_path(&value.packages_directory, overrides->packages_directory);
		if (status == 0)
			status = replace_path(&value.scalers_directory, overrides->scalers_directory);
		if (status == 0)
			status = replace_path(&value.themes_directory, overrides->themes_directory);
		if (status < 0)
			goto fail;
	}
	free(value.system_cache_directory);
	free(value.cached_system_list);
	value.system_cache_directory = st_app_path_join(value.cache_directory, "syncterm-system-cache");
	value.cached_system_list     = st_app_path_join(value.system_cache_directory, "System List.lst");
	if (value.settings_file == NULL || value.personal_list == NULL || value.cache_directory == NULL
	    || value.dosbox_directory == NULL || value.rip_data_directory == NULL || value.system_cache_directory == NULL
	    || value.cached_system_list == NULL || value.download_directory == NULL || value.keys_file == NULL
	    || value.scripts_directory == NULL || value.script_data_directory == NULL || value.packages_directory == NULL
	    || value.scalers_directory == NULL
	    || value.themes_directory == NULL) {
		status = IO_ERROR_OUT_OF_MEMORY;
		goto fail;
	}
	*paths = value;
	return 0;

fail:
	st_app_paths_dispose(&value);
	return status;
}

int
st_app_paths_prepare_settings(const struct st_app_paths *paths)
{
	if (paths == NULL || paths->settings_file == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return fs_create_parent_directories(paths->settings_file);
}

int
st_app_paths_prepare_personal_list(const struct st_app_paths *paths)
{
	if (paths == NULL || paths->personal_list == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return fs_create_parent_directories(paths->personal_list);
}

int
st_app_paths_prepare_cache(const struct st_app_paths *paths)
{
	if (paths == NULL || paths->cache_directory == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return fs_create_directories(paths->cache_directory);
}

int
st_app_paths_prepare_keys(const struct st_app_paths *paths)
{
	if (paths == NULL || paths->keys_file == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return fs_create_parent_directories(paths->keys_file);
}

int
st_app_paths_prepare_scripts(const struct st_app_paths *paths)
{
	if (paths == NULL || paths->scripts_directory == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return fs_create_directories(paths->scripts_directory);
}

int
st_app_paths_prepare_themes(const struct st_app_paths *paths)
{
	if (paths == NULL || paths->themes_directory == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return fs_create_directories(paths->themes_directory);
}

int
st_app_paths_gl_preset(char **result, const struct st_app_paths *paths, const char *selection)
{
	if (!result || !paths)
		return IO_ERROR_INVALID_ARGUMENT;
	if (!selection || !*selection) {
		*result = NULL;
		return 0;
	}
	if (!strcmp(selection, "Nearest") || !strcmp(selection, "Pointy")) {
		char *copy = strdup(selection);
		if (!copy)
			return IO_ERROR_OUT_OF_MEMORY;
		*result = copy;
		return 0;
	}
	size_t length = strlen(selection);
	if (length <= 7 || strcmp(selection + length - 7, ".slangp"))
		return st_app_bundled_scaler(result, paths, selection);
	if (!paths->scalers_directory || path_is_rooted(selection) || strchr(selection, ':') || strchr(selection, '\\'))
		return IO_ERROR_INVALID_ARGUMENT;
	for (const char *component = selection; *component;) {
		const char *end = strchr(component, '/');
		size_t      n   = end ? (size_t)(end - component) : strlen(component);
		if (!n || (n == 1 && component[0] == '.') || (n == 2 && !memcmp(component, "..", 2)))
			return IO_ERROR_INVALID_ARGUMENT;
		if (!end)
			break;
		component = end + 1;
	}
	return path_join_alloc(result, paths->scalers_directory, selection);
}
