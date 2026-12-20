/* UTF-8 filesystem operations used by SyncTERM. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef SYNCTERM_FILESYSTEM_H_
#define SYNCTERM_FILESYSTEM_H_

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "io_error.h"

enum fs_entry_kind {
	FS_ENTRY_FILE,
	FS_ENTRY_DIRECTORY,
	FS_ENTRY_LINK,
	FS_ENTRY_OTHER,
};

struct fs_info {
	enum fs_entry_kind kind;
	/* Defined for FS_ENTRY_FILE and zero for every other kind. */
	uint64_t size;
	/* Whole seconds from the Unix epoch. */
	int64_t modified_time;
};

/*
 * Paths are UTF-8. Windows uses exact extended-namespace names internally;
 * callers never pass or receive a Windows namespace prefix.
 *
 * Result objects are unchanged on failure. fs_get_info() follows the final
 * link; fs_get_link_info() reports the final link itself. FS_ENTRY_LINK also
 * covers Windows reparse points.
 */
int fs_get_info(struct fs_info *result, const char *path);
/* Space available to the current user on the volume containing this directory. */
int fs_available_bytes(uint64_t *result, const char *directory);
int fs_get_link_info(struct fs_info *result, const char *path);
/* Observe the opened file, including after its path is renamed or replaced. */
int fs_get_stream_info(struct fs_info *result, FILE *stream);
int fs_open(FILE **result, const char *path, const char *mode);

/* Returns a byte size or a negative IO_ERROR_* value without seeking. */
int64_t fs_stream_size(FILE *stream);
int64_t fs_stream_position(FILE *stream);
int     fs_stream_seek(FILE *stream, int64_t offset);
int     fs_stream_truncate(FILE *stream, uint64_t size);
int     fs_set_modified_time(const char *path, int64_t modified_time);

int fs_remove_file(const char *path);
int fs_remove_directory(const char *path);
/* Create an exclusive sibling file. The caller owns its path and stream
 * and must rename or remove the file when finished. */
int fs_create_sibling_temp(char **result, FILE **stream, const char *path);
/* As above, with mode 0600 from creation on POSIX. On Windows use only
 * for ciphertext or an empty file until the key writer sets its private ACL. */
int fs_create_key_temp(char **result, FILE **stream, const char *path);
/* Replaces an existing non-directory destination; never copies volumes. */
int fs_rename(const char *source, const char *destination);
/* Publish a completed sibling temporary file only if destination is absent. */
int fs_publish_new_file(const char *source, const char *destination);
/*
 * Atomically replaces path after completely writing and closing a sibling
 * temporary file. The previous path remains intact on every pre-rename
 * failure. A NULL data pointer is valid only when size is zero.
 */
int fs_replace_file(const char *path, const void *data, size_t size);
/* The writer returns zero on success or an IO_ERROR. The stream is borrowed.
 * A failed write or close leaves the destination intact. */
int fs_replace_file_with(const char *path, int (*write_file)(FILE *, void *), void *context);
/* Overwrites destination and preserves permission mode and modified time. */
int fs_copy_file(const char *source, const char *destination);
/* Single creation reports IO_ERROR_ALREADY_EXISTS. */
int fs_create_directory(const char *path);
/* Existing directory components, including the final one, are successful. */
int fs_create_directories(const char *path);
/* Creates the parent hierarchy of a file path. */
int fs_create_parent_directories(const char *path);

#endif
