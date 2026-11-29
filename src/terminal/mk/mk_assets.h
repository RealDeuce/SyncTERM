// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_ASSETS_H
#define ST_MK_ASSETS_H
#include "mk_wire.h"

struct mk_picture {
	uint8_t  pixels[320 * 200];
	uint32_t palette[256];
};

/* directory is the connected BBS's MK subdirectory. */
int16_t *mk_sound_load(const char *directory, const char *name, unsigned output_rate, size_t *frames);
bool     mk_cache_prepare(const char *directory);
void     mk_city_name(const char *directory, unsigned index, uint8_t name[14]);

struct mk_overlay {
	unsigned width, height;
	uint8_t  pixels[209 * 114];
};

bool mk_overlay_load(const char *directory, const char *name, struct mk_overlay *);
bool mk_picture_load(const char *directory, const char *name, struct mk_picture *);
bool mk_map_cached(const char *directory, const uint8_t catalogue_name[12], struct mk_map *);
bool mk_cache_map(const char *directory, const uint8_t catalogue_name[12], unsigned game, const struct mk_map *);
#endif
