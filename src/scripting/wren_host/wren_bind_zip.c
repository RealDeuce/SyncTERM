/* Synchronous ZIP operations over Wren filesystem grants. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "io_error.h"
#include "wren_host_internal.h"
#include "wren_package_internal.h"

static void
zip_unavailable(WrenVM *vm)
{
	st_wren_push_file_error(vm, IO_ERROR_NOT_SUPPORTED, 0, "ZIP backend unavailable");
}

#ifdef ST_WREN_HAVE_LIBZIP
 #include <errno.h>
 #include <limits.h>
 #include <stdlib.h>

 #include <zip.h>

 #include "filesystem_directory_internal.h"
 #include "path.h"
 #include "st_unicode_compare.h"
 #include "st_unicode_text.h"
 #include "st_utf8.h"
 #include "string_compat.h"

 #define ST_API_NAME   zip
 #define ST_API_PREFIX zip_
 #define ST_API_LINKED ST_WREN_LIBZIP_LINKED
 #define ST_API_NAMES  "zip", "libzip"
 #define ST_API_MAJOR  5
 #define ST_API_FUNCTIONS(X)                                                                     \
	 X(int, close, (zip_t *))                                                                \
	 X(zip_int64_t, dir_add, (zip_t *, const char *, zip_flags_t))                           \
	 X(void, discard, (zip_t *))                                                             \
	 X(int, error_code_system, (const zip_error_t *))                                        \
	 X(int, error_code_zip, (const zip_error_t *))                                           \
	 X(void, error_fini, (zip_error_t *))                                                    \
	 X(void, error_init, (zip_error_t *))                                                    \
	 X(int, error_system_type, (const zip_error_t *))                                        \
	 X(int, fclose, (zip_file_t *))                                                          \
	 X(zip_int64_t, file_add, (zip_t *, const char *, zip_source_t *, zip_flags_t))          \
	 X(zip_error_t *, file_get_error, (zip_file_t *))                                        \
	 X(int, file_get_external_attributes,                                                    \
	     (zip_t *, zip_uint64_t, zip_flags_t, zip_uint8_t *, zip_uint32_t *))                \
	 X(zip_file_t *, fopen_index, (zip_t *, zip_uint64_t, zip_flags_t))                      \
	 X(zip_int64_t, fread, (zip_file_t *, void *, zip_uint64_t))                             \
	 X(zip_error_t *, get_error, (zip_t *))                                                  \
	 X(zip_int64_t, get_num_entries, (zip_t *, zip_flags_t))                                 \
	 X(zip_t *, open_from_source, (zip_source_t *, int, zip_error_t *))                      \
	 X(int, set_file_compression, (zip_t *, zip_uint64_t, zip_int32_t, zip_uint32_t))        \
	 X(zip_source_t *, source_buffer_create, (const void *, zip_uint64_t, int, zip_error_t *)) \
	 X(void, source_free, (zip_source_t *))                                                  \
	 X(zip_source_t *, source_function_create, (zip_source_callback, void *, zip_error_t *)) \
	 X(zip_int64_t, source_seek_compute_offset,                                              \
	     (zip_uint64_t, zip_uint64_t, void *, zip_uint64_t, zip_error_t *))                  \
	 X(int, stat_index, (zip_t *, zip_uint64_t, zip_flags_t, zip_stat_t *))                  \
	 X(void, stat_init, (zip_stat_t *))
 #include "dynamic_library_api.inc"

enum member_kind {
	MEMBER_FILE,
	MEMBER_DIRECTORY,
	MEMBER_OTHER,
};

struct zip_entry {
	zip_stat_t       stat;
	enum member_kind kind;
};

struct zip_stream {
	FILE                           *file;
	const struct st_wren_zip_grant *grant;
	int                             status;
	int                             error;
	int                             system_error;
	bool                            writable;
};

static zip_int64_t zip_stream_command(void *, void *, zip_uint64_t, zip_source_cmd_t);

struct zip_input {
	zip_t                  *archive;
	struct zip_stream       stream;
	struct fs_file_identity identity;
	struct zip_entry       *entries;
	struct zip_entry      **by_name;
	size_t                  count;
};

struct zip_job {
	const void *bytes;
	size_t byte_count;
	const char              *member;
	char                    *path;
	char                    *key;
	enum member_kind         kind;
	size_t                   index;
	struct st_wren_zip_grant source;
};

struct zip_jobs {
	struct zip_job *items;
	size_t          count;
	size_t          capacity;
};

static bool
require_zip(WrenVM *vm)
{
	if (zip_available())
		return true;
	zip_unavailable(vm);
	return false;
}

static int
zip_status(int code)
{
	switch (code) {
		case ZIP_ER_NOENT:
			return IO_ERROR_NOT_FOUND;
		case ZIP_ER_EXISTS:
			return IO_ERROR_CONFLICT;
		case ZIP_ER_MEMORY:
			return IO_ERROR_OUT_OF_MEMORY;
		case ZIP_ER_NOPASSWD:
			return IO_ERROR_PASSWORD_REQUIRED;
		case ZIP_ER_COMPNOTSUPP:
		case ZIP_ER_ENCRNOTSUPP:
		case ZIP_ER_MULTIDISK:
		case ZIP_ER_OPNOTSUPP:
			return IO_ERROR_NOT_SUPPORTED;
		case ZIP_ER_CRC:
		case ZIP_ER_EOF:
		case ZIP_ER_NOZIP:
		case ZIP_ER_INCONS:
		case ZIP_ER_ZLIB:
 #ifdef ZIP_ER_COMPRESSED_DATA
		case ZIP_ER_COMPRESSED_DATA:
 #endif
			return IO_ERROR_INVALID_FORMAT;
		default:
			return IO_ERROR_IO;
	}
}

static int
zip_error_status(const zip_error_t *error, int *native_error)
{
	if (zip.error_system_type(error) == ZIP_ET_SYS) {
		int system_error = zip.error_code_system(error);
		if (system_error != 0) {
			*native_error = system_error;
			return io_error_from_errno(system_error);
		}
	}
	return zip_status(zip.error_code_zip(error));
}

static int
stdio_failure(int *native_error)
{
	*native_error = errno;
	return errno == 0 ? IO_ERROR_IO : io_error_from_errno(errno);
}

static bool
valid_utf8(const char *text, size_t length)
{
	for (size_t offset = 0; offset < length;) {
		uint32_t scalar;
		size_t   consumed;
		if (st_utf8_decode_one(&scalar, &consumed, text + offset, length - offset) != 0 || scalar == 0)
			return false;
		offset += consumed;
	}
	return true;
}

static const char *
member_slot(WrenVM *vm, int slot)
{
	int         length = 0;
	const char *name =
	    wrenGetSlotType(vm, slot) == WREN_TYPE_STRING ? wrenGetSlotBytes(vm, slot, &length) : NULL;
	if (name == NULL || length <= 0 || !valid_utf8(name, (size_t)length)) {
		st_wren_abort(vm, "ZIP member name must be nonempty UTF-8 text without NUL");
		return NULL;
	}
	return name;
}

/* Archive identifiers are exact; only paths crossing the filesystem boundary
 * are normalized. Enforce a portable subset of the destination's leaf policy. */
