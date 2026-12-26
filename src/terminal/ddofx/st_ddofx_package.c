/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ddofx_config.h"
#if ST_DDO_HAVE_LIBZIP
 #include <zip.h>
#endif

#include "filesystem.h"
#include "path.h"
#include "st_ddofx_package.h"
#include "st_ddofx_client.h"
#include "st_ddofx_resource.h"
#include "st_file_lock.h"
#include "string_compat.h"
#include "string_util.h"

#if ST_DDO_HAVE_LIBZIP
#define ST_API_NAME zip
#define ST_API_PREFIX zip_
#define ST_API_LINKED ST_DEP_LIBZIP_LINKED
#define ST_API_NAMES "zip", "libzip"
#define ST_API_MAJOR 5
#define ST_API_FUNCTIONS(X) \
	X(void, discard, (zip_t *)) \
	X(int, fclose, (zip_file_t *)) \
	X(int, file_get_external_attributes, (zip_t *, zip_uint64_t, zip_flags_t, zip_uint8_t *, zip_uint32_t *)) \
	X(zip_file_t *, fopen_index, (zip_t *, zip_uint64_t, zip_flags_t)) \
	X(zip_int64_t, fread, (zip_file_t *, void *, zip_uint64_t)) \
	X(zip_int64_t, get_num_entries, (zip_t *, zip_flags_t)) \
	X(zip_t *, open, (const char *, int, int *)) \
	X(int, stat_index, (zip_t *, zip_uint64_t, zip_flags_t, zip_stat_t *))
#include "dynamic_library_api.inc"

static const char *
package_category(const char *filename)
{
	filename = path_untrusted_basename(filename);
	if (strlen(filename) != 12 || !st_ddofx_dos_filename(filename) || ascii_case_ncompare(filename, "$LI$", 4)
	    || ascii_case_compare(filename + 8, ".ZIP"))
		return NULL;
	switch (ascii_to_upper((unsigned char)filename[4])) {
		case 'X':
			return "TERMS";
		case 'M':
			return "MUSIC";
		case 'T':
		case 'R':
			return "BBSTHEME";
		case 'F':
			return "FONTS";
		case 'S':
			return "SCRIPTS";
		case 'P':
			return "THEMES";
		default:
			return NULL;
	}
}

struct member {
	zip_t       *archive;
	zip_uint64_t index, size;
};

static int
write_member(FILE *output, void *context)
{
	const struct member *member = context;
	zip_file_t          *file   = zip.fopen_index(member->archive, member->index, 0);
	if (!file)
		return IO_ERROR_PROTOCOL;
	uint8_t      bytes[16384];
	zip_uint64_t total  = 0;
	int          status = 0;
	for (;;) {
		zip_int64_t count = zip.fread(file, bytes, sizeof(bytes));
		if (count < 0 || (zip_uint64_t)count > member->size - total) {
			status = IO_ERROR_PROTOCOL;
			break;
		}
		if (!count)
			break;
		if (output && fwrite(bytes, 1, (size_t)count, output) != (size_t)count) {
			status = IO_ERROR_IO;
			break;
		}
		total += (zip_uint64_t)count;
	}
	if (zip.fclose(file) || total != member->size)
		status = IO_ERROR_PROTOCOL;
	return status;
}

static int
apply_line(const char *directory, st_ddofx_member_path resolve, char *line, char **resource,
    struct st_ddofx_autoplay *play)
{
	char *arg = strchr(line, '=');
	if (!arg)
		return 0;
	*arg++ = 0;
	if (!ascii_case_compare(line, "[RESOURCE]")) {
		free(*resource);
		*resource = NULL;
		if (st_ddofx_dos_filename(arg))
			(void)resolve(resource, directory, arg);
		return 0;
	}
	bool add  = !ascii_case_compare(line, "[ADD]");
	bool del  = !ascii_case_compare(line, "[DEL]");
	bool real = !ascii_case_compare(line, "[REALPLAY]");
	if (!add && !del && !real)
		return 0;
	char *number = strchr(arg, ',');
	if (number)
		*number++ = 0;
	if (!st_ddofx_dos_filename(arg))
		return 0;
	char *path   = NULL;
	int   status = resolve(&path, directory, arg);
	if (status)
		return status;
	if (real && !play->name[0] && number) {
		struct fs_info info;
		char          *end;
		long           rate = strtol(number, &end, 10);
		if (!*end && rate > 0 && rate <= INT_MAX && fs_get_link_info(&info, path) == 0
		    && info.kind == FS_ENTRY_FILE) {
			strcpy(play->name, arg);
			play->rate = (unsigned)rate;
		}
	}
	else if (del && *resource)
		status = st_ddofx_edit_resource(*resource, arg, NULL, 0);
	else if (add && *resource && ascii_case_compare(path, *resource)) {
		char *end;
		long  id = number ? strtol(number, &end, 10) : 0;
		if ((number && *end) || id < 0)
			id = 0;
		if (id > 64000)
			id = 64000;
		status = st_ddofx_edit_resource(*resource, arg, path, (uint16_t)id);
		/* The SDK also uses ADD with a missing resource for uninstall. */
		int removed = fs_remove_file(path);
		if (removed && removed != IO_ERROR_NOT_FOUND)
			status = removed;
	}
	free(path);
	return status == IO_ERROR_NOT_FOUND || status == IO_ERROR_PROTOCOL ? 0 : status;
}

