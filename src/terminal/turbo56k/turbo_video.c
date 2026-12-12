/* SPDX-License-Identifier: BSD-2-Clause */
#include <string.h>

#include "cterm.h"
#include "cterm_internal.h"
#include "cterm_render.h"
#include "st_pixels.h"
#include "turbo_internal.h"

static unsigned
bitmap_rows(const struct turbo_video *v)
{
	return v->split ? v->split : v->mode ? 25 : 0;
}

/* CTerm temporarily selects its private palette while dispatching a byte.
 * Direct bitmap and cell operations take place outside that dispatch. */
static unsigned
palette_offset(const st_cterm_t *c)
{
	return c->screen.capabilities & ST_CONSOLE_CAP_EXTENDED_PALETTE ? 16 : 0;
}

static uint8_t
screen_to_pet(uint8_t code)
{
	code &= 127;
	if (code < 32)
		return code + 64;
	if (code < 64)
		return code;
	return code < 96 ? code + 32 : code + 64;
}

static uint8_t
pet_to_screen(uint8_t b)
{
	if (b < 64)
		return b;
	if (b < 96)
		return b - 64;
	if (b < 128)
		return b - 32;
	if (b < 192)
		return b - 64;
	return b == 255 ? 94 : b - 128;
}

static void
set_ink(struct st_turbo56k *t, unsigned ink)
{
	st_cterm_t *c = t->config.text;
	c->attr       = ((t->video.split ? t->video.split_bg : t->video.background) << 4) | (ink & 15);
	cterm_render_set_attribute(c, c->attr);
	cterm_render_attribute_colours(c, c->attr, &c->fg_color, &c->bg_color);
	c->fg_color += palette_offset(c);
	c->bg_color += palette_offset(c);
	cterm_render_set_colours(c, c->fg_color, c->bg_color);
}

static int
window(struct st_turbo56k *t, unsigned top, unsigned bottom)
{
	st_cterm_t *c    = t->config.text;
	t->video.top     = top;
	t->video.bottom  = bottom;
	c->top_margin    = (int)top + 1;
	c->bottom_margin = (int)bottom + 1;
	c->extattr |= CTERM_EXTATTR_ORIGINMODE;
	cterm_apply_window(c);
	return st_cterm_position_text(c, 0, 0);
}

void
turbo_video_init(struct st_turbo56k *t)
{
	struct turbo_video *v = &t->video;
	memset(v, 0, sizeof(*v));
	memset(v->ram + 0x400, 32, 1000);
	memset(v->ram + 0xd800, 14, 1000);
	v->pens[1] = 1;
	v->pens[2] = 2;
	v->pens[3] = 3;
	v->bottom  = 24;
	v->pixels = (t->config.text->screen.capabilities & ST_CONSOLE_CAP_PIXELS) != 0;
	set_ink(t, 14);
}

/* Commit ordinary PETSCII editing, including CTerm's row moves, before
 * interpreting a command that can inspect or change the same memory. */
int
turbo_video_sync(struct st_turbo56k *t)
{
	struct turbo_video *v = &t->video;
	st_cterm_t         *c = t->config.text;
	if (!v->pending_text)
		return 0;
	int      status = st_cterm_text_boundary(c);
	unsigned bg     = v->split ? v->split_bg : v->background;
	for (unsigned row = v->top; !status && row <= v->bottom; ++row) {
		struct st_console_cell cells[40];
		status =
		    st_console_read_cells(t->config.console, &(struct st_console_rect) {0, row, 40, 1}, cells, 40);
		for (unsigned x = 0; !status && x < 40; ++x) {
			if (cells[x].flags & ST_CONSOLE_CELL_PIXEL_GRAPHICS)
				continue;
			unsigned i = row * 40 + x;
			if (!memcmp(&cells[x], &v->displayed[i], sizeof(cells[x])))
				continue;
			v->displayed[i]    = cells[x];
			cells[x].foreground -= palette_offset(c);
			cells[x].background -= palette_offset(c);
			uint8_t attr = cterm_render_cell_attribute(c, &cells[x]);
			bool    reverse    = (attr >> 4) != bg;
			uint8_t code       = pet_to_screen(cterm_render_cell_byte(c, &cells[x]));
			v->ram[0x400 + i]  = code | (reverse ? 128 : 0);
			v->ram[0xd800 + i] = reverse ? attr >> 4 : attr & 15;
		}
	}
	v->pending_text = false;
	return status;
}

