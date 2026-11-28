/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_session_history.h"
#include "st_threads.h"

struct st_session_history {
	struct st_history_row     *rows;
	struct st_history_geometry display;
	size_t                     capacity;
	size_t                     lines;
	uint32_t                   width;
	enum st_screen_mode        mode;
	bool                       has_status;
	st_mutex_t                 mutex;
};

void
st_history_row_clear(struct st_history_row *row)
{
	free(row->cells);
	free(row->packed);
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

static size_t
packed_plane_size(size_t count, unsigned bits)
{
	if (!bits)
		return 0;
	unsigned per_byte = 8 / bits;
	return count / per_byte + (count % per_byte != 0);
}

static size_t
packed_size(const struct st_history_row *row)
{
	size_t count = (size_t)row->geometry.columns * row->geometry.cell_width * row->geometry.cell_height;
	size_t bytes = packed_plane_size(count, row->bits) * (row->packed_alternate ? 2 : 1);
	if (row->packed_fast)
		bytes += packed_plane_size(count, 1);
	return bytes ? bytes : 1;
}

static unsigned
colour_index(const struct st_history_row *row, unsigned used, uint32_t colour)
{
	unsigned i = 0;
	while (i < used && row->colours[i] != colour)
		++i;
	return i;
}

void
st_history_pack_text(struct st_history_row *row)
{
	struct st_pixel_buffer *p = row->pixels;
	if (row->graphics || p == NULL)
		return;
	size_t   count  = (size_t)p->width * p->height;
	unsigned used   = 0;
	unsigned planes = p->alternate ? 2 : 1;
	for (unsigned plane = 0; plane < planes; ++plane) {
		const uint32_t *pixels = plane ? p->alternate : p->primary;
		for (size_t i = 0; i < count; ++i) {
			unsigned c = colour_index(row, used, pixels[i]);
			if (c == 16)
				return;
			if (c == used)
				row->colours[used++] = pixels[i];
		}
	}
	row->bits             = used == 1 ? 0 : used <= 2 ? 1 : used <= 4 ? 2 : 4;
	row->packed_alternate = p->alternate != NULL;
	row->packed_fast      = p->fast_blink != NULL;
	row->packed           = calloc(packed_size(row), 1);
	if (row->packed == NULL)
		return;
	size_t stride = packed_plane_size(count, row->bits);
	if (row->bits) {
		unsigned per_byte = 8 / row->bits;
		for (unsigned plane = 0; plane < planes; ++plane) {
			const uint32_t *pixels = plane ? p->alternate : p->primary;
			unsigned char  *packed = row->packed + plane * stride;
			for (size_t i = 0; i < count; ++i) {
				unsigned c = colour_index(row, used, pixels[i]);
				packed[i / per_byte] |= c << (i % per_byte * row->bits);
			}
		}
	}
	if (row->packed_fast)
		memcpy(row->packed + planes * stride, p->fast_blink, packed_plane_size(count, 1));
	st_pixel_buffer_destroy(p);
	row->pixels = NULL;
}

int
st_history_row_pixels(const struct st_history_row *row, struct st_pixel_buffer **result)
{
	if (row->pixels != NULL)
		return st_pixel_buffer_clone(result, row->pixels);
	if (row->packed == NULL) {
		*result = NULL;
		return 0;
	}
	struct st_pixel_buffer *p;
	int status = st_pixel_buffer_create(&p, row->geometry.columns * row->geometry.cell_width,
	    row->geometry.cell_height, row->packed_alternate);
	if (status != 0)
		return status;
	size_t   count  = (size_t)p->width * p->height;
	size_t   stride = packed_plane_size(count, row->bits);
	unsigned planes = p->alternate ? 2 : 1;
	for (unsigned plane = 0; plane < planes; ++plane) {
		uint32_t            *pixels   = plane ? p->alternate : p->primary;
		const unsigned char *packed   = row->packed + plane * stride;
		unsigned             per_byte = row->bits ? 8 / row->bits : 1;
		for (size_t i = 0; i < count; ++i) {
			unsigned index = row->bits ? packed[i / per_byte] >> (i % per_byte * row->bits) : 0;
			pixels[i]      = row->colours[index & ((1u << row->bits) - 1)];
		}
	}
	if (row->packed_fast) {
		status = st_pixel_buffer_ensure_fast_blink(p);
		if (status != 0) {
			st_pixel_buffer_destroy(p);
			return status;
		}
		memcpy(p->fast_blink, row->packed + planes * stride, packed_plane_size(count, 1));
	}
	*result = p;
	return 0;
}

int
st_history_row_clone(struct st_history_row *result, const struct st_history_row *source)
{
	struct st_history_row copy = *source;
	copy.cells                 = malloc((size_t)copy.geometry.columns * sizeof(*copy.cells));
	copy.pixels                = NULL;
	copy.packed                = NULL;
	if (copy.cells == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	memcpy(copy.cells, source->cells, (size_t)copy.geometry.columns * sizeof(*copy.cells));
	int status = 0;
	if (source->pixels)
		status = st_pixel_buffer_clone(&copy.pixels, source->pixels);
	if (source->packed) {
		size_t bytes = packed_size(source);
		copy.packed  = malloc(bytes);
		if (copy.packed == NULL)
			status = IO_ERROR_OUT_OF_MEMORY;
		else
			memcpy(copy.packed, source->packed, bytes);
	}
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

void
st_history_compact_pixels(struct st_pixel_buffer *pixels)
{
	size_t count = (size_t)pixels->width * pixels->height;
	if (!pixels->alternate || memcmp(pixels->primary, pixels->alternate, count * sizeof(*pixels->primary)))
		return;
	if (pixels->fast_blink) {
		for (size_t i = 0; i < count / 8 + (count % 8 != 0); ++i)
			if (pixels->fast_blink[i])
				return;
	}
	st_pixel_buffer_remove_alternate(pixels);
}

int
st_history_capture_pixels(struct st_pixel_buffer **result, st_console_t *console,
    const struct st_console_cell *cells, uint32_t columns, const struct st_console_rect *pixels)
{
	if (result == NULL || console == NULL || cells == NULL || columns == 0 || pixels == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	bool graphics = false;
	for (uint32_t x = 0; x < columns; ++x)
		graphics |= (cells[x].flags & ST_CONSOLE_CELL_PIXEL_GRAPHICS) != 0;
	if (!graphics) {
		*result = NULL;
		return 0;
	}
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
		st_history_compact_pixels(copy);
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
			if (copy->fast_blink != NULL)
				st_pixel_set_bit(copy->fast_blink, to, st_pixel_bit(source->fast_blink, from));
			if (copy->alternate != NULL)
				copy->alternate[to] = source->alternate[from];
		}
	}
	*result = copy;
	return 0;
}

static bool
cell_count(size_t lines, uint32_t width, size_t *result)
{
	if (width != 0 && lines > SIZE_MAX / width)
		return false;
	*result = lines * width;
	return *result <= SIZE_MAX / sizeof(struct st_console_cell);
}

int
st_session_history_create(st_session_history_t **result, size_t line_capacity)
{
	st_session_history_t *history;

	if (result == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	history = calloc(1, sizeof(*history));
	if (history == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&history->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(history);
		return IO_ERROR_IO;
	}
	history->capacity = line_capacity;
	*result           = history;
	return 0;
}

void
st_session_history_destroy(st_session_history_t *history)
{
	if (history == NULL)
		return;
	st_history_rows_free(history->rows, history->lines);
	st_mutex_destroy(&history->mutex);
	free(history);
}

static void
keep_newest(struct st_history_row *rows, size_t lines, size_t keep)
{
	if (lines <= keep)
		return;
	for (size_t i = 0; i < lines - keep; ++i)
		st_history_row_clear(&rows[i]);
	memmove(rows, rows + lines - keep, keep * sizeof(*rows));
}

int
st_session_history_set_capacity(st_session_history_t *history, size_t capacity)
{
	if (!history)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&history->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (history->lines > capacity) {
		keep_newest(history->rows, history->lines, capacity);
		history->lines = capacity;
	}
	if (capacity == 0) {
		free(history->rows);
		history->rows  = NULL;
		history->width = 0;
	}
	history->capacity = capacity;
	(void)st_mutex_unlock(&history->mutex);
	return 0;
}

size_t
st_session_history_capacity(st_session_history_t *history)
{
	size_t result = 0;

	if (history != NULL && st_mutex_lock(&history->mutex) == ST_THREAD_SUCCESS) {
		result = history->capacity;
		(void)st_mutex_unlock(&history->mutex);
	}
	return result;
}

int
st_session_history_publish_rows(st_session_history_t *h, struct st_history_row *rows, size_t lines,
    struct st_history_geometry display, enum st_screen_mode mode, bool has_status)
{
	if (!h || (lines && !rows) || !display.columns)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&h->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	st_history_rows_free(h->rows, h->lines);
	if (lines > h->capacity) {
		keep_newest(rows, lines, h->capacity);
		lines = h->capacity;
	}
	h->rows       = rows;
	h->lines      = lines;
	h->display    = display;
	h->width      = lines ? display.columns : 0;
	h->mode       = mode;
	h->has_status = has_status;
	(void)st_mutex_unlock(&h->mutex);
	return 0;
}

int
st_session_history_publish(st_session_history_t *history, const struct st_console_cell *cells, uint32_t width,
    size_t lines, enum st_screen_mode mode, bool has_status, struct st_pixel_buffer **pixels)
{
	size_t count;
	if (!history || !width || (lines && !cells))
		return IO_ERROR_INVALID_ARGUMENT;
	if (!cell_count(lines, width, &count))
		return IO_ERROR_OUT_OF_RANGE;
	struct st_history_row *rows = calloc(lines, sizeof(*rows));
	if (!rows && lines)
		return IO_ERROR_OUT_OF_MEMORY;
	const struct st_screen_mode_descriptor *descriptor = st_screen_mode_get(mode);
	struct st_history_geometry              display = {width, descriptor ? descriptor->console.cell_width : 0,
            descriptor ? descriptor->console.cell_height : 0};
	int                                     status  = 0;
	for (size_t i = 0; i < lines; ++i) {
		rows[i].cells = malloc((size_t)width * sizeof(*cells));
		if (!rows[i].cells) {
			status = IO_ERROR_OUT_OF_MEMORY;
			break;
		}
		memcpy(rows[i].cells, cells + i * width, (size_t)width * sizeof(*cells));
		rows[i].geometry = display;
		if (pixels && pixels[i]) {
			rows[i].pixels               = pixels[i];
			rows[i].graphics             = true;
			rows[i].geometry.cell_width  = pixels[i]->width / width;
			rows[i].geometry.cell_height = pixels[i]->height;
			display                      = rows[i].geometry;
		}
	}
	if (status == 0)
		status = st_session_history_publish_rows(history, rows, lines, display, mode, has_status);
	if (status == 0)
		free(pixels);
	else {
		for (size_t i = 0; i < lines; ++i)
			rows[i].pixels = NULL;
		st_history_rows_free(rows, lines);
	}
	return status;
}

void
st_session_history_clear(st_session_history_t *history)
{
	if (history == NULL || st_mutex_lock(&history->mutex) != ST_THREAD_SUCCESS)
		return;
	st_history_rows_free(history->rows, history->lines);
	history->rows  = NULL;
	history->width = 0;
	history->lines = 0;
	(void)st_mutex_unlock(&history->mutex);
}

int
st_session_history_copy(st_session_history_t *history, struct st_console_cell **cells, uint32_t *width,
    size_t *lines, enum st_screen_mode *mode, bool *has_status)
{
	struct st_console_cell *copy;
	size_t                  count;

	if (history == NULL || cells == NULL || width == NULL || lines == NULL || mode == NULL
	    || has_status == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&history->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (history->lines == 0) {
		(void)st_mutex_unlock(&history->mutex);
		return IO_ERROR_NOT_FOUND;
	}
	if (!cell_count(history->lines, history->width, &count)) {
		(void)st_mutex_unlock(&history->mutex);
		return IO_ERROR_OUT_OF_RANGE;
	}
	copy = calloc(count, sizeof(*copy));
	if (copy == NULL) {
		(void)st_mutex_unlock(&history->mutex);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	for (size_t i = 0; i < history->lines; ++i) {
		const struct st_history_row *row = &history->rows[i];
		size_t n = row->geometry.columns < history->width ? row->geometry.columns : history->width;
		memcpy(copy + i * history->width, row->cells, n * sizeof(*copy));
	}
	*cells      = copy;
	*width      = history->width;
	*lines      = history->lines;
	*mode       = history->mode;
	*has_status = history->has_status;
	(void)st_mutex_unlock(&history->mutex);
	return 0;
}

int
st_session_history_copy_pixels(st_session_history_t *history, size_t row, struct st_pixel_buffer **result)
{
	if (history == NULL || result == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&history->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = 0;
	if (row >= history->lines)
		status = IO_ERROR_OUT_OF_RANGE;
	else {
		const struct st_history_row *source = &history->rows[row];
		struct st_history_geometry   d      = history->display;
		if (!source->graphics || !source->pixels)
			*result = NULL;
		else if (source->geometry.columns != d.columns || source->geometry.cell_width != d.cell_width
			 || source->geometry.cell_height != d.cell_height)
			status = st_history_resize_pixels(result, source->pixels, source->geometry.columns,
			    d.columns, d.cell_width, d.cell_height);
		else
			status = st_pixel_buffer_clone(result, source->pixels);
	}
	(void)st_mutex_unlock(&history->mutex);
	return status;
}

int
st_session_history_info(st_session_history_t *history, uint32_t *width, size_t *lines, enum st_screen_mode *mode,
    bool *has_status)
{
	if (history == NULL || width == NULL || lines == NULL || mode == NULL || has_status == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&history->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (history->lines == 0) {
		(void)st_mutex_unlock(&history->mutex);
		return IO_ERROR_NOT_FOUND;
	}
	*width      = history->width;
	*lines      = history->lines;
	*mode       = history->mode;
	*has_status = history->has_status;
	(void)st_mutex_unlock(&history->mutex);
	return 0;
}

int
st_session_history_row(st_session_history_t *h, size_t index, struct st_history_geometry *geometry,
    struct st_history_row *copy)
{
	if (!h || (!geometry && !copy))
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&h->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = index >= h->lines ? IO_ERROR_OUT_OF_RANGE : 0;
	if (status == 0 && geometry)
		*geometry = h->rows[index].geometry;
	if (status == 0 && copy)
		status = st_history_row_clone(copy, &h->rows[index]);
	(void)st_mutex_unlock(&h->mutex);
	return status;
}

int
st_session_history_mark(st_session_history_t *h, int (*mark)(void *, uint16_t), void *context)
{
	if (st_mutex_lock(&h->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = 0;
	for (size_t i = 0; status == 0 && i < h->lines; ++i)
		for (size_t x = 0; status == 0 && x < h->rows[i].geometry.columns; ++x)
			status = mark(context, h->rows[i].cells[x].hyperlink);
	(void)st_mutex_unlock(&h->mutex);
	return status;
}
