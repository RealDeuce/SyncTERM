/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_LOD_ASSETS_H
#define ST_LOD_ASSETS_H
#include <stdio.h>

#include "lod.h"

struct lod_library {
	FILE             *file;
	const uint8_t    *bytes;
	struct lod_entry *entries;
	size_t            count;
};

struct lod_assets {
	const char        *directory;
	/* Local libraries precede stock libraries in resource lookup order. */
	struct lod_library images[9], ansi[2];
	uint32_t           palette[256];
};

struct lod_sprite {
	const uint8_t *pixels; /* bottom-up, four-byte aligned rows */
	unsigned       width, height;
};

void              lod_assets_open(struct lod_assets *, const char *);
void              lod_assets_close(struct lod_assets *);
FILE             *lod_asset_open(const struct lod_assets *, const char *file);
struct lod_sprite lod_sprite(struct lod_assets *, const char *name);
const uint8_t    *lod_ansi(struct lod_assets *, const char *, unsigned, size_t *);
#endif
