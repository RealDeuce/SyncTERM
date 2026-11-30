/* Recoverable publication of verified package payloads. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem_directory_internal.h"
#include "path.h"
#include "st_app_paths.h"
#include "st_unicode_compare.h"
#include "string_compat.h"
#include "wren_package_store_internal.h"

struct change {
	char                  *path;
	char                  *comparison;
	const char            *owner; /* borrowed from the approved manifest or old snapshot */
	char                   old_hash[ST_PACKAGE_HASH_SIZE];
	char                   new_hash[ST_PACKAGE_HASH_SIZE];
	struct st_package_zip *zip;
};

struct transaction {
	struct change *items;
	size_t         count;
	uint64_t       generation;
	bool           publishing;
};

static void
transaction_dispose(struct transaction *txn)
{
	for (size_t i = 0; i < txn->count; ++i) {
		free(txn->items[i].path);
		free(txn->items[i].comparison);
	}
	free(txn->items);
}

static const char *
destination_root(struct st_packages *manager, enum st_package_root root)
{
	switch (root) {
		case ST_PACKAGE_SCRIPTS:
			return manager->paths->scripts_directory;
		case ST_PACKAGE_DOS:
			return manager->paths->dosbox_directory;
		case ST_PACKAGE_RIP:
			return manager->paths->rip_data_directory;
		case ST_PACKAGE_THEMES:
			return manager->paths->themes_directory;
	}
	return NULL;
}

struct spelling {
	const char *leaf;
	const char *key;
	bool        conflict;
};

static int
check_spelling(const char *name, void *context)
{
	struct spelling *check = context;
	if (strcmp(name, check->leaf) != 0) {
		char  *key = NULL;
		size_t length;
		int    status = st_unicode_caseless_key(&key, &length, name, strlen(name));
		if (!status)
			check->conflict |= !strcmp(key, check->key);
		free(key);
		if (status != 0 && status != IO_ERROR_INVALID_ENCODING)
			return status;
	}
	return 0;
}

static int
unique_spelling(fs_directory_t *directory, const char *leaf)
{
	char  *key = NULL;
	size_t length;
	int    status = st_unicode_caseless_key(&key, &length, leaf, strlen(leaf));
	if (!status) {
		struct spelling spelling = {leaf, key, false};
		status                   = fs_directory_visit(directory, check_spelling, &spelling);
		if (!status && spelling.conflict)
			status = IO_ERROR_CONFLICT;
	}
	free(key);
	return status;
}

static int
open_destination(struct st_packages *manager, const char *path, bool create, bool check, fs_directory_t **parent,
    const char **leaf)
{
	enum st_package_root root;
	const char          *relative;
	if (!st_package_payload_path(path, &root, &relative))
		return IO_ERROR_INVALID_FORMAT;
	const char     *base   = destination_root(manager, root);
	int             status = create ? fs_create_directories(base) : 0;
	fs_directory_t *dir    = NULL;
	struct fs_info  info;
	if (!status)
		status = fs_get_link_info(&info, base);
	if (!status && info.kind != FS_ENTRY_DIRECTORY)
		status = IO_ERROR_CONFLICT;
	if (!status)
		status = fs_directory_open(&dir, base);
	while (!status) {
		size_t length = strcspn(relative, "/");
		if (relative[length] == 0)
			break;
		char name[256];
		memcpy(name, relative, length);
		name[length] = 0;
		if (check)
			status = unique_spelling(dir, name);
		fs_directory_t *child = NULL;
		if (!status)
			status = fs_directory_child(&child, dir, name, create);
		fs_directory_close(dir);
		dir = child;
		relative += length + 1;
	}
	if (!status && check)
		status = unique_spelling(dir, relative);
	if (status) {
		if (dir != NULL)
			fs_directory_close(dir);
	}
	else {
		*parent = dir;
		*leaf   = relative;
	}
	return status;
}

static bool
valid_hash(const char *hash)
{
	return hash != NULL && strlen(hash) == 64 && strspn(hash, "0123456789abcdef") == 64;
}

