/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <sys/types.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <time.h>

#include "filesystem.h"
#include "filesystem_directory_internal.h"
#include "io_error.h"
#include "path.h"

static int
fs_errno_error(int error)
{
	return io_error_from_errno(error);
}

int
fs_available_bytes(uint64_t *result, const char *directory)
{
	if (!result || !directory || !*directory)
		return IO_ERROR_INVALID_ARGUMENT;
	struct statvfs volume;
	if (statvfs(directory, &volume))
		return fs_errno_error(errno);
	if (volume.f_frsize && volume.f_bavail > UINT64_MAX / volume.f_frsize)
		return IO_ERROR_OUT_OF_RANGE;
	*result = (uint64_t)volume.f_bavail * volume.f_frsize;
	return 0;
}

static enum fs_entry_kind
fs_mode_kind(mode_t mode)
{
	if (S_ISREG(mode))
		return FS_ENTRY_FILE;
	if (S_ISDIR(mode))
		return FS_ENTRY_DIRECTORY;
	if (S_ISLNK(mode))
		return FS_ENTRY_LINK;
	return FS_ENTRY_OTHER;
}

static int
fs_stat_result(struct fs_info *result, const struct stat *status)
{
	struct fs_info info;

	info.kind = fs_mode_kind(status->st_mode);
	if (info.kind == FS_ENTRY_FILE) {
		if (status->st_size < 0)
			return IO_ERROR_IO;
		info.size = (uint64_t)status->st_size;
	}
	else
		info.size = 0;
	info.modified_time = (int64_t)status->st_mtime;
	*result            = info;
	return 0;
}