static int
zip_path(char **result, const char *path, bool relaxed)
{
	size_t length;
	char  *normalized;
	int    status = st_unicode_text_normalize(&normalized, &length, path, strlen(path), NULL);
	if (status)
		return status;
	for (char *part = normalized;;) {
		char *end = strchr(part, '/');
		if (end != NULL)
			*end = '\0';
		if (!st_wren_zip_leaf_valid(part, relaxed) || strpbrk(part, ":*?\"<>|") != NULL) {
			free(normalized);
			return IO_ERROR_INVALID_ARGUMENT;
		}
		if (end == NULL)
			break;
		*end = '/';
		part = end + 1;
	}
	*result = normalized;
	return 0;
}

static bool
caller_path(WrenVM *vm, char **result, int slot, bool relaxed, bool leaf)
{
	const char *path = member_slot(vm, slot);
	if (path == NULL)
		return false;
	int status =
	    leaf && strchr(path, '/') != NULL ? IO_ERROR_INVALID_ARGUMENT : zip_path(result, path, relaxed);
	if (status == IO_ERROR_INVALID_ARGUMENT || status == IO_ERROR_INVALID_ENCODING)
		st_wren_abort(vm, "ZIP requires a valid relative destination or member path");
	else if (status)
		st_wren_push_file_error(vm, status, 0, "ZIP path normalization failed");
	return status == 0;
}

/* A sandbox grant records where its configured root ends. Open the root
 * once, then walk every component below it through the native directory API. */
