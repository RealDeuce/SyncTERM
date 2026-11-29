/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "lod_assets.h"
#include "lod_stock.h"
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

static bool
directory_entry(struct lod_library *lib, uint8_t *raw, unsigned index, unsigned stride)
{
	if (lib->file)
		return fread(raw, 1, stride, lib->file) == stride;
	memcpy(raw, lib->bytes + index * stride, stride);
	return true;
}

static void
open_library(struct lod_library *lib, FILE *file, const struct lod_resource *stock, bool ansi)
{
	lib->file = file;
	lib->bytes = stock ? stock->bytes : NULL;
	uint8_t  raw[24];
	unsigned stride = ansi ? 19 : 24;
	int64_t  end = stock ? (int64_t)stock->size : file ? fs_stream_size(file) : 0;
	if (end < stride || !directory_entry(lib, raw, 0, stride) || memcmp(raw, "\006HEADER", 7))
		return;
	unsigned count = lod_word(raw + 13);
	if (count < 2 || count > 4096 || end < (int64_t)count * stride)
		return;
	lib->entries = calloc(count - 1, sizeof(*lib->entries));
	if (!lib->entries)
		return;
	for (unsigned i = 1; i < count && directory_entry(lib, raw, i, stride); ++i) {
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

static uint32_t
palette_color(const uint8_t bgr[4])
{
	uint32_t rgb = 0;
	for (unsigned i = 0; i < 3; ++i)
		rgb |= (uint32_t)((bgr[i] & 252) | (bgr[i] >> 6)) << (8 * i);
	return rgb;
}

void
lod_assets_open(struct lod_assets *a, const char *directory)
{
	static const struct {
		const char *name;
		const struct lod_resource *stock;
	} images[] = {
		{"BMPSTD.RES", &lod_BMPSTD_RES}, {"BMPBIG.RES", &lod_BMPBIG_RES},
		{"BMPBIG1.RES", &lod_BMPBIG1_RES}, {"BMPBIG2.RES", &lod_BMPBIG2_RES}
	};
	const size_t count = sizeof(images) / sizeof(images[0]);
	a->directory = directory;
	if (directory)
		(void)fs_create_directories(directory);
	open_library(&a->images[0], lod_asset_open(a, "BMPUSER.RES"), NULL, false);
	for (size_t i = 0; i < count; ++i) {
		open_library(&a->images[1 + i], lod_asset_open(a, images[i].name), NULL, false);
		open_library(&a->images[1 + count + i], NULL, images[i].stock, false);
	}
	open_library(&a->ansi[0], lod_asset_open(a, "ANSI.DEF"), NULL, true);
	open_library(&a->ansi[1], NULL, &lod_ANSI_DEF, true);

	const uint8_t *pal = lod_LODVGA_PAL.bytes;
	for (unsigned i = 0; i < lod_word(pal) && i < 256 && 2 + 4 * (i + 1) <= lod_LODVGA_PAL.size; ++i)
		a->palette[i] = palette_color(pal + 2 + 4 * i);
	FILE *file = lod_asset_open(a, "LODVGA.PAL");
	if (file) {
		uint8_t  b[4];
		unsigned colors = fread(b, 1, 2, file) == 2 ? lod_word(b) : 0;
		for (unsigned i = 0; i < colors && i < 256 && fread(b, 1, 4, file) == 4; ++i)
			a->palette[i] = palette_color(b);
		fclose(file);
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
		uint8_t *stored = NULL;
		const uint8_t *src = NULL;
		if (lib->bytes)
			src = lib->bytes + e->offset;
		else {
			stored = malloc(e->stored);
			if (stored && !fs_stream_seek(lib->file, e->offset)
			    && fread(stored, 1, e->stored, lib->file) == e->stored)
				src = stored;
		}
		uint8_t *dst = malloc(e->size);
		bool ok = src && dst;
		if (ok && e->packed)
			ok = lod_unpack(src, e->stored, dst, e->size);
		else if (ok) {
			ok = e->stored == e->size;
			if (ok)
				memcpy(dst, src, e->size);
		}
		free(stored);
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
	for (size_t i = 0; i < sizeof(a->images) / sizeof(a->images[0]); ++i) {
		struct lod_entry *e = lookup(&a->images[i], name, false, 0);
		if (e)
			return (struct lod_sprite) {e->data, e->width, e->height};
	}
	return (struct lod_sprite) {0};
}

const uint8_t *
lod_ansi(struct lod_assets *a, const char *name, unsigned check, size_t *size)
{
	for (size_t i = 0; i < sizeof(a->ansi) / sizeof(a->ansi[0]); ++i) {
		struct lod_entry *e = lookup(&a->ansi[i], name, true, check);
		if (e) {
			*size = e->size;
			return e->data;
		}
	}
	return NULL;
}

static void
close_library(struct lod_library *lib)
{
	for (size_t j = 0; j < lib->count; ++j)
		free(lib->entries[j].data);
	free(lib->entries);
	if (lib->file)
		fclose(lib->file);
}

void
lod_assets_close(struct lod_assets *a)
{
	for (size_t i = 0; i < sizeof(a->images) / sizeof(a->images[0]); ++i)
		close_library(&a->images[i]);
	for (size_t i = 0; i < sizeof(a->ansi) / sizeof(a->ansi[0]); ++i)
		close_library(&a->ansi[i]);
}
