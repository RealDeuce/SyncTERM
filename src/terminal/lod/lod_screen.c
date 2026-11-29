/* Land of Devastation SVGA display. SPDX-License-Identifier: BSD-2-Clause */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "io_error.h"
#include "lod_screen.h"
#include "lod_stock.h"

struct canvas {
	struct lod_screen            *screen;
	const struct st_pixel_buffer *pixels;
};

enum {
	PAPER  = 0x101820,
	INK    = 0xe0e6dd,
	ACCENT = 0xd2b86a
};

static void
pixel(struct canvas *c, int x, int y, unsigned rgb)
{
	if ((unsigned)x < LOD_WIDTH && (unsigned)y < LOD_HEIGHT)
		st_pixel_buffer_set_solid(c->pixels, (size_t)y * LOD_WIDTH + (unsigned)x,
		    ST_PIXEL_COLOR_RGB_TAG | rgb);
}

static void
rect(struct canvas *c, int x, int y, int w, int h, unsigned rgb)
{
	for (int j = 0; j < h; ++j)
		for (int i = 0; i < w; ++i)
			pixel(c, x + i, y + j, rgb);
}

static void
label_with_font(struct canvas *c, const uint8_t *font, int x, int y, const char *s, unsigned limit, unsigned rgb)
{
	for (unsigned i = 0; i < limit && s[i]; ++i) {
		const uint8_t *glyph = font + (uint8_t)s[i] * 8;
		for (int j = 0; j < 8; ++j)
			for (int k = 0; k < 8; ++k)
				if (glyph[j] & (128 >> k))
					pixel(c, x + i * 8 + k, y + j, rgb);
	}
}

static void
label(struct canvas *c, int x, int y, const char *s, unsigned limit, unsigned rgb)
{
	label_with_font(c, c->screen->font, x, y, s, limit, rgb);
}

static void
pascal(struct canvas *c, int x, int y, const uint8_t *p, unsigned capacity, unsigned limit)
{
	char text[48];
	if (*p > capacity || *p >= sizeof(text))
		return;
	memcpy(text, p + 1, *p);
	text[*p] = 0;
	label(c, x, y, text, limit, INK);
}

static bool
picture(struct canvas *c, const char *key, int x, int y, unsigned w, unsigned h, bool overlay)
{
	struct lod_sprite s = lod_sprite(c->screen->assets, key);
	if (!s.pixels)
		return false;
	unsigned stride = (s.width + 3) & ~3u;
	for (unsigned j = 0; j < h; ++j) {
		const uint8_t *row = s.pixels + (s.height - 1 - j * s.height / h) * stride;
		for (unsigned i = 0; i < w; ++i) {
			uint8_t color = row[i * s.width / w];
			if (!overlay || color)
				pixel(c, x + i, y + j, c->screen->assets->palette[color]);
		}
	}
	return true;
}

static void
map(struct canvas *c, int x, int y, bool lr)
{
	struct lod_state *s     = c->screen->state;
	const uint8_t    *grid  = lr ? s->lr : s->general;
	int               start = lr ? 0 : 2, end = 9 - start;
	unsigned          w = lr ? 30 : 51, h = lr ? 18 : 31;
	for (int row = start; row < end; ++row)
		for (int col = start; col < end; ++col) {
			unsigned at = row * 9 + col, id = grid[at];
			unsigned meta = lr ? 0 : s->general[652 + at];
			int      px = x + (col - start) * w, py = y + (row - start) * h;
			char     key[20];
			if (!id)
				strcpy(key, "TERBLANK");
			else if (meta >> 3)
				snprintf(key, sizeof(key), "T%u_%u", id, meta >> 3);
			else
				snprintf(key, sizeof(key), "T%u", id);
			if ((meta & 1) && !(s->general[649] & 16))
				strcpy(key, "TERFORT");
			if (!picture(c, key, px, py, w, h, false) && id) {
				rect(c, px, py, w - 1, h - 1, 0x23353d);
				snprintf(key, sizeof(key), "%u", id);
				label(c, px + 2, py + 2, key, 3, INK);
			}
			const char *icons[] = {"BASICON", "CMPICON", "OBJICON"};
			for (unsigned i = 0; i < 3; ++i)
				if ((meta & (1u << i)) && (i || (s->general[649] & 16))
				    && !picture(c, icons[i], px + i * 16, py + h - 16, 16, 16, true))
					label(c, px + i * 16, py + h - 10, (const char *[]) {"B", "P", "*"}[i], 1,
					    ACCENT);
			if (row == 4 && col == 4) {
				rect(c, px, py, w, 1, ACCENT);
				rect(c, px, py + h - 1, w, 1, ACCENT);
				rect(c, px, py, 1, h, ACCENT);
				rect(c, px + w - 1, py, 1, h, ACCENT);
			}
		}
}

