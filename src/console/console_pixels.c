/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "console_color_rll.h"
#include "console_internal.h"
#include "io_error.h"

enum row_scale {
	ROW_SCALE_NORMAL,
	ROW_SCALE_TOP,
	ROW_SCALE_BOTTOM,
};

size_t
st_console_pixel_position_locked(const st_console_t *console, uint32_t x, uint32_t y)
{
	if (console->raster_parent != NULL)
		return st_console_pixel_position_locked(console->raster_parent,
		    (uint32_t)console->raster_x + (x - console->view_left * console->cell_width),
		    (uint32_t)console->raster_y + (y - console->view_top * console->cell_height));
	uint32_t text_width  = console->columns * console->cell_width;
	uint32_t text_height = console->rows * console->cell_height;
	uint32_t physical_y  = y;

	if (console->full_surface_scroll || (x < text_width && y < text_height)) {
		uint32_t height = console->full_surface_scroll ? console->pixels->height : text_height;

		physical_y =
		    y >= height - console->pixel_top ? y - (height - console->pixel_top) : console->pixel_top + y;
	}
	return (size_t)physical_y * console->pixels->width + x;
}

/* The caller provides a zero-initialized region, including clipped view margins. */
int
st_console_copy_pixels_locked(const st_console_t *console, struct st_pixel_buffer *destination,
    const struct st_console_rect *rectangle)
{
	const struct st_console_rect visible = st_console_visible_pixels(console);
	uint32_t left = rectangle->x > visible.x ? rectangle->x : visible.x;
	uint32_t right = rectangle->x + rectangle->width;
	if (right > visible.x + visible.width)
		right = visible.x + visible.width;
	if (console->pixels->fast_blink) {
		int status = st_pixel_buffer_ensure_fast_blink(destination);
		if (status != 0)
			return status;
	}
	for (uint32_t y = 0; y < rectangle->height; ++y) {
		uint32_t sy = rectangle->y + y;
		if (sy - visible.y >= visible.height)
			continue;
		for (uint32_t x = left; x < right;) {
			/* A fixed right margin sits outside the scrolling text ring. */
			uint32_t text_width = console->columns * console->cell_width;
			uint32_t end = x < text_width && text_width < right ? text_width : right;
			size_t from = st_console_pixel_position_locked(console, x, sy);
			size_t to = (size_t)y * destination->width + x - rectangle->x;
			st_pixel_buffer_copy_span(destination, to, console->pixels, from, end - x);
			x = end;
		}
	}
	return 0;
}

int
st_console_normalize_raster_locked(st_console_t *console)
{
	if (console->pixels == NULL || console->pixel_top == 0 || console->raster_parent != NULL)
		return 0;
	uint32_t width = console->full_surface_scroll ? console->pixels->width : console->columns * console->cell_width;
	uint32_t height = console->full_surface_scroll ? console->pixels->height : console->rows * console->cell_height;
	struct st_pixel_buffer *copy;
	int status = st_pixel_buffer_create(&copy, width, height, true);
	if (status != 0)
		return status;
	const struct st_console_rect area = {0, 0, width, height};
	status = st_console_copy_pixels_locked(console, copy, &area);
	if (status == 0) {
		console->pixel_top = 0;
		for (uint32_t y = 0; y < height; ++y)
			st_pixel_buffer_copy_span(console->pixels, (size_t)y * console->pixels->width,
			    copy, (size_t)y * width, width);
	}
	st_pixel_buffer_destroy(copy);
	return status;
}