static int
change_add(struct transaction *txn, const char *path, const char *old_hash, struct st_package_zip *zip,
    const char *owner)
{
	if (txn->count >= ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	char  *key = NULL;
	size_t size;
	int    status = st_unicode_caseless_key(&key, &size, path, strlen(path));
	if (status)
		return status;
	for (size_t i = 0; i < txn->count; ++i) {
		struct change *change     = &txn->items[i];
		size_t         other_size = strlen(change->comparison);
		if ((size < other_size && change->comparison[size] == '/'
		        && !memcmp(key, change->comparison, size))
		    || (other_size < size && key[other_size] == '/'
		        && !memcmp(change->comparison, key, other_size))) {
			free(key);
			return IO_ERROR_CONFLICT;
		}
		if (strcmp(key, change->comparison) != 0)
			continue;
		free(key);
		if (zip == NULL || change->zip != NULL || strcmp(path, change->path) != 0
		    || strcmp(change->owner, owner) != 0)
			return IO_ERROR_CONFLICT;
		change->zip = zip;
		return 0;
	}
	struct change *items = realloc(txn->items, (txn->count + 1) * sizeof(*items));
	if (items == NULL) {
		free(key);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	txn->items          = items;
	struct change *next = &items[txn->count++];
	*next = (struct change) {.path = strdup(path), .comparison = key, .owner = owner, .zip = zip};
	if (old_hash != NULL)
		memcpy(next->old_hash, old_hash, ST_PACKAGE_HASH_SIZE);
	return next->path == NULL ? IO_ERROR_OUT_OF_MEMORY : 0;
}

static int
previous_files(struct transaction *txn, const ini_section_t *section)
{
	if (section == NULL || !ini_section_get_bool(section, "Installed", false))
		return 0;
	uint64_t count = ini_section_get_uint64(section, "FileCount", 0);
	if (count > ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_INVALID_FORMAT;
	for (uint64_t i = 0; i < count; ++i) {
		char key[32], hash[ST_PACKAGE_HASH_SIZE];
		(void)snprintf(key, sizeof(key), "File%" PRIu64, i);
		const char *field = ini_section_find(section, key);
		if (field == NULL || strlen(field) <= 65 || field[64] != ' ')
			return IO_ERROR_INVALID_FORMAT;
		memcpy(hash, field, 64);
		hash[64] = 0;
		enum st_package_root root;
		const char          *relative;
		if (!valid_hash(hash) || !st_package_payload_path(field + 65, &root, &relative))
			return IO_ERROR_INVALID_FORMAT;
		int status = change_add(txn, field + 65, hash, NULL, ini_section_name(section) + 8);
		if (status)
			return status;
	}
	return 0;
}

static struct change *
find_change(struct transaction *txn, const char *path)
{
	for (size_t i = 0; i < txn->count; ++i)
		if (!strcmp(txn->items[i].path, path))
			return &txn->items[i];
	return NULL;
}

static void
side_name(char name[72], uint64_t generation, size_t index, const char *type)
{
	(void)snprintf(name, 72, ".syncterm-pkg-%" PRIu64 "-%zu.%s", generation, index, type);
}

/* The hash is empty for an absent file. Open through the same checked parent
 * used for publication so links and non-regular files never become payloads. */
static int
sibling_hash(fs_directory_t *dir, const char *name, char hash[ST_PACKAGE_HASH_SIZE])
{
	FILE *file;
	hash[0]    = 0;
	int status = fs_directory_read(&file, NULL, dir, name);
	if (status == IO_ERROR_NOT_FOUND)
		return 0;
	if (status)
		return status;
	status = st_package_hash_stream(file, hash);
	if (fclose(file) && !status)
		status = IO_ERROR_IO;
	return status;
}

static int
remove_sibling(fs_directory_t *dir, const char *name)
{
	struct fs_info          info;
	struct fs_file_identity identity;
	int                     status = fs_directory_info(&info, &identity, dir, name);
	if (status == IO_ERROR_NOT_FOUND)
		return 0;
	if (status)
		return status;
	return fs_directory_remove_file(dir, name, &identity);
}

static int
check_owners(struct st_packages *manager, ini_document_t *state, const struct transaction *txn)
{
	for (size_t i = 0; i < ini_document_section_count(state); ++i) {
		const ini_section_t *section      = ini_document_section_at(state, i);
		const char          *section_name = ini_section_name(section);
		if (strncmp(section_name, "Package:", 8) || !ini_section_get_bool(section, "Installed", false))
			continue;
		uint64_t count = ini_section_get_uint64(section, "FileCount", 0);
		if (count > ST_PACKAGE_ENTRY_LIMIT)
			return IO_ERROR_INVALID_FORMAT;
		for (uint64_t j = 0; j < count; ++j) {
			char key[32];
			(void)snprintf(key, sizeof(key), "File%" PRIu64, j);
			const char *field = ini_section_find(section, key);
			if (field == NULL || strlen(field) <= 65 || field[64] != ' ')
				return IO_ERROR_INVALID_FORMAT;
			const char *path       = field + 65;
			char       *comparison = NULL;
			size_t      length;
			int         status = st_unicode_caseless_key(&comparison, &length, path, strlen(path));
			if (status)
				return status;
			for (size_t k = 0; k < txn->count; ++k) {
				const struct change *change = &txn->items[k];
				if (!strcmp(comparison, change->comparison)
				    && strcmp(section_name + 8, change->owner)) {
					free(comparison);
					return st_package_error(manager, IO_ERROR_CONFLICT,
					    "Payload owned by another package: ", path);
				}
			}
			free(comparison);
		}
	}
	return 0;
}

static int
preflight(struct st_packages *manager, struct transaction *txn)
{
	for (size_t i = 0; i < txn->count; ++i) {
		struct change  *change = &txn->items[i];
		fs_directory_t *dir;
		const char     *leaf;
		int status = open_destination(manager, change->path, change->zip != NULL, true, &dir, &leaf);
		if (status)
			return st_package_error(manager, status, "Cannot prepare ", change->path);
		char hash[ST_PACKAGE_HASH_SIZE];
		status = sibling_hash(dir, leaf, hash);
		if (!status && strcmp(hash, change->old_hash))
			status = IO_ERROR_CONFLICT;
		for (unsigned side = 0; !status && side < 2; ++side) {
			char           name[72];
			struct fs_info info;
			side_name(name, txn->generation, i, side ? "new" : "old");
			status = fs_directory_info(&info, NULL, dir, name);
			status = status == IO_ERROR_NOT_FOUND ? 0 : status == 0 ? IO_ERROR_CONFLICT : status;
		}
		fs_directory_close(dir);
		if (status)
			return st_package_error(manager, status,
			    "Existing file or ownership conflict: ", change->path);
	}
	return 0;
}

static int
journal_write(const char *path, const struct transaction *txn)
{
	ini_document_t *doc    = NULL;
	int             status = ini_document_create(&doc);
	if (!status)
		status = ini_section_set_uint64(ini_document_root(doc), "Generation", txn->generation,
		    &ini_default_style);
	if (!status)
		status = ini_section_set_bool(ini_document_root(doc), "Publishing", txn->publishing,
		    &ini_default_style);
	for (size_t i = 0; !status && i < txn->count; ++i) {
		char name[32];
		(void)snprintf(name, sizeof(name), "Change%zu", i);
		ini_section_t *section;
		status = ini_document_add_section(doc, name, &ini_default_style, &section);
		if (!status)
			status = ini_section_set_string(section, "Path", txn->items[i].path, &ini_default_style);
		if (!status)
			status =
			    ini_section_set_string(section, "Old", txn->items[i].old_hash, &ini_default_style);
		if (!status)
			status =
			    ini_section_set_string(section, "New", txn->items[i].new_hash, &ini_default_style);
	}
	if (!status)
		status = st_package_ini_write(path, doc);
	ini_document_free(&doc);
	return status;
}

static int
journal_read(const char *path, struct transaction *txn)
{
	struct fs_info info;
	int            status = fs_get_link_info(&info, path);
	if (status)
		return status;
	if (info.kind != FS_ENTRY_FILE)
		return IO_ERROR_CONFLICT;
	FILE *stream;
	status = fs_open(&stream, path, "rb");
	if (status)
		return status;
	ini_document_t *doc = NULL;
	status              = ini_document_read(&doc, stream);
	if (fclose(stream) && !status)
		status = IO_ERROR_IO;
	if (!status) {
		const ini_section_t *root = ini_document_root(doc);
		txn->generation           = ini_section_get_uint64(root, "Generation", 0);
		txn->publishing           = ini_section_get_bool(root, "Publishing", false);
		if (txn->generation == 0 || ini_document_section_count(doc) > ST_PACKAGE_ENTRY_LIMIT)
			status = IO_ERROR_INVALID_FORMAT;
	}
	for (size_t i = 0; !status && i < ini_document_section_count(doc); ++i) {
		char name[32];
		(void)snprintf(name, sizeof(name), "Change%zu", i);
		const ini_section_t *section = ini_document_section_at(doc, i);
		const char          *target  = ini_section_find(section, "Path");
		const char *old = ini_section_find(section, "Old"), *next = ini_section_find(section, "New");
		enum st_package_root root;
		const char          *relative;
		if (strcmp(ini_section_name(section), name) || !st_package_payload_path(target, &root, &relative)
		    || old == NULL || next == NULL || (*old && !valid_hash(old)) || (*next && !valid_hash(next))) {
			status = IO_ERROR_INVALID_FORMAT;
			break;
		}
		status = change_add(txn, target, *old ? old : NULL, NULL, NULL);
		if (!status && *next)
			memcpy(txn->items[i].new_hash, next, ST_PACKAGE_HASH_SIZE);
	}
	ini_document_free(&doc);
	return status;
}

static int
recover_item(struct st_packages *manager, struct transaction *txn, size_t index, bool committed)
{
	struct change  *change = &txn->items[index];
	fs_directory_t *dir;
	const char     *leaf;
	int             status = open_destination(manager, change->path, false, false, &dir, &leaf);
	if (status)
		return status;
	char old[72], staged[72];
	side_name(old, txn->generation, index, "old");
	side_name(staged, txn->generation, index, "new");
	char old_hash[ST_PACKAGE_HASH_SIZE], current[ST_PACKAGE_HASH_SIZE];
	if (txn->publishing) {
		status = sibling_hash(dir, old, old_hash);
		if (!status && old_hash[0] != 0 && strcmp(old_hash, change->old_hash))
			status = IO_ERROR_CONFLICT;
		if (!status && !committed)
			status = sibling_hash(dir, leaf, current);
		if (!status && !committed) {
			if (!strcmp(current, change->old_hash)) {
				/* Already restored or interrupted between link and unlink. */
			}
			else if (current[0] != 0 && strcmp(current, change->new_hash))
				status = IO_ERROR_CONFLICT;
			else if (change->old_hash[0] != 0 && old_hash[0] == 0)
				status = IO_ERROR_CONFLICT;
			else {
				if (current[0] != 0)
					status = remove_sibling(dir, leaf);
				if (!status && old_hash[0] != 0)
					status = fs_directory_move_file(dir, old, leaf);
			}
		}
		if (!status)
			status = remove_sibling(dir, old);
	}
	if (!status)
		status = remove_sibling(dir, staged);
	fs_directory_close(dir);
	return status;
}

int
st_package_recover_locked(struct st_packages *manager)
{
	char *path             = NULL;
	int   status           = path_join_alloc(&path, manager->paths->packages_directory, ST_PACKAGE_TXN_NAME);
	struct transaction txn = {0};
	if (!status)
		status = journal_read(path, &txn);
	if (status == IO_ERROR_NOT_FOUND)
		status = 0;
	else if (!status) {
		ini_document_t *state = NULL;
		status                = st_package_state_read(manager, &state);
		if (!status) {
			uint64_t generation = ini_section_get_uint64(ini_document_root(state), "Generation", 0);
			if (generation != txn.generation && generation != txn.generation - 1)
				status = IO_ERROR_CONFLICT;
			for (size_t i = txn.count; !status && i > 0; --i)
				status = recover_item(manager, &txn, i - 1, generation == txn.generation);
		}
		ini_document_free(&state);
		if (!status)
			status = fs_remove_file(path);
	}
	transaction_dispose(&txn);
	free(path);
	if (status)
		st_package_error(manager, status, "Package transaction recovery failed.", NULL);
	return status;
}

int
st_packages_recover(struct st_packages *manager)
{
	char          *path = NULL;
	struct fs_info info;
	int            status = path_join_alloc(&path, manager->paths->packages_directory, ST_PACKAGE_TXN_NAME);
	if (!status)
		status = fs_get_link_info(&info, path);
	free(path);
	if (status == IO_ERROR_NOT_FOUND)
		return 0;
	if (status)
		return status;
	st_file_lock_t *lock = NULL;
	status               = st_package_lock(manager, &lock);
	st_file_lock_release(lock);
	return status;
}

static int
stage_file(struct st_packages *manager, struct transaction *txn, size_t index)
{
	struct change *change = &txn->items[index];
	if (change->zip == NULL)
		return 0;
	fs_directory_t *dir;
	const char     *leaf;
	int             status = open_destination(manager, change->path, false, false, &dir, &leaf);
	if (status)
		return status;
	char staged[72];
	side_name(staged, txn->generation, index, "new");
	FILE *out;
	status = fs_directory_create_file(&out, NULL, dir, staged);
	if (!status) {
		status = st_package_zip_write_member(change->zip, change->path, out);
		if (!status && fflush(out) != 0)
			status = IO_ERROR_IO;
		if (!status)
			status = st_package_hash_stream(out, change->new_hash);
		if (fclose(out) && !status)
			status = IO_ERROR_IO;
	}
	fs_directory_close(dir);
	return status;
}

static int
publish_file(struct st_packages *manager, struct transaction *txn, size_t index)
{
	struct change  *change = &txn->items[index];
	fs_directory_t *dir;
	const char     *leaf;
	int             status = open_destination(manager, change->path, false, true, &dir, &leaf);
	if (status)
		return status;
	char backup[72], staged[72], current[ST_PACKAGE_HASH_SIZE];
	side_name(backup, txn->generation, index, "old");
	side_name(staged, txn->generation, index, "new");
	status = sibling_hash(dir, leaf, current);
	if (!status && strcmp(current, change->old_hash))
		status = IO_ERROR_CONFLICT;
	if (!status && change->old_hash[0] != 0)
		status = fs_directory_move_file(dir, leaf, backup);
	if (!status && change->new_hash[0] != 0)
		status = fs_directory_move_file(dir, staged, leaf);
	fs_directory_close(dir);
	return status;
}

static int
new_state(ini_document_t *state, const struct st_package_release *release, struct transaction *txn)
{
	const struct st_package_manifest *manifest = &release->manifest;
	char                              name[64];
	(void)snprintf(name, sizeof(name), "Package:%s", manifest->id);
	ini_section_t *previous = ini_document_find_section(state, name), *section = NULL;
	if (previous != NULL && !ini_document_remove_section(state, previous))
		return IO_ERROR_IO;
	int status = ini_document_add_section(state, name, &ini_default_style, &section);
	if (!status)
		status = ini_section_set_string(section, "URL", manifest->url, &ini_default_style);
	if (!status)
		status = ini_section_set_string(section, "Name", manifest->name, &ini_default_style);
	if (!status)
		status = ini_section_set_uint64(section, "Version", manifest->version, &ini_default_style);
	if (!status && manifest->label != NULL)
		status = ini_section_set_string(section, "VersionLabel", manifest->label, &ini_default_style);
	if (!status)
		status = ini_section_set_bool(section, "Installed", true, &ini_default_style);
	if (!status)
		status = ini_section_set_bool(section, "Auto", release->automatic, &ini_default_style);
	for (size_t i = 0; !status && i < ST_PACKAGE_EVENT_COUNT; ++i)
		status = ini_section_set_string_list(section, st_package_events[i], manifest->events[i], " ",
		    &ini_default_style);
	size_t count = str_list_count(release->dependencies);
	if (!status)
		status = ini_section_set_uint64(section, "DependencyCount", count, &ini_default_style);
	for (size_t i = 0; !status && i < count; ++i) {
		char key[32];
		(void)snprintf(key, sizeof(key), "Dependency%zu", i);
		status = ini_section_set_string(section, key, release->dependencies[i], &ini_default_style);
	}
	count = str_list_count(manifest->files);
	if (!status)
		status = ini_section_set_uint64(section, "FileCount", count, &ini_default_style);
	for (size_t i = 0; !status && i < count; ++i) {
		struct change *change = find_change(txn, manifest->files[i]);
		char           key[32], field[ST_PACKAGE_HASH_SIZE + 4098];
		if (change == NULL || change->new_hash[0] == 0)
			return IO_ERROR_INVALID_FORMAT;
		(void)snprintf(key, sizeof(key), "File%zu", i);
		(void)snprintf(field, sizeof(field), "%s %s", change->new_hash, change->path);
		status = ini_section_set_string(section, key, field, &ini_default_style);
	}
	return status;
}

static int
new_changes(struct st_packages *manager, ini_document_t *state, struct transaction *txn,
    struct st_package_zip **zips)
{
	for (size_t i = 0; i < manager->pending_count; ++i) {
		struct st_package_release *release = &manager->pending[i];
		char                       hash[ST_PACKAGE_HASH_SIZE], section[64];
		int                        status = st_package_hash_path(release->archive, hash);
		if (!status && strcmp(hash, release->digest))
			status = IO_ERROR_CONFLICT;
		if (!status)
			status = st_package_zip_open(&zips[i], release->archive);
		if (!status)
			status = st_package_zip_verify(zips[i], release->manifest.files);
		(void)snprintf(section, sizeof(section), "Package:%s", release->manifest.id);
		if (!status)
			status = previous_files(txn, ini_document_find_section(state, section));
		for (size_t j = 0;
		    !status && release->manifest.files != NULL && release->manifest.files[j] != NULL; ++j)
			status = change_add(txn, release->manifest.files[j], NULL, zips[i], release->manifest.id);
		if (status)
			return st_package_error(manager, status,
			    "Cannot publish release: ", release->manifest.name);
	}
	return 0;
}

int
st_package_commit(struct st_packages *manager, ini_document_t *state, const char *remove_id)
{
	struct transaction txn        = {0};
	uint64_t           generation = ini_section_get_uint64(ini_document_root(state), "Generation", 0);
	if (generation == UINT64_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	txn.generation                 = generation + 1;
	struct st_package_zip **zips   = NULL;
	int                     status = 0;
	if (remove_id != NULL) {
		char section[64];
		(void)snprintf(section, sizeof(section), "Package:%s", remove_id);
		ini_section_t *entry = ini_document_find_section(state, section);
		status               = previous_files(&txn, entry);
		if (!status)
			status = ini_section_set_bool(entry, "Installed", false, &ini_default_style);
	}
	else {
		zips   = calloc(manager->pending_count, sizeof(*zips));
		status = zips == NULL ? IO_ERROR_OUT_OF_MEMORY : new_changes(manager, state, &txn, zips);
	}
	if (!status)
		status = check_owners(manager, state, &txn);
	if (!status)
		status = preflight(manager, &txn);
	char *journal = NULL;
	if (!status)
		status = path_join_alloc(&journal, manager->paths->packages_directory, ST_PACKAGE_TXN_NAME);
	if (!status)
		status = journal_write(journal, &txn);
	bool started = status == 0;
	for (size_t i = 0; !status && i < txn.count; ++i)
		status = stage_file(manager, &txn, i);
	if (!status) {
		txn.publishing = true;
		status         = journal_write(journal, &txn);
	}
	for (size_t i = 0; !status && i < txn.count; ++i)
		status = publish_file(manager, &txn, i);
	for (size_t i = 0; !status && i < manager->pending_count; ++i)
		status = new_state(state, &manager->pending[i], &txn);
	if (!status)
		status = st_package_save_change(manager, state);
	if (started) {
		int recovery = st_package_recover_locked(manager);
		if (recovery)
			status = recovery;
	}
	for (size_t i = 0; zips != NULL && i < manager->pending_count; ++i)
		st_package_zip_close(zips[i]);
	free(zips);
	free(journal);
	transaction_dispose(&txn);
	return status;
}
