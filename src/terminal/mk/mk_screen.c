// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include <string.h>

#include "io_error.h"
#include "mk_screen.h"

static void
pixel(const struct st_pixel_buffer *buf, unsigned x, unsigned y, uint32_t color)
{
	if (x < 320 && y < 200)
		st_pixel_buffer_set_solid(buf, y * 320 + x, ST_PIXEL_COLOR_RGB_TAG | color);
}

static void
text(const struct st_pixel_buffer *buf, const uint8_t *font, unsigned x, unsigned y, const char *str, uint32_t ink)
{
	for (; *str && x < 320; ++str, x += 8) {
		const uint8_t *glyph = font + 8 * (uint8_t)*str;
		for (unsigned j = 0; j < 8; ++j)
			for (unsigned i = 0; i < 8; ++i)
				if (glyph[j] & (128u >> i))
					pixel(buf, x + i, y + j, ink);
	}
}

static void
tile(const struct st_pixel_buffer *buf, const struct mk_screen *s, unsigned tx, unsigned ty, unsigned px,
    unsigned py)
{
	unsigned              terrain = s->map->tiles[ty * s->map->width + tx];
	unsigned              slot    = s->game ? mk_display_slot(s->game, tx, ty) : 0;
	const struct mk_unit *unit    = slot ? &s->game->unit[slot] : NULL;
	bool                  sprite  = unit && unit->piece < 49;
	unsigned              id      = sprite ? unit->piece : terrain;
	unsigned              ax = (id % 21) * 15, ay = (id / 21) * 15 + (sprite ? 120 : 0);
	static const uint32_t terrain_colors[] = {0x555550, 0x607645, 0x345b36, 0x604f47, 0x997748, 0x34456b,
	    0x9a946b, 0x8b8267, 0x688587, 0x517b8c, 0xa6a993, 0xaa854b, 0x737778, 0x524e4c, 0x6d5555, 0x889349,
	    0x908b79, 0x405262, 0x958351};
	int                   klass            = mk_terrain_class(terrain);
	for (unsigned y = 0; y < 15; ++y) {
		for (unsigned x = 0; x < 15; ++x) {
			uint32_t color = terrain_colors[klass >= 0 ? (unsigned)klass : 0];
			if (s->atlas && (sprite || terrain < 155)) {
				uint8_t idx = s->atlas->pixels[(ay + y) * 320 + ax + x];
				if (sprite && idx == 15 && unit->owner < 10)
					idx = 128 + unit->owner;
				color = s->atlas->palette[idx];
			}
			if (tx == s->x && ty == s->y && (x == 0 || y == 0 || x == 14 || y == 14))
				color = 0xffffff;
			pixel(buf, px + x, py + y, color);
		}
	}
	if (!s->atlas && unit) {
		char label[2] = {(char)unit->name[0], 0};
		text(buf, s->font, px + 4, py + 3, label, unit->owner == s->game->slot ? 0xffffff : 0xff9050);
	}
}

static uint32_t
indicator(const struct mk_screen *s, unsigned idx)
{
	static const uint32_t owners[10] = {0xfd5a51, 0x62a5ff, 0x7fd764, 0xe4d567, 0xe67ed7, 0x68c9cf, 0xea9628,
	    0xae93da, 0xa2aaad, 0xeeeeee};
	if (s->atlas)
		return s->atlas->palette[idx];
	if (idx >= 128 && idx < 138)
		return owners[idx - 128];
	switch (idx) {
		case 0:
			return 0;
		case 2:
			return 0x187026;
		case 7:
			return 0x888888;
		case 10:
			return 0x41ad4d;
		case 13:
			return 0xd31ac4;
		case 15:
			return 0xffffff;
		case 64:
			return 0x215895;
		default:
			return 0xc49658;
	}
}

static unsigned
satellite(const struct mk_map *map, unsigned x, unsigned y)
{
	size_t pos = y * map->width + x;
	switch (mk_terrain_class(map->tiles[pos])) {
		case 1:
		case 9:
		case 15:
			return 10;
		case 2:
			return 2;
		case 3:
		case 4:
		case 8:
			return 7;
		case 5:
		case 17:
			return 64;
		case 6:
		case 14:
			return 73;
		case 7:
			return 15;
		case 10:
			return x && mk_terrain_class(map->tiles[pos - 1]) == 7 ? 0 : 15;
		case 11:
		case 12:
		case 13:
		case 16:
			return 13;
		default:
			return 0;
	}
}