static int
paint(void *context, const struct st_pixel_buffer *pixels, struct st_console_rect *damage)
{
	struct st_turbo56k *t      = context;
	struct turbo_video *v      = &t->video;
	unsigned            height = bitmap_rows(v) * 8;
	if (height > pixels->height || pixels->width < 320)
		return IO_ERROR_OUT_OF_RANGE;
	for (unsigned y = 0; y < height; ++y) {
		for (unsigned x = 0; x < 320; ++x) {
			unsigned cell   = (y / 8) * 40 + x / 8;
			unsigned bits   = v->ram[0x2000 + cell * 8 + (y & 7)];
			unsigned screen = v->ram[0x400 + cell];
			unsigned colour;
			if (v->mode == 2) {
				unsigned values[] = {v->background, screen >> 4, screen & 15,
				    v->ram[0xd800 + cell] & 15};
				colour            = values[(bits >> (6 - (x & 6))) & 3];
			}
			else
				colour = (bits & (128 >> (x & 7))) ? screen >> 4 : screen & 15;
			st_pixel_buffer_set_solid(pixels, (size_t)y * pixels->width + x,
			    t->config.text->screen.mode_palette[colour] + palette_offset(t->config.text));
		}
	}
	*damage = (struct st_console_rect) {0, 0, 320, height};
	return 0;
}

static int
show_text(struct st_turbo56k *t, unsigned first, unsigned end)
{
	struct turbo_video *v = &t->video;
	st_cterm_t         *c = t->config.text;

	unsigned bg     = v->split ? v->split_bg : v->background;
	int      status = 0;
	uint8_t  font   = cterm_render_attribute_font(c, c->attr, c->cell_flags);
	for (unsigned row = first; !status && row < end; ++row) {
		struct st_console_cell cells[40];
		for (unsigned x = 0; x < 40; ++x) {
			unsigned i    = row * 40 + x;
			uint8_t  code = v->ram[0x400 + i];
			unsigned ink  = v->ram[0xd800 + i] & 15;
			unsigned attr = code & 128 ? ink * 16 + bg : bg * 16 + ink;
			uint32_t fg, back;
			cterm_render_attribute_colours(c, attr, &fg, &back);
			fg += palette_offset(c);
			back += palette_offset(c);
			status =
			    cterm_render_make_cell(c, &cells[x], screen_to_pet(code), attr, fg, back, font, 0, 0);
			if (status)
				return status;
		}
		memcpy(v->displayed + row * 40, cells, sizeof(cells));
		status = st_console_write_complete_cells(t->config.console,
		    &(struct st_console_rect) {0, row, 40, 1}, cells, 40);
	}
	return status;
}

int
turbo_video_show(struct st_turbo56k *t)
{
	unsigned rows   = bitmap_rows(&t->video);
	int      status = rows ? st_console_modify_pixels(t->config.console, paint, t) : 0;
	return status ? status : show_text(t, rows, 25);
}

int
turbo_video_text(struct st_turbo56k *t, const uint8_t *bytes, size_t size)
{
	struct turbo_video *v       = &t->video;
	unsigned            rows    = bitmap_rows(v);
	bool                overlap = rows > v->top;
	size_t              used;
	int                 status = 0;
	if (overlap) {
		status = st_console_begin_update(t->config.console);
		if (status)
			return status;
		status = show_text(t, 0, rows);
	}
	if (!status) {
		status          = st_cterm_write(t->config.text, bytes, size, &used);
		v->pending_text = true;
	}
	if (overlap) {
		if (!status)
			status = turbo_video_sync(t);
		if (!status)
			status = st_console_modify_pixels(t->config.console, paint, t);
		int end = st_console_end_update(t->config.console);
		if (!status)
			status = end;
	}
	return status;
}