int
st_console_set_full_surface_scroll(st_console_t *console, bool enabled)
{
	int status;

	if (console == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	status = st_rwlock_write_lock(st_console_state_lock(console));
	if (status != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (console->pixels == NULL)
		status = IO_ERROR_NOT_SUPPORTED;
	else if (console->full_surface_scroll == enabled)
		status = 0;
	else {
		status = st_console_normalize_raster_locked(console);
		if (status == 0)
			console->full_surface_scroll = enabled;
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

/* Cached for one raster pass, alongside the resolved glyph strike. */
struct underline_glyph {
	const uint8_t *bitmap;
	size_t         stride;
	uint32_t       width, height;
	uint16_t       identifier;
	bool           valid;
};

struct font_cache {
	uint32_t                       cell_width, cell_height;
	struct underline_glyph         underline;
	const struct st_console_font *font;
	const struct st_console_font *source;
	uint16_t                      identifier;
	bool                          valid;
	bool                          tall_pixels;
};

#define FAST_CELL_COUNT 128U

struct fast_cell {
	const uint8_t *glyph;
	size_t         row_stride;
	uint32_t       foreground;
	uint32_t       background;
	uint32_t       flags;
	bool           hyperlink;
	bool           hidden;
};

static const struct st_console_font *
cached_font(st_console_t *console, struct font_cache *cache, uint16_t identifier, uint32_t *glyph)
{
	if (!cache->valid || cache->identifier != identifier) {
		cache->font       = st_console_resolve_font_raster_locked(console, identifier, cache->cell_width,
		    cache->cell_height, &cache->source);
		cache->identifier = identifier;
		cache->valid      = true;
	}
	if (cache->source != cache->font && !st_console_font_remap_glyph(cache->source, cache->font, glyph))
		return cache->source;
	return cache->font;
}

static bool
prepare_fast_cell(st_console_t *console, const struct st_console_cell *cell, struct font_cache *font_cache,
    struct fast_cell *state)
{
	struct st_console_cell effective;

	st_console_effective_cell_locked(console, cell, &effective);
	cell                                      = &effective;
	uint16_t                      glyph_font  = st_console_cell_glyph_font(cell);
	uint32_t                      glyph_index = cell->glyph;
	const struct st_console_font *font        = cached_font(console, font_cache, glyph_font, &glyph_index);
	const uint8_t                *glyph;
	uint32_t                      glyph_width;
	size_t                        row_stride;
	uint32_t                      foreground = cell->foreground;
	uint32_t                      background = cell->background;

	if (font == NULL || !st_console_font_glyph(font, glyph_index, &glyph, &glyph_width, &row_stride)
	    || (console->color_emoji && st_console_font_color_glyph(font, glyph_index) != NULL) || glyph_width != 8
	    || font->height != console->cell_height || console->cell_width != 8
	    || (cell->flags & (ST_CONSOLE_CELL_SEPARATED | ST_CONSOLE_CELL_CONTINUATION
	                       | ST_CONSOLE_CELL_UNDERLINE_MASK | ST_CONSOLE_CELL_STRIKETHROUGH | ST_CONSOLE_CELL_OVERLINE)) != 0)
		return false;
	if ((cell->flags & ST_CONSOLE_CELL_REVERSE) != 0) {
		uint32_t swap = foreground;

		foreground = background;
		background = swap;
	}
	state->glyph      = glyph;
	state->row_stride = row_stride;
	state->foreground = st_console_raster_colour(console, foreground);
	state->background = st_console_raster_colour(console, background);
	state->flags      = cell->flags;
	state->hyperlink  = cell->hyperlink != 0;
	state->hidden =
	    (cell->flags & ST_CONSOLE_CELL_CONCEAL) != 0 && (cell->flags & ST_CONSOLE_CELL_REVEAL) == 0;
	return true;
}

static inline void
render_glyph_row(struct st_pixel_buffer *pixels, size_t at, uint32_t width, uint8_t bits,
    uint32_t foreground, uint32_t background, bool blink)
{
	/* Most eight-pixel glyph rows already have exactly the packed mask layout. */
	if (width == 8 && at % 8 == 0) {
		pixels->primary_foreground[at / 8] = bits;
		pixels->alternate_foreground[at / 8] = blink ? 0 : bits;
	}
	else {
		st_pixel_copy_bits(pixels->primary_foreground, at, &bits, 0, width);
		st_pixel_copy_bits(pixels->alternate_foreground, at, blink ? NULL : &bits, 0, width);
	}
	for (uint32_t px = 0; px < width; ++px) {
		bool set = (bits & (UINT8_C(0x80) >> px)) != 0;
		pixels->primary[at + px] = set ? foreground : background;
		pixels->alternate[at + px] = set && !blink ? foreground : background;
	}
}

static size_t
render_fast_cells(st_console_t *console, uint32_t x, uint32_t y, size_t count, struct font_cache *font_cache)
{
	struct fast_cell states[FAST_CELL_COUNT];
	size_t           prepared = 0;
	if (console->raster_parent != NULL) {
		struct st_console_rect v  = st_console_visible_pixels(console);
		uint32_t               px = x * console->cell_width - v.x, py = y * console->cell_height - v.y;
		if (px >= v.width || py >= v.height || console->cell_height > v.height - py)
			return 0;
		size_t visible = (v.width - px) / console->cell_width;
		if (count > visible)
			count = visible;
	}

	if (count > FAST_CELL_COUNT)
		count = FAST_CELL_COUNT;
	while (prepared < count) {
		const struct st_console_cell *cell =
		    st_console_cell_at(console, (size_t)y * console->columns + x + prepared);

		if (!prepare_fast_cell(console, cell, font_cache, &states[prepared]))
			break;
		++prepared;
	}
	if (prepared == 0)
		return 0;
	for (uint32_t py = 0; py < console->cell_height; ++py) {
		size_t pixel = st_console_pixel_position_locked(console, x * console->cell_width,
		    y * console->cell_height + py);
		bool   last  = py + 1 == console->cell_height;

		for (size_t i = 0; i < prepared; ++i) {
			const struct fast_cell *state = &states[i];
			uint8_t bits  = state->hidden ? 0 : state->glyph[(size_t)py * state->row_stride];
			bool    blink = (state->flags & ST_CONSOLE_CELL_BLINK) != 0;

			if (console->pixels->fast_blink)
				st_pixel_fill_bits(console->pixels->fast_blink, pixel, 8,
				    (state->flags & ST_CONSOLE_CELL_FAST_BLINK) != 0);
			if ((state->flags & ST_CONSOLE_CELL_BOLD) != 0)
				bits |= bits >> 1;
			if (!state->hidden && last && state->hyperlink)
				bits |= UINT8_C(0x88);
			render_glyph_row(console->pixels, pixel, 8, bits, state->foreground, state->background, blink);
			pixel += 8;
		}
	}
	return prepared;
}

static bool
row_bit(const uint8_t *row, uint32_t x)
{
	return (row[x / 8] & (uint8_t)(UINT8_C(0x80) >> (x % 8))) != 0;
}

static uint32_t
composite_rgb(st_console_t *console, const uint8_t *channels, uint32_t alpha, uint32_t background)
{
	uint32_t rgb;
	uint32_t result = ST_CONSOLE_COLOR_RGB_TAG | (background & ST_CONSOLE_COLOR_VIEW_RGB);

	if (alpha == 0)
		return background;
	rgb = ST_CONSOLE_COLOR_IS_RGB(background) ? background
	      : background <= UINT16_MAX          ? console->palette[background]
	                                          : 0;
	for (unsigned channel = 0; channel < 3; ++channel) {
		unsigned shift = (2 - channel) * 8;
		uint32_t value = (channels[channel] * alpha + ((rgb >> shift) & 255) * (255 - alpha) + 127) / 255;

		result |= value << shift;
	}
	return result;
}

static inline size_t
render_pixel_position(const st_console_t *console, const struct st_pixel_buffer *pixels, uint32_t x, uint32_t y)
{
	return pixels == console->pixels ? st_console_pixel_position_locked(console, x, y)
	                                 : (size_t)y * pixels->width + x;
}

static inline void
draw_text_pixel(struct st_pixel_buffer *pixels, size_t at, uint32_t value, uint32_t background,
    bool ink, bool blink)
{
	pixels->primary[at] = value;
	pixels->alternate[at] = blink ? background : value;
	st_pixel_set_foreground(pixels, at, ink, ink && !blink);
}

static void
draw_rule(struct st_pixel_buffer *pixels, size_t pixel, uint32_t width, uint32_t foreground, uint32_t background,
    bool blink)
{
	st_pixel_fill_bits(pixels->primary_foreground, pixel, width, true);
	st_pixel_fill_bits(pixels->alternate_foreground, pixel, width, !blink);
	for (uint32_t px = 0; px < width; ++px) {
		pixels->primary[pixel + px] = foreground;
		pixels->alternate[pixel + px] = blink ? background : foreground;
	}
}

static void
render_underline(st_console_t *console, struct st_pixel_buffer *pixels, const struct st_console_cell *cell,
    uint32_t x, uint32_t y, uint32_t draw_width, uint32_t draw_height, enum row_scale scale, uint32_t cell_width,
    uint32_t cell_height, struct underline_glyph *line, uint32_t foreground, uint32_t background)
{
	if (!line->valid || line->identifier != cell->font) {
		const struct st_console_font *source;
		const struct st_console_font *font =
		    st_console_resolve_font_raster_locked(console, cell->font, cell_width, cell_height, &source);
		line->bitmap = st_console_font_underscore(font, &line->width, &line->stride);
		line->height = font != NULL ? font->height : 0;
		line->identifier = cell->font;
		line->valid = true;
	}
	uint32_t first = 0, span = line->height;
	if (scale == ROW_SCALE_TOP && (cell->flags & ST_CONSOLE_CELL_DOUBLE_HEIGHT) != 0)
		span = (span + 1) / 2;
	else if (scale == ROW_SCALE_BOTTOM) {
		span /= 2;
		first = line->height - span;
	}
	for (uint32_t py = 0; py < draw_height; ++py) {
		if (line->bitmap != NULL) {
			uint32_t row = first + (uint32_t)((uint64_t)py * span / cell_height);
			if (row >= line->height)
				continue;
			const uint8_t *bits = line->bitmap + (size_t)row * line->stride;
			uint32_t byte = 0, whole = line->width / 8, tail = line->width % 8;
			while (byte < whole && bits[byte] == 0)
				++byte;
			if (byte == whole && (tail == 0 || (bits[byte] >> (8 - tail)) == 0))
				continue;
		}
		else if (py + 1 != cell_height)
			continue; /* Fonts without an underscore keep the single bottom rule. */
		size_t pixel = render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);
		draw_rule(pixels, pixel, draw_width, foreground, background,
		    (cell->flags & ST_CONSOLE_CELL_BLINK) != 0);
	}
}

/* Each half stores short row spans, matching contiguous raster writes. */
static void
render_color_rll(st_console_t *console, struct st_pixel_buffer *pixels, uint32_t x, uint32_t y,
    const struct st_console_cell *source, const struct st_console_font *font,
    const struct st_console_color_glyph *color, uint32_t glyph_width, uint32_t glyph_x, uint32_t first_y,
    uint32_t y_span, bool expanded, bool repeat_last, uint32_t foreground, uint32_t background,
    uint32_t draw_width, uint32_t draw_height, uint32_t cell_width, uint32_t cell_height)
{
	uint32_t                           width      = color->width == 0 ? glyph_width : color->width;
	uint32_t                           split      = width / 2;
	struct st_console_color_rll_cursor cursors[2] = {
	    {.next = color->rgba + 2},
	    {.next = color->rgba + st_console_color_rll_half_offset(color->rgba)},
	};
	struct st_console_color_rll_cursor row_cursors[2] = {0};
	uint32_t                           previous_y     = UINT32_MAX;
	uint32_t                           font_y = first_y, y_accumulator = 0;
	uint32_t                           y_step      = y_span / cell_height;
	uint32_t                           y_remainder = y_span % cell_height;
	uint32_t                           x_step      = font->width / cell_width;
	uint32_t                           x_remainder = font->width % cell_width;

	for (uint32_t py = 0; py < draw_height; ++py) {
		if (font_y == previous_y) {
			cursors[0] = row_cursors[0];
			cursors[1] = row_cursors[1];
		}
		else {
			row_cursors[0] = cursors[0];
			row_cursors[1] = cursors[1];
		}
		previous_y = font_y;
		size_t   pixel  = render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);
		uint32_t font_x = glyph_x, x_accumulator = 0;
		for (uint32_t px = 0; px < draw_width; ++px) {
			bool     gap   = expanded && px == font->width && !repeat_last;
			uint32_t value = background;
			bool     ink   = false;

			if (expanded)
				font_x = glyph_x + (px < font->width ? px : font->width - 1);
			if (!gap && font_y < font->height) {
				uint32_t       color_x  = color->width == 0
				                              ? font_x
				                              : (uint32_t)((uint64_t)font_x * width / glyph_width);
				bool           right    = color_x >= split;
				uint32_t       span     = right ? width - split : split;
				uint32_t       offset_x = right ? color_x - split : color_x;
				const uint8_t *argb =
				    st_console_color_rll_seek(&cursors[right], (size_t)font_y * span + offset_x);
				if (argb != NULL && argb[0] != 0) {
					ink = true;
					value = composite_rgb(console, argb + 1, argb[0], background);
				}
			}
			if (py + 1 == cell_height && source->hyperlink != 0 && (px & 3U) == 0) {
				ink = true;
				value = foreground;
			}
			draw_text_pixel(pixels, pixel + px, value, background, ink,
			    (source->flags & ST_CONSOLE_CELL_BLINK) != 0);
			if (!expanded) {
				font_x += x_step;
				x_accumulator += x_remainder;
				if (x_accumulator >= cell_width) {
					x_accumulator -= cell_width;
					++font_x;
				}
			}
		}
		font_y += y_step;
		y_accumulator += y_remainder;
		if (y_accumulator >= cell_height) {
			y_accumulator -= cell_height;
			++font_y;
		}
	}
}

static void
render_cell_pixels(st_console_t *console, struct st_pixel_buffer *pixels, const struct st_console_cell *source,
    uint32_t x, uint32_t y, enum row_scale row_scale, bool draw_glyph, struct font_cache *font_cache,
    uint32_t draw_width, uint32_t draw_height)
{
	uint32_t cell_width = font_cache->cell_width, cell_height = font_cache->cell_height;
	struct st_console_cell               effective;
	const struct st_console_font        *font;
	const uint8_t                       *glyph = NULL;
	const struct st_console_color_glyph *color = NULL;
	struct st_console_color_glyph        selected_color;
	uint32_t                             glyph_width      = 0;
	uint32_t                             glyph_x          = 0;
	size_t                               glyph_row_stride = 0;
	uint32_t                             foreground;
	uint32_t                             background;
	bool                                 hidden;
	uint16_t                             glyph_font;
	uint32_t                             glyph_index;

	st_console_effective_cell_locked(console, source, &effective);
	source      = &effective;
	if (pixels->fast_blink) {
		for (uint32_t py = 0; py < draw_height; ++py) {
			size_t at = render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);
			st_pixel_fill_bits(pixels->fast_blink, at, draw_width,
			    (source->flags & ST_CONSOLE_CELL_FAST_BLINK) != 0);
		}
	}
	glyph_font  = st_console_cell_glyph_font(source);
	glyph_index = source->glyph;
	font        = draw_glyph ? cached_font(console, font_cache, glyph_font, &glyph_index) : NULL;
	if (font != NULL && !st_console_font_glyph(font, glyph_index, &glyph, &glyph_width, &glyph_row_stride))
		font = NULL;
	if (font != NULL && glyph_width == font->width * 2 && (source->flags & ST_CONSOLE_CELL_CONTINUATION) != 0)
		glyph_x = font->width;
	if (console->color_emoji && font != NULL)
		color = st_console_font_color_glyph(font, glyph_index);
	if (color != NULL && color->tall_rgba != NULL && font_cache->tall_pixels) {
		selected_color      = *color;
		selected_color.rgba = color->tall_rgba;
		selected_color.size = color->tall_size;
		color               = &selected_color;
	}
	foreground = st_console_raster_colour(console, source->foreground);
	background = st_console_raster_colour(console, source->background);
	if ((source->flags & ST_CONSOLE_CELL_REVERSE) != 0) {
		uint32_t swap = foreground;

		foreground = background;
		background = swap;
	}
	hidden =
	    !draw_glyph
	    || ((source->flags & ST_CONSOLE_CELL_CONCEAL) != 0 && (source->flags & ST_CONSOLE_CELL_REVEAL) == 0);
	if (hidden) {
		for (uint32_t py = 0; py < draw_height; ++py) {
			size_t pixel =
			    render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);

			st_pixel_fill_bits(pixels->primary_foreground, pixel, draw_width, false);
			st_pixel_fill_bits(pixels->alternate_foreground, pixel, draw_width, false);
			for (uint32_t px = 0; px < draw_width; ++px) {
				pixels->primary[pixel + px]   = background;
				pixels->alternate[pixel + px] = background;
			}
		}
		return;
	}
	if (font == NULL) {
		for (uint32_t py = 0; py < draw_height; ++py) {
			size_t pixel =
			    render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);

			for (uint32_t px = 0; px < draw_width; ++px) {
				bool set = py + 1 == cell_height && source->hyperlink != 0 && (px & 3U) == 0;

				draw_text_pixel(pixels, pixel + px, set ? foreground : background, background,
				    set, (source->flags & ST_CONSOLE_CELL_BLINK) != 0);
			}
		}
		goto decorate;
	}
	if (color == NULL && row_scale == ROW_SCALE_NORMAL && font->width == 8 && glyph_width == 8
	    && cell_width == 8 && font->height == cell_height
	    && (source->flags & ST_CONSOLE_CELL_SEPARATED) == 0) {
		bool blink = (source->flags & ST_CONSOLE_CELL_BLINK) != 0;

		for (uint32_t py = 0; py < draw_height; ++py) {
			uint8_t bits  = glyph[(size_t)py * glyph_row_stride];
			size_t  pixel =
			    render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);

			if ((source->flags & ST_CONSOLE_CELL_BOLD) != 0)
				bits |= bits >> 1;
			if (py + 1 == cell_height && source->hyperlink != 0)
				bits |= UINT8_C(0x88);
			render_glyph_row(pixels, pixel, draw_width, bits, foreground, background, blink);
		}
		goto decorate;
	}
	{
		uint32_t font_y;
		uint32_t y_span;
		uint32_t y_accumulator = 0;
		uint32_t y_step;
		uint32_t y_remainder;
		uint32_t x_step      = font->width / cell_width;
		uint32_t x_remainder = font->width % cell_width;
		bool expanded = (console->video_flags & ST_CONSOLE_VIDEO_EXPAND) != 0 && font->width < UINT32_MAX
		                && font->width + 1 == cell_width;
		bool repeat_last = expanded && (console->video_flags & ST_CONSOLE_VIDEO_LINE_GRAPHICS_EXPAND) != 0
		                   && source->glyph >= UINT32_C(0xc0) && source->glyph <= UINT32_C(0xdf);
		bool separated   = (source->flags & ST_CONSOLE_CELL_SEPARATED) != 0 && source->glyph >= 160;
		/* Six mosaic blocks share two columns and three bands. Leave a third
		 * of a block clear at its left and bottom edges in cell coordinates. */
		uint32_t half_width = cell_width / 2, outer_band = cell_height / 3;
		uint32_t gap_x = (half_width + 1) / 3, gap_y = (outer_band + 1) / 3;

		if (row_scale == ROW_SCALE_TOP && (source->flags & ST_CONSOLE_CELL_DOUBLE_HEIGHT) != 0) {
			font_y = 0;
			y_span = (font->height + 1) / 2;
		}
		else if (row_scale == ROW_SCALE_BOTTOM) {
			y_span = font->height / 2;
			font_y = font->height - y_span;
		}
		else {
			font_y = 0;
			y_span = font->height;
		}
		if (color != NULL && color->row_stride == 0) {
			render_color_rll(console, pixels, x, y, source, font, color, glyph_width, glyph_x, font_y,
			    y_span, expanded, repeat_last, foreground, background, draw_width, draw_height,
			    cell_width, cell_height);
			goto decorate;
		}
		y_step      = y_span / cell_height;
		y_remainder = y_span % cell_height;
		for (uint32_t py = 0; py < draw_height; ++py) {
			const uint8_t *font_row =
			    font_y < font->height ? glyph + (size_t)font_y * glyph_row_stride : NULL;
			size_t pixel =
			    render_pixel_position(console, pixels, x * cell_width, y * cell_height + py);
			uint32_t font_x        = glyph_x;
			uint32_t x_accumulator = 0;
			bool mosaic_row_gap = false;
			if (separated) {
				uint32_t row = py;
				if (row_scale == ROW_SCALE_BOTTOM)
					row = (uint32_t)(((uint64_t)cell_height + py) / 2);
				else if (row_scale == ROW_SCALE_TOP && (source->flags & ST_CONSOLE_CELL_DOUBLE_HEIGHT))
					row /= 2;
				uint32_t band_end = row < outer_band ? outer_band
				    : row < cell_height - outer_band ? cell_height - outer_band : cell_height;
				mosaic_row_gap = row >= band_end - gap_y;
			}
			for (uint32_t px = 0; px < draw_width; ++px) {
				bool expansion_gap = expanded && px == font->width && !repeat_last;
				bool set;

				if (expanded)
					font_x = glyph_x + (px < font->width ? px : font->width - 1);
				set = !expansion_gap && font_row != NULL && row_bit(font_row, font_x);

				if (color == NULL && !set && !expansion_gap && font_row != NULL
				    && (source->flags & ST_CONSOLE_CELL_BOLD) != 0 && font_x != 0)
					set = row_bit(font_row, font_x - 1);
				if (separated && (mosaic_row_gap || px < gap_x || (px >= half_width && px < half_width + gap_x)))
					set = false;
				uint32_t value = set ? foreground : background;
				if (color != NULL) {
					set = false;
					value = background;
					if (!expansion_gap && font_y < font->height) {
						uint32_t color_x = color->width == 0
						                       ? font_x
						                       : (uint32_t)((uint64_t)font_x * color->width
						                                    / glyph_width);
						const uint8_t *rgba = color->rgba
						                      + (size_t)font_y * color->row_stride
						                      + (size_t)color_x * 4;
						set = rgba[3] != 0;
						value = composite_rgb(console, rgba, rgba[3], background);
					}
				}
				if (source->hyperlink != 0 && py + 1 == cell_height && (px & 3U) == 0) {
					set = true;
					value = foreground;
				}
				draw_text_pixel(pixels, pixel + px, value, background, set,
				    (source->flags & ST_CONSOLE_CELL_BLINK) != 0);
				if (!expanded) {
					font_x += x_step;
					x_accumulator += x_remainder;
					if (x_accumulator >= cell_width) {
						x_accumulator -= cell_width;
						++font_x;
					}
				}
			}
			font_y += y_step;
			y_accumulator += y_remainder;
			if (y_accumulator >= cell_height) {
				y_accumulator -= cell_height;
				++font_y;
			}
		}
	}

