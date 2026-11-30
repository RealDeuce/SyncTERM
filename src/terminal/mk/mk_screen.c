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
	int left = (15 * (int)s->left + s->pan_x + 7) / 15;
	int top = (15 * (int)s->top + s->pan_y + 7) / 15;
	for (unsigned y = 0; y < 12; ++y)
		for (unsigned x = 0; x < 15; ++x)
			if (!x || x == 14 || !y || y == 11)
				pixel(buf, ox + left + x, oy + top + y, ink);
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
	return at ? 70 + (unsigned)(at - marks) : 81;
}

static bool
font_pixel(const struct mk_screen *s, unsigned char ch, unsigned row, unsigned col)
{
	unsigned left = col * 8 / 5, right = (col + 1) * 8 / 5;
	unsigned mask = (255u >> left) ^ (255u >> right);
	return (s->font[8 * ch + row] & mask) != 0;
}

static void
lettering(const struct st_pixel_buffer *buf, const struct mk_screen *s, unsigned x, unsigned y, const char *str,
    unsigned max, uint32_t ink)
{
	for (unsigned i = 0; i < max && str[i]; ++i, x += 6) {
		unsigned char ch  = (unsigned char)str[i];
		unsigned      idx = small_glyph(ch);
		for (unsigned row = 0; row < 8; ++row) {
			for (unsigned col = 0; col < 5; ++col) {
				bool lit;
				if (s->atlas && idx < 81) {
					unsigned ax = (idx < 29 ? idx : idx - 29) * 6;
					unsigned ay = idx < 29 ? 184 : 192;
					lit         = s->atlas->pixels[(ay + row) * 320 + ax + col] != 21;
				}
				else {
					/* Other CP437 characters in caller names and door mail. */
					lit = font_pixel(s, ch, row, col);
				}
				if (lit)
					pixel(buf, x + col, y + row, ink);
			}
		}
	}
}

static void
label(const struct st_pixel_buffer *buf, const struct mk_screen *s, unsigned x, unsigned y, const char *str,
    unsigned max)
{
	lettering(buf, s, x, y, str, max, indicator(s, 25));
}