static void
overview(const struct st_pixel_buffer *buf, const struct mk_screen *s)
{
	const struct mk_map *m  = s->map;
	int                  ox = 115 - m->width / 2, oy = 93 - m->height / 2;
	for (unsigned y = 0; y < m->height; ++y)
		for (unsigned x = 0; x < m->width; ++x) {
			unsigned idx = s->overview == MK_RADAR ? 7 : satellite(m, x, y);
			pixel(buf, ox + x, oy + y, indicator(s, idx));
		}
	if (s->overview == MK_RADAR) {
		for (unsigned i = 1; i <= s->game->last; ++i) {
			const struct mk_unit *u = &s->game->unit[i];
			if (u->strength && u->owner < 10 && u->x < m->width && u->y < m->height)
				pixel(buf, (unsigned)(ox + u->x), (unsigned)(oy + u->y),
				    indicator(s, 128 + u->owner));
		}
	}
	uint32_t ink = indicator(s, 15);
	for (unsigned y = 0; y < 12; ++y)
		for (unsigned x = 0; x < 15; ++x)
			if (!x || x == 14 || !y || y == 11)
				pixel(buf, ox + s->left + x, oy + s->top + y, ink);
}

static unsigned
small_glyph(unsigned char ch)
{
	if (ch >= 'a' && ch <= 'z')
		return ch - 'a';
	if (ch >= 'A' && ch <= 'Z')
		return 29 + ch - 'A';
	if (ch >= '0' && ch <= '9')
		return 60 + ch - '0';
	if (ch == 130 || ch == 138 || ch == 133) /* CP437 é, è, à */
		return ch == 130 ? 26 : ch == 138 ? 27 : 28;
	const char *marks = ".,!?$";
	const char *at    = strchr(marks, ch);
	if (at)
		return 55 + (unsigned)(at - marks);
	marks = "()/%:-*' ";
	at    = strchr(marks, ch);
	return at ? 70 + (unsigned)(at - marks) : 58;
}

static void
label(const struct st_pixel_buffer *buf, const struct mk_screen *s, unsigned x, unsigned y, const char *label,
    unsigned max)
{
	for (unsigned i = 0; i < max && label[i]; ++i, x += 6) {
		unsigned idx = small_glyph((unsigned char)label[i]);
		unsigned ax = (idx < 29 ? idx : idx - 29) * 6, ay = idx < 29 ? 184 : 192;
		for (unsigned row = 0; row < 8; ++row)
			for (unsigned col = 0; col < 5; ++col) {
				uint8_t ink = s->atlas->pixels[(ay + row) * 320 + ax + col];
				if (ink != 21)
					pixel(buf, x + col, y + row, s->atlas->palette[ink]);
			}
	}
}

static void
panel_number(const struct st_pixel_buffer *buf, const struct mk_screen *s, unsigned x, unsigned y, unsigned value)
{
	char digits[12];
	snprintf(digits, sizeof(digits), "%u", value);
	label(buf, s, x, y, digits, 6);
}

static void
inspection(const struct st_pixel_buffer *buf, const struct mk_screen *s)
{
	const struct mk_player *p = &s->game->player[s->game->slot];
	const struct mk_unit   *u = s->inspect_slot ? &s->game->unit[s->inspect_slot] : NULL;
	label(buf, s, 242, 50, (const char *)p->name, 12);
	panel_number(buf, s, 279, 61, p->budget);
	char position[32];
	snprintf(position, sizeof(position), "Day %u %u,%u", s->game->day, s->x, s->y);
	label(buf, s, 239, 74, position, 13);
	const char *name = u ? (const char *)u->name : mk_terrain_name(s->map->tiles[s->y * s->map->width + s->x]);
	label(buf, s, 242, 87, name, 12);
	label(buf, s, 239, 98, "Nbr Unit", 8);
	label(buf, s, 239, 109, "Gnd", 3);
	label(buf, s, 239, 120, "Defense", 7);
	label(buf, s, 239, 131, "Range", 5);
	label(buf, s, 239, 142, "Moves", 5);
	label(buf, s, 239, 153, "Exp", 3);
	if (u)
		panel_number(buf, s, 291, 98, u->strength);
	if (u && u->piece >= 10) {
		panel_number(buf, s, 259, 109, u->ground);
		panel_number(buf, s, 296, 109, u->air);
		panel_number(buf, s, 291, 120, u->defense);
		panel_number(buf, s, 291, 131, u->range);
		panel_number(buf, s, 291, 142, u->spent >= u->speed ? 0 : (unsigned)(u->speed - u->spent));
		panel_number(buf, s, 263, 153, u->experience);
	}
	if (!p->radar)
		label(buf, s, 254, 175, "No Radar", 8);
}

