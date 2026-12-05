/* Terminal scrollback and native row capture. */
/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cterm_internal.h"
#include "cterm_render.h"
#include "io_error.h"
#include "st_session_history.h"

static void
cterm_history_push(struct cterminal *cterm, struct st_history_row *row)
{
	struct st_history_row *destination = &cterm->scrollback[cterm->backpos];
	st_history_row_clear(destination);
	*destination = *row;
	*row         = (struct st_history_row) {0};
	if (cterm->backfilled == cterm->backlines)
		cterm->backstart = (cterm->backstart + 1) % cterm->backlines;
	else
		++cterm->backfilled;
	cterm->backpos = (cterm->backpos + 1) % cterm->backlines;
}

bool
cterm_history_raster_changed(const struct cterminal *t, uint32_t pixel_width, uint32_t cell_height)
{
	if (t->backpartial)
		return t->backpartial->width != pixel_width || t->backpartial->height != cell_height;
	if (t->raster_suffix) {
		int                           last = t->backpos == 0 ? t->backlines - 1 : t->backpos - 1;
		const struct st_pixel_buffer *p    = t->scrollback[last].pixels;
		return p->width != pixel_width || p->height != cell_height;
	}
	return false;
}

int
cterm_history_append_pixels(struct cterminal *cterm, const struct st_pixel_buffer *strip, uint32_t cell_height)
{
	if (cterm->scrollback == NULL)
		return 0;
	if (!strip || !cell_height || !strip->height || cterm->backwidth <= 0
	    || strip->width < (uint32_t)cterm->backwidth || strip->width % (uint32_t)cterm->backwidth
	    || strip->height > SIZE_MAX - cterm->backpartial_rows)
		return IO_ERROR_INVALID_ARGUMENT;
	/* The terminal geometry setters finish the pending prefix before changing
	 * metrics. Refuse a strip supplied against an inconsistent physical grid. */
	if (cterm_history_raster_changed(cterm, strip->width, cell_height))
		return IO_ERROR_INVALID_ARGUMENT;
	uint32_t               old_rows  = cterm->backpartial_rows;
	size_t                 total     = (size_t)old_rows + strip->height;
	size_t                 full      = total / cell_height;
	uint32_t               remainder = (uint32_t)(total % cell_height);
	size_t                 count     = full + (remainder != 0);
	struct st_history_row *prepared  = calloc(count, sizeof(*prepared));
	if (!prepared)
		return IO_ERROR_OUT_OF_MEMORY;
	struct st_console_cell fill   = {0};
	int                    status = cterm_render_make_current_cell(cterm, &fill, ' ', 0);
	fill.flags |= ST_CONSOLE_CELL_PIXEL_GRAPHICS;
	fill.hyperlink = 0;
	bool alternate =
	    strip->alternate != NULL || (cterm->backpartial != NULL && cterm->backpartial->alternate != NULL);
	for (size_t row = 0; row < count && status == 0; ++row) {
		status = st_pixel_buffer_create(&prepared[row].pixels, strip->width, cell_height, alternate);
		if (status == 0 && (strip->fast_blink || (old_rows && cterm->backpartial->fast_blink)))
			status = st_pixel_buffer_ensure_fast_blink(prepared[row].pixels);
		if (status == 0)
			status = st_pixel_buffer_fill(prepared[row].pixels, ST_PIXEL_COLOR_RGB_TAG,
			    ST_PIXEL_COLOR_RGB_TAG);
	}
	for (size_t i = 0; status == 0 && i < full; ++i) {
		prepared[i].geometry =
		    (struct st_history_geometry) {cterm->backwidth, strip->width / cterm->backwidth, cell_height};
		prepared[i].graphics = true;
		size_t bytes         = (size_t)cterm->backwidth * sizeof(*prepared[i].cells);
		prepared[i].cells    = malloc(bytes);
		if (prepared[i].cells == NULL)
			status = IO_ERROR_OUT_OF_MEMORY;
		else
			for (int x = 0; x < cterm->backwidth; ++x)
				prepared[i].cells[x] = fill;
	}
	/* Prepare every row before publishing anything: allocation failure must
	 * leave both the ring and its pending RGB prefix intact. */
	if (status == 0) {
		for (size_t y = 0; y < total; ++y) {
			const struct st_pixel_buffer *source = y < old_rows ? cterm->backpartial : strip;
			size_t                        from   = (y < old_rows ? y : y - old_rows) * strip->width;
			struct st_pixel_buffer       *target = prepared[y / cell_height].pixels;
			size_t                        to     = y % cell_height * strip->width;
			st_pixel_buffer_copy_span(target, to, source, from, strip->width);
		}
		for (size_t row = 0; row < full; ++row) {
			cterm_history_push(cterm, &prepared[row]);
			if (cterm->raster_suffix < (size_t)cterm->backlines)
				++cterm->raster_suffix;
		}
		st_pixel_buffer_destroy(cterm->backpartial);
		cterm->backpartial = remainder == 0 ? NULL : prepared[full].pixels;
		if (remainder != 0)
			prepared[full].pixels = NULL;
		cterm->backpartial_rows = remainder;
		cterm->backpartial_cell = fill;
	}
	st_history_rows_free(prepared, count);
	return status;
}