static void
tile(const struct st_pixel_buffer *buf, const struct mk_screen *s, unsigned tx, unsigned ty, int px, int py)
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
	for (int y = py < 5 ? 5 - py : 0; y < 15 && py + y < 185; ++y) {
		for (int x = px < 5 ? 5 - px : 0; x < 15 && px + x < 230; ++x) {
			uint32_t color = terrain_colors[klass >= 0 ? (unsigned)klass : 0];
			if (s->atlas && (sprite || terrain < 155)) {
				uint8_t idx = s->atlas->pixels[(ay + y) * 320 + ax + x];
				if (sprite && idx == 15 && unit->owner < 10)
					idx = 128 + unit->owner;
				color = s->atlas->palette[idx];
			}
			if (tx == s->x && ty == s->y && (x == 0 || y == 0 || x == 14 || y == 14))
				color = 0xffffff;
			if (!s->atlas && unit && unit->name[0] && x >= 5 && x < 10 && y >= 3 && y < 11
			    && font_pixel(s, unit->name[0], y - 3, x - 5))
				color = unit->owner == s->game->slot ? 0xffffff : 0xff9050;
			pixel(buf, px + x, py + y, color);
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

static void
place(struct mk_screen *s, unsigned row, int x, int y)
{
	s->rows[row] = (struct mk_box) {x, y, (int)strlen(s->lines[row]) * 6, 8};
}

static void
dialog_layout(struct mk_screen *s)
{
	int longest = 0, count = 0;
	for (unsigned i = 0; i < 25; ++i) {
		int length = (int)strlen(s->lines[i]);
		if (length > longest)
			longest = length;
		if (length || (s->layout == MK_PROMPT && i == 3))
			++count;
	}
	int width = 20 + 6 * longest;
	if (width < 190)
		width = 190;
	int pitch  = count > 15 ? 180 / count : 12;
	int height = 20 + count * pitch;
	int center = s->battlefield && !s->scene ? 118 : 160;
	int left   = center - width / 2;
	if (left < 4)
		left = 4;
	s->panel = (struct mk_box) {left, (200 - height) / 2, width, height};
	int y    = s->panel.y + 9;
	for (unsigned i = 0; i < 25; ++i) {
		if (!s->lines[i][0] && !(s->layout == MK_PROMPT && i == 3))
			continue;
		int x = s->panel.x + 9;
		if (i == 0 || i >= 23)
			x = s->panel.x + (s->panel.width - (int)strlen(s->lines[i]) * 6) / 2;
		place(s, i, x, y);
		y += pitch;
	}
}

/* All coordinates are pixels on the original 320x200 page. Mouse bindings
 * use these same rectangles, including rows that share a baseline. */
void
mk_screen_layout(struct mk_screen *s)
{
	memset(s->rows, 0, sizeof(s->rows));
	s->panel = (struct mk_box) {0};
	switch (s->layout) {
		case MK_SPLASH:
			place(s, 24, 160 - (int)strlen(s->lines[24]) * 3, 192);
			break;
		case MK_LOBBY:
		{
			static const int ids_x[] = {88, 70, 82, 82};
			int gap  = strlen(s->lines[1]) + strlen(s->lines[2]) + strlen(s->lines[3]) > 44 ? 5 : 12;
			s->panel = (struct mk_box) {6, 8, 305, 183};
			place(s, 0, 110, 19);
			place(s, 1, 20, 37);
			place(s, 2, 20 + gap + s->rows[1].width, 37);
			place(s, 3, s->rows[2].x + s->rows[2].width + gap, 37);
			for (unsigned i = 4; i < 12; i += 2) {
				place(s, i, 12, 53 + 11 * (int)((i - 4) / 2));
				place(s, i + 1, ids_x[(i - 4) / 2], s->rows[i].y);
			}
			place(s, 12, 25, 100);
			for (unsigned i = 13; i < 21; ++i)
				place(s, i, i < 18 ? 20 : 162, 115 + 11 * (int)((i - 13) % 5));
			break;
		}
		case MK_SUMMARY:
			s->panel = (struct mk_box) {30, 15, 241, 176};
			place(s, 0, 120, 25);
			place(s, 1, 40, 50);
			place(s, 2, 175, 65);
			place(s, 3, 40, 65);
			for (unsigned i = 4; i < 14; ++i)
				place(s, i, 94, 65 + (int)(i - 4) * 11);
			place(s, 24, 55, 180);
			break;
		case MK_INFO:
		{
			int width = 20 + (int)strlen(s->lines[1]) * 6;
			s->panel  = (struct mk_box) {30, 40, width > 191 ? width : 191, 117};
			place(s, 0, 80, 50);
			for (unsigned i = 1; i <= 6; ++i)
				place(s, i, 40, 70 + (int)(i - 1) * 12 + (i >= 5 ? 8 : 0));
			break;
		}
		case MK_BUDGET:
		case MK_FACILITIES:
			s->panel = (struct mk_box) {5, 5, 225, 180};
			place(s, 0, 117 - (int)strlen(s->lines[0]) * 3, 18);
			place(s, 2, 11, 33);
			for (unsigned i = 4; i < 16; ++i)
				place(s, i, 11,
				    (s->layout == MK_BUDGET ? 56 : 57)
					+ (int)(i - 4) * (s->layout == MK_BUDGET ? 9 : 14));
			place(s, 21, 11, 163);
			place(s, 24, 11, 174);
			break;
		case MK_BASE:
			place(s, 1, 185, 47);
			place(s, 2, 277, 47);
			for (unsigned i = 13; i <= 18; i += 2) {
				place(s, i, 185, 59 + (int)((i - 13) / 2) * 12);
				place(s, i + 1, 277, s->rows[i].y);
			}
			place(s, 3, 22, 27);
			place(s, 4, 22, 39);
			place(s, 5, 22, 51);
			place(s, 8, 22, 63);
			place(s, 7, 22, 75);
			place(s, 11, 22, 87);
			place(s, 24, 56, 99);
			break;
		case MK_CITY:
		{
			place(s, 0, 12, 13);
			place(s, 13, 8, 37);
			place(s, 14, 101, 37);
			place(s, 15, 8, 48);
			place(s, 16, 101, 48);
			place(s, 17, 8, 81);
			place(s, 18, 101, 81);
			place(s, 2, 101, 70);
			place(s, 1, 8, 70);
			/* Keep every available action in the right-hand city panel. */
			static const unsigned actions[] = {12, 11, 9, 3, 4, 5, 7, 10, 24};
			int                   y         = 31;
			for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i) {
				unsigned row = actions[i];
				if (s->lines[row][0]) {
					place(s, row, 150, y);
					y += 9;
				}
			}
			break;
		}
		case MK_FIELD:
			if (s->overview) {
				s->panel = (struct mk_box) {10, 12, 298, 173};
				place(s, 0, 224, 33);
				if (s->overview == MK_RADAR) {
					for (unsigned i = 2; i < 12; ++i)
						place(s, i, 220, 50 + (int)(i - 2) * 12);
				}
				else {
					for (unsigned i = 2; i < 8; ++i)
						place(s, i, 244, 49 + (int)(i - 2) * 11);
					place(s, 8, 232, 137);
					place(s, 9, 232, 149);
				}
			}
			else if (s->inspect && (!s->frame || !s->atlas)) {
				s->panel = (struct mk_box) {235, 30, 84, 155};
				for (unsigned i = 0; i < 19; ++i)
					place(s, i, 238, 32 + (int)i * 8);
			}
			else if (!s->inspect && s->lines[0][0]) {
				s->panel = (struct mk_box) {237, 46, 80, 41};
				for (unsigned i = 0; i < 23; ++i)
					place(s, i, 241, 49 + (int)i * 6);
			}
			place(s, 23, 4, 192);
			place(s, 24, 8 + s->rows[23].width, 192);
			break;
		case MK_STATISTICS:
			s->panel = (struct mk_box) {5, 5, 225, 180};
			place(s, 0, 102 - (int)strlen(s->lines[0]) * 3, 25);
			for (unsigned i = 0; i < 10; ++i)
				place(s, 3 + 2 * i, s->territory ? 130 : 12, 55 + (int)i * 12);
			place(s, 24, 9, 172);
			break;
		case MK_SITE:
			s->panel = (struct mk_box) {9, 9, 218, 173};
			place(s, 0, 20, 18);
			place(s, 2, 20, 36);
			place(s, 3, 20, 48);
			place(s, 5, 20, 60);
			place(s, 9, 40, 72);
			place(s, 10, 40, 84);
			place(s, 8, 40, 96);
			place(s, 23, 16, 115);
			break;
		case MK_TREATIES:
			place(s, 0, 114, 7);
			place(s, 1, 10, 23);
			for (unsigned i = 2; i < 12; ++i)
				place(s, i, 10, 43 + (int)(i - 2) * 11);
			place(s, 22, 10, 163);
			place(s, 24, 10, 175);
			break;
		case MK_SHOP:
			s->panel = (struct mk_box) {10, 3, 258, 195};
			place(s, 0, 32, 11);
			place(s, 1, 121, 11);
			for (unsigned i = 2; i < 10; ++i) {
				place(s, i, 18, 27 + (int)(i - 2) * 17);
				s->rows[i].height = 16;
			}
			place(s, 22, 20, 170);
			place(s, 23, 17, 184);
			break;
		case MK_DOCUMENT:
		{
			int first = 0, last = 24;
			while (first < 24 && !s->lines[first][0])
				++first;
			while (last > first && !s->lines[last - 1][0])
				--last;
			int height = (last - first + 1) * 8 + 8;
			s->panel   = (struct mk_box) {34, (200 - height) / 2, 252, height};
			for (int i = first; i < last; ++i)
				place(s, (unsigned)i, 40, s->panel.y + 4 + (i - first) * 8);
			place(s, 24, 40, s->panel.y + height - 11);
			break;
		}
		case MK_VICTORY:
			s->panel = (struct mk_box) {44, 169, 232, 28};
			place(s, 0, 136, 173);
			place(s, 24, 55, 185);
			break;
		default:
			dialog_layout(s);
			break;
	}
}

static void
bevel(const struct st_pixel_buffer *buf, struct mk_box box, uint32_t light, uint32_t face, uint32_t dark)
{
	for (int y = 0; y < box.height; ++y) {
		for (int x = 0; x < box.width; ++x) {
			uint32_t color = x == box.width - 1 || y == box.height - 1 ? dark
			                 : !x || !y                                ? light
			                                                           : face;
			pixel(buf, box.x + x, box.y + y, color);
		}
	}
}

static void
shop_units(const struct st_pixel_buffer *buf, const struct mk_screen *s)
{
	for (unsigned i = 0; i < 8 && s->rows[2 + i].width; ++i) {
		const struct mk_box *r  = &s->rows[2 + i];
		unsigned             id = mk_types[s->shop_start + i].piece;
		if (s->shop_selected == s->shop_start + i)
			bevel(buf, (struct mk_box) {14, r->y, 249, r->height}, 0xd5d5d5, 0xb2b2b2, 0x707070);
		if (!s->atlas || id >= 49 || s->shop_start + i >= 33)
			continue;
		for (unsigned y = 0; y < 15; ++y)
			for (unsigned x = 0; x < 15; ++x) {
				unsigned idx =
				    s->atlas->pixels[(120 + 15 * (id / 21) + y) * 320 + 15 * (id % 21) + x];
				pixel(buf, r->x + x, r->y + 1 + y, indicator(s, idx));
			}
	}
}

int
mk_screen_paint(void *ctx, const struct st_pixel_buffer *buf, struct st_console_rect *changed)
{
	const struct mk_screen *s = ctx;
	if (buf->width != 320 || buf->height != 200)
		return IO_ERROR_INVALID_ARGUMENT;
	bool                     field      = s->layout == MK_FIELD || (s->battlefield && !s->scene);
	const struct mk_picture *background = field ? s->frame : s->scene;
	for (unsigned i = 0; i < 64000; ++i) {
		uint32_t color = background ? background->palette[background->pixels[i]] : 0x101820;
		st_pixel_buffer_set_solid(buf, i, ST_PIXEL_COLOR_RGB_TAG | color);
	}
	if (field && s->map) {
		radar_strip(buf, s);
		int left = 15 * (int)s->left + s->pan_x, top = 15 * (int)s->top + s->pan_y;
		for (int ty = top / 15; ty < s->map->height && ty * 15 < top + 180; ++ty)
			for (int tx = left / 15; tx < s->map->width && tx * 15 < left + 225; ++tx)
				tile(buf, s, tx, ty, 5 + tx * 15 - left, 5 + ty * 15 - top);
		if (s->game && s->atlas && s->frame && (s->inspect || s->layout != MK_FIELD || s->overview))
			inspection(buf, s);
	}

	bool lobby = s->layout == MK_LOBBY;
	/* The Hall artwork has its own colored ramp in the dialog indices. */
	const struct mk_picture *ui = background;
	if (!ui || ui->palette[21] != (ui->palette[21] & 255) * 0x010101u)
		ui = s->atlas;
	uint32_t face  = ui ? ui->palette[21] : 0xa5a5a5;
	uint32_t light = ui ? ui->palette[18] : 0xd5d5d5;
	uint32_t dark  = ui ? ui->palette[24] : 0x707070;
	bevel(buf, s->panel, light, face, dark);
	if (lobby) {
		bevel(buf, (struct mk_box) {104, 16, 98, 13}, light, face, dark);
		for (int x = 0; x < s->rows[1].width - 1; ++x)
			pixel(buf, 20 + x, 45, dark);
	}
	if (s->layout == MK_SHOP)
		shop_units(buf, s);
	if (s->overlay && s->atlas) {
		const struct mk_overlay *o = s->overlay;
		for (unsigned y = 0; y < o->height; ++y)
			for (unsigned x = 0; x < o->width; ++x)
				pixel(buf, 13 + x, 177 - o->height + y, indicator(s, o->pixels[y * o->width + x]));
	}
	if (s->territory) {
		for (unsigned i = 1; i <= s->game->last; ++i) {
			const struct mk_unit *u = &s->game->unit[i];
			if (!u->strength || u->piece > 9 || u->owner >= s->game->count)
				continue;
			unsigned x = 16 + 100u * u->x / s->map->width;
			unsigned y = 53 + 100u * u->y / s->map->height;
			for (unsigned row = 0; row < 2; ++row)
				for (unsigned col = 0; col < 2; ++col)
					pixel(buf, x + col, y + row, indicator(s, 128 + u->owner));
		}
	}
	for (unsigned i = 0; i < 10; ++i)
		for (unsigned x = 0; x < s->bars[i]; ++x)
			for (unsigned y = 0; y < 5; ++y)
				pixel(buf, 158 + x, 56 + i * 12 + y, indicator(s, 128 + i));
	if (s->overview)
		overview(buf, s);
	if (s->overview == MK_SATELLITE) {
		static const unsigned colors[] = {10, 2, 7, 64, 73, 15, 15, 13};
		for (unsigned i = 0; i < 8; ++i) {
			int width = i < 6 ? 13 : 4, height = i < 6 ? 8 : 4;
			for (int y = 0; y < height; ++y)
				for (int x = 0; x < width; ++x)
					pixel(buf, 224 + x, s->rows[2 + i].y + (i < 6 ? -1 : 2) + y,
					    indicator(s, colors[i]));
		}
	}
	for (unsigned row = 0; row < 25; ++row) {
		const struct mk_box *r = &s->rows[row];
		if (!r->width)
			continue;
		uint32_t ink = ui ? ui->palette[25] : 0x606060;
		if (s->layout == MK_SPLASH || (s->layout == MK_FIELD && row >= 23) || (lobby && row == 12))
			ink = 0xeaeaea;
		if (s->overview == MK_RADAR && row >= 2 && row < 12)
			ink = indicator(s, 128 + row - 2);
		if (s->territory && row >= 3 && row <= 21)
			ink = indicator(s, 128 + (row - 3) / 2);
		lettering(buf, s, r->x, r->y + (r->height - 8) / 2, s->lines[row], r->width / 6, ink);
	}
	*changed = (struct st_console_rect) {0, 0, 320, 200};
	return 0;
}
