/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>

#include "console_internal.h"
#include "console_pointer_pixels.h"

uint32_t
st_console_pointer_size(const struct st_console_bitmap_frame *frame)
{
	if (!frame->source_width || !frame->source_height)
		return 16;
	/* Aspect correction expands one axis. The other gives the terminal zoom. */
	uint64_t width = ((uint64_t)frame->destination.width * 16 + frame->source_width / 2) / frame->source_width;
	uint64_t height =
	    ((uint64_t)frame->destination.height * 16 + frame->source_height / 2) / frame->source_height;
	uint64_t size = width < height ? width : height;
	if (size < 16)
		return 16;
	return size > INT32_MAX ? INT32_MAX : (uint32_t)size;
}

uint32_t
st_console_pointer_hotspot(uint32_t coordinate, uint32_t size)
{
	return (uint32_t)(((uint64_t)coordinate * size + 8) / 16);
}

static size_t
source_coordinate(uint32_t pixel, uint32_t size)
{
	return (size_t)((uint64_t)pixel * 16 / size);
}

static uint32_t
scaled_pixel(const uint32_t *source, enum st_console_pointer_shape shape, uint32_t size, uint32_t x, uint32_t y)
{
	size_t          col = source_coordinate(x, size);
	const uint32_t *row = &source[source_coordinate(y, size) * 16];
	if (shape != ST_CONSOLE_POINTER_TEXT || row[col] != 0)
		return row[col];

	/* Sample the I-beam's neighbors in output pixels so its outline stays one pixel wide at any zoom. */
	if ((x > 0 && row[source_coordinate(x - 1, size)] != 0)
	    || (x + 1 < size && row[source_coordinate(x + 1, size)] != 0)
	    || (y > 0 && source[source_coordinate(y - 1, size) * 16 + col] != 0)
	    || (y + 1 < size && source[source_coordinate(y + 1, size) * 16 + col] != 0))
		return UINT32_C(0xffffffff);
	return 0;
}

void
st_console_pointer_scaled_pixels(uint32_t *pixels, uint32_t size, enum st_console_pointer_shape shape)
{
	uint32_t source[256];
	st_console_pointer_pixels(source, shape);
	for (uint32_t y = 0; y < size; ++y)
		for (uint32_t x = 0; x < size; ++x)
			*pixels++ = scaled_pixel(source, shape, size, x, y);
}

unsigned char *
st_console_pointer_masks(enum st_console_pointer_shape shape, uint32_t size, size_t stride, bool lsb_first)
{
	uint32_t source[256];
	if (!size || stride < ((uint64_t)size + 7) / 8 || stride > SIZE_MAX / 2 / size)
		return NULL;
	size_t         bytes  = stride * size;
	unsigned char *planes = calloc(2, bytes);
	if (!planes)
		return NULL;
	st_console_pointer_pixels(source, shape);
	for (uint32_t y = 0; y < size; ++y) {
		unsigned char  *black  = planes + stride * y;
		unsigned char  *opaque = black + bytes;
		for (uint32_t x = 0; x < size; ++x) {
			uint32_t      color = scaled_pixel(source, shape, size, x, y);
			unsigned char bit   = (unsigned char)(lsb_first ? 1u << (x % 8) : 0x80u >> (x % 8));
			if (color != 0)
				opaque[x / 8] |= bit;
			if (color == UINT32_C(0xff000000))
				black[x / 8] |= bit;
		}
	}
	return planes;
}