static void
radar_strip(const struct st_pixel_buffer *buf, const struct mk_screen *s)
{
	if (!s->game || !s->atlas || !s->game->player[s->game->slot].radar)
		return;
	unsigned col = 0;
	for (unsigned i = 1; i <= s->game->last && col < 5; ++i) {
		const struct mk_unit *u = &s->game->unit[i];
		if (u->x != s->x || u->y != s->y || u->piece >= 49 || !mk_visible(s->game, u))
			continue;
		unsigned ax = 15 * (u->piece % 21), ay = 120 + 15 * (u->piece / 21);
		for (unsigned y = 0; y < 15; ++y)
			for (unsigned x = 0; x < 15; ++x) {
				unsigned idx = s->atlas->pixels[(ay + y) * 320 + ax + x];
				if (idx == 15 && u->owner < 10)
					idx = 128 + u->owner;
				pixel(buf, 239 + col * 15 + x, 170 + y, s->atlas->palette[idx]);
			}
		++col;
	}
}

int
mk_screen_paint(void *ctx, const struct st_pixel_buffer *buf, struct st_console_rect *changed)
{
	const struct mk_screen *s = ctx;
	if (buf->width != 320 || buf->height != 200)
		return IO_ERROR_INVALID_ARGUMENT;
	const struct mk_picture *background = s->field && !s->overview ? s->frame : s->scene;
	for (unsigned i = 0; i < 64000; ++i) {
		uint32_t color = background ? background->palette[background->pixels[i]] : 0x101820;
		st_pixel_buffer_set_solid(buf, i, ST_PIXEL_COLOR_RGB_TAG | color);
	}
	if (s->overlay && s->atlas) {
		const struct mk_overlay *o = s->overlay;
		for (unsigned y = 0; y < o->height; ++y)
			for (unsigned x = 0; x < o->width; ++x)
				pixel(buf, (320 - o->width) / 2 + x, 190 - o->height + y,
				    s->atlas->palette[o->pixels[y * o->width + x]]);
	}
	if (s->territory) {
		for (unsigned i = 1; i <= s->game->last; ++i) {
			const struct mk_unit *u = &s->game->unit[i];
			if (!u->strength || u->piece > 9 || u->owner >= s->game->count)
				continue;
			unsigned x = 16 + 100u * u->x / s->map->width;
			unsigned y = 53 + 100u * u->y / s->map->width;
			for (unsigned row = 0; row < 2; ++row)
				for (unsigned col = 0; col < 2; ++col)
					pixel(buf, x + col, y + row, indicator(s, 128 + u->owner));
		}
	}
	for (unsigned i = 0; i < 10; ++i)
		for (unsigned x = 0; x < s->bars[i]; ++x)
			for (unsigned y = 0; y < 5; ++y)
				pixel(buf, 210 + x, 25 + i * 16 + y, indicator(s, 128 + i));
	if (s->overview)
		overview(buf, s);
	else if (s->field && s->map) {
		radar_strip(buf, s);
		for (unsigned row = 0; row < 12 && s->top + row < s->map->height; ++row)
			for (unsigned col = 0; col < 15 && s->left + col < s->map->width; ++col)
				tile(buf, s, s->left + col, s->top + row, 5 + 15 * col, 5 + 15 * row);
	}
	bool original_panel = s->inspect && s->atlas && s->frame;
	if (original_panel)
		inspection(buf, s);
	for (unsigned row = original_panel ? 23 : 0; row < 25; ++row) {
		if (s->scene || s->overlay) {
			for (unsigned col = 0; s->lines[row][col]; ++col)
				for (unsigned y = 0; y < 8; ++y)
					for (unsigned x = 0; x < 8; ++x)
						pixel(buf, col * 8 + x, row * 8 + y, 0x182028);
		}
		text(buf, s->font, s->field && row < 23 ? 232 : 0, s->field && row == 23 ? 185 : row * 8,
		    s->lines[row], row == 0 ? 0xecce89 : 0xeeeeea);
	}
	*changed = (struct st_console_rect) {0, 0, 320, 200};
	return 0;
}