static const char *const names[] = {
#include "device_names.inc"
};

static void
item(struct canvas *c, unsigned slot, int x, int y, unsigned width)
{
	const uint8_t *g  = c->screen->state->general;
	unsigned       id = g[97 + slot] * 256u + g[121 + slot], use = g[145 + slot] * 256u + g[169 + slot];
	char           key[24], name[20]                             = {0};
	snprintf(key, sizeof(key), "INV%u", id);
	const uint8_t *p = g + 193 + 19 * slot;
	while (*p && *p <= slot) {
		slot = *p - 1;
		p    = g + 193 + 19 * slot;
	}
	const char *text = name;
	if (*p >= 128 && (unsigned)(*p - 128) < sizeof(names) / sizeof(*names))
		text = names[*p - 128];
	else if (*p > 24 && *p < 128)
		memcpy(name, p, 19);
	else if (*p >= 128)
		snprintf(name, sizeof(name), "Item %u", id);
	picture(c, !id ? "INVUNK" : id == 65535 || id == 1000 ? "INVBLANK" : key, x, y, 91, 31, false);
	label(c, x, y + 33, text, width / 8, INK);
	if (*text && use != 65535) {
		snprintf(key, sizeof(key), "%u", use);
		label(c, x, y + 43, key, 6, ACCENT);
	}
}

static int64_t
signed_le(const uint8_t *p, unsigned n)
{
	int64_t v = p[n - 1] < 128 ? p[n - 1] : (int)p[n - 1] - 256;
	while (--n)
		v = v * 256 + p[n - 1];
	return v;
}

static void
rankings(struct canvas *c, unsigned panel)
{
	const uint8_t *r     = c->screen->state->rank;
	const unsigned count = r[0] > 12 ? 12 : r[0];
	char           line[48];
	if (panel == 2) {
		label(c, 268, 8, "Ranking profile", 36, ACCENT);
		const uint8_t        *rows[] = {r + 1, r + 35, r + 69};
		static const unsigned ink[]  = {INK, 0x85b7ca, ACCENT};

		static const struct {
			const char *name;
			unsigned    offset, size;
		} measures[] = {
		    {"Worth",      16, 8},
                    {"Level",      24, 2},
                    {"Attributes", 26, 4},
                    {"Quests",     30, 2},
		    {"Combat",     32, 2}
                };

		label(c, 268, 26, "Player", 7, ink[0]);
		label(c, 340, 26, "Average", 7, ink[1]);
		label(c, 428, 26, "Leader", 7, ink[2]);
		for (unsigned m = 0; m < sizeof(measures) / sizeof(*measures); ++m) {
			double values[3], max = 1;
			int    y = 48 + 29 * m;
			label(c, 268, y + 4, measures[m].name, 10, INK);
			for (unsigned i = 0; i < 3; ++i) {
				const uint8_t *field = rows[i] + measures[m].offset;
				values[i]            = measures[m].size == 2 ? lod_word(field)
				                                             : (double)signed_le(field, measures[m].size);
				if (values[i] > max)
					max = values[i];
			}
			for (unsigned i = 0; i < 3; ++i)
				if (values[i] > 0)
					rect(c, 360, y + i * 6, (int)(195 * (values[i] / max)), 4, ink[i]);
		}
		return;
	}
	label(c, 268, 8, panel == 3 ? "Rank  Player         Level  Worth" : "Rank  Player         Quest  Combat",
	    36, ACCENT);
	for (unsigned i = 0; i < count; ++i) {
		const uint8_t *row = r + 69 + 34 * i;
		int            y   = 27 + 13 * i;
		snprintf(line, sizeof(line), "%2u", i + 1);
		label(c, 268, y, line, 2, ACCENT);
		pascal(c, 304, y, row, 14, 14);
		if (panel == 3)
			snprintf(line, sizeof(line), "%5u %10" PRId64, lod_word(row + 24), signed_le(row + 16, 8));
		else
			snprintf(line, sizeof(line), "%5u %6u", lod_word(row + 30), lod_word(row + 32));
		label(c, 423, y, line, 18, (row[15] & 1) ? ACCENT : INK);
	}
}