decorate:
	if ((source->flags & ST_CONSOLE_CELL_OVERLINE) != 0 && row_scale != ROW_SCALE_BOTTOM) {
		size_t at = render_pixel_position(console, pixels, x * cell_width, y * cell_height);
		draw_rule(pixels, at, draw_width, foreground, background,
		    (source->flags & ST_CONSOLE_CELL_BLINK) != 0);
	}
	if ((source->flags & ST_CONSOLE_CELL_STRIKETHROUGH) != 0
	    && !(row_scale == ROW_SCALE_TOP && (source->flags & ST_CONSOLE_CELL_DOUBLE_HEIGHT))) {
		/* A double-height character crosses its midpoint at the start of the lower half. */
		uint32_t row = row_scale == ROW_SCALE_BOTTOM ? 0 : cell_height / 2;
		if (row < draw_height) {
			size_t at = render_pixel_position(console, pixels, x * cell_width, y * cell_height + row);
			draw_rule(pixels, at, draw_width, foreground, background,
			    (source->flags & ST_CONSOLE_CELL_BLINK) != 0);
		}
	}
	if ((source->flags & ST_CONSOLE_CELL_DOUBLE_UNDERLINE) != 0) {
		for (uint32_t offset = 1; offset <= 3 && offset <= cell_height; offset += 2) {
			uint32_t row = cell_height - offset;
			if (row < draw_height) {
				size_t at =
				    render_pixel_position(console, pixels, x * cell_width, y * cell_height + row);
				draw_rule(pixels, at, draw_width, foreground, background,
				    (source->flags & ST_CONSOLE_CELL_BLINK) != 0);
			}
		}
	}
	else if ((source->flags & ST_CONSOLE_CELL_UNDERLINE) != 0)
		render_underline(console, pixels, source, x, y, draw_width, draw_height, row_scale, cell_width,
		    cell_height, &font_cache->underline, foreground, background);
}

