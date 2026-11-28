/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <limits.h>
#include "st_screen_mode.h"

static const struct {
	unsigned type;
	enum st_screen_mode mode;
} presets[] = {
	{10, ST_SCREEN_MODE_AMIGA_640X200}, {11, ST_SCREEN_MODE_AMIGA_640X400},
	{20, ST_SCREEN_MODE_ATARIST_40X25}, {21, ST_SCREEN_MODE_ATARIST_80X25},
	{22, ST_SCREEN_MODE_ATARIST_80X25_MONO}, {30, ST_SCREEN_MODE_C64},
	{31, ST_SCREEN_MODE_C128_40}, {32, ST_SCREEN_MODE_C128_80}, {40, ST_SCREEN_MODE_ATARI},
	{50, ST_SCREEN_MODE_BEEB}, {51, ST_SCREEN_MODE_PRESTEL},
};

/* Empty fields retain the initial value. Leave the separator for the caller. */
static bool
decimal(const char **p, const char *end, uint32_t *value)
{
	if (*p == end || **p == ';')
		return true;
	uint32_t number = 0;
	while (*p < end && **p != ';') {
		unsigned digit = (unsigned)(*(*p)++ - '0');
		if (digit > 9 || number > ((unsigned)INT_MAX - digit) / 10)
			return false;
		number = number * 10 + digit;
	}
	*value = number;
	return true;
}

bool
st_screen_mode_resolve(const char *text, size_t size, const struct st_console_config *live,
    unsigned live_aspect, struct st_screen_mode_descriptor *result, unsigned *aspect)
{
	const char *end = text + size;
	uint32_t type = UINT32_MAX;
	if (!decimal(&text, end, &type))
		return false;
	if (type > 1) {
		for (size_t i = 0; i < sizeof(presets) / sizeof(*presets); ++i) {
			if (type != presets[i].type)
				continue;
			*result = *st_screen_mode_get(presets[i].mode);
			*aspect = result->console.aspect_width == 4 && result->console.aspect_height == 3 ? 0 : 2;
			return true;
		}
		return false;
	}
	uint32_t fields[] = {live->pixel_width, live->pixel_height, live->cell_height, live_aspect,
	    live_aspect == 2 ? live->aspect_width : 0, live_aspect == 2 ? live->aspect_height : 0};
	for (size_t i = 0; text < end; ++i) {
		if (i == sizeof(fields) / sizeof(*fields) || *text++ != ';' || !decimal(&text, end, &fields[i]))
			return false;
	}
	uint32_t width = type == 1 ? 9 : 8;
	uint32_t height = fields[2];
	if (height == 0 || height > 64 || fields[3] > 2)
		return false;
	uint32_t columns = fields[0] / width, rows = fields[1] / height;
	if (!columns || columns > 255 || !rows || rows > 255)
		return false;
	uint32_t aw = fields[3] == 2 ? fields[4] : 4, ah = fields[3] == 2 ? fields[5] : 3;
	if (st_screen_mode_custom(result, columns, rows, height, aw, ah))
		return false;
	result->console.cell_width = width;
	result->console.pixel_width = fields[0];
	result->console.pixel_height = fields[1];
	if (type == 1)
		result->console.video_flags = ST_CONSOLE_VIDEO_EXPAND | ST_CONSOLE_VIDEO_LINE_GRAPHICS_EXPAND;
	if (fields[3] == 1)
		result->console.aspect_width = result->console.aspect_height = 0;
	*aspect = fields[3];
	return true;
}