static void
panel(struct canvas *c)
{
	struct lod_state *s    = c->screen->state;
	unsigned          view = c->screen->panel;
	char              key[9];
	if (view == 1) {
		label(c, 268, 8, "Equipment", 35, ACCENT);
		for (unsigned i = 0; i < 6; ++i)
			item(c, 18 + i, 268 + 100 * (i % 3), 35 + 72 * (i / 3), 98);
	}
	else if (view >= 2 && view <= 4)
		rankings(c, view);
	else if (view == 5) {
		char line[40];
		snprintf(line, sizeof(line), "Last LR scan   Map %u (%u,%u)", s->lr[81], s->lr[82], s->lr[83]);
		label(c, 268, 8, s->have_lr ? line : "No LR scan received", 36, ACCENT);
		if (s->have_lr)
			map(c, 268, 29, true);
	}
	else if (s->combat[582]) {
		for (unsigned i = 0; i < 2; ++i) {
			if (lod_name(key, s->combat + i * 9)
			    && !picture(c, key, 268 + i * 150, 20, 145, 140, false))
				label(c, 268 + i * 150, 75, key, 8, INK);
			char line[32];
			snprintf(line, sizeof(line), "HP %u/%u", lod_word(s->combat + 22 + i * 2),
			    lod_word(s->combat + 578 + i * 2));
			label(c, 268 + i * 150, 165, line, 18, INK);
			snprintf(line, sizeof(line), "Hit %u", lod_word(s->combat + 18 + i * 2));
			label(c, 268 + i * 150, 181, line, 18, INK);
		}
	}
	else if (lod_name(key, s->general + 750) && *key && !picture(c, key, 266, 0, 301, 201, false))
		label(c, 268, 8, key, 8, INK);
}