static void
scroll_plane(uint8_t *base, unsigned rows, int lines, uint8_t blank)
{
	unsigned count = lines < 0 ? (unsigned)-lines : (unsigned)lines;
	if (count > rows)
		count = rows;
	size_t shift = count * 40, kept = (rows - count) * 40;
	if (lines > 0) {
		memmove(base, base + shift, kept);
		memset(base + kept, blank, shift);
	}
	else {
		memmove(base + shift, base, kept);
		memset(base, blank, shift);
	}
}

bool
turbo_video_bitmap_command(uint8_t cmd)
{
	return cmd == 0x91 || cmd == 0x92 || (cmd >= 0x98 && cmd <= 0x9e) || cmd == 0xb3;
}

int
turbo_video_command(struct st_turbo56k *t)
{
	struct turbo_video *v      = &t->video;
	st_cterm_t         *c      = t->config.text;
	uint8_t            *a      = t->args;
	unsigned            ink    = c->attr & 15;
	int                 status = 0;
	if (!v->pixels && turbo_video_bitmap_command(t->cmd))
		return 0;
	switch (t->cmd) {
		case 0x90:
		case 0x91:
		case 0x92:
			v->mode   = t->cmd - 0x90;
			v->border = a[1] & 15;
			if (v->mode != 1)
				v->background = a[2] & 15;
			if (!v->mode) {
				size_t  used;
				uint8_t lower = 14;
				status        = st_cterm_write(c, &lower, 1, &used);
			}
			set_ink(t, ink);
			break;
		case 0xb0:
			t->phase = TURBO_TEXT;
			return st_cterm_position_text(c, a[0], a[1]);
		case 0xb1:
			if (a[0] < 25) {
				memset(v->ram + 0x400 + a[0] * 40, a[1], 40);
				memset(v->ram + 0xd800 + a[0] * 40, ink, 40);
			}
			break;
		case 0xb2:
			cterm_set_cursor_visible(c, a[0] != 0);
			return 0;
		case 0xb3:
			v->split      = (a[0] & 31) < 25 ? a[0] & 31 : 0;
			v->mode       = v->split ? ((a[0] & 128) ? 2 : 1) : 0;
			v->split_bg   = a[1] >> 4;
			v->background = v->split ? a[1] & 15 : v->split_bg;
			status        = window(t, v->split, 24);
			set_ink(t, ink);
			break;
		case 0xb4:
		{
			int x, y;
			cterm_coord_get_xy(c, CTERM_COORD_ABSTERM, &x, &y);
			uint8_t pos[] = {(uint8_t)(x - 1), (uint8_t)(y - 1 - v->top)};
			t->config.reply(t->config.context, pos, sizeof(pos));
			t->phase = TURBO_TEXT;
			return 0;
		}
		case 0xb5:
			if (a[0] <= a[1] && a[1] < 25)
				return window(t, a[0], a[1]);
			return 0;
		case 0xb6:
		{
			int      lines = a[0] < 128 ? a[0] : a[0] - 256;
			unsigned rows  = v->bottom - v->top + 1;
			scroll_plane(v->ram + 0x400 + v->top * 40, rows, lines, 32);
			scroll_plane(v->ram + 0xd800 + v->top * 40, rows, lines, ink);
			break;
		}
		case 0xb7:
			set_ink(t, a[0]);
			t->phase = TURBO_TEXT;
			return 0;
		default:
			status = turbo_draw(t);
			break;
	}
	return status ? status : turbo_video_show(t);
}