/* Read only the INI from this archive. A stale loose INI in the cache must
 * never cause a subsequent package to repeat a resource update. */
static int
apply_ini(zip_t *archive, zip_uint64_t index, const char *directory, st_ddofx_member_path resolve,
    struct st_ddofx_autoplay *play)
{
	zip_file_t *file = zip.fopen_index(archive, index, 0);
	if (!file)
		return IO_ERROR_PROTOCOL;
	char   line[256], *resource = NULL;
	size_t used     = 0;
	bool   overflow = false;
	int    status   = 0;
	char   bytes[1024];
	for (;;) {
		zip_int64_t count = zip.fread(file, bytes, sizeof(bytes));
		if (count < 0) {
			status = IO_ERROR_PROTOCOL;
			break;
		}
		for (zip_int64_t i = 0; i < count; ++i) {
			char c = bytes[i];
			if (c == '\r' || c == '\n') {
				line[used] = 0;
				if (!overflow)
					status = apply_line(directory, resolve, line, &resource, play);
				used     = 0;
				overflow = false;
				if (status)
					break;
			}
			else if (!c || used == sizeof(line) - 1)
				overflow = true;
			else
				line[used++] = c;
		}
		if (status || !count)
			break;
	}
	if (!status && used && !overflow) {
		line[used] = 0;
		status     = apply_line(directory, resolve, line, &resource, play);
	}
	free(resource);
	if (zip.fclose(file))
		status = IO_ERROR_PROTOCOL;
	return status;
}

static int
validate_member(zip_t *archive, zip_uint64_t i, const zip_stat_t *st, const char *name, zip_uint64_t total)
{
	/* The SDK's installers discard archive directories. Only regular
	 * DOS files can be installed, using the BBS cache's case lookup. */
	if (!st_ddofx_dos_filename(name))
		return IO_ERROR_INVALID_ARGUMENT;
	zip_uint8_t  os;
	zip_uint32_t attributes;
	if (zip.file_get_external_attributes(archive, (zip_uint64_t)i, 0, &os, &attributes) < 0)
		return IO_ERROR_PROTOCOL;
	unsigned type = (attributes >> 16) & 0170000;
	if (os == ZIP_OPSYS_UNIX && type != 0 && type != 0100000)
		return IO_ERROR_PROTOCOL;
	if ((st->comp_method != ZIP_CM_STORE && st->comp_method != ZIP_CM_DEFLATE)
	    || st->encryption_method != ZIP_EM_NONE || st->size > UINT32_MAX - total)
		return IO_ERROR_NOT_SUPPORTED;
	return 0;
}

static int
unpack(zip_t *archive, const char *directory, st_ddofx_member_path resolve, struct st_ddofx_autoplay *play)
{
	zip_int64_t  ini   = -1;
	zip_int64_t  count = zip.get_num_entries(archive, 0);
	zip_uint64_t total = 0;
	if (count < 0)
		return IO_ERROR_PROTOCOL;
	for (zip_int64_t i = 0; i < count; ++i) {
		zip_stat_t st;
		if (zip.stat_index(archive, (zip_uint64_t)i, 0, &st) < 0)
			return IO_ERROR_PROTOCOL;
		const char *name = path_untrusted_basename(st.name);
		if (!name[0])
			continue;
		int valid = validate_member(archive, i, &st, name, total);
		if (valid)
			return valid;
		total += st.size;
		if (play && !ascii_case_compare(name, "DDOFX.INI")) {
			/* Check the full instruction stream's size and CRC before it
			 * can change the resource directory. */
			struct member instructions = {archive, (zip_uint64_t)i, st.size};
			int           status       = write_member(NULL, &instructions);
			if (status)
				return status;
			ini = i;
			continue;
		}
		char *path   = NULL;
		int   status = resolve(&path, directory, name);
		if (!status) {
			struct member member = {archive, (zip_uint64_t)i, st.size};
			status               = fs_replace_file_with(path, write_member, &member);
			if (!status && (st.valid & ZIP_STAT_MTIME))
				status = fs_set_modified_time(path, st.mtime);
		}
		free(path);
		if (status)
			return status;
	}
	if (ini < 0)
		return 0;
	struct st_ddofx_autoplay next   = *play;
	int                      status = apply_ini(archive, (zip_uint64_t)ini, directory, resolve, &next);
	if (!status)
		*play = next;
	return status;
}

