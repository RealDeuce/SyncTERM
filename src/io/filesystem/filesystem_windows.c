/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <windows.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "filesystem.h"
#include "filesystem_directory_internal.h"
#include "io_error.h"
#include "path.h"
#include "path_windows.h"
#include "st_windows_utf.h"

static int
fs_windows_error(DWORD error)
{
	return io_error_from_windows(error);
}

static int
fs_errno_error(int error)
{
	return io_error_from_errno(error);
}

static int
fs_utf8_to_wide(const char *source, wchar_t **result)
{
	return st_windows_utf8_to_utf16(result, source);
}

static int
fs_windows_path(const char *path, wchar_t **result)
{
	return path_windows_extended(result, path);
}

int
fs_available_bytes(uint64_t *result, const char *directory)
{
	if (!result || !directory || !*directory)
		return IO_ERROR_INVALID_ARGUMENT;
	wchar_t *path;
	int      status = fs_windows_path(directory, &path);
	if (status)
		return status;
	ULARGE_INTEGER available;
	if (GetDiskFreeSpaceExW(path, &available, NULL, NULL))
		*result = available.QuadPart;
	else
		status = fs_windows_error(GetLastError());
	free(path);
	return status;
}

static int64_t
fs_filetime_seconds(FILETIME value)
{
	const uint64_t epoch            = UINT64_C(116444736000000000);
	const uint64_t ticks_per_second = UINT64_C(10000000);
	ULARGE_INTEGER ticks;

	ticks.LowPart  = value.dwLowDateTime;
	ticks.HighPart = value.dwHighDateTime;
	if (ticks.QuadPart >= epoch)
		return (int64_t)((ticks.QuadPart - epoch) / ticks_per_second);
	uint64_t difference = epoch - ticks.QuadPart;
	return -(int64_t)((difference + ticks_per_second - 1) / ticks_per_second);
}

static int
fs_seconds_filetime(int64_t value, FILETIME *result)
{
	const uint64_t epoch            = UINT64_C(116444736000000000);
	const uint64_t ticks_per_second = UINT64_C(10000000);
	uint64_t       ticks;

	if (value >= 0) {
		uint64_t positive = (uint64_t)value;
		if (positive > (UINT64_MAX - epoch) / ticks_per_second)
			return IO_ERROR_OUT_OF_RANGE;
		ticks = epoch + positive * ticks_per_second;
	}
	else {
		uint64_t magnitude = (uint64_t)(-(value + 1)) + 1;
		if (magnitude > epoch / ticks_per_second)
			return IO_ERROR_OUT_OF_RANGE;
		ticks = epoch - magnitude * ticks_per_second;
	}
	ULARGE_INTEGER converted;
	converted.QuadPart     = ticks;
	result->dwLowDateTime  = converted.LowPart;
	result->dwHighDateTime = converted.HighPart;
	return 0;
}

static void
fs_windows_info(struct fs_info *result, DWORD attributes, DWORD size_high, DWORD size_low, FILETIME modified_time,
    DWORD file_type)
{
	if (file_type != FILE_TYPE_DISK)
		result->kind = FS_ENTRY_OTHER;
	else if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
		result->kind = FS_ENTRY_DIRECTORY;
	else
		result->kind = FS_ENTRY_FILE;
	result->size          = result->kind == FS_ENTRY_FILE ? ((uint64_t)size_high << 32) | size_low : 0;
	result->modified_time = fs_filetime_seconds(modified_time);
}

static int
fs_handle_info(struct fs_info *result, HANDLE handle)
{
	BY_HANDLE_FILE_INFORMATION native;
	if (!GetFileInformationByHandle(handle, &native))
		return fs_windows_error(GetLastError());
	SetLastError(NO_ERROR);
	DWORD type = GetFileType(handle);
	if (type == FILE_TYPE_UNKNOWN && GetLastError() != NO_ERROR)
		return fs_windows_error(GetLastError());
	fs_windows_info(result, native.dwFileAttributes, native.nFileSizeHigh, native.nFileSizeLow,
	    native.ftLastWriteTime, type);
	return 0;
}

