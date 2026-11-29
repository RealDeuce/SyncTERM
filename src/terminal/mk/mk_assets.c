// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "mk_assets.h"
#include "mk_stock.h"
#include "path.h"

static FILE *
open_cached_map(const char *directory, const char *name)
{
	char          *path;
	FILE          *file = NULL;
	struct fs_info info;
	if (!directory || fs_get_link_info(&info, directory) || info.kind != FS_ENTRY_DIRECTORY
	    || !path_untrusted_component_valid(name) || path_join_alloc(&path, directory, name))
		return NULL;
	if (!fs_get_link_info(&info, path) && info.kind == FS_ENTRY_FILE)
		fs_open(&file, path, "rb");
	free(path);
	return file;
}

bool
mk_picture_load(const char *name, struct mk_picture *pic)
{
	const struct mk_resource *r = mk_stock_resource(name);
	if (!r || r->size < 128 + 769 || memcmp(r->bytes, "Metal Knights PIC File", 22))
		return false;
	const uint8_t *p       = r->bytes + 128;
	const uint8_t *palette = r->bytes + r->size - 769;
	if (*palette != 12)
		return false;
	for (size_t i = 0; i < sizeof(pic->pixels);) {
		if (p == palette)
			return false;
		uint8_t value = *p++;
		size_t  n     = 1;
		if (value >= 192) {
			n = value - 192;
			if (!n || n > sizeof(pic->pixels) - i || p == palette)
				return false;
			value = *p++;
		}
		memset(pic->pixels + i, value, n);
		i += n;
	}
	if (p != palette)
		return false;
	const uint8_t *rgb = palette + 1;
	for (size_t i = 0; i < 256; ++i, rgb += 3)
		pic->palette[i] = (uint32_t)rgb[0] << 16 | (uint32_t)rgb[1] << 8 | rgb[2];
	return true;
}

bool
mk_overlay_load(const char *name, struct mk_overlay *overlay)
{
	const struct mk_resource *r = mk_stock_resource(name);
	if (!r || r->size < 5)
		return false;
	const uint8_t *p    = r->bytes;
	unsigned       bits = p[0] + 256u * p[1], rows = p[2] + 256u * p[3];
	if (!bits || bits > 209 * 8 || bits % 8 || !rows || rows > 114)
		return false;
	size_t pixels = bits / 8 * rows;
	if (r->size != pixels + 5 || p[r->size - 1] != 0)
		return false;
	overlay->width  = bits / 8;
	overlay->height = rows;
	memcpy(overlay->pixels, p + 4, pixels);
	return true;
}

static void
map_filename(char out[40], const uint8_t *name, unsigned game)
{
	if (!name) {
		snprintf(out, 40, "game-%u.map", game);
		return;
	}
	/* The fixed DOS field may contain separators, padding or device names. */
	static const char hex[] = "0123456789abcdef";
	memcpy(out, "stock-", 6);
	size_t n = 6;
	for (size_t i = 0; i < 12 && name[i]; ++i) {
		out[n++] = hex[name[i] >> 4];
		out[n++] = hex[name[i] & 15];
	}
	memcpy(out + n, ".map", 5);
}

bool
mk_map_cached(const char *directory, const uint8_t name[12], struct mk_map *map)
{
	char file_name[40];
	map_filename(file_name, name, 0);
	FILE *file = open_cached_map(directory, file_name);
	if (!file)
		return false;
	uint8_t header[5];
	bool    ok   = fread(header, 1, 5, file) == 5 && !memcmp(header, "MK2", 3) && header[3] && header[4];
	size_t  area = ok ? (size_t)header[3] * header[4] : 0;
	for (size_t pos = 0; ok && pos < area;) {
		int    b     = fgetc(file);
		size_t count = 1;
		if (b > 192) {
			count = (unsigned)b - 192;
			b     = fgetc(file);
		}
		ok = b != EOF && count <= area - pos;
		if (ok) {
			memset(map->tiles + pos, b, count);
			pos += count;
		}
	}
	ok = ok && fread(map->description, 1, 46, file) == 46 && fgetc(file) == EOF && !ferror(file);
	fclose(file);
	if (ok) {
		map->width  = header[3];
		map->height = header[4];
	}
	return ok;
}

