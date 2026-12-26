/* Internal operations on single children of an open directory. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */

#ifndef SYNCTERM_FILESYSTEM_DIRECTORY_INTERNAL_H_
#define SYNCTERM_FILESYSTEM_DIRECTORY_INTERNAL_H_

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "filesystem.h"

typedef struct fs_directory fs_directory_t;

struct fs_file_identity {
	uint64_t volume;
	uint64_t file;
};

/* Only the host-configured root may resolve through links. Children are
 * opened without following links and retain any required native ancestry. */
int  fs_directory_open(fs_directory_t **result, const char *root);
int  fs_directory_child(fs_directory_t **result, fs_directory_t *parent, const char *name, bool create);
void fs_directory_close(fs_directory_t *directory);

int fs_directory_visit(fs_directory_t *directory, int (*visit)(const char *, void *), void *context);
int fs_directory_info(struct fs_info *info, struct fs_file_identity *identity, fs_directory_t *directory,
    const char *name);
/* With no directory, name is a trusted, user-picked pathname. */
int fs_directory_read(FILE **result, struct fs_file_identity *identity, fs_directory_t *directory,
    const char *name);
/* Creation requires a parent for identity-checked failure cleanup. */
int fs_directory_create_file(FILE **result, struct fs_file_identity *identity, fs_directory_t *directory,
    const char *name);
/* Only remove the regular directory entry we inspected or created. */
int fs_directory_remove_file(fs_directory_t *directory, const char *name, const struct fs_file_identity *identity);

/* Publish a sibling regular file exclusively. */
int fs_directory_move_file(fs_directory_t *directory, const char *source, const char *destination);

static inline bool
fs_file_identity_equal(const struct fs_file_identity *left, const struct fs_file_identity *right)
{
	return left->volume == right->volume && left->file == right->file;
}

#endif
