/* Registry discovery, selection of canonical releases, and package build. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "file_map.h"
#include "filesystem_directory_internal.h"
#include "path.h"
#include "st_app_paths.h"
#include "st_digest.h"
#include "st_hex.h"
#include "st_webget.h"
#include "string_compat.h"
#include "wren_package_store_internal.h"

static int
hash_bytes(const void *bytes, size_t length, char hash[ST_PACKAGE_HASH_SIZE])
{
	uint8_t digest[32];
	if (st_digest(ST_DIGEST_SHA256, bytes, length, digest, sizeof(digest)) != 0)
		return IO_ERROR_IO;
	return st_hex_encode(hash, ST_PACKAGE_HASH_SIZE, digest, sizeof(digest)) ? 0 : IO_ERROR_IO;
}

int
st_package_hash_stream(FILE *stream, char hash[ST_PACKAGE_HASH_SIZE])
{
	file_map_t *map    = NULL;
	int         status = file_map_open_stream(&map, stream);
	if (!status)
		status = hash_bytes(file_map_data(map), file_map_size(map), hash);
	file_map_close(map);
	return status;
}

int
st_package_hash_path(const char *path, char hash[ST_PACKAGE_HASH_SIZE])
{
	struct fs_info info;
	int            status = fs_get_link_info(&info, path);
	if (status)
		return status;
	if (info.kind != FS_ENTRY_FILE)
		return IO_ERROR_CONFLICT;
	FILE *stream;
	status = fs_directory_read(&stream, NULL, NULL, path);
	if (!status) {
		status = st_package_hash_stream(stream, hash);
		if (fclose(stream) && !status)
			status = IO_ERROR_IO;
	}
	return status;
}

int
st_package_error(struct st_packages *manager, int status, const char *message, const char *subject)
{
	if (status)
		(void)snprintf(manager->detail, sizeof(manager->detail), "%s%.220s", message,
		    subject != NULL ? subject : "");
	return status;
}

const char *
st_packages_error(const struct st_packages *manager, int status)
{
	if (manager != NULL && manager->detail[0] != 0)
		return manager->detail;
	switch (status) {
		case IO_ERROR_NOT_FOUND:
			return "Package or file not found";
		case IO_ERROR_CONFLICT:
			return "Package conflicts with installed state or an existing file";
		case IO_ERROR_ALREADY_EXISTS:
			return "The release is already installed or the output exists";
		case IO_ERROR_NOT_SUPPORTED:
			return "This operation requires libzip";
		case IO_ERROR_INVALID_FORMAT:
		case IO_ERROR_INVALID_ARGUMENT:
			return "Invalid package, registry, or argument";
		case IO_ERROR_READ_ONLY:
		case IO_ERROR_PERMISSION_DENIED:
			return "Package operation is read-only or permission was denied";
		case IO_ERROR_MESSAGE_TOO_LARGE:
			return "Package exceeds the supported size or entry count";
		default:
			return "Package operation failed";
	}
}

static void
release_dispose(struct st_package_release *release)
{
	st_package_manifest_dispose(&release->manifest);
	str_list_free(&release->dependencies);
	free(release->archive);
	*release = (struct st_package_release) {0};
}

void
st_package_clear_plan(struct st_packages *manager)
{
	for (size_t i = 0; i < manager->pending_count; ++i)
		release_dispose(&manager->pending[i]);
	free(manager->pending);
	manager->pending       = NULL;
	manager->pending_count = 0;
}

int
st_packages_open(struct st_packages **out, const struct st_app_paths *paths)
{
	if (paths == NULL || paths->packages_directory == NULL || paths->system_cache_directory == NULL)
		return IO_ERROR_NOT_SUPPORTED;
	struct st_packages *manager = calloc(1, sizeof(*manager));
	if (manager == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	manager->paths = paths;
	*out           = manager;
	return 0;
}

void
st_packages_close(struct st_packages *manager)
{
	if (manager != NULL) {
		st_package_clear_plan(manager);
		st_package_commands_dispose(manager);
		st_package_parser_dispose(&manager->parser);
		free(manager);
	}
}

static int
require_parser(struct st_packages *manager)
{
	if (manager->parser.vm != NULL)
		return 0;
	int status = st_package_parser_init(&manager->parser);
	if (status)
		st_package_parser_dispose(&manager->parser);
	return status;
}

int
st_package_lock(struct st_packages *manager, st_file_lock_t **lock)
{
	manager->detail[0]    = 0;
	int            status = fs_create_directories(manager->paths->packages_directory);
	struct fs_info info;
	if (!status)
		status = fs_get_link_info(&info, manager->paths->packages_directory);
	if (!status && info.kind != FS_ENTRY_DIRECTORY)
		status = IO_ERROR_CONFLICT;
	char *path = NULL;
	if (!status)
		status = path_join_alloc(&path, manager->paths->packages_directory, "manager");
	if (!status)
		status = st_file_lock_acquire(lock, path, true);
	if (!status)
		status = st_package_recover_locked(manager);
	if (status && *lock != NULL) {
		st_file_lock_release(*lock);
		*lock = NULL;
	}
	free(path);
	return status;
}

int
st_package_state_read(struct st_packages *manager, ini_document_t **state)
{
	char *path   = NULL;
	int   status = path_join_alloc(&path, manager->paths->packages_directory, ST_PACKAGE_STATE_NAME);
	if (!status) {
		struct fs_info info;
		status = fs_get_link_info(&info, path);
		if (status == IO_ERROR_NOT_FOUND)
			status = ini_document_create(state);
		else if (!status) {
			if (info.kind != FS_ENTRY_FILE)
				status = IO_ERROR_CONFLICT;
			else {
				FILE *stream;
				status = fs_open(&stream, path, "rb");
				if (!status) {
					status = ini_document_read(state, stream);
					if (fclose(stream) && !status)
						status = IO_ERROR_IO;
				}
			}
		}
	}
	free(path);
	return status;
}

int
st_package_ini_write(const char *path, ini_document_t *state)
{
	char  *text = NULL;
	size_t length;
	int    status = ini_document_serialize(state, &text, &length);
	if (!status)
		status = fs_replace_file(path, text, length);
	free(text);
	return status;
}

int
st_package_state_write(struct st_packages *manager, ini_document_t *state)
{
	char *path   = NULL;
	int   status = path_join_alloc(&path, manager->paths->packages_directory, ST_PACKAGE_STATE_NAME);
	if (!status)
		status = st_package_ini_write(path, state);
	free(path);
	return status;
}

int
st_package_save_change(struct st_packages *manager, ini_document_t *state)
{
	ini_section_t *root       = ini_document_root(state);
	uint64_t       generation = ini_section_get_uint64(root, "Generation", 0);
	if (generation == UINT64_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	int status = ini_section_set_uint64(root, "Generation", generation + 1, &ini_default_style);
	return status ? status : st_package_state_write(manager, state);
}

static bool
installed_section(const ini_section_t *section)
{
	return strncmp(ini_section_name(section), "Package:", 8) == 0
	       && ini_section_get_bool(section, "Installed", false);
}

ini_section_t *
st_package_installed_url(ini_document_t *state, const char *url)
{
	for (size_t i = 0; i < ini_document_section_count(state); ++i) {
		ini_section_t *section = ini_document_section_at(state, i);
		const char    *stored  = ini_section_find(section, "URL");
		if (installed_section(section) && stored != NULL && !strcmp(url, stored))
			return section;
	}
	return NULL;
}

static bool
find_registry(ini_document_t *state, const char *url, ini_section_t **result)
{
	for (size_t i = 0; i < ini_document_section_count(state); ++i) {
		ini_section_t *section = ini_document_section_at(state, i);
		const char    *value   = ini_section_find(section, "URL");
		if (!strncmp(ini_section_name(section), "Registry:", 9) && value != NULL && !strcmp(url, value)) {
			*result = section;
			return true;
		}
	}
	return false;
}

int
st_packages_registries(struct st_packages *manager, str_list_t *names, str_list_t *urls, bool *startup)
{
	ini_document_t *state  = NULL;
	int             status = st_package_state_read(manager, &state);
	if (!status) {
		*startup = ini_section_get_bool(ini_document_root(state), "CheckAtStartup", false);
		for (size_t i = 0; !status && i < ini_document_section_count(state); ++i) {
			ini_section_t *section = ini_document_section_at(state, i);
			if (strncmp(ini_section_name(section), "Registry:", 9))
				continue;
			const char *name = ini_section_find(section, "Name");
			const char *url  = ini_section_find(section, "URL");
			if (!st_package_name_valid(name) || !st_package_url_valid(url))
				status = IO_ERROR_INVALID_FORMAT;
			else if (!str_list_append(names, name) || !str_list_append(urls, url))
				status = IO_ERROR_OUT_OF_MEMORY;
		}
	}
	ini_document_free(&state);
	return status;
}

int
st_packages_set_registry(struct st_packages *manager, const char *old_url, const char *name, const char *url)
{
	if (url != NULL && (!st_package_name_valid(name) || !st_package_url_valid(url)))
		return IO_ERROR_INVALID_ARGUMENT;
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	ini_section_t *old = NULL, *entry = NULL;
	if (!status && old_url != NULL && !find_registry(state, old_url, &old))
		status = IO_ERROR_NOT_FOUND;
	if (!status && url != NULL) {
		if (find_registry(state, url, &entry) && entry != old)
			status = IO_ERROR_ALREADY_EXISTS;
		else if (entry == NULL) {
			char section[sizeof("Registry:") + ST_PACKAGE_HASH_SIZE];
			memcpy(section, "Registry:", sizeof("Registry:") - 1);
			status = hash_bytes(url, strlen(url), section + sizeof("Registry:") - 1);
			if (!status)
				status = ini_document_add_section(state, section, &ini_default_style, &entry);
		}
		if (!status)
			status = ini_section_set_string(entry, "Name", name, &ini_default_style);
		if (!status)
			status = ini_section_set_string(entry, "URL", url, &ini_default_style);
	}
	if (!status && old != NULL && old != entry && !ini_document_remove_section(state, old))
		status = IO_ERROR_IO;
	if (!status)
		status = st_package_save_change(manager, state);
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

int
st_packages_set_startup(struct st_packages *manager, bool enabled)
{
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	if (!status)
		status =
		    ini_section_set_bool(ini_document_root(state), "CheckAtStartup", enabled, &ini_default_style);
	if (!status)
		status = st_package_save_change(manager, state);
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

static int
parse_registry_file(struct st_packages *manager, const char *path, str_list_t *names, str_list_t *urls,
    str_list_t *categories)
{
	char  *data = NULL;
	size_t length;
	int    status = st_package_read_document(path, &data, &length);
	if (!status)
		status = st_package_parse_registry(&manager->parser, data, length, names, urls, categories);
	free(data);
	return status;
}

static int
parse_archive(struct st_packages *manager, const char *path, struct st_package_manifest *manifest)
{
	struct st_package_zip *zip  = NULL;
	char                  *data = NULL;
	size_t                 length;
	int                    status = st_package_zip_open(&zip, path);
	if (!status)
		status = st_package_zip_manifest(zip, &data, &length);
	if (!status)
		status = st_package_parse_release(&manager->parser, data, length, manifest);
	if (!status)
		status = st_package_zip_verify(zip, manifest->files);
	free(data);
	st_package_zip_close(zip);
	return status;
}

static int
validate_registry(const char *path, void *context)
{
	str_list_t names = NULL, urls = NULL, categories = NULL;
	int        status = parse_registry_file(context, path, &names, &urls, &categories);
	str_list_free(&names);
	str_list_free(&urls);
	str_list_free(&categories);
	return status;
}

static int
validate_release(const char *path, void *context)
{
	struct st_package_manifest manifest = {0};
	int                        status   = parse_archive(context, path, &manifest);
	st_package_manifest_dispose(&manifest);
	return status;
}

static int
cached_path(struct st_packages *manager, const char *url, bool catalog, bool refresh, char **result, int *fetched)
{
	if (!st_package_url_valid(url))
		return IO_ERROR_INVALID_ARGUMENT;
	char        key[ST_PACKAGE_HASH_SIZE];
	char       *directory = NULL;
	char       *bucket    = NULL;
	int         status    = hash_bytes(url, strlen(url), key);
	const char *filename  = catalog ? "registry.won" : "release.zip";
	if (!status)
		status = path_join_alloc(&bucket, manager->paths->system_cache_directory,
		    catalog ? "package-registries" : "package-releases");
	if (!status)
		status = path_join_alloc(&directory, bucket, key);
	if (!status)
		status = path_join_alloc(result, directory, filename);
	*fetched = 0;
	if (!status && refresh) {
		struct st_webget_request request = {
		    .url                = url,
		    .cache_directory    = directory,
		    .cache_key          = filename,
		    .output_name        = filename,
		    .connect_timeout_ms = 10000,
		    .io_timeout_ms      = 10000,
		    .maximum_redirects  = 5,
		    .maximum_size       = catalog ? ST_PACKAGE_DOCUMENT_LIMIT : ST_PACKAGE_ZIP_LIMIT,
		    .revalidate         = true,
		    .validate           = catalog ? validate_registry : validate_release,
		    .validate_context   = manager,
		};
		struct st_webget_result fetch;
		*fetched = st_webget(&fetch, &request);
	}
	free(bucket);
	free(directory);
	return status;
}

int
st_packages_registry(struct st_packages *manager, const char *url, bool refresh, str_list_t *names,
    str_list_t *urls, str_list_t *categories, int *refresh_status)
{
	st_file_lock_t *lock = NULL;
	manager->detail[0]   = 0;
	int status           = refresh ? st_package_lock(manager, &lock) : 0;
	if (!status)
		status = require_parser(manager);
	char *path = NULL;
	if (!status)
		status = cached_path(manager, url, true, refresh, &path, refresh_status);
	if (!status) {
		status = parse_registry_file(manager, path, names, urls, categories);
		if (status && *refresh_status)
			status = *refresh_status;
	}
	if (status)
		st_package_error(manager, status, "Registry unavailable: ", url);
	free(path);
	st_file_lock_release(lock);
	return status;
}

static int
load_release(struct st_packages *manager, const char *url, struct st_package_release *release)
{
	if (!st_package_zip_available())
		return IO_ERROR_NOT_SUPPORTED;
	int status  = require_parser(manager);
	int fetched = 0;
	if (!status)
		status = cached_path(manager, url, false, true, &release->archive, &fetched);
	if (!status && fetched)
		status = fetched;
	if (!status)
		status = parse_archive(manager, release->archive, &release->manifest);
	if (!status)
		status = st_package_hash_path(release->archive, release->digest);
	if (status)
		release_dispose(release);
	else
		release->insecure = !strncmp(url, "http://", 7);
	return status;
}

static int
canonical_release(struct st_packages *manager, const char *url, struct st_package_release *release)
{
	int status = load_release(manager, url, release);
	if (status || !strcmp(url, release->manifest.url))
		return status;
	char *canonical = strdup(release->manifest.url);
	bool  insecure  = release->insecure;
	release_dispose(release);
	if (canonical == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	status = load_release(manager, canonical, release);
	if (!status && strcmp(canonical, release->manifest.url))
		status = IO_ERROR_CONFLICT;
	if (!status)
		release->insecure |= insecure;
	free(canonical);
	return status;
}

static int
prepare_lists(ini_document_t *state, str_list_t *names, str_list_t *urls, str_list_t *modes)
{
	for (size_t i = 0; i < ini_document_section_count(state); ++i) {
		ini_section_t *section = ini_document_section_at(state, i);
		if (!installed_section(section))
			continue;
		const char *url = ini_section_find(section, "URL"), *name = ini_section_find(section, "Name");
		if (url == NULL || name == NULL)
			return IO_ERROR_INVALID_FORMAT;
		uint64_t version   = ini_section_get_uint64(section, "Version", 0);
		bool     automatic = ini_section_get_bool(section, "Auto", false);
		char     label[420];
		(void)snprintf(label, sizeof(label), "%s (v%" PRIu64 ", %s)", name, version,
		    automatic ? "Auto" : "Manual");
		const char *display_version = ini_section_find(section, "VersionLabel");
		if (display_version != NULL)
			(void)snprintf(label, sizeof(label), "%s (%s, %s)", name, display_version,
			    automatic ? "Auto" : "Manual");
		if (!str_list_append(names, label) || !str_list_append(urls, url)
		    || !str_list_append(modes, automatic ? "Auto" : "Manual"))
			return IO_ERROR_OUT_OF_MEMORY;
	}
	return 0;
}

int
st_packages_installed(struct st_packages *manager, str_list_t *names, str_list_t *urls, str_list_t *modes)
{
	ini_document_t *state  = NULL;
	int             status = st_package_state_read(manager, &state);
	if (!status)
		status = prepare_lists(state, names, urls, modes);
	ini_document_free(&state);
	return status;
}

int
st_packages_updates(struct st_packages *manager, str_list_t *names, str_list_t *urls, size_t *failed)
{
	if (!st_package_zip_available())
		return IO_ERROR_NOT_SUPPORTED;
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	*failed = 0;
	for (size_t i = 0; !status && i < ini_document_section_count(state); ++i) {
		ini_section_t *section = ini_document_section_at(state, i);
		if (!installed_section(section))
			continue;
		const char               *url     = ini_section_find(section, "URL");
		struct st_package_release release = {0};
		int entry = url == NULL ? IO_ERROR_INVALID_FORMAT : load_release(manager, url, &release);
		if (entry || strcmp(release.manifest.url, url)
		    || strcmp(release.manifest.id, ini_section_name(section) + 8))
			++*failed;
		else if (release.manifest.version > ini_section_get_uint64(section, "Version", 0)) {
			char label[410];
			(void)snprintf(label, sizeof(label), "%s (v%" PRIu64 ")", release.manifest.name,
			    release.manifest.version);
			if (!str_list_append(names, label) || !str_list_append(urls, url))
				status = IO_ERROR_OUT_OF_MEMORY;
		}
		release_dispose(&release);
	}
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

static struct st_package_release *
planned(struct st_packages *manager, const char *url)
{
	for (size_t i = 0; i < manager->pending_count; ++i)
		if (!strcmp(url, manager->pending[i].manifest.url))
			return &manager->pending[i];
	return NULL;
}

struct resolution {
	struct st_packages *manager;
	ini_document_t     *state;
	str_list_t          visiting;
	str_list_t          requested;
	bool                automatic;
};

static int
resolve_release(struct resolution *resolution, const char *url, bool top_level, char **canonical)
{
	struct st_packages *manager = resolution->manager;
	if (str_list_contains(resolution->visiting, url))
		return st_package_error(manager, IO_ERROR_CONFLICT, "Dependency cycle at ", url);
	ini_section_t             *existing = st_package_installed_url(resolution->state, url);
	struct st_package_release *pending  = planned(manager, url);
	if ((!top_level && existing != NULL) || pending != NULL) {
		*canonical = strdup(url);
		return *canonical == NULL ? IO_ERROR_OUT_OF_MEMORY : 0;
	}
	if (str_list_count(resolution->visiting) == 64 || manager->pending_count >= ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	struct st_package_release release = {0};
	int                       status  = canonical_release(manager, url, &release);
	if (status) {
		const char *detail = manager->parser.error;
		st_package_error(manager, status, "Cannot load release: ", detail[0] ? detail : url);
		goto done;
	}
	const char *key = release.manifest.url;
	if (str_list_contains(resolution->visiting, key)) {
		status = st_package_error(manager, IO_ERROR_CONFLICT, "Dependency cycle at ", key);
		goto done;
	}
	*canonical = strdup(key);
	if (*canonical == NULL) {
		status = IO_ERROR_OUT_OF_MEMORY;
		goto done;
	}
	pending = planned(manager, key);
	if (pending != NULL)
		goto done;
	existing = st_package_installed_url(resolution->state, key);
	if (existing != NULL) {
		if (strcmp(ini_section_name(existing) + 8, release.manifest.id))
			status = st_package_error(manager, IO_ERROR_CONFLICT, "Package changed storage ID: ", key);
		else if (!top_level || release.manifest.version <= ini_section_get_uint64(existing, "Version", 0))
			status = top_level ? IO_ERROR_ALREADY_EXISTS : 0;
		if (status || !top_level)
			goto done;
	}
	for (size_t i = 0; i < ini_document_section_count(resolution->state); ++i) {
		const ini_section_t *entry      = ini_document_section_at(resolution->state, i);
		const char          *entry_name = ini_section_name(entry);
		const char          *reserved   = ini_section_find(entry, "URL");
		if (!strncmp(entry_name, "Package:", 8) && reserved != NULL && !strcmp(reserved, key)
		    && strcmp(entry_name + 8, release.manifest.id)) {
			status = st_package_error(manager, IO_ERROR_CONFLICT, "Package changed storage ID: ", key);
			goto done;
		}
	}
	char section[sizeof("Package:") + 48];
	(void)snprintf(section, sizeof(section), "Package:%s", release.manifest.id);
	ini_section_t *owner = ini_document_find_section(resolution->state, section);
	if (owner != NULL) {
		const char *reserved = ini_section_find(owner, "URL");
		if (reserved == NULL || strcmp(reserved, key)) {
			status = st_package_error(manager, IO_ERROR_CONFLICT,
			    "Storage ID already reserved: ", release.manifest.id);
			goto done;
		}
	}
	release.automatic =
	    existing != NULL ? ini_section_get_bool(existing, "Auto", false) : resolution->automatic && top_level;
	if (!str_list_append(&resolution->visiting, key)) {
		status = IO_ERROR_OUT_OF_MEMORY;
		goto done;
	}
	for (size_t i = 0;
	    !status && release.manifest.dependencies != NULL && release.manifest.dependencies[i] != NULL; ++i) {
		const char *dependency = release.manifest.dependencies[i];
		char       *resolved   = NULL;
		status                 = resolve_release(resolution, dependency,
		    str_list_contains(resolution->requested, dependency), &resolved);
		if (status == IO_ERROR_ALREADY_EXISTS && resolved != NULL)
			status = 0;
		if (!status && !str_list_contains(release.dependencies, resolved)
		    && !str_list_append(&release.dependencies, resolved))
			status = IO_ERROR_OUT_OF_MEMORY;
		release.insecure |= !strncmp(dependency, "http://", 7);
		free(resolved);
	}
	(void)str_list_remove(resolution->visiting, str_list_count(resolution->visiting) - 1);
	for (size_t i = 0; !status && i < manager->pending_count; ++i) {
		if (!strcmp(manager->pending[i].manifest.id, release.manifest.id))
			status = st_package_error(manager, IO_ERROR_CONFLICT,
			    "Package storage ID conflict: ", release.manifest.id);
	}
	if (!status) {
		struct st_package_release *next =
		    realloc(manager->pending, (manager->pending_count + 1) * sizeof(*next));
		if (next == NULL)
			status = IO_ERROR_OUT_OF_MEMORY;
		else {
			manager->pending               = next;
			next[manager->pending_count++] = release;
			release                        = (struct st_package_release) {0};
		}
	}
done:
	release_dispose(&release);
	return status;
}

static int
visit_installed_graph(struct st_packages *manager, ini_document_t *state, const char *url, str_list_t *visiting,
    str_list_t *complete)
{
	if (str_list_contains(*visiting, url))
		return st_package_error(manager, IO_ERROR_CONFLICT, "Dependency cycle at ", url);
	if (str_list_contains(*complete, url))
		return 0;
	if (str_list_count(*visiting) >= 64 || str_list_count(*complete) >= ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	if (!str_list_append(visiting, url))
		return IO_ERROR_OUT_OF_MEMORY;
	const struct st_package_release *release   = planned(manager, url);
	const ini_section_t             *installed = release == NULL ? st_package_installed_url(state, url) : NULL;
	int                              status    = 0;
	if (release != NULL) {
		for (size_t i = 0; !status && release->dependencies != NULL && release->dependencies[i] != NULL;
		    ++i)
			status =
			    visit_installed_graph(manager, state, release->dependencies[i], visiting, complete);
	}
	else if (installed != NULL) {
		uint64_t count = ini_section_get_uint64(installed, "DependencyCount", 0);
		if (count > ST_PACKAGE_ENTRY_LIMIT)
			status = IO_ERROR_INVALID_FORMAT;
		for (uint64_t i = 0; !status && i < count; ++i) {
			char key[32];
			(void)snprintf(key, sizeof(key), "Dependency%" PRIu64, i);
			const char *dependency = ini_section_find(installed, key);
			status = dependency == NULL
			             ? IO_ERROR_INVALID_FORMAT
			             : visit_installed_graph(manager, state, dependency, visiting, complete);
		}
	}
	else
		status = IO_ERROR_NOT_FOUND;
	(void)str_list_remove(*visiting, str_list_count(*visiting) - 1);
	if (!status && !str_list_append(complete, url))
		status = IO_ERROR_OUT_OF_MEMORY;
	return status;
}

static int
add_summary(const struct st_package_release *release, const ini_section_t *previous, str_list_t *summary)
{
	const struct st_package_manifest *manifest = &release->manifest;
	char                              line[560];
	(void)snprintf(line, sizeof(line), "%s (v%" PRIu64 ") [%s]", manifest->name, manifest->version,
	    release->automatic ? "Auto" : "Manual");
	if (manifest->label != NULL)
		(void)snprintf(line, sizeof(line), "%s (%s) [%s]", manifest->name, manifest->label,
		    release->automatic ? "Auto" : "Manual");
	if (!str_list_append(summary, line) || !str_list_append(summary, manifest->url))
		return IO_ERROR_OUT_OF_MEMORY;
	if (release->insecure && !str_list_append(summary, "An HTTP source is involved in this release."))
		return IO_ERROR_OUT_OF_MEMORY;
	for (size_t i = 0; i < ST_PACKAGE_EVENT_COUNT; ++i) {
		if (release->automatic && manifest->events[i] != NULL) {
			for (size_t j = 0; manifest->events[i][j] != NULL; ++j) {
				(void)snprintf(line, sizeof(line), "Auto %s: %s", st_package_events[i],
				    manifest->events[i][j]);
				if (!str_list_append(summary, line))
					return IO_ERROR_OUT_OF_MEMORY;
			}
		}
		if (previous == NULL || !ini_section_get_bool(previous, "Auto", false))
			continue;
		const char *value = ini_section_find(previous, st_package_events[i]);
		str_list_t  old   = NULL;
		if (value != NULL && !str_list_split(&old, value, " "))
			return IO_ERROR_OUT_OF_MEMORY;
		int status = 0;
		for (size_t j = 0; !status && old != NULL && old[j] != NULL; ++j) {
			if (release->automatic && str_list_contains(manifest->events[i], old[j]))
				continue;
			(void)snprintf(line, sizeof(line), "Remove auto %s: %s", st_package_events[i], old[j]);
			if (!str_list_append(summary, line))
				status = IO_ERROR_OUT_OF_MEMORY;
		}
		str_list_free(&old);
		if (status)
			return status;
	}
	return 0;
}

int
st_packages_plan(struct st_packages *manager, str_list_t urls, bool automatic, str_list_t *summary)
{
	st_package_clear_plan(manager);
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	if (!status) {
		manager->generation          = ini_section_get_uint64(ini_document_root(state), "Generation", 0);
		struct resolution resolution = {manager, state, NULL, urls, automatic};
		for (size_t i = 0; !status && urls != NULL && urls[i] != NULL; ++i) {
			char *canonical = NULL;
			status          = resolve_release(&resolution, urls[i], true, &canonical);
			free(canonical);
		}
		str_list_free(&resolution.visiting);
		str_list_t visiting = NULL, complete = NULL;
		for (size_t i = 0; !status && i < manager->pending_count; ++i)
			status = visit_installed_graph(manager, state, manager->pending[i].manifest.url, &visiting,
			    &complete);
		str_list_free(&visiting);
		str_list_free(&complete);
	}
	if (!status && manager->pending_count == 0)
		status = IO_ERROR_NOT_FOUND;
	for (size_t i = 0; !status && i < manager->pending_count; ++i) {
		const struct st_package_release *release = &manager->pending[i];
		status = add_summary(release, st_package_installed_url(state, release->manifest.url), summary);
	}
	if (status)
		st_package_clear_plan(manager);
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

int
st_packages_apply(struct st_packages *manager)
{
	if (manager->pending_count == 0)
		return IO_ERROR_NOT_FOUND;
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	if (!status && manager->generation != ini_section_get_uint64(ini_document_root(state), "Generation", 0))
		status = st_package_error(manager, IO_ERROR_CONFLICT,
		    "Installed package state changed. Review the release again.", NULL);
	if (!status)
		status = st_package_commit(manager, state, NULL);
	st_package_clear_plan(manager);
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

int
st_packages_activation(struct st_packages *manager, const char *url, str_list_t *entries)
{
	ini_document_t      *state   = NULL;
	int                  status  = st_package_state_read(manager, &state);
	const ini_section_t *section = status ? NULL : st_package_installed_url(state, url);
	if (!status && section == NULL)
		status = IO_ERROR_NOT_FOUND;
	for (size_t i = 0; !status && i < ST_PACKAGE_EVENT_COUNT; ++i) {
		const char *modules = ini_section_find(section, st_package_events[i]);
		if (modules != NULL && *modules != 0) {
			char line[2048];
			(void)snprintf(line, sizeof(line), "%s: %s", st_package_events[i], modules);
			if (!str_list_append(entries, line))
				status = IO_ERROR_OUT_OF_MEMORY;
		}
	}
	ini_document_free(&state);
	return status;
}

int
st_packages_mode(struct st_packages *manager, const char *url, bool automatic)
{
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	if (!status) {
		ini_section_t *section = st_package_installed_url(state, url);
		status = section == NULL ? IO_ERROR_NOT_FOUND
		                         : ini_section_set_bool(section, "Auto", automatic, &ini_default_style);
	}
	if (!status)
		status = st_package_save_change(manager, state);
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

int
st_packages_remove(struct st_packages *manager, const char *url)
{
	st_package_clear_plan(manager);
	st_file_lock_t *lock   = NULL;
	ini_document_t *state  = NULL;
	int             status = st_package_lock(manager, &lock);
	if (!status)
		status = st_package_state_read(manager, &state);
	const char *id = NULL;
	if (!status) {
		ini_section_t *section = st_package_installed_url(state, url);
		if (section == NULL)
			status = IO_ERROR_NOT_FOUND;
		else
			id = ini_section_name(section) + 8;
	}
	for (size_t i = 0; !status && i < ini_document_section_count(state); ++i) {
		const ini_section_t *section = ini_document_section_at(state, i);
		if (!installed_section(section))
			continue;
		uint64_t count = ini_section_get_uint64(section, "DependencyCount", 0);
		for (uint64_t j = 0; j < count && j < ST_PACKAGE_ENTRY_LIMIT; ++j) {
			char key[32];
			(void)snprintf(key, sizeof(key), "Dependency%" PRIu64, j);
			const char *dependency = ini_section_find(section, key);
			if (dependency != NULL && !strcmp(dependency, url)) {
				status = st_package_error(manager, IO_ERROR_CONFLICT, "Required by ",
				    ini_section_find(section, "Name"));
				break;
			}
		}
	}
	if (!status)
		status = st_package_commit(manager, state, id);
	ini_document_free(&state);
	st_file_lock_release(lock);
	return status;
}

int
st_packages_autoload(struct st_packages *manager, const char *event, str_list_t *modules)
{
	size_t e;
	for (e = 0; e < ST_PACKAGE_EVENT_COUNT; ++e)
		if (!strcmp(event, st_package_events[e]))
			break;
	if (e == ST_PACKAGE_EVENT_COUNT)
		return IO_ERROR_INVALID_ARGUMENT;
	ini_document_t *state  = NULL;
	int             status = st_package_state_read(manager, &state);
	for (size_t i = 0; !status && i < ini_document_section_count(state); ++i) {
		const ini_section_t *section = ini_document_section_at(state, i);
		if (!installed_section(section) || !ini_section_get_bool(section, "Auto", false))
			continue;
		const char *names   = ini_section_find(section, event);
		str_list_t  entries = NULL;
		if (names != NULL && !str_list_split(&entries, names, " "))
			status = IO_ERROR_OUT_OF_MEMORY;
		if (!status && !str_list_append_list(modules, entries))
			status = IO_ERROR_OUT_OF_MEMORY;
		str_list_free(&entries);
	}
	ini_document_free(&state);
	return status;
}

static int
read_build_manifest(const char *path, struct st_package_manifest *manifest, char **bytes, size_t *length)
{
	struct st_package_parser parser = {0};
	int                      status = st_package_read_document(path, bytes, length);
	if (!status)
		status = st_package_parser_init(&parser);
	if (!status)
		status = st_package_parse_release(&parser, *bytes, *length, manifest);
	st_package_parser_dispose(&parser);
	return status;
}

int
st_packages_build_preview(const char *manifest, str_list_t *files)
{
	struct st_package_manifest package = {0};
	char                      *bytes   = NULL;
	size_t                     length  = 0;
	int                        status  = read_build_manifest(manifest, &package, &bytes, &length);
	if (!status && !str_list_append_list(files, package.files))
		status = IO_ERROR_OUT_OF_MEMORY;
	free(bytes);
	st_package_manifest_dispose(&package);
	return status;
}

int
st_wren_build_package(const struct st_app_paths *paths, const char *manifest, char **result)
{
	if (!st_package_zip_available())
		return IO_ERROR_NOT_SUPPORTED;
	struct st_package_manifest package = {0};
	char                      *bytes   = NULL;
	size_t                     length  = 0;
	int                        status  = read_build_manifest(manifest, &package, &bytes, &length);
	char                      *source  = NULL;
	char                      *full    = NULL;
	if (!status) {
		ptrdiff_t length = path_make_absolute(NULL, 0, manifest);
		full             = length >= 0 ? malloc((size_t)length + 1) : NULL;
		if (full == NULL)
			status = length < 0 ? (int)length : IO_ERROR_OUT_OF_MEMORY;
		else if (path_make_absolute(full, (size_t)length + 1, manifest) != length)
			status = IO_ERROR_INVALID_ARGUMENT;
		else {
			source = malloc((size_t)length + 1);
			if (source == NULL)
				status = IO_ERROR_OUT_OF_MEMORY;
			else if (path_parent(source, (size_t)length + 1, full) < 0)
				status = IO_ERROR_INVALID_ARGUMENT;
		}
	}
	if (!status)
		status = st_package_zip_build(NULL, source, bytes, length, package.files);
	const char     *downloads = paths->download_directory;
	fs_directory_t *root      = NULL;
	if (!status)
		status = fs_create_directories(downloads);
	if (!status)
		status = fs_directory_open(&root, downloads);
	if (!status) {
		char name[96];
		(void)snprintf(name, sizeof(name), "%s-%" PRIu64 ".zip", package.id, package.version);
		char *path = NULL;
		status     = path_join_alloc(&path, downloads, name);
		struct fs_file_identity identity;
		FILE                   *out;
		if (!status)
			status = fs_directory_create_file(&out, &identity, root, name);
		if (!status) {
			status = st_package_zip_build(out, source, bytes, length, package.files);
			if (!status) {
				int64_t size = fs_stream_size(out);
				if (size < 0)
					status = (int)size;
				else if ((uint64_t)size > ST_PACKAGE_ZIP_LIMIT)
					status = IO_ERROR_MESSAGE_TOO_LARGE;
			}
			if (fclose(out) && !status)
				status = IO_ERROR_IO;
			if (status)
				(void)fs_directory_remove_file(root, name, &identity);
		}
		if (!status)
			*result = path;
		else
			free(path);
		fs_directory_close(root);
	}
	free(source);
	free(full);
	free(bytes);
	st_package_manifest_dispose(&package);
	return status;
}