int
lod_paint(void *ctx, const struct st_pixel_buffer *pixels, struct st_console_rect *damage)
{
	struct lod_screen *screen = ctx;
	struct canvas      canvas = {screen, pixels}, *c = &canvas;
	struct lod_state  *s = screen->state;
	const uint8_t     *g = s->general;
	if (pixels->width != LOD_WIDTH || pixels->height != LOD_HEIGHT)
		return IO_ERROR_INVALID_ARGUMENT;
	rect(c, 0, 0, 800, LOD_TEXT_Y, PAPER);
	rect(c, 640, LOD_TEXT_Y, 160, 200, PAPER);
	rect(c, 0, LOD_TEXT_Y + 200, 800, LOD_HEIGHT - LOD_TEXT_Y - 200, PAPER);
	label(c, 4, 6, "Wasteland", 30, ACCENT);
	map(c, 4, 22, false);
	pascal(c, 4, 185, g + 733, 16, 16);
	panel(c);
	/* Keep the original on-screen credit legible even with a custom BBS font. */
	label_with_font(c, lod_FONT8X8_FNT.bytes, 656, 2, "SyncTERM", 8, ACCENT);
	label_with_font(c, lod_FONT8X8_FNT.bytes, 652, 12, "For L.O.D", 9, ACCENT);
	label_with_font(c, lod_FONT8X8_FNT.bytes, 648, 22, "LoD assets", 10, 0x9090ff);
	label_with_font(c, lod_FONT8X8_FNT.bytes, 628, 32, "(c) Scott Baker", 15, 0x9090ff);
	pascal(c, 578, 42, s->misc + 44, 35, 27);
	char line[48];
	snprintf(line, sizeof(line), "Map %u   X %u   Y %u", g[81], g[82], g[83]);
	label(c, 578, 52, line, 27, INK);
	snprintf(line, sizeof(line), "HP %u/%u   Lvl %u", lod_word(g + 86), lod_word(s->misc + 189), s->misc[197]);
	label(c, 578, 67, line, 27, INK);
	snprintf(line, sizeof(line), "Exp %" PRId64, signed_le(g + 88, 4));
	label(c, 578, 85, line, 27, INK);
	snprintf(line, sizeof(line), "Cash %" PRId64, signed_le(g + 92, 4));
	label(c, 578, 103, line, 27, INK);
	snprintf(line, sizeof(line), "Hunger %u   Danger %u", g[96], g[85]);
	label(c, 578, 121, line, 27, INK);
	snprintf(line, sizeof(line), "Time left %u min", g[651]);
	label(c, 578, 139, line, 27, INK);
	static const char *const mode[] = {"Unknown", "N/A", "Neutral", "Noisy", "Quiet"};
	snprintf(line, sizeof(line), "SFG %s   Zone %u", g[650] < 5 ? mode[g[650]] : mode[0], g[84]);
	label(c, 578, 157, line, 27, INK);
	snprintf(line, sizeof(line), "STR %u DEX %u AGI %u", lod_word(s->misc + 191), lod_word(s->misc + 193),
	    lod_word(s->misc + 195));
	label(c, 578, 175, line, 27, INK);
	label(c, 654, 220, "Mapper", 16, ACCENT);
	if (s->have_mapper && (g[649] & 8)) {
		static const unsigned colors[] = {0, 0xaaaaaa, 0x5555ff, 0xffffff};
		for (unsigned x = 0; x < 125; ++x)
			for (unsigned y = 0; y < 125; ++y)
				pixel(c, 654 + x, 239 + y,
				    colors[(s->mapper[4 + x / 4 * 125 + y] >> (2 * (x % 4))) & 3]);
		unsigned scale = lod_word(s->mapper);
		unsigned x = g[82] * scale, y = g[83] * scale;
		if (scale && x < 125 && y < 125)
			pixel(c, 654 + x, 239 + y, 0xff5555);
	}
	label(c, 4, 411, "Inventory", 23, ACCENT);
	for (unsigned i = 0; i < 18; ++i)
		item(c, i, 4 + 106 * (i % 6), 427 + 55 * (i / 6), 104);
	const char *keys[] = {"F1  Equipment", "F2  Rank profile", "F3  Standings", "F4  Scores",
	    "F5  Last LR scan", "F10 Return to ANSI"};
	for (unsigned i = 0; i < 6; ++i)
		label(c, 644, 427 + i * 20, keys[i], 19, ACCENT);
	*damage = (struct st_console_rect) {0, 0, LOD_WIDTH, LOD_HEIGHT};
	return 0;
}

uint8_t
lod_mouse(int x, int y)
{
	if (x < 4 || x >= 259 || y < 22 || y >= 177)
		return 0;
	int col = (x - 4) / 51 - 2, row = (y - 22) / 31 - 2;
	if (!col && row)
		return row < 0 ? '8' : '2';
	if (!row && col)
		return col < 0 ? '4' : '6';
	return 0;
}