static int
fs_stat_info(struct fs_info *result, const char *path, bool follow)
{
	struct stat status;

	if (result == NULL || path == NULL || *path == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	if ((follow ? stat(path, &status) : lstat(path, &status)) != 0)
		return fs_errno_error(errno);
	return fs_stat_result(result, &status);
}

int
fs_get_info(struct fs_info *result, const char *path)
{
	return fs_stat_info(result, path, true);
}

int
fs_get_link_info(struct fs_info *result, const char *path)
{
	return fs_stat_info(result, path, false);
}

int
fs_get_stream_info(struct fs_info *result, FILE *stream)
{
	struct stat status;

	if (result == NULL || stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	int descriptor = fileno(stream);
	if (descriptor < 0 || fstat(descriptor, &status) != 0)
		return fs_errno_error(errno);
	return fs_stat_result(result, &status);
}

int
fs_open(FILE **result, const char *path, const char *mode)
{
	FILE *stream;

	if (result == NULL || path == NULL || *path == '\0' || mode == NULL || *mode == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	stream = fopen(path, mode);
	if (stream == NULL)
		return fs_errno_error(errno);
	*result = stream;
	return 0;
}

struct fs_directory {
	int fd;
};

static int
open_directory(fs_directory_t **result, int parent, const char *name, int flags)
{
	int fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | flags);
	if (fd < 0)
		return fs_errno_error(errno);
	fs_directory_t *directory = malloc(sizeof(*directory));
	if (directory == NULL) {
		(void)close(fd);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	directory->fd = fd;
	*result       = directory;
	return 0;
}

int
fs_directory_open(fs_directory_t **result, const char *root)
{
	return open_directory(result, AT_FDCWD, root, 0);
}

int
fs_directory_child(fs_directory_t **result, fs_directory_t *parent, const char *name, bool create)
{
	if (!path_untrusted_component_valid(name))
		return IO_ERROR_INVALID_ARGUMENT;
	int status = open_directory(result, parent->fd, name, O_NOFOLLOW);
	if (status == IO_ERROR_NOT_FOUND && create) {
		if (mkdirat(parent->fd, name, 0777) && errno != EEXIST)
			return fs_errno_error(errno);
		status = open_directory(result, parent->fd, name, O_NOFOLLOW);
	}
	return status;
}

void
fs_directory_close(fs_directory_t *directory)
{
	(void)close(directory->fd);
	free(directory);
}

int
fs_directory_visit(fs_directory_t *directory, int (*visit)(const char *, void *), void *context)
{
	int fd = openat(directory->fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0)
		return fs_errno_error(errno);
	DIR *entries = fdopendir(fd);
	if (entries == NULL) {
		int status = fs_errno_error(errno);
		(void)close(fd);
		return status;
	}
	int status = 0;
	while (!status) {
		errno                = 0;
		struct dirent *entry = readdir(entries);
		if (entry == NULL) {
			if (errno != 0)
				status = fs_errno_error(errno);
			break;
		}
		if (path_untrusted_component_valid(entry->d_name))
			status = visit(entry->d_name, context);
	}
	if (closedir(entries) && !status)
		status = fs_errno_error(errno);
	return status;
}

static void
file_identity(struct fs_file_identity *identity, const struct stat *info)
{
	if (identity != NULL)
		*identity = (struct fs_file_identity) {(uint64_t)info->st_dev, (uint64_t)info->st_ino};
}

int
fs_directory_info(struct fs_info *info, struct fs_file_identity *identity, fs_directory_t *directory,
    const char *name)
{
	if (!path_untrusted_component_valid(name))
		return IO_ERROR_INVALID_ARGUMENT;
	struct stat native;
	if (fstatat(directory->fd, name, &native, AT_SYMLINK_NOFOLLOW))
		return fs_errno_error(errno);
	int status = fs_stat_result(info, &native);
	if (status == 0)
		file_identity(identity, &native);
	return status;
}

static int
directory_file(FILE **result, struct fs_file_identity *identity, fs_directory_t *directory, const char *name,
    bool create)
{
	if (directory != NULL && !path_untrusted_component_valid(name))
		return IO_ERROR_INVALID_ARGUMENT;
	int flags = O_CLOEXEC | O_NONBLOCK;
	if (directory != NULL)
		flags |= O_NOFOLLOW;
	flags |= create ? O_RDWR | O_CREAT | O_EXCL : O_RDONLY;
	int fd = openat(directory != NULL ? directory->fd : AT_FDCWD, name, flags, 0666);
	if (fd < 0)
		return fs_errno_error(errno);
	struct stat native;
	int         status = 0;
	if (fstat(fd, &native))
		status = fs_errno_error(errno);
	else if (!S_ISREG(native.st_mode))
		status = S_ISDIR(native.st_mode) ? IO_ERROR_IS_DIRECTORY : IO_ERROR_NOT_SUPPORTED;
	else {
		file_identity(identity, &native);
		FILE *stream = fdopen(fd, create ? "w+b" : "rb");
		if (stream != NULL) {
			*result = stream;
			return 0;
		}
		status = fs_errno_error(errno);
		if (create) {
			struct fs_file_identity opened;
			file_identity(&opened, &native);
			(void)fs_directory_remove_file(directory, name, &opened);
		}
	}
	(void)close(fd);
	return status;
}

int
fs_directory_read(FILE **result, struct fs_file_identity *identity, fs_directory_t *directory, const char *name)
{
	return directory_file(result, identity, directory, name, false);
}

int
fs_directory_create_file(FILE **result, struct fs_file_identity *identity, fs_directory_t *directory,
    const char *name)
{
	if (directory == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	return directory_file(result, identity, directory, name, true);
}

int
fs_directory_remove_file(fs_directory_t *directory, const char *name, const struct fs_file_identity *identity)
{
	struct fs_info          info;
	struct fs_file_identity current;
	int                     status = fs_directory_info(&info, &current, directory, name);
	if (status)
		return status;
	if (info.kind != FS_ENTRY_FILE || !fs_file_identity_equal(identity, &current))
		return IO_ERROR_CONFLICT;
	if (unlinkat(directory->fd, name, 0))
		return fs_errno_error(errno);
	return 0;
}

int
fs_directory_move_file(fs_directory_t *directory, const char *source, const char *destination)
{
	if (!path_untrusted_component_valid(source) || !path_untrusted_component_valid(destination))
		return IO_ERROR_INVALID_ARGUMENT;
	struct fs_info info;
	int status = fs_directory_info(&info, NULL, directory, source);
	if (status)
		return status;
	if (info.kind != FS_ENTRY_FILE)
		return IO_ERROR_CONFLICT;
	if (linkat(directory->fd, source, directory->fd, destination, 0))
		return fs_errno_error(errno);
	if (unlinkat(directory->fd, source, 0))
		return fs_errno_error(errno);
	return 0;
}

int64_t
fs_stream_size(FILE *stream)
{
	struct stat status;
	int         descriptor;

	if (stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	descriptor = fileno(stream);
	if (descriptor < 0)
		return fs_errno_error(errno);
	if (fstat(descriptor, &status) != 0)
		return fs_errno_error(errno);
	if (status.st_size < 0)
		return IO_ERROR_IO;
	if ((uintmax_t)status.st_size > INT64_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	return (int64_t)status.st_size;
}

int64_t
fs_stream_position(FILE *stream)
{
	off_t position;

	if (stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	position = ftello(stream);
	if (position < 0)
		return fs_errno_error(errno);
	if ((uintmax_t)position > INT64_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	return (int64_t)position;
}

int
fs_stream_seek(FILE *stream, int64_t offset)
{
	off_t native_offset = (off_t)offset;

	if (stream == NULL || offset < 0)
		return IO_ERROR_INVALID_ARGUMENT;
	if ((int64_t)native_offset != offset)
		return IO_ERROR_OUT_OF_RANGE;
	if (fseeko(stream, native_offset, SEEK_SET) != 0)
		return fs_errno_error(errno);
	return 0;
}

int
fs_stream_truncate(FILE *stream, uint64_t size)
{
	int   descriptor;
	off_t native_size;

	if (stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	native_size = (off_t)size;
	if (native_size < 0 || (uint64_t)native_size != size)
		return IO_ERROR_OUT_OF_RANGE;
	if (fflush(stream) != 0)
		return fs_errno_error(errno);
	descriptor = fileno(stream);
	if (descriptor < 0)
		return fs_errno_error(errno);
	if (ftruncate(descriptor, native_size) != 0)
		return fs_errno_error(errno);
	return 0;
}

static int
fs_time_value(int64_t value, time_t *result)
{
	time_t converted = (time_t)value;
	if ((int64_t)converted != value)
		return IO_ERROR_OUT_OF_RANGE;
	*result = converted;
	return 0;
}

int
fs_set_modified_time(const char *path, int64_t modified_time)
{
	struct timespec times[2] = {{0, UTIME_OMIT}, {0, 0}};

	if (path == NULL || *path == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	int error = fs_time_value(modified_time, &times[1].tv_sec);
	if (error < 0)
		return error;
	if (utimensat(AT_FDCWD, path, times, 0) != 0)
		return fs_errno_error(errno);
	return 0;
}

int
fs_remove_file(const char *path)
{
	if (path == NULL || *path == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	if (unlink(path) == 0)
		return 0;
	int error = errno;
	/* Some systems report EPERM instead of EISDIR for a directory. */
	if (error == EPERM) {
		struct stat status;
		if (lstat(path, &status) == 0 && S_ISDIR(status.st_mode))
			return IO_ERROR_IS_DIRECTORY;
	}
	return fs_errno_error(error);
}

int
fs_remove_directory(const char *path)
{
	if (path == NULL || *path == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	if (rmdir(path) != 0)
		return fs_errno_error(errno);
	return 0;
}

int
fs_rename(const char *source, const char *destination)
{
	if (source == NULL || *source == '\0' || destination == NULL || *destination == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	if (rename(source, destination) != 0)
		return fs_errno_error(errno);
	return 0;
}

int
fs_create_key_temp(char **result, FILE **stream, const char *path)
{
	static const char suffix[] = ".syncterm-XXXXXX";
	if (!result || !stream || !path || !*path)
		return IO_ERROR_INVALID_ARGUMENT;
	size_t n = strlen(path);
	if (n > SIZE_MAX - sizeof(suffix))
		return IO_ERROR_OUT_OF_RANGE;
	char *name = malloc(n + sizeof(suffix));
	if (!name)
		return IO_ERROR_OUT_OF_MEMORY;
	memcpy(name, path, n);
	memcpy(name + n, suffix, sizeof(suffix));
	/* Restrict access at creation. A later chmod cannot revoke open handles. */
	int fd = mkstemp(name);
	FILE *out = fd < 0 ? NULL : fdopen(fd, "wb");
	if (!out) {
		int status = fs_errno_error(errno);
		if (fd >= 0) {
			(void)close(fd);
			(void)unlink(name);
		}
		free(name);
		return status;
	}
	*result = name;
	*stream = out;
	return 0;
}

int
fs_publish_new_file(const char *source, const char *destination)
{
	if (source == NULL || *source == '\0' || destination == NULL || *destination == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	if (link(source, destination) != 0)
		return fs_errno_error(errno);
	return fs_remove_file(source);
}

static int
copy_destination(FILE **output, const char *path, const struct stat *source)
{
	/* Keep the destination intact until we know the two open files differ. */
	int fd = open(path, O_WRONLY | O_CREAT | O_NONBLOCK | O_CLOEXEC, 0666);
	if (fd < 0)
		return fs_errno_error(errno);
	struct stat status;
	int         error;
	if (fstat(fd, &status) != 0)
		error = fs_errno_error(errno);
	else if (!S_ISREG(status.st_mode))
		error = S_ISDIR(status.st_mode) ? IO_ERROR_IS_DIRECTORY : IO_ERROR_NOT_SUPPORTED;
	else if (source->st_dev == status.st_dev && source->st_ino == status.st_ino)
		error = IO_ERROR_INVALID_ARGUMENT;
	else if (ftruncate(fd, 0) != 0)
		error = fs_errno_error(errno);
	else {
		*output = fdopen(fd, "wb");
		if (*output != NULL)
			return 0;
		error = fs_errno_error(errno);
	}
	(void)close(fd);
	return error;
}

int
fs_copy_file(const char *source, const char *destination)
{
	unsigned char buffer[64 * 1024];
	struct stat   source_status;
	FILE         *input  = NULL;
	FILE         *output = NULL;
	int           error  = 0;

	if (source == NULL || *source == '\0' || destination == NULL || *destination == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	error = fs_directory_read(&input, NULL, NULL, source);
	if (error != 0)
		return error;
	if (fstat(fileno(input), &source_status) != 0)
		error = fs_errno_error(errno);
	else
		error = copy_destination(&output, destination, &source_status);
	if (error != 0) {
		(void)fclose(input);
		return error;
	}
	for (;;) {
		size_t count = fread(buffer, 1, sizeof(buffer), input);
		if (count != 0 && fwrite(buffer, 1, count, output) != count) {
			error = fs_errno_error(errno == 0 ? EIO : errno);
			break;
		}
		if (count < sizeof(buffer)) {
			if (ferror(input))
				error = fs_errno_error(errno == 0 ? EIO : errno);
			break;
		}
	}
	if (error == 0 && fflush(output) != 0)
		error = fs_errno_error(errno);
	if (error == 0 && fchmod(fileno(output), source_status.st_mode & 0777) != 0)
		error = fs_errno_error(errno);
	struct timespec times[2] = {{0, UTIME_OMIT}, {source_status.st_mtime, 0}};
	if (error == 0 && futimens(fileno(output), times) != 0)
		error = fs_errno_error(errno);
	if (fclose(output) != 0 && error == 0)
		error = fs_errno_error(errno);
	(void)fclose(input);
	return error;
}

int
fs_create_directory(const char *path)
{
	if (path == NULL || *path == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	if (mkdir(path, 0777) != 0)
		return fs_errno_error(errno);
	return 0;
}

static int
fs_create_or_confirm_directory(const char *path)
{
	struct stat status;

	if (mkdir(path, 0777) == 0)
		return 0;
	if (errno != EEXIST)
		return fs_errno_error(errno);
	if (stat(path, &status) != 0)
		return fs_errno_error(errno);
	return S_ISDIR(status.st_mode) ? 0 : IO_ERROR_NOT_DIRECTORY;
}

int
fs_create_directories(const char *path)
{
	char  *copy;
	size_t length;
	int    error = 0;

	if (path == NULL || *path == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	length = strlen(path);
	copy   = malloc(length + 1);
	if (copy == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	memcpy(copy, path, length + 1);
	while (length > 1 && copy[length - 1] == '/')
		copy[--length] = '\0';
	for (char *current = copy + (copy[0] == '/' ? 1 : 0); *current != '\0'; current++) {
		if (*current != '/')
			continue;
		*current = '\0';
		if (*copy != '\0')
			error = fs_create_or_confirm_directory(copy);
		*current = '/';
		if (error < 0)
			break;
		while (current[1] == '/')
			current++;
	}
	if (error == 0 && strcmp(copy, "/") != 0)
		error = fs_create_or_confirm_directory(copy);
	free(copy);
	return error;
}
