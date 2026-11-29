/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "lod_assets.h"
#include "path.h"

struct lod_entry {
	char     name[9];
	uint32_t offset;
	unsigned stored, size, checksum, width, height;
	bool     packed;
	uint8_t *data;
};

FILE *
lod_asset_open(const struct lod_assets *a, const char *name)
{
	char *path;
	FILE *file = NULL;
	if (a->directory && !path_join_alloc(&path, a->directory, name)) {
		fs_open(&file, path, "rb");
		free(path);
	}
	return file;
}

static void
open_library(struct lod_library *lib, FILE *file, bool ansi)
{
	lib->file = file;
	uint8_t  raw[24];
	unsigned stride = ansi ? 19 : 24;
	if (!file || fread(raw, 1, stride, file) != stride || memcmp(raw, "\006HEADER", 7))
		return;
	int64_t  end   = fs_stream_size(file);
	unsigned count = lod_word(raw + 13);
	if (count < 2 || count > 4096 || end < (int64_t)count * stride)
		return;
	lib->entries = calloc(count - 1, sizeof(*lib->entries));
	if (!lib->entries)
		return;
	for (unsigned i = 1; i < count && fread(raw, 1, stride, file) == stride; ++i) {
		struct lod_entry *e = &lib->entries[lib->count];
		if (!lod_name(e->name, raw))
			continue;
		e->offset   = lod_word(raw + 9) | (uint32_t)lod_word(raw + 11) << 16;
		e->stored   = lod_word(raw + 13);
		e->size     = lod_word(raw + 15);
		e->checksum = lod_word(raw + 17);
		e->packed   = ansi || raw[19];
		if (!e->size || !e->stored || e->offset < count * stride || (int64_t)e->offset + e->stored > end)
			continue;
		if (!ansi) {
			e->width  = lod_word(raw + 20);
			e->height = lod_word(raw + 22);
			if (!e->width || !e->height || ((e->width + 3u) & ~3u) * e->height != e->size)
				continue;
		}
		++lib->count;
	}
}

void
lod_assets_open(struct lod_assets *a, const char *directory)
{
	static const char *const images[] = {"BMPUSER.RES", "BMPSTD.RES", "BMPBIG.RES", "BMPBIG1.RES",
	    "BMPBIG2.RES"};
	a->directory = directory;
	if (directory)
		(void)fs_create_directories(directory);
	for (size_t i = 0; i < 5; ++i)
		open_library(&a->images[i], lod_asset_open(a, images[i]), false);
	open_library(&a->ansi, lod_asset_open(a, "ANSI.DEF"), true);
	FILE *pal = lod_asset_open(a, "LODVGA.PAL");
	if (pal) {
		uint8_t  b[4];
		unsigned count = fread(b, 1, 2, pal) == 2 ? lod_word(b) : 0;
		for (unsigned i = 0; i < count && i < 256 && fread(b, 1, 4, pal) == 4; ++i) {
			for (unsigned j = 0; j < 3; ++j)
				b[j] = (b[j] & 252) | (b[j] >> 6);
			a->palette[i] = (uint32_t)b[2] << 16 | (uint32_t)b[1] << 8 | b[0];
		}
		fclose(pal);
	}
}

static struct lod_entry *
lookup(struct lod_library *lib, const char *name, bool ansi, unsigned checksum)
{
	for (size_t i = 0; i < lib->count; ++i) {
		struct lod_entry *e = &lib->entries[i];
		if (strcmp(e->name, name) || (ansi && checksum != e->checksum))
			continue;
		if (e->data)
			return e;
		uint8_t *src = malloc(e->stored), *dst = malloc(e->size);
		bool     ok = src && dst && !fs_stream_seek(lib->file, e->offset)
		          && fread(src, 1, e->stored, lib->file) == e->stored;
		if (ok && e->packed)
			ok = lod_unpack(src, e->stored, dst, e->size);
		else if (ok) {
			ok = e->stored == e->size;
			if (ok)
				memcpy(dst, src, e->size);
		}
		free(src);
		unsigned sum = 0;
		if (ok) {
			for (size_t j = 0; j < e->size; ++j) {
				sum += dst[j];
				if (ansi)
					dst[j] -= 5;
			}
			ok = (!ansi && !e->checksum) || (sum & 65535) == e->checksum;
		}
		if (!ok) {
			free(dst);
			return NULL;
		}
		e->data = dst;
		return e;
	}
	return NULL;
}

struct lod_sprite
lod_sprite(struct lod_assets *a, const char *name)
{
	for (size_t i = 0; i < 5; ++i) {
		struct lod_entry *e = lookup(&a->images[i], name, false, 0);
		if (e)
			return (struct lod_sprite) {e->data, e->width, e->height};
	}
	return (struct lod_sprite) {0};
}

const uint8_t *
lod_ansi(struct lod_assets *a, const char *name, unsigned check, size_t *size)
{
	struct lod_entry *e = lookup(&a->ansi, name, true, check);
	if (e)
		*size = e->size;
	return e ? e->data : NULL;
}

void
lod_assets_close(struct lod_assets *a)
{
	for (unsigned i = 0; i < 6; ++i) {
		struct lod_library *lib = i == 5 ? &a->ansi : &a->images[i];
		for (size_t j = 0; j < lib->count; ++j)
			free(lib->entries[j].data);
		free(lib->entries);
		if (lib->file)
			fclose(lib->file);
	}
}