static void
render_cell(st_console_t *console, uint32_t x, uint32_t y, enum row_scale row_scale, struct font_cache *font_cache)
{
	size_t                        index      = (size_t)y * console->columns + x;
	const struct st_console_cell *cell       = st_console_cell_at(console, index);
	const struct st_console_cell *source     = cell;
	bool                          draw_glyph = true;
	uint32_t                      draw_width, draw_height;

	st_console_raster_cell_clip(console, x, y, &draw_width, &draw_height);
	if (draw_width != 0 && draw_height != 0) {
		if (row_scale == ROW_SCALE_BOTTOM) {
			if ((cell->flags & ST_CONSOLE_CELL_TERMINAL_FONT) != 0)
				source = st_console_cell_at(console, (size_t)(y - 1) * console->columns + x);
			draw_glyph = (source->flags & ST_CONSOLE_CELL_DOUBLE_HEIGHT) != 0;
		}
		render_cell_pixels(console, console->pixels, source, x, y, row_scale, draw_glyph, font_cache,
		    draw_width, draw_height);
	}
}

int
st_console_set_display_origin(st_console_t *console, uint32_t rows, uint32_t x, uint32_t y)
{
	if (!console || console->raster_parent)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = 0;
	if (rows > console->rows || !console->cell_height || rows > UINT32_MAX / console->cell_height
	    || y > rows * console->cell_height
	    || (x && (!console->pixels || rows != console->rows || x >= console->pixels->width)))
		status = IO_ERROR_OUT_OF_RANGE;
	else if (x != console->origin_x || y != console->origin_y || ((x || y) && rows != console->origin_rows)) {
		console->origin_rows   = (x || y) ? rows : 0;
		console->origin_x      = x;
		console->origin_y      = y;
		console->changed       = true;
		if (console->pixels) {
			console->pixel_damage =
			    (struct st_console_rect) {0, 0, console->pixels->width, console->pixels->height};
			console->pixel_damage_valid = true;
		}
		status = st_console_finish_change_locked(console);
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

static bool
double_height_row(const st_console_t *console, uint32_t y)
{
	const uint32_t                flags = ST_CONSOLE_CELL_SAA5050 | ST_CONSOLE_CELL_DOUBLE_HEIGHT;
	const struct st_console_cell *cells = st_console_cell_at(console, (size_t)y * console->columns);
	for (uint32_t x = 0; x < console->columns; ++x)
		if ((cells[x].flags & flags) == flags)
			return true;
	return false;
}

int
st_console_teletext_row_layout(st_console_t *console, const struct st_console_rect *rect,
    struct st_console_text_row_layout *result)
{
	if (!console || !rect || !result || rect->height != 1)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_rwlock_read_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int                               status = 0;
	struct st_console_text_row_layout layout = {0};
	if (!st_console_rect_valid(console, rect))
		status = IO_ERROR_OUT_OF_RANGE;
	else {
		uint32_t first = rect->y;
		while (first && double_height_row(console, first - 1))
			--first;
		if ((rect->y - first) % 2) {
			size_t bytes       = (size_t)rect->width * sizeof(*layout.upper_cells);
			layout.upper_cells = malloc(bytes);
			if (layout.upper_cells)
				memcpy(layout.upper_cells,
				    st_console_cell_at(console,
					(size_t)(rect->y - 1) * console->columns + rect->x),
				    bytes);
			else
				status = IO_ERROR_OUT_OF_MEMORY;
		}
		else
			layout.double_top = rect->y + 1 < console->rows && double_height_row(console, rect->y);
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	if (!status)
		*result = layout;
	return status;
}

int
st_console_render_text_row(st_console_t *console, const struct st_console_cell *cells, uint32_t columns,
    uint32_t cell_width, uint32_t cell_height, const struct st_console_text_row_layout *layout,
    struct st_pixel_buffer **result)
{
	if (!console || !cells || !layout || !columns || !cell_width || !cell_height
	    || columns > UINT32_MAX / cell_width || !result)
		return IO_ERROR_INVALID_ARGUMENT;
	struct st_pixel_buffer *row;
	int                     status = st_pixel_buffer_create(&row, columns * cell_width, cell_height, true);
	if (status != 0)
		return status;
	if (st_rwlock_read_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS) {
		st_pixel_buffer_destroy(row);
		return IO_ERROR_IO;
	}
	struct font_cache cache = {.cell_width = cell_width, .cell_height = cell_height};
	enum row_scale    scale = layout->upper_cells  ? ROW_SCALE_BOTTOM
	                          : layout->double_top ? ROW_SCALE_TOP
	                                               : ROW_SCALE_NORMAL;
	if (console->aspect_width && console->pixels)
		cache.tall_pixels = ((double)console->pixels->width * console->aspect_height)
		                        / ((double)console->pixels->height * console->aspect_width)
		                    >= 1.1;
	for (uint32_t x = 0; x < columns; ++x) {
		const struct st_console_cell *cell = &cells[x];
		if (layout->upper_cells && (cell->flags & ST_CONSOLE_CELL_TERMINAL_FONT))
			cell = &layout->upper_cells[x];
		bool draw_glyph = scale != ROW_SCALE_BOTTOM || (cell->flags & ST_CONSOLE_CELL_DOUBLE_HEIGHT);
		if ((cell->flags & ST_CONSOLE_CELL_FAST_BLINK) && !row->fast_blink) {
			status = st_pixel_buffer_ensure_fast_blink(row);
			if (status != 0)
				break;
		}
		render_cell_pixels(console, row, cell, x, 0, scale, draw_glyph, &cache, cell_width, cell_height);
	}
	if (status == 0) {
		for (size_t i = 0; i < (size_t)row->width * row->height; ++i) {
			if (row->primary[i] <= UINT16_MAX)
				row->primary[i] = ST_PIXEL_COLOR_RGB_TAG | console->palette[row->primary[i]];
			if (row->alternate[i] <= UINT16_MAX)
				row->alternate[i] = ST_PIXEL_COLOR_RGB_TAG | console->palette[row->alternate[i]];
		}
		*result = row;
	}
	else
		st_pixel_buffer_destroy(row);
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

int
st_console_write_status_row(st_console_t *console, const struct st_console_cell *cells, size_t count)
{
	if (console == NULL || (cells == NULL && count != 0) || console->raster_parent != NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (cells == NULL) {
		bool visible = st_console_status_pixels_locked(console) != NULL;
		st_pixel_buffer_destroy(console->status_pixels);
		console->status_pixels  = NULL;
		console->status_visible = false;
		int status              = 0;
		if (visible) {
			st_console_dirty_rows(console, console->rows - 1, console->rows);
			status = st_console_finish_change_locked(console);
		}
		(void)st_rwlock_unlock(st_console_state_lock(console));
		return status;
	}
	uint32_t                width  = console->columns * console->cell_width;
	uint32_t                height = console->cell_height;
	struct st_pixel_buffer *row    = console->status_pixels;
	int                     status = console->pixels == NULL     ? IO_ERROR_NOT_SUPPORTED
	                                 : count != console->columns ? IO_ERROR_OUT_OF_RANGE
	                                                             : 0;
	if (status == 0 && (row == NULL || row->width != width || row->height != height)) {
		status = st_pixel_buffer_create(&row, width, height, true);
		if (status == 0) {
			st_pixel_buffer_destroy(console->status_pixels);
			console->status_pixels = row;
		}
	}
	if (status == 0 && !row->fast_blink) {
		for (size_t x = 0; x < count; ++x)
			if (cells[x].flags & ST_CONSOLE_CELL_FAST_BLINK) {
				status = st_pixel_buffer_ensure_fast_blink(row);
				break;
			}
	}
	if (status == 0) {
		struct font_cache cache = {.cell_width = console->cell_width, .cell_height = console->cell_height};
		if (console->aspect_width != 0)
			cache.tall_pixels = ((double)console->pixels->width * console->aspect_height)
			                        / ((double)console->pixels->height * console->aspect_width)
			                    >= 1.1;
		for (uint32_t x = 0; x < console->columns; x++)
			render_cell_pixels(console, row, &cells[x], x, 0, ROW_SCALE_NORMAL, true, &cache,
			    console->cell_width, height);
		if (console->status_visible) {
			st_console_dirty_rows(console, console->rows - 1, console->rows);
			status = st_console_finish_change_locked(console);
		}
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

int
st_console_show_status_row(st_console_t *console, bool visible)
{
	if (console == NULL || console->raster_parent != NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = 0;
	if (console->status_visible != visible) {
		console->status_visible = visible;
		if (console->status_pixels != NULL) {
			st_console_dirty_rows(console, console->rows - 1, console->rows);
			status = st_console_finish_change_locked(console);
		}
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

int
st_console_rasterize_locked(st_console_t *console, bool force)
{
	bool              previous_top = false;
	struct font_cache font_cache   = {.cell_width = console->cell_width, .cell_height = console->cell_height};

	if (console->pixels == NULL || (console->raster_parent != NULL && !console->raster_enabled))
		return 0;
	/* Moving an aperture exposes retained cells even when their contents
	 * match the drawn-cell cache. Coalesce moves in the same update. */
	if (console->view_repaint) {
		console->view_repaint = false;
		if (!console->view_hidden) {
			for (uint32_t y = 0; y < console->view_rows; ++y) {
				size_t index =
				    (size_t)(console->view_top + y) * console->columns + console->view_left;
				struct st_console_cell *row = st_console_drawn_at(console, index);
				for (uint32_t x = 0; x < console->view_columns; ++x)
					row[x].flags |= ST_CONSOLE_RASTER_INVALID;
			}
		}
	}
	/* Choose the nearer of square pixels and 6:5 tall pixels. The midpoint
	 * is 11:10; use the whole native raster, including mode margins. */
	if (console->aspect_width != 0) {
		double pixel_ratio     = ((double)console->pixels->width * console->aspect_height)
		                         / ((double)console->pixels->height * console->aspect_width);
		font_cache.tall_pixels = pixel_ratio >= 1.1;
	}
	for (uint32_t y = 0; y < console->rows; ++y) {
		enum row_scale          scale = ROW_SCALE_NORMAL;
		bool                    row_changed;
		struct st_console_cell *cells = st_console_cell_at(console, (size_t)y * console->columns);
		struct st_console_cell *drawn = st_console_drawn_at(console, (size_t)y * console->columns);

		if (previous_top) {
			scale        = ROW_SCALE_BOTTOM;
			previous_top = false;
		}
		else if (y + 1 < console->rows && double_height_row(console, y)) {
			scale        = ROW_SCALE_TOP;
			previous_top = true;
		}
		row_changed = console->raster_rows[st_console_row_index(console, y)] != (uint8_t)scale;
		for (uint32_t x = 0; x < console->columns;) {
			const struct st_console_cell *cell = &cells[x];
			uint32_t                      end;

			if (!force && !row_changed && (drawn[x].flags & ST_CONSOLE_RASTER_INVALID) == 0
			    && st_console_cells_equal(cell, &drawn[x])) {
				++x;
				continue;
			}
			uint32_t flags = cell->flags;
			end = x + 1;
			while (end < console->columns) {
				cell = &cells[end];
				if (!force && !row_changed && (drawn[end].flags & ST_CONSOLE_RASTER_INVALID) == 0
				    && st_console_cells_equal(cell, &drawn[end]))
					break;
				flags |= cell->flags;
				++end;
			}
			if ((flags & ST_CONSOLE_CELL_FAST_BLINK) && !console->pixels->fast_blink) {
				int status = st_pixel_buffer_ensure_fast_blink(console->pixels);
				if (status != 0)
					return status;
			}
			uint32_t first = x;
			while (x < end) {
				size_t n = scale == ROW_SCALE_NORMAL
				               ? render_fast_cells(console, x, y, end - x, &font_cache)
				               : 0;
				if (n == 0) {
					render_cell(console, x, y, scale, &font_cache);
					/* Prestel's lower half is derived from the upper cell. */
					if (scale == ROW_SCALE_TOP) {
						size_t below = (size_t)(y + 1) * console->columns + x;
						if (st_console_cell_at(console, below)->flags
						    & ST_CONSOLE_CELL_TERMINAL_FONT)
							st_console_drawn_at(console, below)->flags |=
							    ST_CONSOLE_RASTER_INVALID;
					}
					n = 1;
				}
				x += (uint32_t)n;
			}
			/* Copying the logical cells also retires RASTER_INVALID. */
			memcpy(drawn + first, cells + first, (end - first) * sizeof(*drawn));
			if (console->raster_parent != NULL) {
				size_t base = (size_t)st_console_row_index(console, y) * console->columns;
				for (uint32_t col = first; col < end; ++col)
					console->view_text_batch[base + col] = console->view_batch;
				st_console_view_pixels_written_locked(console, first * console->cell_width,
				    y * console->cell_height, (end - first) * console->cell_width,
				    console->cell_height);
			}
			else {
				for (uint32_t col = first; col < end; ++col)
					cells[col].flags |= ST_CONSOLE_CELL_DIRTY;
			}
		}
		console->raster_rows[st_console_row_index(console, y)] = (uint8_t)scale;
	}
	console->raster_current = true;
	return 0;
}

static void
copy_pixel_row_locked(st_console_t *console, uint32_t from, uint32_t to, size_t bytes)
{
	size_t source = st_console_pixel_position_locked(console, 0, from);
	size_t target = st_console_pixel_position_locked(console, 0, to);

	st_pixel_buffer_copy_span(console->pixels, target, console->pixels, source, bytes / sizeof(uint32_t));
}

static void
move_raster_locked(st_console_t *console, const struct st_console_rect *source, uint32_t destination_x,
    uint32_t destination_y, bool metadata)
{
	bool   backwards;
	bool   full_scroll_up;
	bool   full_scroll_down;
	size_t cell_bytes;
	size_t pixel_bytes;

	if (console->pixels == NULL || source->width == 0 || source->height == 0
	    || (source->x == destination_x && source->y == destination_y))
		return;
	console->raster_current = false;
	backwards               = destination_y > source->y;
	cell_bytes              = (size_t)source->width * sizeof(console->drawn_cells[0]);
	pixel_bytes = (size_t)source->width * console->cell_width * sizeof(console->pixels->primary[0]);
	if (console->raster_parent != NULL) {
		struct st_console_rect v = st_console_visible_pixels(console);
		/* Offsets within each moved row for which both ends have pixels. */
		uint32_t sx = source->x * console->cell_width, dx = destination_x * console->cell_width;
		uint32_t min_x = sx < dx ? sx : dx, max_x = sx < dx ? dx : sx;
		uint32_t first = v.x > min_x ? v.x - min_x : 0;
		uint32_t end   = v.x + v.width > max_x ? v.x + v.width - max_x : 0;
		if (end > source->width * console->cell_width)
			end = source->width * console->cell_width;
		for (uint32_t i = 0; i < source->height; i++) {
			uint32_t row = backwards ? source->height - i - 1 : i;
			uint32_t sy = source->y + row, dy = destination_y + row;
			if (metadata) {
				memmove(console->view_text_batch
				            + st_console_cell_index(console,
						(size_t)dy * console->columns + destination_x),
				    console->view_text_batch
				        + st_console_cell_index(console,
					    (size_t)sy * console->columns + source->x),
				    source->width * sizeof(*console->view_text_batch));
				memmove(st_console_drawn_at(console,
					    (size_t)dy * console->columns + destination_x),
				    st_console_drawn_at(console, (size_t)sy * console->columns + source->x),
				    cell_bytes);
				if (source->x == 0 && destination_x == 0 && source->width == console->columns)
					console->raster_rows[st_console_row_index(console, dy)] =
					    console->raster_rows[st_console_row_index(console, sy)];
			}
			/* A clipped text window can bring logical cells into view for
			 * which there were no source pixels to move. The drawn-cell
			 * cache follows the source row during a circular scroll. */
			if ((console->view_rows < console->rows || console->view_columns < console->columns)
			    && dy - console->view_top < console->view_rows) {
				uint32_t start =
				    destination_x < console->view_left ? console->view_left - destination_x : 0;
				uint32_t limit = console->view_left + console->view_columns;
				limit          = destination_x < limit ? limit - destination_x : 0;
				if (limit > source->width)
					limit = source->width;
				size_t cell = metadata ? (size_t)dy * console->columns + destination_x
				                       : (size_t)sy * console->columns + source->x;
				for (uint32_t col = start; col < limit; ++col)
					if (sy - console->view_top >= v.height / console->cell_height
					    || col * console->cell_width < first
					    || (col + 1) * console->cell_width > end)
						st_console_drawn_at(console, cell + col)->flags |=
						    ST_CONSOLE_RASTER_INVALID;
			}
			if (first >= end)
				continue;
			for (uint32_t py = 0; py < console->cell_height; ++py) {
				uint32_t from_y = sy * console->cell_height + py,
					 to_y   = dy * console->cell_height + py;
				if (from_y - v.y >= v.height || to_y - v.y >= v.height)
					continue;
				size_t from  = st_console_pixel_position_locked(console, sx + first, from_y);
				size_t to    = st_console_pixel_position_locked(console, dx + first, to_y);
				st_pixel_buffer_copy_span(console->pixels, to, console->pixels, from, end - first);
			}
		}
		uint32_t sy = source->y * console->cell_height, dy = destination_y * console->cell_height;
		uint32_t min_y = sy < dy ? sy : dy, max_y = sy > dy ? sy : dy;
		uint32_t top    = min_y < v.y ? v.y - min_y : 0;
		uint32_t bottom = max_y < v.y + v.height ? v.y + v.height - max_y : 0;
		if (bottom > source->height * console->cell_height)
			bottom = source->height * console->cell_height;
		if (end > first && bottom > top)
			st_console_view_pixels_written_locked(console, dx + first, dy + top, end - first,
			    bottom - top);
		return;
	}
	full_scroll_up   = source->x == 0 && destination_x == 0 && source->width == console->columns
	                   && destination_y == 0 && source->y > 0 && source->height == console->rows - source->y;
	full_scroll_down = source->x == 0 && destination_x == 0 && source->width == console->columns
	                   && source->y == 0 && destination_y > 0
	                   && source->height == console->rows - destination_y;
	/* Origin rotation is valid only for move-and-clear: a plain move must
	 * retain the old exposed source pixels, including pixel graphics. */
	if (!metadata && (full_scroll_up || full_scroll_down)) {
		uint32_t text_height =
		    console->full_surface_scroll ? console->pixels->height : console->rows * console->cell_height;
		uint32_t shift = (full_scroll_up ? source->y : destination_y) * console->cell_height;

		if (full_scroll_up) {
			console->pixel_top += shift;
			if (console->pixel_top >= text_height)
				console->pixel_top -= text_height;
		}
		else if (console->pixel_top < shift)
			console->pixel_top += text_height - shift;
		else
			console->pixel_top -= shift;
		return;
	}
	if (!metadata && source->x == 0 && destination_x == 0 && source->width == console->columns
	    && (!console->full_surface_scroll
	        || (console->pixel_extra_width == 0 && console->pixel_extra_height == 0))) {
		uint32_t height = console->rows * console->cell_height;
		uint32_t shift =
		    (backwards ? destination_y - source->y : source->y - destination_y) * console->cell_height;
		uint32_t first = (backwards ? source->y : destination_y) * console->cell_height;
		uint32_t end   = ((backwards ? destination_y : source->y) + source->height) * console->cell_height;

		/* As with the cell ring, only rows outside the scroll region
		 * require copying. Keep status rows and non-text margins fixed. */
		if (!backwards) {
			for (uint32_t y = first; y-- > 0;)
				copy_pixel_row_locked(console, y, (y + shift) % height, pixel_bytes);
			for (uint32_t y = height; y-- > end;)
				copy_pixel_row_locked(console, y, (y + shift) % height, pixel_bytes);
			console->pixel_top = (console->pixel_top + shift) % height;
		}
		else {
			for (uint32_t y = end; y < height; ++y)
				copy_pixel_row_locked(console, y, (y + height - shift) % height, pixel_bytes);
			for (uint32_t y = 0; y < first; ++y)
				copy_pixel_row_locked(console, y, (y + height - shift) % height, pixel_bytes);
			console->pixel_top = (console->pixel_top + height - shift) % height;
		}
		return;
	}
	for (uint32_t row_index = 0; row_index < source->height; ++row_index) {
		uint32_t row         = backwards ? source->height - row_index - 1 : row_index;
		uint32_t source_y    = source->y + row;
		uint32_t target_y    = destination_y + row;
		size_t   source_cell = (size_t)source_y * console->columns + source->x;
		size_t   target_cell = (size_t)target_y * console->columns + destination_x;

		if (metadata) {
			memmove(st_console_drawn_at(console, target_cell),
			    st_console_drawn_at(console, source_cell), cell_bytes);
			if (source->x == 0 && destination_x == 0 && source->width == console->columns)
				console->raster_rows[st_console_row_index(console, target_y)] =
				    console->raster_rows[st_console_row_index(console, source_y)];
		}
		for (uint32_t py = 0; pixel_bytes != 0 && py < console->cell_height; ++py) {
			size_t source_pixel = st_console_pixel_position_locked(console,
			    source->x * console->cell_width, source_y * console->cell_height + py);
			size_t target_pixel = st_console_pixel_position_locked(console,
			    destination_x * console->cell_width, target_y * console->cell_height + py);

			st_pixel_buffer_copy_span(console->pixels, target_pixel, console->pixels, source_pixel,
			    pixel_bytes / sizeof(uint32_t));
		}
	}
}

void
st_console_move_raster_locked(st_console_t *console, const struct st_console_rect *source, uint32_t destination_x,
    uint32_t destination_y)
{
	move_raster_locked(console, source, destination_x, destination_y, true);
}

void
st_console_move_pixels_locked(st_console_t *console, const struct st_console_rect *source, uint32_t destination_x,
    uint32_t destination_y)
{
	move_raster_locked(console, source, destination_x, destination_y, false);
}

static bool
pixel_rect_valid(const st_console_t *console, const struct st_console_rect *rect)
{
	return console->pixels != NULL && rect != NULL && rect->width != 0 && rect->height != 0
	       && rect->x < console->pixels->width && rect->y < console->pixels->height
	       && rect->width <= console->pixels->width - rect->x
	       && rect->height <= console->pixels->height - rect->y;
}

static bool
pixel_changes_supported(const st_console_t *console)
{
	return console->display->backend_ops == NULL || console->display->backend_ops->presents_pixels;
}

int
st_console_pixel_size(st_console_t *console, uint32_t *width, uint32_t *height)
{
	int status;

	if (console == NULL || width == NULL || height == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	status = st_rwlock_read_lock(st_console_state_lock(console));
	if (status != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (console->pixels == NULL)
		status = IO_ERROR_NOT_SUPPORTED;
	else {
		*width  = console->pixels->width;
		*height = console->pixels->height;
		status  = 0;
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

static void
damage_pixel_cells(st_console_t *console, int64_t left, int64_t top, int64_t right, int64_t bottom, bool graphics)
{
	uint32_t first_x;
	uint32_t first_y;
	uint32_t last_x;
	uint32_t last_y;

	if (left < 0)
		left = 0;
	if (top < 0)
		top = 0;
	if (right > console->pixels->width)
		right = console->pixels->width;
	if (bottom > console->pixels->height)
		bottom = console->pixels->height;
	if (left >= right || top >= bottom)
		return;
	struct st_console_rect area = {(uint32_t)left, (uint32_t)top, (uint32_t)(right - left),
	    (uint32_t)(bottom - top)};
	if (console->raster_parent == NULL) {
		st_console_rect_accumulate(&console->pixel_damage, &console->pixel_damage_valid, &area);
		if ((uint32_t)right > console->columns * console->cell_width
		    || (uint32_t)bottom > console->rows * console->cell_height)
			console->pixel_surface_dirty = true;
	}
	console->changed = true;
	if (!graphics)
		return;
	first_x = area.x / console->cell_width;
	first_y = area.y / console->cell_height;
	last_x  = ((uint32_t)right - 1) / console->cell_width;
	last_y  = ((uint32_t)bottom - 1) / console->cell_height;
	if (last_x >= console->columns)
		last_x = console->columns - 1;
	if (last_y >= console->rows)
		last_y = console->rows - 1;

	for (uint32_t y = first_y; y <= last_y; ++y) {
		for (uint32_t x = first_x; x <= last_x; ++x) {
			size_t                  index = (size_t)y * console->columns + x;
			struct st_console_cell *cell  = st_console_cell_at(console, index);

			cell->flags |= ST_CONSOLE_CELL_PIXEL_GRAPHICS;
			/* This raster write supersedes pending text invalidation,
			 * including a clear whose blank cells compared unchanged. */
			struct st_console_cell *drawn = st_console_drawn_at(console, index);
			if (console->raster_current)
				drawn->flags = cell->flags;
			else
				*drawn = *cell;
		}
	}
}

static void
mark_pixel_cells(st_console_t *console, int64_t left, int64_t top, int64_t right, int64_t bottom)
{
	damage_pixel_cells(console, left, top, right, bottom, true);
	if (console->raster_parent != NULL)
		st_console_view_pixels_written_locked(console, (uint32_t)left, (uint32_t)top,
		    (uint32_t)(right - left), (uint32_t)(bottom - top));
}

/* Record ownership at the write, while disjoint writes are still distinct.
 * Their upload rectangle may include gaps; their ownership must not. */
void
st_console_view_pixels_written_locked(st_console_t *console, uint32_t x, uint32_t y, uint32_t width,
    uint32_t height)
{
	struct st_console_rect v    = st_console_visible_pixels(console);
	uint32_t               left = x < v.x ? v.x : x, top = y < v.y ? v.y : y;
	uint32_t               right = x + width, bottom = y + height;
	if (right > v.x + v.width)
		right = v.x + v.width;
	if (bottom > v.y + v.height)
		bottom = v.y + v.height;
	if (left >= right || top >= bottom)
		return;
	width                         = right - left;
	height                        = bottom - top;
	st_console_t          *parent = console->raster_parent;
	struct st_console_rect area   = {(uint32_t)console->raster_x + (left - v.x),
	    (uint32_t)console->raster_y + (top - v.y), width, height};
	damage_pixel_cells(parent, area.x, area.y, (int64_t)area.x + width, (int64_t)area.y + height,
	    !console->raster_transient);
	if (console->view_output) {
		uint32_t stride = parent->pixels->width;
		uint32_t end    = area.y + area.height;
		while (area.y < end) {
			size_t first = st_console_pixel_position_locked(parent, area.x, area.y);
			area.height  = 1;
			while (area.y + area.height < end
			       && st_console_pixel_position_locked(parent, area.x, area.y + area.height)
			              == first + (size_t)area.height * stride)
				++area.height;
			console->view_output(console->view_output_context, console, area,
			    parent->pixels, first, console->palette);
			area.y += area.height;
		}
	}
	console->view_pixels_written = true;
}

int
st_console_publish_raster_view_locked(st_console_t *console)
{
	int status = console->raster_current ? 0 : st_console_rasterize_locked(console, false);
	if (status == 0 && console->view_pixels_written) {
		status = st_console_finish_change_locked(console->raster_parent);
		if (status == 0)
			console->view_pixels_written = false;
	}
	console->changed             = false;
	console->dirty_row_end       = 0;
	console->pixel_surface_dirty = false;
	console->palette_dirty       = false;
	return status;
}

int
st_console_set_pixel(st_console_t *console, uint32_t x, uint32_t y, uint32_t colour)
{
	size_t position;
	int    status;

	if (console == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	status = st_rwlock_write_lock(st_console_state_lock(console));
	if (status != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (console->pixels == NULL || !pixel_changes_supported(console))
		status = IO_ERROR_NOT_SUPPORTED;
	else if (x >= console->pixels->width || y >= console->pixels->height)
		status = IO_ERROR_OUT_OF_RANGE;

	else {
		struct st_console_rect v = st_console_visible_pixels(console);
		if (x - v.x >= v.width || y - v.y >= v.height) {
			(void)st_rwlock_unlock(st_console_state_lock(console));
			return 0;
		}
		status = console->raster_current ? 0 : st_console_rasterize_locked(console, false);
		if (status == 0) {
			position = st_console_pixel_position_locked(console, x, y);
			st_pixel_buffer_set_solid(console->pixels, position, st_console_raster_colour(console, colour));
			mark_pixel_cells(console, x, y, (int64_t)x + 1, (int64_t)y + 1);
			status = st_console_finish_change_locked(console);
		}
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

int
st_console_invert_pixels(st_console_t *console, const struct st_console_rect *area)
{
	if (console == NULL || area == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (console->raster_parent != NULL)
		return IO_ERROR_NOT_SUPPORTED;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = 0;
	if (console->pixels == NULL || !pixel_changes_supported(console))
		status = IO_ERROR_NOT_SUPPORTED;
	else {
		status         = console->raster_current ? 0 : st_console_rasterize_locked(console, false);
		uint64_t right = (uint64_t)area->x + area->width, bottom = (uint64_t)area->y + area->height;
		if (right > console->pixels->width)
			right = console->pixels->width;
		if (bottom > console->pixels->height)
			bottom = console->pixels->height;
		if (status == 0 && right > area->x && bottom > area->y) {
			uint32_t text_width = console->columns * console->cell_width;
			for (uint32_t y = area->y; y < bottom; y++) {
				size_t at = st_console_pixel_position_locked(console, area->x, y);
				for (uint32_t x = area->x; x < right; x++, at++) {
					/* The fixed right strip need not share the text row ring. */
					if (x == text_width)
						at = st_console_pixel_position_locked(console, x, y);
					uint32_t p = console->pixels->primary[at],
						 a = console->pixels->alternate[at];
					p          = ST_PIXEL_COLOR_IS_RGB(p) ? p
					             : p <= UINT16_MAX        ? console->palette[p]
					                                      : 0;
					a          = ST_PIXEL_COLOR_IS_RGB(a) ? a
					             : a <= UINT16_MAX        ? console->palette[a]
					                                      : 0;
					console->pixels->primary[at] =
					    ST_PIXEL_COLOR_RGB_TAG | ((~p) & UINT32_C(0xffffff));
					console->pixels->alternate[at] =
					    ST_PIXEL_COLOR_RGB_TAG | ((~a) & UINT32_C(0xffffff));
				}
			}
			mark_pixel_cells(console, area->x, area->y, (int64_t)right, (int64_t)bottom);
			status = st_console_finish_change_locked(console);
		}
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

static int
restore_pixel_region(st_console_t *console, const struct st_pixel_buffer *source, const struct st_pixel_mask *mask,
    uint32_t x, uint32_t y, bool graphics)
{
	if (console == NULL || source == NULL || source->primary == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (mask != NULL && (mask->bits == NULL || mask->width != source->width || mask->height != source->height))
		return IO_ERROR_INVALID_ARGUMENT;
	if (console->raster_parent != NULL)
		return IO_ERROR_NOT_SUPPORTED;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	int status = 0;
	if (console->pixels == NULL || !pixel_changes_supported(console))
		status = IO_ERROR_NOT_SUPPORTED;
	else if (source == console->pixels || source->primary == console->pixels->primary)
		status = IO_ERROR_INVALID_ARGUMENT;
	else {
		status         = console->raster_current ? 0 : st_console_rasterize_locked(console, false);
		uint64_t right = (uint64_t)x + source->width, bottom = (uint64_t)y + source->height;
		if (right > console->pixels->width)
			right = console->pixels->width;
		if (bottom > console->pixels->height)
			bottom = console->pixels->height;
		if (status == 0 && source->fast_blink)
			status = st_pixel_buffer_ensure_fast_blink(console->pixels);
		if (status == 0 && right > x && bottom > y) {
			uint32_t text_width = console->columns * console->cell_width;
			for (uint32_t row = y; row < bottom; row++) {
				for (uint32_t left = x; left < right;) {
					uint32_t end =
					    left < text_width && text_width < right ? text_width : (uint32_t)right;
					if (mask != NULL) {
						uint32_t limit    = end;
						bool     selected = false;
						while (left < limit) {
							(void)st_pixel_mask_get(mask, left - x, row - y,
							    &selected);
							if (selected)
								break;
							left++;
						}
						if (left == limit)
							continue;
						for (end = left + 1; end < limit; end++) {
							(void)st_pixel_mask_get(mask, end - x, row - y, &selected);
							if (!selected)
								break;
						}
						damage_pixel_cells(console, left, row, end, (int64_t)row + 1,
						    graphics);
					}
					size_t to    = st_console_pixel_position_locked(console, left, row);
					size_t from  = (size_t)(row - y) * source->width + left - x;
					st_pixel_buffer_copy_span(console->pixels, to, source, from, end - left);
					left = end;
				}
			}
			if (mask == NULL)
				damage_pixel_cells(console, x, y, (int64_t)right, (int64_t)bottom, graphics);
			status = st_console_finish_change_locked(console);
		}
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

int
st_console_restore_pixel_region(st_console_t *console, const struct st_pixel_buffer *source, uint32_t x,
    uint32_t y)
{
	return restore_pixel_region(console, source, NULL, x, y, true);
}

int
st_console_restore_masked_pixel_region(st_console_t *console, const struct st_pixel_buffer *source,
    const struct st_pixel_mask *mask, uint32_t x, uint32_t y)
{
	return restore_pixel_region(console, source, mask, x, y, true);
}

int
st_console_raster_view_restore_transient(st_console_t *console, const struct st_pixel_buffer *source)
{
	if (console == NULL || console->raster_parent == NULL || !console->raster_transient || source == NULL
	    || console->raster_x > UINT32_MAX || console->raster_y > UINT32_MAX
	    || source->width != console->pixels->width || source->height != console->pixels->height)
		return IO_ERROR_INVALID_ARGUMENT;
	return restore_pixel_region(console->raster_parent, source, NULL, (uint32_t)console->raster_x,
	    (uint32_t)console->raster_y, false);
}

static int
modify_pixels(st_console_t *console, const struct st_pixel_buffer *source,
    int   (*edit)(void *context, const struct st_pixel_buffer *pixels, struct st_console_rect *changed),
    int   (*edit_with_palette)(void *context, const struct st_pixel_buffer *pixels, const uint32_t *palette,
	struct st_console_rect *changed),
    void *context)
{
	int status;

	if (console == NULL || (edit == NULL && edit_with_palette == NULL))
		return IO_ERROR_INVALID_ARGUMENT;
	/* Positioned views are not flat buffers. Their native cell/blit APIs map
	 * rows through the parent's circular raster instead of exporting aliases. */
	if (console->raster_parent != NULL)
		return IO_ERROR_NOT_SUPPORTED;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (console->pixels == NULL || !pixel_changes_supported(console))
		status = IO_ERROR_NOT_SUPPORTED;
	else {
		status = console->raster_current ? 0 : st_console_rasterize_locked(console, false);
		if (status == 0)
			status = st_console_normalize_raster_locked(console);
		if (status == 0 && source && source->fast_blink)
			status = st_pixel_buffer_ensure_fast_blink(console->pixels);
		if (status == 0) {
			struct st_console_rect changed = {0};

			status = edit_with_palette == NULL
			             ? edit(context, console->pixels, &changed)
			             : edit_with_palette(context, console->pixels, console->palette, &changed);
			if (changed.width != 0 && changed.height != 0) {
				mark_pixel_cells(console, changed.x, changed.y, (int64_t)changed.x + changed.width,
				    (int64_t)changed.y + changed.height);
				int finished = st_console_finish_change_locked(console);
				if (status == 0)
					status = finished;
			}
		}
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

int
st_console_modify_pixels_from(st_console_t *console, const struct st_pixel_buffer *source,
    int (*edit)(void *, const struct st_pixel_buffer *, struct st_console_rect *), void *context)
{
	return modify_pixels(console, source, edit, NULL, context);
}

int
st_console_modify_pixels(st_console_t *console,
    int (*edit)(void *, const struct st_pixel_buffer *, struct st_console_rect *), void *context)
{
	return modify_pixels(console, NULL, edit, NULL, context);
}

int
st_console_modify_pixels_with_palette(st_console_t *console,
    int (*edit)(void *, const struct st_pixel_buffer *, const uint32_t *, struct st_console_rect *), void *context)
{
	return modify_pixels(console, NULL, NULL, edit, context);
}

int
st_console_get_pixels(struct st_pixel_buffer **result, st_console_t *console, const struct st_console_rect *source,
    bool force_text)
{
	struct st_pixel_buffer *copy = NULL;
	int                     status;

	if (result == NULL || console == NULL || source == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	status = st_rwlock_write_lock(st_console_state_lock(console));
	if (status != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (console->pixels == NULL)
		status = IO_ERROR_NOT_SUPPORTED;
	else if (!pixel_rect_valid(console, source))
		status = IO_ERROR_OUT_OF_RANGE;
	else {
		status =
		    !force_text && console->raster_current ? 0 : st_console_rasterize_locked(console, force_text);
		if (status == 0 && force_text) {
			console->changed = true;
			status           = st_console_finish_change_locked(console);
		}
		if (status == 0)
			status = st_pixel_buffer_create(&copy, source->width, source->height, true);
		if (status == 0)
			status = st_console_copy_pixels_locked(console, copy, source);
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	if (status != 0) {
		st_pixel_buffer_destroy(copy);
		return status;
	}
	*result = copy;
	return 0;
}

static void
blend_image_pixel(st_console_t *console, size_t to, uint32_t rgb, uint8_t alpha)
{
	/* Indexed pixels in a shared raster use its parent's palette. The new
	 * direct colour belongs to the drawing view, as with an opaque write. */
	st_console_t *raster = console->raster_parent ? console->raster_parent : console;
	const uint8_t channels[] = {(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb};
	uint32_t primary   = console->pixels->primary[to] & ~ST_CONSOLE_COLOR_VIEW_RGB;
	uint32_t alternate = console->pixels->alternate[to] & ~ST_CONSOLE_COLOR_VIEW_RGB;
	uint32_t blended   = st_console_raster_colour(console, composite_rgb(raster, channels, alpha, primary));
	console->pixels->primary[to] = blended;
	console->pixels->alternate[to] = primary == alternate ? blended : st_console_raster_colour(console,
	    composite_rgb(raster, channels, alpha, alternate));
}

static int
blit_raster_locked(st_console_t *console, const struct st_pixel_buffer *source, const uint8_t *alpha,
    const struct st_pixel_mask *mask, const struct st_pixel_blit *blit)
{
	int64_t right, bottom;
	int     status = st_pixel_buffer_validate_blit(console->pixels, source, mask, blit, &right, &bottom);
	if (status != 0)
		return status;
	struct st_console_rect v    = st_console_visible_pixels(console);
	int64_t                left = blit->destination_x < (int64_t)v.x ? (int64_t)v.x : blit->destination_x;
	int64_t                top  = blit->destination_y < (int64_t)v.y ? (int64_t)v.y : blit->destination_y;
	if (right > v.x + v.width)
		right = v.x + v.width;
	if (bottom > v.y + v.height)
		bottom = v.y + v.height;
	for (int64_t y = top; y < bottom; y++) {
		int64_t  start = left;
		uint32_t sy    = (uint32_t)((y - blit->destination_y) / blit->scale_y);
		if (blit->flags & ST_PIXEL_BLIT_FLIP_Y)
			sy = blit->height - 1 - sy;
		for (int64_t x = left; x < right; x++) {
			uint32_t sx = (uint32_t)((x - blit->destination_x) / blit->scale_x);
			if (blit->flags & ST_PIXEL_BLIT_FLIP_X)
				sx = blit->width - 1 - sx;
			size_t from = (size_t)(blit->source_y + sy) * source->width + blit->source_x + sx;
			uint8_t opacity = alpha != NULL ? alpha[from] : 255;
			if (mask != NULL && !st_pixel_bit(mask->bits,
			    (size_t)(blit->mask_y + sy) * mask->width + blit->mask_x + sx))
				opacity = 0;
			if (opacity == 0) {
				if (x > start)
					mark_pixel_cells(console, start, y, x, y + 1);
				start = x + 1;
				continue;
			}
			size_t to = st_console_pixel_position_locked(console, (uint32_t)x, (uint32_t)y);
			st_pixel_copy_foreground(console->pixels, to, source, from);
			if (opacity < 255) {
				blend_image_pixel(console, to, source->primary[from], opacity);
				continue;
			}
			if (console->pixels->fast_blink)
				st_pixel_set_bit(console->pixels->fast_blink, to, st_pixel_bit(source->fast_blink, from));
			console->pixels->primary[to]   = st_console_raster_colour(console, source->primary[from]);
			console->pixels->alternate[to] = st_console_raster_colour(console,
			    source->alternate == NULL ? source->primary[from] : source->alternate[from]);
		}
		if ((mask != NULL || alpha != NULL) && right > start)
			mark_pixel_cells(console, start, y, right, y + 1);
	}
	if (mask == NULL && alpha == NULL && right > left && bottom > top)
		mark_pixel_cells(console, left, top, right, bottom);
	return 0;
}

int
st_console_blit_pixels(st_console_t *console, const struct st_pixel_buffer *source,
    const struct st_pixel_mask *mask, const struct st_pixel_blit *blit)
{
	return st_console_blit_pixels_alpha(console, source, NULL, mask, blit);
}

int
st_console_blit_pixels_alpha(st_console_t *console, const struct st_pixel_buffer *source, const uint8_t *alpha,
    const struct st_pixel_mask *mask, const struct st_pixel_blit *blit)
{
	uint64_t width;
	uint64_t height;
	int      status;

	if (console == NULL || source == NULL || blit == NULL || (alpha != NULL && source->alternate != NULL))
		return IO_ERROR_INVALID_ARGUMENT;
	status = st_rwlock_write_lock(st_console_state_lock(console));
	if (status != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (console->pixels == NULL || !pixel_changes_supported(console))
		status = IO_ERROR_NOT_SUPPORTED;
	else {
		status = console->raster_current ? 0 : st_console_rasterize_locked(console, false);
		if (status == 0)
			status = st_console_normalize_raster_locked(console);
		if (status == 0 && (console->raster_parent != NULL || alpha != NULL))
			status = blit_raster_locked(console, source, alpha, mask, blit);
		else if (status == 0) {
			status = st_pixel_buffer_blit(console->pixels, source, mask, blit);
			if (status == 0) {
				width  = (uint64_t)blit->width * blit->scale_x;
				height = (uint64_t)blit->height * blit->scale_y;
				mark_pixel_cells(console, blit->destination_x, blit->destination_y,
				    (int64_t)blit->destination_x + (int64_t)width,
				    (int64_t)blit->destination_y + (int64_t)height);
			}
		}
		if (status == 0)
			status = st_console_finish_change_locked(console);
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}

/* Most source pixels already carry hardware indices. Text extensions can
 * paint direct RGB, in which case capture the nearest available DAC entry. */
uint8_t
st_console_palette_index256(const uint32_t *palette, uint32_t pixel)
{
	if (pixel < 256)
		return (uint8_t)pixel;
	uint32_t rgb     = ST_CONSOLE_COLOR_IS_RGB(pixel) ? pixel : palette[(uint16_t)pixel];
	unsigned closest = 0, distance = UINT32_MAX;
	for (unsigned i = 0; i < 256; ++i) {
		int      dr = (int)((rgb >> 16) & 255) - (int)(palette[i] >> 16);
		int      dg = (int)((rgb >> 8) & 255) - (int)((palette[i] >> 8) & 255);
		int      db = (int)(rgb & 255) - (int)(palette[i] & 255);
		unsigned d  = (unsigned)(dr * dr + dg * dg + db * db);
		if (d < distance) {
			closest  = i;
			distance = d;
			if (!d)
				break;
		}
	}
	return (uint8_t)closest;
}

int
st_console_set_indexed_pointer(st_console_t *console, int32_t x, int32_t y,
    const struct st_console_indexed_pointer *image)
{
	if (!console)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_rwlock_write_lock(st_console_state_lock(console)) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (!console->pixels || console->raster_parent) {
		(void)st_rwlock_unlock(st_console_state_lock(console));
		return IO_ERROR_NOT_SUPPORTED;
	}
	int64_t left = x < 0 ? 0 : x, top = y < 0 ? 0 : y;
	int64_t right = (int64_t)x + 16, bottom = (int64_t)y + 16;
	if (right > console->pixels->width)
		right = console->pixels->width;
	if (bottom > console->pixels->height)
		bottom = console->pixels->height;
	struct st_console_rect rect   = {0};
	unsigned               skip_x = 0, skip_y = 0;
	if (image && left < right && top < bottom) {
		rect   = (struct st_console_rect) {(uint32_t)left, (uint32_t)top, (uint32_t)(right - left),
		    (uint32_t)(bottom - top)};
		skip_x = (unsigned)(left - x);
		skip_y = (unsigned)(top - y);
	}
	int status = 0;
	if (!st_console_rects_equal(&rect, &console->pointer_rect)
	    || (rect.width
	        && (skip_x != console->pointer_skip_x || skip_y != console->pointer_skip_y
	            || memcmp(image, &console->indexed_pointer, sizeof(*image))))) {
		if (console->pointer_rect.width)
			st_console_rect_accumulate(&console->pixel_damage, &console->pixel_damage_valid,
			    &console->pointer_rect);
		if (rect.width) {
			st_console_rect_accumulate(&console->pixel_damage, &console->pixel_damage_valid, &rect);
			console->indexed_pointer = *image;
		}
		console->pointer_rect   = rect;
		console->pointer_skip_x = skip_x;
		console->pointer_skip_y = skip_y;
		console->changed        = true;
		status                  = st_console_finish_change_locked(console);
	}
	(void)st_rwlock_unlock(st_console_state_lock(console));
	return status;
}