size_t
cterm_history_rows(const struct cterminal *cterm)
{
	size_t rows = (size_t)cterm->backfilled + (cterm->backpartial_rows != 0);
	return rows > (size_t)cterm->backlines ? (size_t)cterm->backlines : rows;
}

static size_t
physical_row(const struct cterminal *t, size_t row)
{
	return ((size_t)t->backstart + row) % (size_t)t->backlines;
}

static size_t
logical_row(const struct cterminal *t, size_t row)
{
	/* The pending row consumes a slot in a full logical history. */
	return row + (t->backpartial_rows && t->backfilled == t->backlines);
}

static bool
partial_row(const struct cterminal *t, size_t logical)
{
	return t->backpartial_rows && logical >= (size_t)t->backfilled - t->raster_suffix;
}

int
st_cterm_history_geometry(const struct cterminal *t, size_t row, struct st_history_geometry *g)
{
	if (t == NULL || g == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	size_t history = cterm_history_rows(t);
	if (row >= history + (size_t)t->height)
		return IO_ERROR_OUT_OF_RANGE;
	if (row >= history) {
		g->columns = t->width;
		return st_console_cell_pixel_size(t->screen.console, &g->cell_width, &g->cell_height);
	}
	size_t logical = logical_row(t, row);
	if (partial_row(t, logical))
		*g = (struct st_history_geometry) {t->backwidth, t->backpartial->width / t->backwidth,
		    t->backpartial->height};
	else
		*g = t->scrollback[physical_row(t, logical)].geometry;
	return 0;
}

void
cterm_history_copy_cells(const struct cterminal *t, size_t row, struct st_console_cell *dest, size_t columns)
{
	size_t logical = logical_row(t, row);
	if (partial_row(t, logical)) {
		for (size_t x = 0; x < columns; ++x)
			dest[x] = t->backpartial_cell;
		return;
	}
	const struct st_history_row *source = &t->scrollback[physical_row(t, logical)];
	size_t count = source->geometry.columns < columns ? source->geometry.columns : columns;
	memcpy(dest, source->cells, count * sizeof(*dest));
	memset(dest + count, 0, (columns - count) * sizeof(*dest));
}

int
cterm_history_copy_pixels(const struct cterminal *cterm, size_t row, struct st_pixel_buffer **result)
{
	size_t logical = logical_row(cterm, row);
	if (!partial_row(cterm, logical)) {
		const struct st_history_row *source = &cterm->scrollback[physical_row(cterm, logical)];
		if (source->graphics && source->pixels)
			return st_pixel_buffer_clone(result, source->pixels);
		*result = NULL;
		return 0;
	}
	const struct st_pixel_buffer *partial = cterm->backpartial;
	struct st_pixel_buffer       *copy    = NULL;
	int status = st_pixel_buffer_create(&copy, partial->width, partial->height, true);
	if (status != 0)
		return status;
	st_pixel_buffer_fill(copy, ST_PIXEL_COLOR_RGB_TAG, ST_PIXEL_COLOR_RGB_TAG);
	size_t prefix   = (size_t)cterm->backfilled - cterm->raster_suffix;
	size_t first    = (logical - prefix) * partial->height;
	size_t pad      = partial->height - cterm->backpartial_rows;
	size_t complete = cterm->raster_suffix * partial->height;
	/* Align at the live boundary. Any padding belongs at the oldest end,
	 * never between a pending strip and the current screen. */
	for (size_t y = 0; y < partial->height; ++y) {
		if (first + y < pad)
			continue;
		size_t                        at     = first + y - pad;
		const struct st_pixel_buffer *source = partial;
		size_t                        sy;
		if (at < complete) {
			size_t physical = physical_row(cterm, prefix + at / partial->height);
			source          = cterm->scrollback[physical].pixels;
			sy              = at % partial->height;
		}
		else
			sy = at - complete;
		if (source->fast_blink && !copy->fast_blink) {
			status = st_pixel_buffer_ensure_fast_blink(copy);
			if (status != 0) {
				st_pixel_buffer_destroy(copy);
				return status;
			}
		}
		st_pixel_buffer_copy_span(copy, y * copy->width, source, sy * source->width, copy->width);
	}
	*result = copy;
	return 0;
}

static int
archive_view_row(struct cterminal *view, int row)
{
	struct cterminal *display = view->history_display;
	if (display->scrollback == NULL)
		return 0;
	uint32_t cw, ch, view_cw, view_ch, width, height;
	int      status = st_console_cell_pixel_size(view->screen.console, &view_cw, &view_ch);
	if (status == 0)
		status = st_console_cell_pixel_size(display->screen.console, &cw, &ch);
	if (status == 0)
		status = st_console_pixel_size(display->screen.console, &width, &height);
	if (status != 0)
		return status;
	uint64_t y = (uint64_t)(row - 1) * view_ch;
	if (y >= height)
		return 0;
	/* History surfaces use the physical console's cell grid. Pack the
	 * departing scanlines at native size even when the two fonts differ. */
	const struct st_console_rect strip    = {0, (uint32_t)y, (uint32_t)display->backwidth * cw,
            view_ch < height - y ? view_ch : (uint32_t)(height - y)};
	status                                = st_console_present(view->screen.console);
	return status ? status : cterm_history_archive_strip(display, &strip, ch);
}

static int
cterm_capture_row(struct cterminal *t, int x, int y, int width, struct st_history_row *result)
{
	struct st_history_row row     = {0};
	uint32_t              columns = (uint32_t)width;
	row.geometry.columns          = columns;
	row.cells                     = malloc((size_t)columns * sizeof(*row.cells));
	if (row.cells == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	int status =
	    st_console_cell_pixel_size(t->screen.console, &row.geometry.cell_width, &row.geometry.cell_height);
	if (status == 0 && !cterm_render_read_cells(t, x, y, x + width - 1, y, row.cells))
		status = IO_ERROR_IO;
	uint32_t capabilities = 0;
	if (status == 0)
		status = st_console_capabilities(t->screen.console, &capabilities);
	if (status == 0 && (capabilities & ST_CONSOLE_CAP_PIXELS)) {
		uint32_t                     cw = row.geometry.cell_width, ch = row.geometry.cell_height;
		const struct st_console_rect region = {(uint32_t)(x - 1) * cw, (uint32_t)(y - 1) * ch,
		    columns * cw, ch};
		status = st_history_capture_pixels(&row.pixels, t->screen.console, row.cells, columns, &region);
		row.graphics = row.pixels != NULL;
		if (!status && !row.graphics
		    && (t->emulation == CTERM_EMULATION_PRESTEL || t->emulation == CTERM_EMULATION_BEEB))
			status = st_console_teletext_row_layout(t->screen.console,
			    &(struct st_console_rect) {(uint32_t)x - 1, (uint32_t)y - 1, columns, 1}, &row.layout);
	}
	if (status == 0)
		*result = row;
	else
		st_history_row_clear(&row);
	return status;
}

int
st_cterm_history_row(struct cterminal *t, size_t row, struct st_history_row *result)
{
	struct st_history_row copy = {0};
	int                   status =
            result == NULL ? IO_ERROR_INVALID_ARGUMENT : st_cterm_history_geometry(t, row, &copy.geometry);
	if (status != 0)
		return status;
	size_t history = cterm_history_rows(t);
	if (row >= history)
		return cterm_capture_row(t, t->x, t->y + (int)(row - history), t->width, result);
	size_t logical = logical_row(t, row);
	if (!partial_row(t, logical))
		return st_history_row_clone(result, &t->scrollback[physical_row(t, logical)]);
	copy.cells = malloc((size_t)copy.geometry.columns * sizeof(*copy.cells));
	if (!copy.cells)
		return IO_ERROR_OUT_OF_MEMORY;
	cterm_history_copy_cells(t, row, copy.cells, copy.geometry.columns);
	copy.graphics = true;
	status        = cterm_history_copy_pixels(t, row, &copy.pixels);
	if (status == 0)
		*result = copy;
	else
		st_history_row_clear(&copy);
	return status;
}

int
cterm_history_prepare_boundary(struct cterminal *t, struct cterm_history_boundary *boundary)
{
	if (!t->backpartial_rows)
		return 0;
	size_t first = 0, count = cterm_history_rows(t);
	while (!partial_row(t, logical_row(t, first)))
		++first;
	struct st_history_row *rows = calloc(count - first, sizeof(*rows));
	if (rows == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	int status = 0;
	for (size_t i = first; status == 0 && i < count; ++i)
		status = st_cterm_history_row(t, i, &rows[i - first]);
	if (status == 0)
		*boundary = (struct cterm_history_boundary) {rows, first, count - first};
	else
		st_history_rows_free(rows, count - first);
	return status;
}

void
cterm_history_finish_boundary(struct cterminal *t, struct cterm_history_boundary *boundary, bool commit)
{
	if (commit) {
		if (boundary->rows) {
			t->backstart  = (int)physical_row(t, logical_row(t, 0));
			t->backpos    = (int)physical_row(t, boundary->first);
			t->backfilled = (int)boundary->first;
			for (size_t i = 0; i < boundary->count; ++i)
				cterm_history_push(t, &boundary->rows[i]);
			st_pixel_buffer_destroy(t->backpartial);
			t->backpartial      = NULL;
			t->backpartial_rows = 0;
		}
		t->raster_suffix = 0;
	}
	st_history_rows_free(boundary->rows, boundary->count);
}

int
cterm_history_grid_is_blank(struct cterminal *t, int width, int height, bool *blank)
{
	const struct st_console_rect grid = {t->x - 1, t->y - 1, width, height};
	return st_console_region_is_blank(t->screen.console, &grid, blank);
}

int
cterm_history_prepare_grid(struct cterminal *t, struct cterm_history_page *page, int width, int height)
{
	int status = cterm_history_prepare_boundary(t, &page->boundary);
	if (status != 0 || !t->backlines)
		return status;
	bool blank;
	status = cterm_history_grid_is_blank(t, width, height, &blank);
	if (status != 0 || blank)
		return status;
	/* Only the retained tail of the outgoing page can enter the ring. */
	page->count = height < t->backlines ? (size_t)height : (size_t)t->backlines;
	page->rows  = calloc(page->count, sizeof(*page->rows));
	if (!page->rows)
		return IO_ERROR_OUT_OF_MEMORY;
	for (size_t i = 0; status == 0 && i < page->count; ++i)
		status =
		    cterm_capture_row(t, t->x, t->y + height - (int)page->count + (int)i, width, &page->rows[i]);
	return status;
}

int
cterm_history_prepare_page(struct cterminal *t, struct cterm_history_page *page)
{
	return cterm_history_prepare_grid(t, page, t->width, t->height);
}

void
cterm_history_finish_page(struct cterminal *t, struct cterm_history_page *page, bool commit)
{
	cterm_history_finish_boundary(t, &page->boundary, commit);
	if (commit)
		for (size_t i = 0; i < page->count; ++i)
			cterm_history_push(t, &page->rows[i]);
	st_history_rows_free(page->rows, page->count);
}

int
cterm_reconfigure_page(struct cterminal *t, const struct st_console_config *config)
{
	struct cterm_history_page page = {0};
	int status = cterm_history_prepare_page(t, &page);
	if (status == 0)
		status = st_console_reconfigure(t->screen.console, config);
	cterm_history_finish_page(t, &page, status == 0);
	if (status == 0)
		t->backwidth = (int)config->columns;
	return status;
}

/* Stage the whole scroll before publishing any of its rows. */
static int
archive_cell_rows(struct cterminal *t, int x, int y, int width, size_t count, bool raster_scroll)
{
	struct st_history_row  single = {0};
	struct st_history_row *rows   = count == 1 ? &single : calloc(count, sizeof(*rows));
	if (!rows)
		return IO_ERROR_OUT_OF_MEMORY;
	int status = 0;
	for (size_t i = 0; !status && i < count; ++i)
		status = cterm_capture_row(t, x, y + (int)i, width, &rows[i]);
	if (!status && t->backpartial) {
		struct cterm_history_boundary boundary = {0};
		status                                 = cterm_history_prepare_boundary(t, &boundary);
		cterm_history_finish_boundary(t, &boundary, !status);
	}
	if (!status) {
		for (size_t i = 0; i < count; ++i) {
			if (raster_scroll && rows[i].pixels) {
				if (t->raster_suffix < (size_t)t->backlines)
					++t->raster_suffix;
			}
			else
				t->raster_suffix = 0;
			cterm_history_push(t, &rows[i]);
		}
	}
	if (rows == &single)
		st_history_row_clear(&single);
	else
		st_history_rows_free(rows, count);
	return status;
}

int
cterm_history_archive_strip(struct cterminal *t, const struct st_console_rect *strip, uint32_t cell_height)
{
	if (!t->scrollback)
		return 0;
	if (!strip || !cell_height || !strip->height || t->backwidth <= 0 || !strip->width
	    || strip->width % (uint32_t)t->backwidth || cterm_history_raster_changed(t, strip->width, cell_height))
		return IO_ERROR_INVALID_ARGUMENT;
	uint32_t cw = strip->width / (uint32_t)t->backwidth;
	if (!t->backpartial && strip->x % cw == 0 && strip->y % cell_height == 0
	    && strip->height % cell_height == 0) {
		return archive_cell_rows(t, 1 + (int)(strip->x / cw), 1 + (int)(strip->y / cell_height),
		    t->backwidth, strip->height / cell_height, true);
	}
	struct st_pixel_buffer *pixels = NULL;
	int                     status = st_history_capture_strip(&pixels, t->screen.console, strip);
	if (status == 0)
		status = cterm_history_append_pixels(t, pixels, cell_height);
	st_pixel_buffer_destroy(pixels);
	return status;
}

void
cterm_line_to_scrollback(struct cterminal *t, int y)
{
	if (t->history_display != NULL) {
		cterm_render_record_error(t, archive_view_row(t, y));
		return;
	}
	if (!t->scrollback)
		return;
	int status;
	if (t->device.pixel_history && t->backpartial) {
		uint32_t cw, ch;
		status = st_console_cell_pixel_size(t->screen.console, &cw, &ch);
		if (!status)
			status = cterm_history_archive_strip(t,
			    &(struct st_console_rect) {(uint32_t)(t->x - 1) * cw, (uint32_t)(y - 1) * ch,
				(uint32_t)t->width * cw, ch},
			    ch);
	}
	else
		status = archive_cell_rows(t, t->x, y, t->width, 1, t->device.pixel_history);
	cterm_render_record_error(t, status);
}
