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

/* Glyphs in archived rows use the capturing console's font registrations.
 * Resolve every identifier before publishing any of the rows to the menu. */
static int
history_fonts(struct st_console_cell *cells, size_t count, st_console_t *target, st_console_t *source,
    uint32_t *mapping, bool apply)
{
	for (size_t i = 0; cells && i < count; ++i) {
		uint16_t *ids[] = {&cells[i].font, &cells[i].glyph_font};
		for (size_t j = 0; j < 2; ++j) {
			uint16_t id = *ids[j];
			if (apply)
				*ids[j] = (uint16_t)mapping[id];
			else if (mapping[id] == UINT32_MAX) {
				uint16_t assigned;
				int      status = st_console_import_history_font(target, source, id, &assigned);
				if (status)
					return status;
				mapping[id] = assigned;
			}
		}
	}
	return 0;
}

static int
map_history_rows(st_session_history_t *history, st_console_t *target, st_console_t *source, uint32_t *mapping,
    bool apply)
{
	for (size_t i = 0; i < history->lines; ++i) {
		struct st_history_row *row = &history->rows[i];
		int status = history_fonts(row->cells, row->geometry.columns, target, source, mapping, apply);
		if (!status)
			status = history_fonts(row->layout.upper_cells, row->geometry.columns, target, source,
			    mapping, apply);
		if (status)
			return status;
	}
	return 0;
}

int
st_session_history_move(st_session_history_t *destination, st_console_t *target_console,
    st_session_history_t *source, st_console_t *source_console)
{
	if (!destination || !source || destination == source || !target_console || !source_console)
		return IO_ERROR_INVALID_ARGUMENT;
	uint32_t *mapping = NULL;
	if (target_console != source_console && source->lines) {
		const size_t size = (UINT16_MAX + 1U) * sizeof(*mapping);
		mapping           = malloc(size);
		if (!mapping)
			return IO_ERROR_OUT_OF_MEMORY;
		memset(mapping, 0xff, size);
		int status = map_history_rows(source, target_console, source_console, mapping, false);
		if (status) {
			free(mapping);
			return status;
		}
	}
	/* The source belongs exclusively to the retiring session. Directory
	 * capture readers see one complete archive under the destination lock. */
	if (st_mutex_lock(&destination->mutex) != ST_THREAD_SUCCESS) {
		free(mapping);
		return IO_ERROR_IO;
	}
	if (mapping) {
		(void)map_history_rows(source, target_console, source_console, mapping, true);
		free(mapping);
	}
	st_history_rows_free(destination->rows, destination->lines);
	keep_newest(source->rows, source->lines, destination->capacity);
	if (source->lines > destination->capacity)
		source->lines = destination->capacity;
	destination->rows       = source->rows;
	destination->lines      = source->lines;
	destination->width      = source->width;
	destination->display    = source->display;
	destination->mode       = source->mode;
	destination->has_status = source->has_status;
	source->rows            = NULL;
	source->lines           = 0;
	source->width           = 0;
	(void)st_mutex_unlock(&destination->mutex);
	return 0;
}
