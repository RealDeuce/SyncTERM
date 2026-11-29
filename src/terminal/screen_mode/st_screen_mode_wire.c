/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <limits.h>
#include <string.h>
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

/* At a field boundary, p points to the next separator or the end. */
static bool
optional_decimal(const char **p, const char *end, uint32_t *value)
{
	if (*p == end)
		return true;
	++*p;
	return decimal(p, end, value);
}

bool
st_screen_mode_resolve(const char *text, size_t size, const struct st_console_config *live,
    unsigned live_aspect, struct st_screen_mode_descriptor *result, unsigned *aspect)
{
	const char *end = text + size;
	uint32_t type = UINT32_MAX;
	if (!decimal(&text, end, &type))
		return false;
	const struct st_screen_mode_descriptor *preset = NULL;
	const struct st_console_config *base = live;
	uint32_t policy = live_aspect;
	if (type > 1) {
		for (size_t i = 0; i < sizeof(presets) / sizeof(*presets); ++i) {
			if (type == presets[i].type) {
				preset = st_screen_mode_get(presets[i].mode);
				break;
			}
		}
		if (!preset)
			return false;
		base = &preset->console;
		policy = base->aspect_width == 4 && base->aspect_height == 3 ? 0 : 2;
	}
	uint32_t geometry[] = {live->pixel_width, live->pixel_height, live->cell_height};
	for (size_t i = 0; i < 3 && text < end; ++i) {
		if (preset) {
			/* Geometry placeholders may contain arbitrary bytes on fixed modes. */
			++text;
			const char *next = memchr(text, ';', (size_t)(end - text));
			text = next ? next : end;
		}
		else if (!optional_decimal(&text, end, &geometry[i]))
			return false;
	}
	uint32_t aw = policy == 2 ? base->aspect_width : 0;
	uint32_t ah = policy == 2 ? base->aspect_height : 0;
	if (!optional_decimal(&text, end, &policy) || !optional_decimal(&text, end, &aw)
	    || !optional_decimal(&text, end, &ah) || (!preset && text < end))
		return false;
	if (policy > 2 || (policy == 2 && (!aw || !ah)))
		return false;
	if (policy != 2) {
		aw = 4;
		ah = 3;
	}
	if (preset) {
		*result = *preset;
	}
	else {
		uint32_t width = type == 1 ? 9 : 8;
		uint32_t height = geometry[2];
		if (!height || height > 64)
			return false;
		uint32_t columns = geometry[0] / width, rows = geometry[1] / height;
		if (!columns || columns > 255 || !rows || rows > 255)
			return false;
		if (st_screen_mode_custom(result, columns, rows, height, aw, ah))
			return false;
		result->console.cell_width = width;
		result->console.pixel_width = geometry[0];
		result->console.pixel_height = geometry[1];
		if (type == 1)
			result->console.video_flags = ST_CONSOLE_VIDEO_EXPAND | ST_CONSOLE_VIDEO_LINE_GRAPHICS_EXPAND;
	}
	result->console.aspect_width = policy == 1 ? 0 : aw;
	result->console.aspect_height = policy == 1 ? 0 : ah;
	*aspect = policy;
	return true;
}
