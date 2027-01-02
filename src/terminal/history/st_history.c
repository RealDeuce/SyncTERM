/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_history.h"

void
st_history_row_clear(struct st_history_row *row)
{
	free(row->cells);
	free(row->layout.upper_cells);
	st_pixel_buffer_destroy(row->pixels);
	*row = (struct st_history_row) {0};
}

void
st_history_rows_free(struct st_history_row *rows, size_t count)
{
	if (rows != NULL)
		for (size_t i = 0; i < count; ++i)
			st_history_row_clear(&rows[i]);
	free(rows);
}

int
st_history_row_clone(struct st_history_row *result, const struct st_history_row *source)
{
	struct st_history_row copy = *source;
	copy.cells                 = malloc((size_t)copy.geometry.columns * sizeof(*copy.cells));
	copy.pixels                = NULL;
	copy.layout.upper_cells    = NULL;
	if (copy.cells == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	memcpy(copy.cells, source->cells, (size_t)copy.geometry.columns * sizeof(*copy.cells));
	int status = 0;
	if (source->layout.upper_cells) {
		size_t bytes            = (size_t)source->geometry.columns * sizeof(*copy.layout.upper_cells);
		copy.layout.upper_cells = malloc(bytes);
		if (copy.layout.upper_cells)
			memcpy(copy.layout.upper_cells, source->layout.upper_cells, bytes);
		else
			status = IO_ERROR_OUT_OF_MEMORY;
	}
	if (status == 0 && source->pixels)
		status = st_pixel_buffer_clone(&copy.pixels, source->pixels);
	if (status != 0)
		st_history_row_clear(&copy);
	else
		*result = copy;
	return status;
}

void
st_history_free_pixels(struct st_pixel_buffer **pixels, size_t lines)
{
	if (pixels == NULL)
		return;
	for (size_t row = 0; row < lines; ++row)
		st_pixel_buffer_destroy(pixels[row]);
	free(pixels);
}

int
st_history_capture_pixels(struct st_pixel_buffer **result, st_console_t *console,
    const struct st_console_cell *cells, uint32_t columns, const struct st_console_rect *pixels)
{
	if (result == NULL || console == NULL || cells == NULL || columns == 0 || pixels == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	for (uint32_t x = 0; x < columns; ++x)
		if (cells[x].flags & ST_CONSOLE_CELL_PIXEL_GRAPHICS)
			return st_history_capture_strip(result, console, pixels);
	*result = NULL;
	return 0;
}

int
st_history_capture_strip(struct st_pixel_buffer **result, st_console_t *console,
    const struct st_console_rect *pixels)
{
	if (!result)
		return IO_ERROR_INVALID_ARGUMENT;
	struct st_pixel_buffer *copy   = NULL;
	int                     status = st_console_get_pixels(&copy, console, pixels, false);
	if (status != 0)
		return status;
	size_t   count   = (size_t)copy->width * copy->height;
	uint32_t maximum = 0;
	bool     indexed = false;
	for (size_t i = 0; i < count; ++i) {
		uint32_t colours[2] = {copy->primary[i], copy->alternate[i]};
		for (unsigned plane = 0; plane < 2; ++plane) {
			if (ST_PIXEL_COLOR_IS_RGB(colours[plane]))
				continue;
			indexed = true;
			if (colours[plane] > maximum)
				maximum = colours[plane];
		}
	}
	uint32_t *palette = NULL;
	if (indexed) {
		if (maximum > UINT16_MAX)
			status = IO_ERROR_INVALID_ARGUMENT;
		else {
			palette = malloc(((size_t)maximum + 1) * sizeof(*palette));
			status  = palette == NULL
			              ? IO_ERROR_OUT_OF_MEMORY
			              : st_console_get_palette(console, 0, palette, (size_t)maximum + 1);
		}
	}
	if (status == 0) {
		for (size_t i = 0; i < count; ++i) {
			if (!ST_PIXEL_COLOR_IS_RGB(copy->primary[i]))
				copy->primary[i] = ST_PIXEL_COLOR_RGB_TAG | palette[copy->primary[i]];
			if (!ST_PIXEL_COLOR_IS_RGB(copy->alternate[i]))
				copy->alternate[i] = ST_PIXEL_COLOR_RGB_TAG | palette[copy->alternate[i]];
		}
	}
	free(palette);
	if (status != 0) {
		st_pixel_buffer_destroy(copy);
		return status;
	}
	*result = copy;
	return 0;
}

int
st_history_resize_pixels(struct st_pixel_buffer **result, const struct st_pixel_buffer *source,
    uint32_t source_columns, uint32_t columns, uint32_t cell_width, uint32_t cell_height)
{
	if (result == NULL || source == NULL || source_columns == 0 || columns == 0 || cell_width == 0
	    || cell_height == 0 || source->width % source_columns != 0 || source->width / source_columns == 0
	    || columns > UINT32_MAX / cell_width)
		return IO_ERROR_INVALID_ARGUMENT;
	struct st_pixel_buffer *copy = NULL;
	int status = st_pixel_buffer_create(&copy, columns * cell_width, cell_height, source->alternate != NULL);
	if (status != 0)
		return status;
	if (source->fast_blink != NULL) {
		status = st_pixel_buffer_ensure_fast_blink(copy);
		if (status != 0) {
			st_pixel_buffer_destroy(copy);
			return status;
		}
	}
	st_pixel_buffer_fill(copy, ST_PIXEL_COLOR_RGB_TAG, ST_PIXEL_COLOR_RGB_TAG);
	uint32_t old_width = source->width / source_columns;
	uint32_t retained  = columns < source_columns ? columns : source_columns;
	for (uint32_t y = 0; y < cell_height; ++y) {
		size_t sy = (size_t)((uint64_t)y * source->height / cell_height) * source->width;
		for (uint32_t x = 0; x < retained * cell_width; ++x) {
			size_t from       = sy + (size_t)((uint64_t)x * old_width / cell_width);
			size_t to         = (size_t)y * copy->width + x;
			copy->primary[to] = source->primary[from];
			st_pixel_copy_foreground(copy, to, source, from);
			if (copy->fast_blink != NULL)
				st_pixel_set_bit(copy->fast_blink, to, st_pixel_bit(source->fast_blink, from));
			if (copy->alternate != NULL)
				copy->alternate[to] = source->alternate[from];
		}
	}
	*result = copy;
	return 0;
}