static int
unpack_package(const char *path, const char *directory, st_ddofx_member_path resolve,
    struct st_ddofx_autoplay *play)
{
	zip_t *archive = zip.open(path, ZIP_RDONLY | ZIP_CHECKCONS, NULL);
	if (!archive)
		return IO_ERROR_PROTOCOL;
	int status = unpack(archive, directory, resolve, play);
	zip.discard(archive);
	return status;
}

int
st_ddofx_remember_package(void *context, const char *filename, const char *path)
{
	if (!zip_available())
		return 0;
	struct st_ddofx_package_batch *batch    = context;
	const char                    *category = package_category(filename);
	unsigned                       slot     = batch->count;
	/* If the user overwrites a destination twice, only the last offer
	 * determines its contents and its position in the install order. */
	for (unsigned i = 0; i < slot; ++i) {
		if (!strcmp(batch->files[i].path, path)) {
			free(batch->files[i].path);
			memmove(&batch->files[i], &batch->files[i + 1], (slot - i - 1) * sizeof(batch->files[0]));
			slot = --batch->count;
			break;
		}
	}
	if (!category)
		return 0;
	if (slot == 50)
		return IO_ERROR_OUT_OF_RANGE;
	char *saved = strdup(path);
	if (!saved)
		return IO_ERROR_OUT_OF_MEMORY;
	batch->files[slot].path     = saved;
	batch->files[slot].category = category;
	++batch->count;
	return 0;
}

struct staged_file {
	char *path, *next, *backup;
	bool saved, installed;
};

static int
stage_member(struct staged_file *file, const char *directory, st_ddofx_member_path resolve,
    zip_t *archive, zip_uint64_t index, const zip_stat_t *st)
{
	int status = resolve(&file->path, directory, path_untrusted_basename(st->name));
	FILE *out;
	if (!status)
		status = fs_create_sibling_temp(&file->next, &out, file->path);
	if (!status) {
		struct member member = {archive, index, st->size};
		status = write_member(out, &member);
		if (fclose(out) && !status)
			status = IO_ERROR_IO;
		if (!status && (st->valid & ZIP_STAT_MTIME))
			status = fs_set_modified_time(file->next, st->mtime);
	}
	return status;
}

static int
publish_member(struct staged_file *file)
{
	struct fs_info info;
	int status = fs_get_link_info(&info, file->path);
	if (!status) {
		if (info.kind != FS_ENTRY_FILE)
			return IO_ERROR_PERMISSION_DENIED;
		FILE *empty;
		status = fs_create_sibling_temp(&file->backup, &empty, file->path);
		if (!status) {
			if (fclose(empty))
				return IO_ERROR_IO;
			status = fs_rename(file->path, file->backup);
			file->saved = status == 0;
		}
	}
	else if (status == IO_ERROR_NOT_FOUND)
		status = 0;
	if (!status) {
		status = fs_rename(file->next, file->path);
		file->installed = status == 0;
	}
	return status;
}

static int
compare_destinations(const void *left, const void *right)
{
	const struct staged_file *a = left, *b = right;
	return ascii_case_compare(a->path ? a->path : "", b->path ? b->path : "");
}