static int
open_scope(fs_directory_t **result, const struct st_wren_zip_grant *grant, size_t length)
{
	if (grant->root_length == 0 || grant->root_length > length)
		return IO_ERROR_INVALID_ARGUMENT;
	char *path = malloc(length + 1);
	if (path == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	memcpy(path, grant->path, length);
	path[length] = '\0';
	char *part   = path + grant->root_length;
	char  saved  = *part;
	*part        = '\0';
	fs_directory_t *directory;
	int             status = fs_directory_open(&directory, path);
	*part                  = saved;
	while (!status && *part != '\0') {
		if (path_is_separator(*part)) {
			++part;
			continue;
		}
		char *end = part;
		while (*end != '\0' && !path_is_separator(*end))
			++end;
		saved = *end;
		*end  = '\0';
		fs_directory_t *child;
		status = fs_directory_child(&child, directory, part, false);
		fs_directory_close(directory);
		directory = status == 0 ? child : NULL;
		*end      = saved;
		part      = end;
	}
	if (!status)
		*result = directory;
	free(path);
	return status;
}

static int
open_granted_file(FILE **stream, struct fs_file_identity *identity, const struct st_wren_zip_grant *grant)
{
	if (grant->root_length == 0)
		return fs_directory_read(stream, identity, NULL, grant->path);
	const char     *name   = path_basename(grant->path);
	size_t          length = (size_t)(name - grant->path);
	fs_directory_t *parent;
	int             status = open_scope(&parent, grant, length);
	if (!status) {
		status = fs_directory_read(stream, identity, parent, name);
		fs_directory_close(parent);
	}
	return status;
}

static int
open_archive(struct zip_input *input, const struct st_wren_zip_grant *grant, int *native_error)
{
	int status = open_granted_file(&input->stream.file, &input->identity, grant);
	if (status)
		return status;
	int64_t size = fs_stream_size(input->stream.file);
	if (size <= 0)
		return size == 0 ? IO_ERROR_INVALID_FORMAT : (int)size;
	zip_error_t error;
	zip.error_init(&error);
	zip_source_t *source = zip.source_function_create(zip_stream_command, &input->stream, &error);
	if (source == NULL)
		status = zip_error_status(&error, native_error);
	else {
		input->archive = zip.open_from_source(source, ZIP_RDONLY, &error);
		if (input->archive == NULL) {
			status = zip_error_status(&error, native_error);
			zip.source_free(source);
		}
	}
	zip.error_fini(&error);
	if (status && input->stream.status) {
		status        = input->stream.status;
		*native_error = input->stream.system_error;
	}
	return status;
}

static void
close_archive(struct zip_input *input)
{
	free(input->by_name);
	free(input->entries);
	if (input->archive != NULL)
		zip.discard(input->archive);
	if (input->stream.file != NULL)
		(void)fclose(input->stream.file);
}

static enum member_kind
entry_kind(const char *name, zip_uint8_t os, zip_uint32_t attributes)
{
	if (os == ZIP_OPSYS_UNIX || os == ZIP_OPSYS_OS_X) {
		unsigned type = (attributes >> 16) & 0170000;
		if (type == 0040000)
			return MEMBER_DIRECTORY;
		if (type != 0 && type != 0100000)
			return MEMBER_OTHER;
	}
	if (os == ZIP_OPSYS_DOS || os == ZIP_OPSYS_WINDOWS_NTFS || os == ZIP_OPSYS_VFAT) {
		if (attributes & (0x08U | 0x400U))
			return MEMBER_OTHER;
		if (attributes & 0x10U)
			return MEMBER_DIRECTORY;
	}
	return name[strlen(name) - 1] == '/' ? MEMBER_DIRECTORY : MEMBER_FILE;
}

static int
compare_names(const void *left, const void *right)
{
	const struct zip_entry *const *a = left, *const *b = right;
	return strcmp((*a)->stat.name, (*b)->stat.name);
}

static int
catalog_archive(struct zip_input *input, bool lookup, int *native_error)
{
	zip_int64_t count = zip.get_num_entries(input->archive, 0);
	if (count < 0)
		return zip_error_status(zip.get_error(input->archive), native_error);
	if ((uint64_t)count > SIZE_MAX / sizeof(*input->entries) || count > INT_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	input->count = (size_t)count;
	if (count == 0)
		return 0;
	input->entries = calloc(input->count, sizeof(*input->entries));
	if (lookup)
		input->by_name = malloc(input->count * sizeof(*input->by_name));
	if (input->entries == NULL || (lookup && input->by_name == NULL))
		return IO_ERROR_OUT_OF_MEMORY;
	for (size_t i = 0; i < input->count; ++i) {
		struct zip_entry *entry = &input->entries[i];
		zip_uint8_t       os;
		zip_uint32_t      attributes;
		if (zip.stat_index(input->archive, i, ZIP_FL_ENC_STRICT, &entry->stat) < 0
		    || zip.file_get_external_attributes(input->archive, i, 0, &os, &attributes) < 0)
			return zip_error_status(zip.get_error(input->archive), native_error);
		const zip_uint64_t fields = ZIP_STAT_NAME | ZIP_STAT_SIZE | ZIP_STAT_COMP_SIZE
		                            | ZIP_STAT_COMP_METHOD | ZIP_STAT_ENCRYPTION_METHOD;
		if ((entry->stat.valid & fields) != fields || entry->stat.name == NULL || !entry->stat.name[0]
		    || !valid_utf8(entry->stat.name, strlen(entry->stat.name)))
			return IO_ERROR_INVALID_FORMAT;
		entry->kind = entry_kind(entry->stat.name, os, attributes);
		if (lookup)
			input->by_name[i] = entry;
	}
	if (lookup)
		qsort(input->by_name, input->count, sizeof(*input->by_name), compare_names);
	return 0;
}

static int
find_entry(const struct zip_input *input, const char *name, size_t *index)
{
	size_t lower = 0, upper = input->count;
	while (lower < upper) {
		size_t middle = lower + (upper - lower) / 2;
		if (strcmp(input->by_name[middle]->stat.name, name) < 0)
			lower = middle + 1;
		else
			upper = middle;
	}
	if (lower == input->count || strcmp(input->by_name[lower]->stat.name, name) != 0)
		return IO_ERROR_NOT_FOUND;
	if (lower + 1 < input->count && strcmp(input->by_name[lower + 1]->stat.name, name) == 0)
		return IO_ERROR_CONFLICT;
	*index = (size_t)(input->by_name[lower] - input->entries);
	return 0;
}

static int
member_supported(const struct zip_entry *entry)
{
	if (entry->kind == MEMBER_OTHER)
		return IO_ERROR_NOT_SUPPORTED;
	if (entry->stat.encryption_method != ZIP_EM_NONE)
		return IO_ERROR_PASSWORD_REQUIRED;
	if (entry->kind == MEMBER_DIRECTORY && entry->stat.size != 0)
		return IO_ERROR_INVALID_FORMAT;
	return 0;
}

/* Read through EOF even after receiving exactly the advertised byte count.
 * libzip verifies the CRC as it completes the stream. */
static int
read_member(zip_file_t *member, uint64_t expected, FILE *output, char *memory, int *native_error)
{
	char     buffer[32768];
	uint64_t total  = 0;
	int      status = 0;
	for (;;) {
		zip_int64_t count = zip.fread(member, buffer, sizeof(buffer));
		if (count < 0) {
			status = zip_error_status(zip.file_get_error(member), native_error);
			break;
		}
		if ((uint64_t)count > expected - total) {
			status = IO_ERROR_INVALID_FORMAT;
			break;
		}
		if (count == 0) {
			if (total != expected)
				status = IO_ERROR_INVALID_FORMAT;
			break;
		}
		if (memory != NULL)
			memcpy(memory + (size_t)total, buffer, (size_t)count);
		if (output != NULL) {
			errno = 0;
			if (fwrite(buffer, 1, (size_t)count, output) != (size_t)count) {
				status = stdio_failure(native_error);
				break;
			}
		}
		total += (uint64_t)count;
	}
	int close_error = zip.fclose(member);
	return !status && close_error ? zip_status(close_error) : status;
}

static void
fn_zip_entries(WrenVM *vm)
{
	if (!require_zip(vm))
		return;
	struct st_wren_zip_grant grant;
	if (!st_wren_zip_file_grant(vm, 1, &grant))
		return;
	struct zip_input input        = {0};
	int              native_error = 0;
	int              status       = open_archive(&input, &grant, &native_error);
	if (!status)
		status = catalog_archive(&input, false, &native_error);
	wrenEnsureSlots(vm, 4);
	wrenSetSlotNewList(vm, 0);
	for (size_t i = 0; !status && i < input.count; ++i) {
		const struct zip_entry *entry = &input.entries[i];
		if (!st_wren_u64_exact(entry->stat.size) || !st_wren_u64_exact(entry->stat.comp_size)) {
			status = IO_ERROR_OUT_OF_RANGE;
			break;
		}
		wrenSetSlotNewMap(vm, 1);
		wrenSetSlotString(vm, 2, "name");
		wrenSetSlotString(vm, 3, entry->stat.name);
		wrenSetMapValue(vm, 1, 2, 3);
		wrenSetSlotString(vm, 2, "kind");
		static const char *const kinds[] = {"file", "directory", "other"};
		wrenSetSlotString(vm, 3, kinds[entry->kind]);
		wrenSetMapValue(vm, 1, 2, 3);
		wrenSetSlotString(vm, 2, "size");
		wrenSetSlotDouble(vm, 3, (double)entry->stat.size);
		wrenSetMapValue(vm, 1, 2, 3);
		wrenSetSlotString(vm, 2, "compressedSize");
		wrenSetSlotDouble(vm, 3, (double)entry->stat.comp_size);
		wrenSetMapValue(vm, 1, 2, 3);
		wrenInsertInList(vm, 0, -1, 1);
	}
	close_archive(&input);
	if (status)
		st_wren_push_file_error(vm, status, native_error, "ZIP member listing failed");
}

static void
fn_zip_read(WrenVM *vm)
{
	if (!require_zip(vm))
		return;
	const char *name = member_slot(vm, 2);
	if (name == NULL)
		return;
	uint64_t limit;
	if (!st_wren_number_u64(vm, 3, &limit) || limit > INT_MAX) {
		st_wren_abort(vm, "ZIP maxBytes is outside the String size range");
		return;
	}
	struct st_wren_zip_grant grant;
	if (!st_wren_zip_file_grant(vm, 1, &grant))
		return;
	struct zip_input input        = {0};
	int              native_error = 0;
	int              status       = open_archive(&input, &grant, &native_error);
	if (!status)
		status = catalog_archive(&input, true, &native_error);
	size_t index = 0;
	if (!status)
		status = find_entry(&input, name, &index);
	char  *bytes = NULL;
	size_t size  = 0;
	if (!status) {
		const struct zip_entry *entry = &input.entries[index];
		status = entry->kind == MEMBER_DIRECTORY ? IO_ERROR_IS_DIRECTORY : member_supported(entry);
		if (!status && entry->stat.size > limit)
			status = IO_ERROR_MESSAGE_TOO_LARGE;
		if (!status) {
			size  = (size_t)entry->stat.size;
			bytes = malloc(size == 0 ? 1 : size);
			if (bytes == NULL)
				status = IO_ERROR_OUT_OF_MEMORY;
		}
		if (!status) {
			zip_file_t *member = zip.fopen_index(input.archive, index, 0);
			status = member == NULL ? zip_error_status(zip.get_error(input.archive), &native_error)
			                        : read_member(member, size, NULL, bytes, &native_error);
		}
	}
	close_archive(&input);
	if (status)
		st_wren_push_file_error(vm, status, native_error, "ZIP member read failed");
	else
		wrenSetSlotBytes(vm, 0, bytes, size);
	free(bytes);
}

static void
dispose_jobs(struct zip_jobs *jobs)
{
	for (size_t i = 0; i < jobs->count; ++i) {
		free(jobs->items[i].key);
		free(jobs->items[i].path);
		free((void *)jobs->items[i].source.path);
	}
	free(jobs->items);
}

static int
add_job(struct zip_jobs *jobs, struct zip_job job)
{
	if (jobs->count == jobs->capacity) {
		size_t capacity = jobs->capacity == 0 ? 32 : jobs->capacity * 2;
		if (capacity < jobs->capacity || capacity > SIZE_MAX / sizeof(*jobs->items))
			return IO_ERROR_OUT_OF_RANGE;
		struct zip_job *items = realloc(jobs->items, capacity * sizeof(*items));
		if (items == NULL)
			return IO_ERROR_OUT_OF_MEMORY;
		jobs->capacity = capacity;
		jobs->items    = items;
	}
	jobs->items[jobs->count++] = job;
	return 0;
}

static int
compare_keys(const void *left, const void *right)
{
	const struct zip_job *const *a = left, *const *b = right;
	return strcmp((*a)->key, (*b)->key);
}

struct path_prefix {
	const char *key;
	size_t      length;
};

static int
compare_prefix(const void *left, const void *right)
{
	const struct path_prefix    *prefix     = left;
	const struct zip_job *const *job        = right;
	int                          comparison = strncmp(prefix->key, (*job)->key, prefix->length);
	if (comparison == 0 && (*job)->key[prefix->length] != '\0')
		return -1;
	return comparison;
}

static int
validate_jobs(struct zip_jobs *jobs)
{
	if (jobs->count == 0)
		return 0;
	struct zip_job **ordered = malloc(jobs->count * sizeof(*ordered));
	if (ordered == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	int status = 0;
	for (size_t i = 0; !status && i < jobs->count; ++i) {
		ordered[i] = &jobs->items[i];
		size_t length;
		status =
		    st_unicode_caseless_key(&ordered[i]->key, &length, ordered[i]->path, strlen(ordered[i]->path));
	}
	if (!status) {
		qsort(ordered, jobs->count, sizeof(*ordered), compare_keys);
		for (size_t i = 1; i < jobs->count; ++i) {
			if (compare_keys(&ordered[i - 1], &ordered[i]) == 0) {
				status = IO_ERROR_CONFLICT;
				break;
			}
		}
	}
	for (size_t i = 0; !status && i < jobs->count; ++i) {
		const char *key = ordered[i]->key;
		for (const char *end = strchr(key, '/'); end != NULL; end = strchr(end + 1, '/')) {
			struct path_prefix prefix = {key, (size_t)(end - key)};
			struct zip_job   **match =
			    bsearch(&prefix, ordered, jobs->count, sizeof(*ordered), compare_prefix);
			if (match != NULL && (*match)->kind != MEMBER_DIRECTORY) {
				status = IO_ERROR_CONFLICT;
				break;
			}
		}
	}
	free(ordered);
	return status;
}

static int
compare_indices(const void *left, const void *right)
{
	const struct zip_job *a = left, *b = right;
	return (a->index > b->index) - (a->index < b->index);
}

/* Validate and copy the caller's selection before opening any archive.
 * Names from the archive only become paths when preserving its hierarchy. */
static bool
selection_jobs(WrenVM *vm, struct zip_jobs *jobs, bool mapped, bool relaxed)
{
	wrenEnsureSlots(vm, 9);
	for (int i = 0; i < wrenGetListCount(vm, 3); ++i) {
		wrenGetListElement(vm, 3, i, 6);
		int slot = 6;
		if (mapped) {
			if (wrenGetSlotType(vm, 6) != WREN_TYPE_LIST || wrenGetListCount(vm, 6) != 2) {
				st_wren_abort(vm, "ZIP selection requires member/path pairs");
				return false;
			}
			wrenGetListElement(vm, 6, 0, 7);
			wrenGetListElement(vm, 6, 1, 8);
			slot = 7;
		}
		struct zip_job job = {.member = member_slot(vm, slot)};
		if (job.member == NULL || (mapped && !caller_path(vm, &job.path, 8, relaxed, false)))
			return false;
		int status = add_job(jobs, job);
		if (status) {
			free(job.path);
			st_wren_push_file_error(vm, status, 0, "ZIP selection allocation failed");
			return false;
		}
	}
	return true;
}

static int
entry_path(char **result, const struct zip_entry *entry, bool relaxed)
{
	const char *name           = entry->stat.name;
	size_t      length         = strlen(name);
	char       *directory_name = NULL;
	if (entry->kind == MEMBER_DIRECTORY && name[length - 1] == '/') {
		directory_name = malloc(length);
		if (directory_name == NULL)
			return IO_ERROR_OUT_OF_MEMORY;
		memcpy(directory_name, name, length - 1);
		directory_name[length - 1] = '\0';
		name                       = directory_name;
	}
	int status = zip_path(result, name, relaxed);
	free(directory_name);
	return status == IO_ERROR_INVALID_ARGUMENT || status == IO_ERROR_INVALID_ENCODING ? IO_ERROR_INVALID_FORMAT
	                                                                                  : status;
}

static int
extraction_jobs(struct zip_jobs *jobs, const struct zip_input *input, bool all, bool relaxed)
{
	if (all) {
		for (size_t i = 0; i < input->count; ++i) {
			const struct zip_entry *entry  = &input->entries[i];
			struct zip_job          job    = {.index = i, .kind = entry->kind};
			int                     status = member_supported(entry);
			if (!status)
				status = entry_path(&job.path, entry, relaxed);
			if (!status)
				status = add_job(jobs, job);
			if (status) {
				free(job.path);
				return status;
			}
		}
	}
	else {
		for (size_t i = 0; i < jobs->count; ++i) {
			struct zip_job *job    = &jobs->items[i];
			int             status = find_entry(input, job->member, &job->index);
			if (status)
				return status;
			const struct zip_entry *entry = &input->entries[job->index];
			if (entry->kind == MEMBER_DIRECTORY)
				return IO_ERROR_IS_DIRECTORY;
			status = member_supported(entry);
			if (!status && job->path == NULL)
				status = entry_path(&job->path, entry, relaxed);
			if (status)
				return status;
		}
		if (jobs->count > 1) {
			qsort(jobs->items, jobs->count, sizeof(*jobs->items), compare_indices);
			for (size_t i = 1; i < jobs->count; ++i)
				if (jobs->items[i].index == jobs->items[i - 1].index)
					return IO_ERROR_CONFLICT;
		}
	}
	return validate_jobs(jobs);
}

/* Walk the parent path using single-component native operations. The
 * returned parent is borrowed if it is the provided root. */
static int
output_parent(fs_directory_t **parent, const char **leaf, fs_directory_t *root, char *path, bool create)
{
	fs_directory_t *directory = root;
	char           *part      = path, *end;
	int             status    = 0;
	while ((end = strchr(part, '/')) != NULL) {
		fs_directory_t *child;
		*end   = '\0';
		status = fs_directory_child(&child, directory, part, create);
		*end   = '/';
		if (directory != root)
			fs_directory_close(directory);
		if (status)
			return status;
		directory = child;
		part      = end + 1;
	}
	*parent = directory;
	*leaf   = part;
	return 0;
}

static int
check_destination(fs_directory_t *parent, const char *leaf, enum member_kind kind, bool overwrite,
    const struct fs_file_identity *source, struct fs_file_identity *existing, bool *present)
{
	struct fs_info info;
	int            status = fs_directory_info(&info, existing, parent, leaf);
	*present              = status == 0;
	if (status == IO_ERROR_NOT_FOUND)
		return 0;
	if (status)
		return status;
	if (info.kind == FS_ENTRY_LINK || info.kind == FS_ENTRY_OTHER)
		return IO_ERROR_PERMISSION_DENIED;
	if (kind == MEMBER_DIRECTORY)
		return info.kind == FS_ENTRY_DIRECTORY ? 0 : IO_ERROR_CONFLICT;
	if (info.kind == FS_ENTRY_DIRECTORY || fs_file_identity_equal(source, existing))
		return IO_ERROR_CONFLICT;
	return overwrite ? 0 : IO_ERROR_ALREADY_EXISTS;
}

static int
extract_job(const struct zip_input *input, fs_directory_t *root, struct zip_job *job, bool overwrite,
    bool preflight, int *native_error)
{
	fs_directory_t *parent;
	const char     *leaf;
	int             status = output_parent(&parent, &leaf, root, job->path, !preflight);
	if (status)
		return preflight && status == IO_ERROR_NOT_FOUND ? 0 : status;
	bool                    present;
	struct fs_file_identity existing;
	status = check_destination(parent, leaf, job->kind, overwrite, &input->identity, &existing, &present);
	if (status || preflight)
		goto finished;
	zip_file_t *member = zip.fopen_index(input->archive, job->index, 0);
	if (member == NULL) {
		status = zip_error_status(zip.get_error(input->archive), native_error);
		goto finished;
	}
	if (job->kind == MEMBER_DIRECTORY) {
		status = read_member(member, 0, NULL, NULL, native_error);
		if (!status) {
			fs_directory_t *directory;
			status = fs_directory_child(&directory, parent, leaf, true);
			if (!status)
				fs_directory_close(directory);
		}
		goto finished;
	}
	if (present)
		status = fs_directory_remove_file(parent, leaf, &existing);
	struct fs_file_identity created;
	FILE                   *output;
	if (!status)
		status = fs_directory_create_file(&output, &created, parent, leaf);
	if (!status) {
		status = read_member(member, input->entries[job->index].stat.size, output, NULL, native_error);
		errno  = 0;
		if (fclose(output) != 0 && status == 0)
			status = stdio_failure(native_error);
		if (status)
			(void)fs_directory_remove_file(parent, leaf, &created);
	}
	else
		(void)zip.fclose(member);
finished:
	if (parent != root)
		fs_directory_close(parent);
	return status;
}

static void
fn_zip_extract(WrenVM *vm)
{
	if (!require_zip(vm))
		return;
	bool all = wrenGetSlotType(vm, 3) == WREN_TYPE_NULL;
	if ((!all && wrenGetSlotType(vm, 3) != WREN_TYPE_LIST) || wrenGetSlotType(vm, 4) != WREN_TYPE_BOOL
	    || wrenGetSlotType(vm, 5) != WREN_TYPE_BOOL || (all && wrenGetSlotBool(vm, 5))) {
		st_wren_abort(vm, "ZIP extraction requires a valid selection and Bool overwrite flag");
		return;
	}
	struct st_wren_zip_grant archive, destination;
	if (!st_wren_zip_directory_grant(vm, 2, &destination) || !st_wren_zip_file_grant(vm, 1, &archive))
		return;
	bool            overwrite = wrenGetSlotBool(vm, 4);
	struct zip_jobs jobs      = {0};
	if (!all && !selection_jobs(vm, &jobs, wrenGetSlotBool(vm, 5), destination.relaxed)) {
		dispose_jobs(&jobs);
		return;
	}
	struct zip_input input        = {0};
	int              native_error = 0;
	int              status       = open_archive(&input, &archive, &native_error);
	if (!status)
		status = catalog_archive(&input, !all, &native_error);
	if (!status)
		status = extraction_jobs(&jobs, &input, all, destination.relaxed);
	fs_directory_t *root = NULL;
	if (!status)
		status = open_scope(&root, &destination, strlen(destination.path));
	const char *failed_path = NULL;
	for (unsigned pass = 0; !status && pass < 2; ++pass) {
		for (size_t i = 0; !status && i < jobs.count; ++i) {
			status = extract_job(&input, root, &jobs.items[i], overwrite, pass == 0, &native_error);
			if (status)
				failed_path = jobs.items[i].path;
		}
	}
	if (root != NULL)
		fs_directory_close(root);
	close_archive(&input);
	if (status) {
		char message[256];
		if (failed_path != NULL)
			(void)snprintf(message, sizeof(message), "ZIP extraction failed for %.200s", failed_path);
		st_wren_push_file_error(vm, status, native_error,
		    failed_path != NULL ? message : "ZIP extraction could not be prepared");
	}
	else
		wrenSetSlotNull(vm, 0);
	dispose_jobs(&jobs);
}

static bool
mapped_sources(WrenVM *vm, struct zip_jobs *jobs)
{
	wrenEnsureSlots(vm, 7);
	for (int i = 0; i < wrenGetListCount(vm, 3); ++i) {
		wrenGetListElement(vm, 3, i, 4);
		if (wrenGetSlotType(vm, 4) != WREN_TYPE_LIST || wrenGetListCount(vm, 4) != 2) {
			st_wren_abort(vm, "ZIP.create requires member/File pairs");
			return false;
		}
		wrenGetListElement(vm, 4, 0, 5);
		wrenGetListElement(vm, 4, 1, 6);
		struct zip_job job = {.kind = MEMBER_FILE};
		if (!caller_path(vm, &job.path, 5, true, false))
			return false;
		if (!st_wren_zip_file_grant(vm, 6, &job.source)) {
			free(job.path);
			return false;
		}
		job.source.path = strdup(job.source.path);
		int status      = job.source.path == NULL ? IO_ERROR_OUT_OF_MEMORY : add_job(jobs, job);
		if (status) {
			free(job.path);
			free((void *)job.source.path);
			st_wren_push_file_error(vm, status, 0, "ZIP source allocation failed");
			return false;
		}
	}
	return true;
}

struct source_scan {
	struct zip_jobs         *jobs;
	fs_directory_t          *directory;
	struct st_wren_zip_grant grant;
	const char              *prefix;
};

static int
scan_source(const char *name, void *context)
{
	struct source_scan *scan = context;
	if (!valid_utf8(name, strlen(name)) || !st_wren_zip_leaf_valid(name, scan->grant.relaxed))
		return 0;
	struct fs_info info;
	int            status = fs_directory_info(&info, NULL, scan->directory, name);
	if (status == IO_ERROR_NOT_FOUND)
		return 0;
	if (status || (info.kind != FS_ENTRY_FILE && info.kind != FS_ENTRY_DIRECTORY))
		return status;

	char *path   = NULL;
	char *source = NULL;
	char *member = NULL;
	if (scan->prefix == NULL)
		status = zip_path(&member, name, scan->grant.relaxed);
	else {
		size_t length = strlen(scan->prefix) + strlen(name) + 2;
		path          = malloc(length);
		if (path == NULL)
			status = IO_ERROR_OUT_OF_MEMORY;
		else {
			(void)snprintf(path, length, "%s/%s", scan->prefix, name);
			status = zip_path(&member, path, scan->grant.relaxed);
		}
	}
	free(path);
	if (status == IO_ERROR_INVALID_ARGUMENT)
		return 0;
	if (!status)
		status = path_join_alloc(&source, scan->grant.path, name);
	if (!status) {
		struct zip_job job = {
		    .path   = member,
		    .kind   = info.kind == FS_ENTRY_DIRECTORY ? MEMBER_DIRECTORY : MEMBER_FILE,
		    .source = {source, scan->grant.root_length, scan->grant.relaxed},
		};
		status = add_job(scan->jobs, job);
	}
	if (status) {
		free(member);
		free(source);
	}
	return status;
}

static int
scan_tree(struct zip_jobs *jobs, struct st_wren_zip_grant grant)
{
	struct source_scan scan   = {.jobs = jobs, .grant = grant};
	int                status = 0;
	for (size_t i = 0;; ++i) {
		status = open_scope(&scan.directory, &scan.grant, strlen(scan.grant.path));
		if (status)
			break;
		status = fs_directory_visit(scan.directory, scan_source, &scan);
		fs_directory_close(scan.directory);
		if (status)
			break;

		/* Scanning appends to jobs. Visit new directories by index so deep
		 * trees use neither recursion nor a stack of open directory handles. */
		while (i < jobs->count && jobs->items[i].kind != MEMBER_DIRECTORY)
			++i;
		if (i == jobs->count)
			break;
		scan.grant  = jobs->items[i].source;
		scan.prefix = jobs->items[i].path;
	}
	return status;
}

static zip_int64_t
source_error(struct zip_stream *stream, int code, int status)
{
	stream->error        = code;
	stream->status       = status == 0 ? IO_ERROR_IO : status;
	stream->system_error = errno;
	return -1;
}

/* An output source represents an exclusively created file. Libzip can seek
 * back to fill its headers. The caller closes or removes the new file after
 * zip_close; rollback has no previous contents to restore. Input sources
 * reopen their granted file only when libzip needs it. */
static zip_int64_t
zip_stream_command(void *context, void *data, zip_uint64_t length, zip_source_cmd_t command)
{
	struct zip_stream *stream   = context;
	bool               borrowed = stream->grant == NULL;
	int                status;
	errno = 0;
	switch (command) {
		case ZIP_SOURCE_SUPPORTS:
			if (stream->writable)
				return ZIP_SOURCE_SUPPORTS_WRITABLE;
			if (borrowed)
				return ZIP_SOURCE_SUPPORTS_SEEKABLE;
			return ZIP_SOURCE_SUPPORTS_READABLE | ZIP_SOURCE_MAKE_COMMAND_BITMASK(ZIP_SOURCE_SUPPORTS);
		case ZIP_SOURCE_OPEN:
			status = borrowed ? fs_stream_seek(stream->file, 0)
			                  : open_granted_file(&stream->file, NULL, stream->grant);
			return status ? source_error(stream, ZIP_ER_OPEN, status) : 0;
		case ZIP_SOURCE_STAT:
		{
			if (length < sizeof(zip_stat_t))
				return source_error(stream, ZIP_ER_INVAL, IO_ERROR_INVALID_ARGUMENT);
			FILE *file = stream->file;
			if (file == NULL) {
				status = open_granted_file(&file, NULL, stream->grant);
				if (status)
					return source_error(stream, ZIP_ER_OPEN, status);
			}
			int64_t size       = fs_stream_size(file);
			int     size_error = errno;
			if (file != stream->file && fclose(file) != 0 && size >= 0)
				return source_error(stream, ZIP_ER_CLOSE, io_error_from_errno(errno));
			if (size < 0) {
				errno = size_error;
				return source_error(stream, ZIP_ER_READ, (int)size);
			}
			zip_stat_t *stat = data;
			zip.stat_init(stat);
			stat->size  = (zip_uint64_t)size;
			stat->valid = ZIP_STAT_SIZE;
			return sizeof(*stat);
		}
		case ZIP_SOURCE_READ:
		{
			size_t size = length > SIZE_MAX ? SIZE_MAX : (size_t)length;
			if (length > INT64_MAX)
				return source_error(stream, ZIP_ER_READ, IO_ERROR_OUT_OF_RANGE);
			size_t count = fread(data, 1, size, stream->file);
			return ferror(stream->file) ? source_error(stream, ZIP_ER_READ, io_error_from_errno(errno))
			                            : (zip_int64_t)count;
		}
		case ZIP_SOURCE_CLOSE:
		case ZIP_SOURCE_FREE:
			if (!borrowed && stream->file != NULL) {
				FILE *file   = stream->file;
				stream->file = NULL;
				if (fclose(file) != 0)
					return source_error(stream, ZIP_ER_CLOSE, io_error_from_errno(errno));
			}
			return 0;
		case ZIP_SOURCE_ERROR:
		{
			if (length < 2 * sizeof(int))
				return -1;
			int errors[] = {stream->error, stream->system_error};
			memcpy(data, errors, sizeof(errors));
			return sizeof(errors);
		}
		case ZIP_SOURCE_BEGIN_WRITE:
			status = fs_stream_seek(stream->file, 0);
			return status ? source_error(stream, ZIP_ER_SEEK, status) : 0;
		case ZIP_SOURCE_WRITE:
		{
			if (length > SIZE_MAX || length > INT64_MAX)
				return source_error(stream, ZIP_ER_WRITE, IO_ERROR_OUT_OF_RANGE);
			size_t size = (size_t)length;
			return fwrite(data, 1, size, stream->file) != size
				   ? source_error(stream, ZIP_ER_WRITE, io_error_from_errno(errno))
				   : (zip_int64_t)size;
		}
		case ZIP_SOURCE_SEEK:
		case ZIP_SOURCE_SEEK_WRITE:
		{
			if (command == ZIP_SOURCE_SEEK_WRITE && fflush(stream->file) != 0)
				return source_error(stream, ZIP_ER_WRITE, io_error_from_errno(errno));
			int64_t position = fs_stream_position(stream->file), size = fs_stream_size(stream->file);
			if (position < 0 || size < 0)
				return source_error(stream, ZIP_ER_SEEK, position < 0 ? (int)position : (int)size);
			zip_error_t error;
			zip.error_init(&error);
			zip_int64_t offset = zip.source_seek_compute_offset((zip_uint64_t)position,
			    (zip_uint64_t)size, data, length, &error);
			zip.error_fini(&error);
			status = offset < 0 ? IO_ERROR_OUT_OF_RANGE : fs_stream_seek(stream->file, offset);
			return status ? source_error(stream, ZIP_ER_SEEK, status) : 0;
		}
		case ZIP_SOURCE_TELL:
		case ZIP_SOURCE_TELL_WRITE:
		{
			int64_t position = fs_stream_position(stream->file);
			return position < 0 ? source_error(stream, ZIP_ER_TELL, (int)position) : position;
		}
		case ZIP_SOURCE_COMMIT_WRITE:
			return fflush(stream->file) != 0
				   ? source_error(stream, ZIP_ER_WRITE, io_error_from_errno(errno))
				   : 0;
		case ZIP_SOURCE_ROLLBACK_WRITE:
			return 0;
		case ZIP_SOURCE_REMOVE:
			status = fs_stream_truncate(stream->file, 0);
			return status ? source_error(stream, ZIP_ER_REMOVE, status) : 0;
		default:
			return source_error(stream, ZIP_ER_OPNOTSUPP, IO_ERROR_NOT_SUPPORTED);
	}
}

static int
write_zip(FILE *output, const struct zip_jobs *jobs, int *native_error)
{
	if (jobs->count == 0) {
		/* An empty ZIP consists of its end-of-central-directory record.
		 * Older libzip releases remove empty archives on close. */
		static const unsigned char empty[22] = {0x50, 0x4b, 0x05, 0x06};
		errno                                = 0;
		return fwrite(empty, 1, sizeof(empty), output) == sizeof(empty) ? 0 : stdio_failure(native_error);
	}
	struct zip_stream *sources = calloc(jobs->count, sizeof(*sources));
	if (sources == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	struct zip_stream destination = {.file = output, .writable = true};
	zip_error_t       error;
	zip.error_init(&error);
	zip_source_t *source = zip.source_function_create(zip_stream_command, &destination, &error);
	zip_t *archive = source == NULL ? NULL : zip.open_from_source(source, ZIP_CREATE | ZIP_TRUNCATE, &error);
	int    status  = 0;
	if (archive == NULL) {
		status = zip_error_status(&error, native_error);
		if (source != NULL)
			zip.source_free(source);
	}
	zip.error_fini(&error);
	for (size_t i = 0; !status && i < jobs->count; ++i) {
		const struct zip_job *job = &jobs->items[i];
		if (job->kind == MEMBER_DIRECTORY) {
			if (zip.dir_add(archive, job->path, ZIP_FL_ENC_UTF_8) < 0)
				status = zip_error_status(zip.get_error(archive), native_error);
			continue;
		}
		sources[i].grant = &job->source;
		zip.error_init(&error);
		source = job->bytes == NULL ? zip.source_function_create(zip_stream_command, &sources[i], &error)
		                            : zip.source_buffer_create(job->bytes, job->byte_count, 0, &error);
		if (source == NULL)
			status = zip_error_status(&error, native_error);
		zip.error_fini(&error);
		if (status)
			break;
		zip_int64_t index = zip.file_add(archive, job->path, source, ZIP_FL_ENC_UTF_8);
		if (index < 0) {
			status = zip_error_status(zip.get_error(archive), native_error);
			zip.source_free(source);
		}
		else if (zip.set_file_compression(archive, (zip_uint64_t)index, ZIP_CM_DEFLATE, 0) < 0)
			status = zip_error_status(zip.get_error(archive), native_error);
	}
	if (!status) {
		if (zip.close(archive) == 0)
			archive = NULL;
		else
			status = zip_error_status(zip.get_error(archive), native_error);
	}
	if (archive != NULL)
		zip.discard(archive);
	if (status && destination.status) {
		status        = destination.status;
		*native_error = destination.system_error;
	}
	for (size_t i = 0; status && i < jobs->count; ++i) {
		if (sources[i].status) {
			status        = sources[i].status;
			*native_error = sources[i].system_error;
			break;
		}
	}
	free(sources);
	return status;
}

static void
fn_zip_create(WrenVM *vm)
{
	if (!require_zip(vm))
		return;
	struct st_wren_zip_grant destination;
	char                    *name = NULL;
	if (!st_wren_zip_directory_grant(vm, 1, &destination)
	    || !caller_path(vm, &name, 2, destination.relaxed, true))
		return;
	struct zip_jobs jobs         = {0};
	int             native_error = 0, status = 0;
	if (wrenGetSlotType(vm, 3) == WREN_TYPE_LIST) {
		if (!mapped_sources(vm, &jobs))
			goto finished;
	}
	else {
		struct st_wren_zip_grant source;
		if (!st_wren_zip_directory_grant(vm, 3, &source))
			goto finished;
		status = scan_tree(&jobs, source);
	}
	if (!status)
		status = validate_jobs(&jobs);
	char *path = NULL;
	if (!status)
		status = path_join_alloc(&path, destination.path, name);
	fs_directory_t *root = NULL;
	if (!status)
		status = open_scope(&root, &destination, strlen(destination.path));
	if (!status) {
		struct fs_file_identity identity;
		FILE                   *output;
		status = fs_directory_create_file(&output, &identity, root, name);
		if (!status) {
			status = write_zip(output, &jobs, &native_error);
			errno  = 0;
			if (fclose(output) != 0 && status == 0)
				status = stdio_failure(&native_error);
			if (!status && !st_wren_zip_push_file(vm, 1, path))
				status = IO_ERROR_OUT_OF_MEMORY;
			if (status)
				(void)fs_directory_remove_file(root, name, &identity);
		}
		fs_directory_close(root);
	}
	free(path);
	if (status)
		st_wren_push_file_error(vm, status, native_error, "ZIP archive creation failed");
finished:
	dispose_jobs(&jobs);
	free(name);
}
struct st_package_zip {
	struct zip_input input;
};

bool
st_package_zip_available(void)
{
	return zip_available();
}

int
st_package_zip_open(struct st_package_zip **result, const char *path)
{
	if (!zip_available())
		return IO_ERROR_NOT_SUPPORTED;
	struct st_package_zip *archive = calloc(1, sizeof(*archive));
	if (archive == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	struct st_wren_zip_grant grant = {.path = path};
	int native_error = 0;
	int status = open_archive(&archive->input, &grant, &native_error);
	if (!status) {
		zip_int64_t count = zip.get_num_entries(archive->input.archive, 0);
		if (count < 0 || count > ST_PACKAGE_ENTRY_LIMIT + 1)
			status = IO_ERROR_MESSAGE_TOO_LARGE;
		else
			status = catalog_archive(&archive->input, true, &native_error);
	}
	if (status)
		st_package_zip_close(archive);
	else
		*result = archive;
	return status;
}

void
st_package_zip_close(struct st_package_zip *archive)
{
	if (archive != NULL) {
		close_archive(&archive->input);
		free(archive);
	}
}

int
st_package_zip_manifest(struct st_package_zip *archive, char **text, size_t *length)
{
	size_t index;
	int status = find_entry(&archive->input, "package.won", &index);
	if (status)
		return status;
	const struct zip_entry *entry = &archive->input.entries[index];
	if (entry->kind != MEMBER_FILE || entry->stat.size == 0)
		return IO_ERROR_INVALID_FORMAT;
	if (entry->stat.size > ST_PACKAGE_DOCUMENT_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	status = member_supported(entry);
	if (status)
		return status;
	size_t size = (size_t)entry->stat.size;
	char *buffer = malloc(size);
	if (buffer == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	int native_error = 0;
	zip_file_t *member = zip.fopen_index(archive->input.archive, index, 0);
	status = member == NULL ? zip_error_status(zip.get_error(archive->input.archive), &native_error)
	                        : read_member(member, size, NULL, buffer, &native_error);
	if (status)
		free(buffer);
	else {
		*text = buffer;
		*length = size;
	}
	return status;
}

static bool
package_directory_is_used(const char *name, str_list_t files)
{
	size_t length = strlen(name);
	if (length == 0 || name[length - 1] != '/')
		return false;
	for (size_t i = 0; files != NULL && files[i] != NULL; ++i)
		if (strncmp(files[i], name, length) == 0)
			return true;
	return false;
}

int
st_package_zip_verify(struct st_package_zip *archive, str_list_t files)
{
	uint64_t total = 0;
	size_t regular = 0;
	struct zip_jobs jobs = {0};
	int status = 0;
	for (size_t i = 0; !status && i < archive->input.count; ++i) {
		const struct zip_entry *entry = &archive->input.entries[i];
		const char *name = entry->stat.name;
		status = member_supported(entry);
		if (status)
			break;
		if (entry->kind == MEMBER_DIRECTORY) {
			if (!package_directory_is_used(name, files))
				status = IO_ERROR_INVALID_FORMAT;
			continue;
		}
		++regular;
		if (strcmp(name, "package.won") && !str_list_contains(files, name))
			status = IO_ERROR_INVALID_FORMAT;
		else if (entry->stat.size > ST_PACKAGE_PAYLOAD_LIMIT - total)
			status = IO_ERROR_MESSAGE_TOO_LARGE;
		else {
			total += entry->stat.size;
			struct zip_job job = {.path = strdup(name), .kind = MEMBER_FILE};
			status = job.path == NULL ? IO_ERROR_OUT_OF_MEMORY : add_job(&jobs, job);
			if (status)
				free(job.path);
		}
	}
	if (!status && regular != str_list_count(files) + 1)
		status = IO_ERROR_INVALID_FORMAT;
	if (!status)
		status = validate_jobs(&jobs);
	dispose_jobs(&jobs);
	return status;
}

int
st_package_zip_write_member(struct st_package_zip *archive, const char *name, FILE *out)
{
	size_t index;
	int status = find_entry(&archive->input, name, &index);
	if (status)
		return status;
	const struct zip_entry *entry = &archive->input.entries[index];
	if (entry->kind != MEMBER_FILE)
		return IO_ERROR_INVALID_FORMAT;
	int native_error = 0;
	zip_file_t *member = zip.fopen_index(archive->input.archive, index, 0);
	return member == NULL ? zip_error_status(zip.get_error(archive->input.archive), &native_error)
	                       : read_member(member, entry->stat.size, out, NULL, &native_error);
}

int
st_package_zip_build(FILE *out, const char *source, const char *manifest, size_t length, str_list_t files)
{
	if (!zip_available())
		return IO_ERROR_NOT_SUPPORTED;
	struct zip_jobs jobs = {0};
	size_t count = str_list_count(files);
	size_t root_length = strlen(source);
	uint64_t total = length;
	struct zip_job manifest_job = {
	    .bytes = manifest, .byte_count = length, .path = strdup("package.won"), .kind = MEMBER_FILE,
	};
	int status = manifest_job.path == NULL ? IO_ERROR_OUT_OF_MEMORY : add_job(&jobs, manifest_job);
	if (status)
		free(manifest_job.path);
	for (size_t i = 0; !status && i < count; ++i) {
		const char *relative = files[i];
		char *path = NULL;
		struct zip_job job = {.kind = MEMBER_FILE};
		status = path_join_alloc(&path, source, relative);
		if (status)
			break;
		job.source = (struct st_wren_zip_grant) {path, root_length, false};
		job.path = strdup(relative);
		if (job.path == NULL)
			status = IO_ERROR_OUT_OF_MEMORY;
		FILE *input;
		if (!status)
			status = open_granted_file(&input, NULL, &job.source);
		if (!status) {
			int64_t size = fs_stream_size(input);
			if (fclose(input) != 0)
				status = IO_ERROR_IO;
			else if (size < 0)
				status = (int)size;
			else if ((uint64_t)size > ST_PACKAGE_PAYLOAD_LIMIT - total)
				status = IO_ERROR_MESSAGE_TOO_LARGE;
			else
				total += (uint64_t)size;
		}
		if (!status)
			status = add_job(&jobs, job);
		if (status) {
			free(path);
			free(job.path);
		}
	}
	if (!status)
		status = validate_jobs(&jobs);
	int native_error = 0;
	if (!status && out != NULL)
		status = write_zip(out, &jobs, &native_error);
	dispose_jobs(&jobs);
	return status;
}

#else
 #define fn_zip_entries zip_unavailable
 #define fn_zip_read    zip_unavailable
 #define fn_zip_extract zip_unavailable
 #define fn_zip_create  zip_unavailable

static bool
zip_available(void)
{
	return false;
}
bool st_package_zip_available(void) { return false; }
int st_package_zip_open(struct st_package_zip **out, const char *path)
{
	(void)out;
	(void)path;
	return IO_ERROR_NOT_SUPPORTED;
}
void st_package_zip_close(struct st_package_zip *archive) { (void)archive; }
int st_package_zip_manifest(struct st_package_zip *archive, char **text, size_t *length)
{
	(void)archive;
	(void)text;
	(void)length;
	return IO_ERROR_NOT_SUPPORTED;
}
int st_package_zip_verify(struct st_package_zip *archive, str_list_t files)
{
	(void)archive;
	(void)files;
	return IO_ERROR_NOT_SUPPORTED;
}
int st_package_zip_write_member(struct st_package_zip *archive, const char *name, FILE *out)
{
	(void)archive;
	(void)name;
	(void)out;
	return IO_ERROR_NOT_SUPPORTED;
}
int st_package_zip_build(FILE *out, const char *source, const char *manifest, size_t length, str_list_t files)
{
	(void)out;
	(void)source;
	(void)manifest;
	(void)length;
	(void)files;
	return IO_ERROR_NOT_SUPPORTED;
}

#endif

static void
fn_zip_available(WrenVM *vm)
{
	wrenSetSlotBool(vm, 0, zip_available());
}

WrenForeignMethodFn
st_wren_zip_bind_method(const char *class_name, bool is_static, const char *signature)
{
	if (!is_static || strcmp(class_name, "ZIP") != 0)
		return NULL;

	static const struct {
		const char         *signature;
		WrenForeignMethodFn method;
	} methods[] = {
	    {"available",           fn_zip_available},
	    {"entries(_)",          fn_zip_entries  },
	    {"read(_,_,_)",         fn_zip_read     },
	    {"extract_(_,_,_,_,_)", fn_zip_extract  },
	    {"create_(_,_,_)",      fn_zip_create   },
	};

	for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); ++i)
		if (strcmp(methods[i].signature, signature) == 0)
			return methods[i].method;
	return NULL;
}