static int
write_map(FILE *file, void *context)
{
	const struct mk_map *map      = context;
	uint8_t              header[] = {'M', 'K', '2', map->width, map->height};
	if (fwrite(header, 1, 5, file) != 5)
		return IO_ERROR_IO;
	size_t area = (size_t)map->width * map->height;
	for (size_t i = 0; i < area;) {
		uint8_t value = map->tiles[i];
		size_t  n     = 1;
		while (n < 63 && i + n < area && map->tiles[i + n] == value)
			++n;
		if ((n > 1 || value > 192) && fputc((int)(192 + n), file) == EOF)
			return IO_ERROR_IO;
		if (fputc(value, file) == EOF)
			return IO_ERROR_IO;
		i += n;
	}
	return fwrite(map->description, 1, 46, file) == 46 ? 0 : IO_ERROR_IO;
}

bool
mk_cache_prepare(const char *directory)
{
	struct fs_info info;
	return directory && !fs_create_directories(directory) && !fs_get_link_info(&info, directory)
	       && info.kind == FS_ENTRY_DIRECTORY;
}

bool
mk_cache_map(const char *directory, const uint8_t name[12], unsigned game, const struct mk_map *map)
{
	char file_name[40], *path;
	if (!map->width || !map->height || !mk_cache_prepare(directory))
		return false;
	map_filename(file_name, name, game);
	if (path_join_alloc(&path, directory, file_name))
		return false;
	int status = fs_replace_file_with(path, write_map, (void *)map);
	free(path);
	return status == 0;
}

void
mk_city_name(unsigned index, uint8_t name[14])
{
	const struct mk_resource *r = mk_stock_resource("VILLE.DAT");
	if (r) {
		const uint8_t *p = r->bytes, *end = p + r->size;
		for (unsigned line = 0; p < end; ++line) {
			size_t n = 0;
			while (p < end && *p != '\n') {
				if (line == index && *p >= 32 && n < 12)
					name[n++] = *p;
				++p;
			}
			if (line == index) {
				if (!n)
					break;
				name[n] = 0;
				return;
			}
			if (p < end)
				++p;
		}
	}
	snprintf((char *)name, 14, "City %u", index + 1);
}

int16_t *
mk_sound_decode(const uint8_t *data, size_t length, unsigned output_rate, size_t *frames)
{
	if (length <= 2 || length > 1024 * 1024 || data[1] != 0)
		return NULL;
	unsigned rate  = 1000000u / (256u - data[0]);
	size_t   count = (size_t)length - 2;
	uint64_t n     = (uint64_t)count * output_rate / rate;
	if (!n || n > SIZE_MAX / (2 * sizeof(int16_t)))
		return NULL;
	int16_t *stereo = malloc((size_t)n * 2 * sizeof(*stereo));
	if (stereo) {
		*frames = (size_t)n;
		for (size_t i = 0; i < *frames; ++i) {
			uint64_t position = (uint64_t)i * rate;
			size_t   j        = (size_t)(position / output_rate);
			int      a        = ((int)data[2 + j] - 128) * 256;
			int      b        = j + 1 < count ? ((int)data[3 + j] - 128) * 256 : a;
			int16_t  sample =
			    (int16_t)(a + (int64_t)(b - a) * (int64_t)(position % output_rate) / output_rate);
			stereo[2 * i] = stereo[2 * i + 1] = sample;
		}
	}
	return stereo;
}

int16_t *
mk_sound_load(const char *name, unsigned output_rate, size_t *frames)
{
	const struct mk_resource *r = mk_stock_resource(name);
	return r ? mk_sound_decode(r->bytes, r->size, output_rate, frames) : NULL;
}