static int
install_client(zip_t *archive, const char *terms, struct st_ddofx_package_batch *batch)
{
	zip_int64_t count = zip.get_num_entries(archive, 0);
	if (count < 1 || (uint64_t)count > SIZE_MAX / sizeof(struct staged_file))
		return IO_ERROR_PROTOCOL;
	struct st_ddofx_client client = {0};
	zip_uint64_t total = 0;
	for (zip_int64_t i = 0; i < count; ++i) {
		zip_stat_t st;
		if (zip.stat_index(archive, i, 0, &st))
			return IO_ERROR_PROTOCOL;
		const char *name = path_untrusted_basename(st.name);
		if (!*name)
			continue;
		int status = validate_member(archive, i, &st, name, total);
		if (status)
			return status;
		total += st.size;
		if (!ascii_case_compare(name, "DDOFXPRO.INI")) {
			char data[4096];
			if (client.directory[0] || st.size > sizeof(data))
				return IO_ERROR_INVALID_FORMAT;
			zip_file_t *in = zip.fopen_index(archive, i, 0);
			if (!in)
				return IO_ERROR_PROTOCOL;
			zip_int64_t bytes = zip.fread(in, data, st.size);
			if (zip.fclose(in) || bytes != (zip_int64_t)st.size || !st_ddofx_client_parse(&client, data, st.size))
				return IO_ERROR_INVALID_FORMAT;
		}
	}
	if (!client.directory[0])
		return IO_ERROR_INVALID_FORMAT;
	struct staged_file *files = calloc((size_t)count, sizeof(*files));
	if (!files)
		return IO_ERROR_OUT_OF_MEMORY;
	char *directory = NULL;
	st_file_lock_t *lock = NULL;
	bool created = false;
	int status = st_file_lock_acquire(&lock, terms, true);
	if (!status)
		status = batch->directory(&directory, terms, client.directory, &created);
	for (zip_int64_t i = 0; !status && i < count; ++i) {
		zip_stat_t st;
		if (zip.stat_index(archive, i, 0, &st))
			status = IO_ERROR_PROTOCOL;
		else if (*path_untrusted_basename(st.name))
			status = stage_member(&files[i], directory, batch->resolve, archive, i, &st);
	}
	if (!status) {
		qsort(files, (size_t)count, sizeof(*files), compare_destinations);
		for (zip_int64_t i = 1; i < count; ++i)
			if (files[i - 1].path && !compare_destinations(files + i - 1, files + i))
				status = IO_ERROR_CONFLICT;
	}
	for (zip_int64_t i = 0; !status && i < count; ++i)
		if (files[i].next)
			status = publish_member(&files[i]);
	for (zip_int64_t i = count; i-- > 0;) {
		struct staged_file *f = &files[i];
		if (status && f->installed)
			fs_remove_file(f->path);
		if (status && f->saved) {
			int restore = fs_rename(f->backup, f->path);
			if (restore)
				status = restore;
		}
		else if (f->backup)
			fs_remove_file(f->backup);
		if (f->next && !f->installed)
			fs_remove_file(f->next);
		free(f->backup);
		free(f->next);
		free(f->path);
	}
	if (status && created)
		(void)fs_remove_directory(directory);
	if (lock)
		st_file_lock_release(lock);
	free(files);
	free(directory);
	return status;
}

static int
install_download(struct st_ddofx_package_batch *batch, const char *category, const char *path)
{
	char *directory = NULL;
	int   status    = batch->directory(&directory, batch->root, category, NULL);
	bool theme = !strcmp(category, "BBSTHEME");
	st_file_lock_t *lock = NULL;
	if (!status && theme)
		status = st_file_lock_acquire(&lock, directory, true);
	if (!status && !strcmp(category, "TERMS")) {
		zip_t *archive = zip.open(path, ZIP_RDONLY | ZIP_CHECKCONS, NULL);
		status = archive ? install_client(archive, directory, batch) : IO_ERROR_PROTOCOL;
		if (archive)
			zip.discard(archive);
	}
	else if (!status)
		status = unpack_package(path, directory, batch->resolve, theme ? &batch->autoplay : NULL);
	if (lock)
		st_file_lock_release(lock);
	free(directory);
	return status ? status : fs_remove_file(path);
}

int
st_ddofx_install_packages(void *context, bool complete)
{
	struct st_ddofx_package_batch *batch       = context;
	int                            first_error = 0;
	for (unsigned i = 0; i < batch->count; ++i) {
		char *path = batch->files[i].path;
		if (complete) {
			int status = install_download(batch, batch->files[i].category, path);
			if (!first_error)
				first_error = status;
		}
		free(path);
	}
	batch->count = 0;
	return first_error;
}
#else
int
st_ddofx_remember_package(void *context, const char *filename, const char *path)
{
	(void)context;
	(void)filename;
	(void)path;
	return 0;
}

int
st_ddofx_install_packages(void *context, bool complete)
{
	(void)context;
	(void)complete;
	return 0;
}
#endif