int
fs_get_info(struct fs_info *result, const char *path)
{
	wchar_t *wide;
	if (result == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	int error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	HANDLE handle =
	    CreateFileW(wide, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
		OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	free(wide);
	if (handle == INVALID_HANDLE_VALUE)
		return fs_windows_error(GetLastError());
	error = fs_handle_info(result, handle);
	CloseHandle(handle);
	return error;
}

int
fs_get_stream_info(struct fs_info *result, FILE *stream)
{
	if (result == NULL || stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	int descriptor = _fileno(stream);
	if (descriptor < 0)
		return fs_errno_error(errno);
	intptr_t handle = _get_osfhandle(descriptor);
	if (handle == -1)
		return fs_errno_error(errno);
	return fs_handle_info(result, (HANDLE)handle);
}

int
fs_get_link_info(struct fs_info *result, const char *path)
{
	wchar_t                  *wide;
	WIN32_FILE_ATTRIBUTE_DATA native;
	struct fs_info            info;
	int                       error;

	if (result == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &native)) {
		error = fs_windows_error(GetLastError());
		free(wide);
		return error;
	}
	free(wide);
	if ((native.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
		info.kind          = FS_ENTRY_LINK;
		info.size          = 0;
		info.modified_time = fs_filetime_seconds(native.ftLastWriteTime);
	}
	else
		fs_windows_info(&info, native.dwFileAttributes, native.nFileSizeHigh, native.nFileSizeLow,
		    native.ftLastWriteTime, FILE_TYPE_DISK);
	*result = info;
	return 0;
}

int
fs_open(FILE **result, const char *path, const char *mode)
{
	wchar_t *wide_path;
	wchar_t *wide_mode;
	FILE    *stream;
	int      error;

	if (result == NULL || mode == NULL || *mode == '\0')
		return IO_ERROR_INVALID_ARGUMENT;
	error = fs_windows_path(path, &wide_path);
	if (error < 0)
		return error;
	error = fs_utf8_to_wide(mode, &wide_mode);
	if (error < 0) {
		free(wide_path);
		return error;
	}
	stream = _wfopen(wide_path, wide_mode);
	free(wide_mode);
	free(wide_path);
	if (stream == NULL)
		return fs_errno_error(errno);
	*result = stream;
	return 0;
}

int64_t
fs_stream_size(FILE *stream)
{
	if (stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	int descriptor = _fileno(stream);
	if (descriptor < 0)
		return fs_errno_error(errno);
	__int64 size = _filelengthi64(descriptor);
	if (size < 0)
		return fs_errno_error(errno);
	return (int64_t)size;
}

int64_t
fs_stream_position(FILE *stream)
{
	__int64 position;

	if (stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	position = _ftelli64(stream);
	if (position < 0)
		return fs_errno_error(errno);
	return (int64_t)position;
}

int
fs_stream_seek(FILE *stream, int64_t offset)
{
	if (stream == NULL || offset < 0)
		return IO_ERROR_INVALID_ARGUMENT;
	if (_fseeki64(stream, (__int64)offset, SEEK_SET) != 0)
		return fs_errno_error(errno);
	return 0;
}

int
fs_stream_truncate(FILE *stream, uint64_t size)
{
	if (stream == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (size > INT64_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	if (fflush(stream) != 0)
		return fs_errno_error(errno);
	int descriptor = _fileno(stream);
	if (descriptor < 0)
		return fs_errno_error(errno);
	errno_t error = _chsize_s(descriptor, (__int64)size);
	return error == 0 ? 0 : fs_errno_error(error);
}

int
fs_set_modified_time(const char *path, int64_t modified_time)
{
	wchar_t *wide;
	FILETIME native_time;
	int      error = fs_seconds_filetime(modified_time, &native_time);
	if (error < 0)
		return error;
	error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	HANDLE handle =
	    CreateFileW(wide, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
		OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	free(wide);
	if (handle == INVALID_HANDLE_VALUE)
		return fs_windows_error(GetLastError());
	if (!SetFileTime(handle, NULL, NULL, &native_time))
		error = fs_windows_error(GetLastError());
	else
		error = 0;
	CloseHandle(handle);
	return error;
}

int
fs_remove_file(const char *path)
{
	wchar_t *wide;
	int      error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	DWORD attributes = GetFileAttributesW(wide);
	if (attributes == INVALID_FILE_ATTRIBUTES) {
		error = fs_windows_error(GetLastError());
		free(wide);
		return error;
	}
	if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
		free(wide);
		return IO_ERROR_IS_DIRECTORY;
	}
	if (!DeleteFileW(wide))
		error = fs_windows_error(GetLastError());
	else
		error = 0;
	free(wide);
	return error;
}

int
fs_remove_directory(const char *path)
{
	wchar_t *wide;
	int      error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	DWORD attributes = GetFileAttributesW(wide);
	if (attributes == INVALID_FILE_ATTRIBUTES) {
		error = fs_windows_error(GetLastError());
		free(wide);
		return error;
	}
	if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
		free(wide);
		return IO_ERROR_NOT_DIRECTORY;
	}
	if (!RemoveDirectoryW(wide))
		error = fs_windows_error(GetLastError());
	else
		error = 0;
	free(wide);
	return error;
}

static int
move_file(const char *source, const char *destination, DWORD flags)
{
	wchar_t *wide_source;
	wchar_t *wide_destination;
	int      error = fs_windows_path(source, &wide_source);
	if (error < 0)
		return error;
	error = fs_windows_path(destination, &wide_destination);
	if (error < 0) {
		free(wide_source);
		return error;
	}
	if (!MoveFileExW(wide_source, wide_destination, flags))
		error = fs_windows_error(GetLastError());
	else
		error = 0;
	free(wide_destination);
	free(wide_source);
	return error;
}

int
fs_rename(const char *source, const char *destination)
{
	return move_file(source, destination, MOVEFILE_REPLACE_EXISTING);
}

int
fs_create_key_temp(char **result, FILE **stream, const char *path)
{
	return fs_create_sibling_temp(result, stream, path);
}

int
fs_publish_new_file(const char *source, const char *destination)
{
	return move_file(source, destination, 0);
}

int
fs_copy_file(const char *source, const char *destination)
{
	wchar_t *wide_source;
	wchar_t *wide_destination;
	int      error = fs_windows_path(source, &wide_source);
	if (error < 0)
		return error;
	error = fs_windows_path(destination, &wide_destination);
	if (error < 0) {
		free(wide_source);
		return error;
	}
	HANDLE source_handle =
	    CreateFileW(wide_source, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	if (source_handle == INVALID_HANDLE_VALUE) {
		error = fs_windows_error(GetLastError());
		free(wide_destination);
		free(wide_source);
		return error;
	}
	HANDLE destination_handle = CreateFileW(wide_destination, FILE_READ_ATTRIBUTES,
	    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
	    FILE_FLAG_BACKUP_SEMANTICS, NULL);
	if (destination_handle != INVALID_HANDLE_VALUE) {
		BY_HANDLE_FILE_INFORMATION source_info;
		BY_HANDLE_FILE_INFORMATION destination_info;
		if (!GetFileInformationByHandle(source_handle, &source_info)
		    || !GetFileInformationByHandle(destination_handle, &destination_info))
			error = fs_windows_error(GetLastError());
		else if (source_info.dwVolumeSerialNumber == destination_info.dwVolumeSerialNumber
		         && source_info.nFileIndexHigh == destination_info.nFileIndexHigh
		         && source_info.nFileIndexLow == destination_info.nFileIndexLow)
			error = IO_ERROR_INVALID_ARGUMENT;
		CloseHandle(destination_handle);
	}
	else {
		DWORD native_error = GetLastError();
		if (native_error != ERROR_FILE_NOT_FOUND && native_error != ERROR_PATH_NOT_FOUND)
			error = fs_windows_error(native_error);
	}
	CloseHandle(source_handle);
	if (error < 0) {
		free(wide_destination);
		free(wide_source);
		return error;
	}
	if (!CopyFileW(wide_source, wide_destination, FALSE))
		error = fs_windows_error(GetLastError());
	else
		error = 0;
	free(wide_destination);
	free(wide_source);
	return error;
}

int
fs_create_directory(const char *path)
{
	wchar_t *wide;
	int      error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	if (!CreateDirectoryW(wide, NULL))
		error = fs_windows_error(GetLastError());
	else
		error = 0;
	free(wide);
	return error;
}

static size_t
fs_windows_root_length(const wchar_t *path)
{
	if (wcsncmp(path, L"\\\\?\\UNC\\", 8) == 0) {
		size_t position = 8;
		while (path[position] != L'\0' && path[position] != L'\\')
			position++;
		if (path[position] == L'\0')
			return 0;
		position++;
		while (path[position] != L'\0' && path[position] != L'\\')
			position++;
		return path[position] == L'\\' ? position + 1 : position;
	}
	if (wcsncmp(path, L"\\\\?\\", 4) == 0 && path[5] == L':' && path[6] == L'\\')
		return 7;
	return 0;
}

static int
fs_create_or_confirm_directory(wchar_t *path)
{
	if (CreateDirectoryW(path, NULL))
		return 0;
	DWORD error = GetLastError();
	if (error != ERROR_ALREADY_EXISTS)
		return fs_windows_error(error);
	DWORD attributes = GetFileAttributesW(path);
	if (attributes == INVALID_FILE_ATTRIBUTES)
		return fs_windows_error(GetLastError());
	return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? 0 : IO_ERROR_NOT_DIRECTORY;
}

int
fs_create_directories(const char *path)
{
	wchar_t *wide;
	int      error = fs_windows_path(path, &wide);
	if (error < 0)
		return error;
	size_t root = fs_windows_root_length(wide);
	if (root == 0) {
		free(wide);
		return IO_ERROR_INVALID_ARGUMENT;
	}
	size_t length = wcslen(wide);
	while (length > root && wide[length - 1] == L'\\')
		wide[--length] = L'\0';
	/* A volume/share root cannot be created. In particular, Windows may
	 * reject CreateDirectory(root) without reporting ALREADY_EXISTS. */
	if (length == root) {
		DWORD attributes = GetFileAttributesW(wide);
		if (attributes == INVALID_FILE_ATTRIBUTES)
			error = fs_windows_error(GetLastError());
		else
			error = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? 0 : IO_ERROR_NOT_DIRECTORY;
		free(wide);
		return error;
	}
	for (wchar_t *current = wide + root; *current != L'\0'; current++) {
		if (*current != L'\\')
			continue;
		*current = L'\0';
		error    = fs_create_or_confirm_directory(wide);
		*current = L'\\';
		if (error < 0)
			break;
	}
	if (error == 0)
		error = fs_create_or_confirm_directory(wide);
	free(wide);
	return error;
}

/* Retain the ancestors while a descendant is open. Directory handles deny
 * sharing for delete and write so a checked directory cannot be moved or
 * converted to a reparse point while we resolve its children. */
struct fs_directory {
	HANDLE handle;
	wchar_t *path;
	fs_directory_t *parent;
	size_t references;
};

static int
directory_child_path(wchar_t **result, fs_directory_t *directory, const char *name)
{
	if (!path_untrusted_component_valid(name) || strpbrk(name, ":*?\"<>|") != NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	wchar_t *wide;
	int status = fs_utf8_to_wide(name, &wide);
	if (status)
		return status;
	size_t   base = wcslen(directory->path), length = wcslen(wide);
	wchar_t *path = malloc((base + length + 2) * sizeof(*path));
	if (path == NULL) {
		free(wide);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	memcpy(path, directory->path, base * sizeof(*path));
	if (base && path[base - 1] != L'\\')
		path[base++] = L'\\';
	memcpy(path + base, wide, (length + 1) * sizeof(*path));
	free(wide);
	*result = path;
	return 0;
}

static int
open_directory(fs_directory_t **result, fs_directory_t *parent, wchar_t *path)
{
	DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
	if (parent != NULL)
		flags |= FILE_FLAG_OPEN_REPARSE_POINT;
	HANDLE handle = CreateFileW(path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL,
	    OPEN_EXISTING, flags, NULL);
	if (handle == INVALID_HANDLE_VALUE)
		return fs_windows_error(GetLastError());

	BY_HANDLE_FILE_INFORMATION info;
	int                        status = 0;
	if (!GetFileInformationByHandle(handle, &info))
		status = fs_windows_error(GetLastError());
	else if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
		status = IO_ERROR_PERMISSION_DENIED;
	else if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
		status = IO_ERROR_NOT_DIRECTORY;
	if (status) {
		CloseHandle(handle);
		return status;
	}

	fs_directory_t *directory = malloc(sizeof(*directory));
	if (directory == NULL) {
		CloseHandle(handle);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	*directory = (fs_directory_t) {handle, path, parent, 1};
	if (parent != NULL)
		++parent->references;
	*result = directory;
	return 0;
}

int
fs_directory_open(fs_directory_t **result, const char *root)
{
	wchar_t *path;
	int      status = fs_windows_path(root, &path);
	if (status)
		return status;
	fs_directory_t *directory;
	status = open_directory(&directory, NULL, path);
	if (status) {
		free(path);
		return status;
	}
	/* Use the resolved root pathname for descendants even if the configured
	 * root was reached through a user-configured junction or symlink. */
	DWORD capacity = GetFinalPathNameByHandleW(directory->handle, NULL, 0, FILE_NAME_NORMALIZED);
	if (capacity == 0)
		status = fs_windows_error(GetLastError());
	else {
		wchar_t *resolved = calloc(capacity, sizeof(*resolved));
		if (resolved == NULL)
			status = IO_ERROR_OUT_OF_MEMORY;
		else {
			DWORD length =
			    GetFinalPathNameByHandleW(directory->handle, resolved, capacity, FILE_NAME_NORMALIZED);
			if (length == 0)
				status = fs_windows_error(GetLastError());
			else if (length >= capacity)
				status = IO_ERROR_OUT_OF_RANGE;
			if (status)
				free(resolved);
			else {
				free(directory->path);
				directory->path = resolved;
			}
		}
	}
	if (status)
		fs_directory_close(directory);
	else
		*result = directory;
	return status;
}

int
fs_directory_child(fs_directory_t **result, fs_directory_t *parent, const char *name, bool create)
{
	wchar_t *path;
	int      status = directory_child_path(&path, parent, name);
	if (status)
		return status;
	status = open_directory(result, parent, path);
	if (create && status == IO_ERROR_NOT_FOUND) {
		if (!CreateDirectoryW(path, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
			status = fs_windows_error(GetLastError());
		else
			status = open_directory(result, parent, path);
	}
	if (status)
		free(path);
	return status;
}

void
fs_directory_close(fs_directory_t *directory)
{
	while (directory != NULL && --directory->references == 0) {
		fs_directory_t *parent = directory->parent;
		CloseHandle(directory->handle);
		free(directory->path);
		free(directory);
		directory = parent;
	}
}

int
fs_directory_visit(fs_directory_t *directory, int (*visit)(const char *, void *), void *context)
{
	size_t   length  = wcslen(directory->path);
	wchar_t *pattern = malloc((length + 3) * sizeof(*pattern));
	if (pattern == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	memcpy(pattern, directory->path, length * sizeof(*pattern));
	if (length && pattern[length - 1] != L'\\')
		pattern[length++] = L'\\';
	pattern[length++] = L'*';
	pattern[length]   = 0;
	WIN32_FIND_DATAW info;
	HANDLE           entries = FindFirstFileW(pattern, &info);
	free(pattern);
	if (entries == INVALID_HANDLE_VALUE) {
		DWORD failure = GetLastError();
		return failure == ERROR_FILE_NOT_FOUND ? 0 : fs_windows_error(failure);
	}
	int status = 0;
	do {
		char *name;
		status = st_windows_utf16_to_utf8(&name, info.cFileName);
		if (status == IO_ERROR_INVALID_ENCODING)
			status = 0;
		else if (!status) {
			if (path_untrusted_component_valid(name))
				status = visit(name, context);
			free(name);
		}
		if (status)
			break;
		if (!FindNextFileW(entries, &info)) {
			DWORD failure = GetLastError();
			if (failure != ERROR_NO_MORE_FILES)
				status = fs_windows_error(failure);
			break;
		}
	} while (true);
	FindClose(entries);
	return status;
}

static int
directory_file_info(struct fs_info *result, struct fs_file_identity *identity, HANDLE handle)
{
	BY_HANDLE_FILE_INFORMATION info;
	if (!GetFileInformationByHandle(handle, &info))
		return fs_windows_error(GetLastError());
	fs_windows_info(result, info.dwFileAttributes, info.nFileSizeHigh, info.nFileSizeLow, info.ftLastWriteTime,
	    GetFileType(handle));
	if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
		result->kind = FS_ENTRY_LINK;
		result->size = 0;
	}
	if (identity != NULL)
		*identity = (struct fs_file_identity) {info.dwVolumeSerialNumber,
		    ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow};
	return 0;
}

static int
open_child_file(HANDLE *result, fs_directory_t *directory, const char *name, DWORD access, DWORD share,
    DWORD disposition)
{
	wchar_t *path;
	int      status =
	    directory != NULL ? directory_child_path(&path, directory, name) : fs_windows_path(name, &path);
	if (status)
		return status;
	DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
	if (directory != NULL)
		flags |= FILE_FLAG_OPEN_REPARSE_POINT;
	HANDLE handle = CreateFileW(path, access, share, NULL, disposition, flags, NULL);
	free(path);
	if (handle == INVALID_HANDLE_VALUE)
		return fs_windows_error(GetLastError());
	*result = handle;
	return 0;
}

int
fs_directory_info(struct fs_info *info, struct fs_file_identity *identity, fs_directory_t *directory,
    const char *name)
{
	HANDLE handle;
	int    status = open_child_file(&handle, directory, name, FILE_READ_ATTRIBUTES,
	    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
	if (!status) {
		status = directory_file_info(info, identity, handle);
		CloseHandle(handle);
	}
	return status;
}

static int
directory_file(FILE **result, struct fs_file_identity *identity, fs_directory_t *directory, const char *name,
    bool create)
{
	HANDLE handle;
	DWORD  access  = create ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
	DWORD  sharing = create ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
	int    status =
	    open_child_file(&handle, directory, name, access, sharing, create ? CREATE_NEW : OPEN_EXISTING);
	if (status)
		return status;
	struct fs_info          info = {.kind = FS_ENTRY_OTHER};
	struct fs_file_identity opened;
	status = directory_file_info(&info, &opened, handle);
	if (!status && info.kind != FS_ENTRY_FILE)
		status = info.kind == FS_ENTRY_DIRECTORY ? IO_ERROR_IS_DIRECTORY : IO_ERROR_PERMISSION_DENIED;
	int descriptor = -1;
	if (!status) {
		descriptor = _open_osfhandle((intptr_t)handle, _O_BINARY | (create ? _O_RDWR : _O_RDONLY));
		if (descriptor < 0)
			status = fs_errno_error(errno);
	}
	if (!status) {
		FILE *stream = _fdopen(descriptor, create ? "w+b" : "rb");
		if (stream != NULL) {
			if (identity != NULL)
				*identity = opened;
			*result = stream;
			return 0;
		}
		status = fs_errno_error(errno);
	}
	if (descriptor >= 0)
		_close(descriptor);
	else
		CloseHandle(handle);
	if (create && info.kind == FS_ENTRY_FILE)
		(void)fs_directory_remove_file(directory, name, &opened);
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
	HANDLE handle;
	int    status = open_child_file(&handle, directory, name, DELETE | FILE_READ_ATTRIBUTES,
	    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
	if (status)
		return status;
	struct fs_info          info;
	struct fs_file_identity current;
	status = directory_file_info(&info, &current, handle);
	if (!status) {
		if (info.kind != FS_ENTRY_FILE || !fs_file_identity_equal(identity, &current))
			status = IO_ERROR_CONFLICT;
		else {
			FILE_DISPOSITION_INFO remove = {.DeleteFile = TRUE};
			if (!SetFileInformationByHandle(handle, FileDispositionInfo, &remove, sizeof(remove)))
				status = fs_windows_error(GetLastError());
		}
	}
	CloseHandle(handle);
	return status;
}

int
fs_directory_move_file(fs_directory_t *directory, const char *source, const char *destination)
{
	wchar_t *from = NULL, *to = NULL;
	struct fs_info info;
	int status = fs_directory_info(&info, NULL, directory, source);
	if (!status && info.kind != FS_ENTRY_FILE)
		status = IO_ERROR_CONFLICT;
	if (!status)
		status = directory_child_path(&from, directory, source);
	if (!status)
		status = directory_child_path(&to, directory, destination);
	if (!status && !MoveFileExW(from, to, 0))
		status = fs_windows_error(GetLastError());
	free(from);
	free(to);
	return status;
}
