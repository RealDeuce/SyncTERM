/* Land of Devastation SVGA display. SPDX-License-Identifier: BSD-2-Clause */
#include <inttypes.h>
#include <stdarg.h>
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
	ACCENT = 0xd2b86a,
	TRACK  = 0x344752,
	GREEN  = 0x68ca88,
	RED    = 0xff7777,
	MUTED  = 0xa1b5bd,
	BLUE   = 0x859fff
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
pascal(struct canvas *c, int x, int y, const uint8_t *p, unsigned capacity, unsigned limit, unsigned rgb)
{
	if (*p > capacity)
		return;
	const char *text = (const char *)p + 1;
	for (unsigned start = 0; start < *p; start += limit) {
		unsigned remaining = *p - start;
		label(c, x, y, text + start, remaining < limit ? remaining : limit, rgb);
		y += 8;
	}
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
			/* Pascal map[x, y] stores a column contiguously. */
			unsigned at = col * 9 + row, id = grid[at];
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

static unsigned
slot_value(const uint8_t *high, unsigned slot)
{
	return high[slot] * 256u + high[24 + slot];
}

static void
item(struct canvas *c, unsigned slot, int x, int y)
{
	static const char *const roles[] = {"Close weapon", "Ranged weapon", "Armor", "Laptop", "Medical lining",
	    "Aux weapon"};
	const uint8_t           *g       = c->screen->state->general;
	unsigned                 id = slot_value(g + 97, slot), use = slot_value(g + 145, slot);
	char                     key[24], name[20]                  = {0};
	snprintf(key, sizeof(key), "INV%u", id);
	const uint8_t *p      = g + 193 + 19 * slot;
	unsigned       source = slot;
	while (*p && *p <= source) {
		source = *p - 1;
		p      = g + 193 + 19 * source;
	}
	const char *text = name;
	if (*p >= 128 && (unsigned)(*p - 128) < sizeof(names) / sizeof(*names))
		text = names[*p - 128];
	else if (*p > 24 && *p < 128)
		memcpy(name, p, 19);
	else if (*p >= 128)
		snprintf(name, sizeof(name), "Item %u", id);
	picture(c, !id ? "INVUNK" : id == 65535 || id == 1000 ? "INVBLANK" : key, x, y, 91, 31, false);
	if (slot >= 18) {
		label(c, x + 98, y, roles[slot - 18], 24, ACCENT);
		label(c, x + 98, y + 10, text, 24, INK);
		if (*text && use != 65535) {
			snprintf(key, sizeof(key), "Uses %u", use);
			label(c, x + 98, y + 20, key, 24, INK);
		}
	}
	else {
		snprintf(key, sizeof(key), "%u>", slot + 1);
		label(c, x, y + 32, key, 3, ACCENT);
		if (*text && use != 65535) {
			snprintf(key, sizeof(key), "%u %s", use, use == 1 ? "use" : "uses");
			label(c, x + 104 - (int)strlen(key) * 8, y + 32, key, 10, MUTED);
		}
		label(c, x, y + 41, text, 13, INK);
		if (strlen(text) > 13)
			label(c, x, y + 49, text + 13, 13, INK);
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

static bool
valid_misc(const struct lod_state *s)
{
	return s->misc[0] && !s->misc[1];
}

static unsigned
health_max(const struct lod_state *s)
{
	if (s->combat[582] && lod_word(s->combat + 580))
		return lod_word(s->combat + 580);
	return valid_misc(s) ? lod_word(s->misc + 189) : 0;
}

static void
status_field(struct canvas *c, int y, const char *name, unsigned rgb, const char *format, ...)
{
	char    value[32];
	va_list args;
	va_start(args, format);
	vsnprintf(value, sizeof(value), format, args);
	va_end(args);
	label(c, 570, y, name, 11, MUTED);
	label(c, 662, y, value, 17, rgb);
}

static void
player_status(struct canvas *c)
{
	const struct lod_state  *s = c->screen->state;
	const uint8_t           *g = s->general, *m = s->misc;
	bool                     meta     = valid_misc(s);
	static const char *const hunger[] = {"Minimal", "Slight", "Moderate", "Extreme", "Dying"};
	static const char *const mode[]   = {"Unknown", "N/A", "Neutral", "Noisy", "Quiet"};

	if (s->have_map) {
		pascal(c, 570, 44, g + 733, 16, 16, ACCENT);
		status_field(c, 54, "Map, X, Y", INK, "%u, %u, %u", g[81], g[82], g[83]);
		status_field(c, 64, "Dist / Zone", INK, "%u / %u", g[84], 1u + g[84] / 30u);
		status_field(c, 74, "Danger", INK, "%u%%", g[85]);
	}
	else
		label(c, 570, 44, "Awaiting map", 28, ACCENT);
	if (meta) {
		if (m[44])
			pascal(c, 570, 84, m + 44, 35, 28, ACCENT);
		else
			label(c, 570, 84, "Player", 6, ACCENT);
		status_field(c, 110, "Str/Dex/Agi", INK, "%u/%u/%u", lod_word(m + 191), lod_word(m + 193),
		    lod_word(m + 195));
		status_field(c, 128, "Level", INK, "%u", m[197]);
		label(c, 570, 177, "Registered to", 28, ACCENT);
		if (m[188])
			pascal(c, 570, 185, m + 152, 35, 28, INK);
		else
			label(c, 570, 185, "UNREGISTERED", 12, RED);
	}
	if (s->have_status || s->combat[582]) {
		unsigned hp  = lod_word(g + 86);
		unsigned max = health_max(s);
		if (max)
			status_field(c, 101, "Health", INK, "%u/%u", hp, max);
		else
			status_field(c, 101, "Health", INK, "%u", hp);
	}
	if (s->have_status) {
		unsigned h = g[96];
		status_field(c, 119, "Experience", INK, "%" PRId64, signed_le(g + 88, 4));
		if (h < sizeof(hunger) / sizeof(*hunger))
			status_field(c, 137, "Hunger", h < 2 ? GREEN : h == 2 ? ACCENT : RED, "%s", hunger[h]);
		else
			status_field(c, 137, "Hunger", INK, "Unknown (%u)", h);
		status_field(c, 146, "Money", INK, "%" PRId64, signed_le(g + 92, 4));
		status_field(c, 155, "SFG", INK, "%s", g[650] < 5 ? mode[g[650]] : mode[0]);
		status_field(c, 164, "Time left", INK, "%u min", g[651]);
	}
}

static double
level_threshold(const uint8_t *m, unsigned level)
{
	if (level < 2)
		return 0;
	/* Level two has a fixed cost. After the repeat level, add the last
	 * exponential threshold once per additional level (GTERM 5.11). */
	double   base   = (double)signed_le(m + 291, 4);
	unsigned repeat = m[296] > 2 ? m[296] : 2;
	for (unsigned i = 2; i < repeat && i < level; ++i)
		base *= m[295] / 100.0;
	return level > repeat ? base * (1 + level - repeat) : base;
}

static void
gauge(struct canvas *c, int x, const char *name, double value, double maximum, bool experience)
{
	label(c, x, 182, name, 7, INK);
	rect(c, x, 194, 56, 5, TRACK);
	if (value > 0 && maximum > 0) {
		double   fraction = value >= maximum ? 1 : value / maximum;
		unsigned color    = experience ? BLUE : fraction < 0.33 ? RED : fraction < 0.66 ? ACCENT : GREEN;
		rect(c, x, 194, (int)(56 * fraction), 5, color);
	}
}

static void
vitals(struct canvas *c)
{
	const struct lod_state *s = c->screen->state;
	const uint8_t          *g = s->general, *m = s->misc;
	bool                    meta = valid_misc(s), fighting = s->combat[582] != 0;
	gauge(c, 4, "Health", lod_word(g + 86), health_max(s), false);
	gauge(c, 68, "Enemy", lod_word(s->combat + 22), fighting ? lod_word(s->combat + 578) : 0, false);
	unsigned armor = slot_value(g + 145, 20);
	unsigned pic   = slot_value(g + 97, 20);
	gauge(c, 132, "Armor", armor,
	    meta && armor != 65535 && pic != 65535 && pic != 1000 ? lod_word(m + 298) : 0, false);
	double start = level_threshold(m, m[197]);
	double end   = level_threshold(m, m[197] + 1u);
	gauge(c, 196, "XP", (double)signed_le(g + 88, 4) - start, meta && s->have_status ? end - start : 0, true);
}

static void
rankings(struct canvas *c, unsigned panel)
{
	const uint8_t *r     = c->screen->state->rank;
	const unsigned count = r[0] > 12 ? 12 : r[0];
	char           line[48];
	if (!count) {
		label(c, 268, 8, "Rankings", 36, ACCENT);
		label(c, 268, 28, "Request rankings at troop quarters.", 36, INK);
		return;
	}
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
		    {"Completion", 32, 2}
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
				values[i] = measures[m].size == 2 ? lod_word(field)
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
	if (panel == 3) {
		label(c, 268, 8, "#  Player", 16, ACCENT);
		label(c, 408, 8, "Worth", 20, ACCENT);
	}
	else {
		label(c, 268, 0, "#  Player", 18, ACCENT);
		label(c, 436, 0, "Level   Quests", 16, ACCENT);
	}
	for (unsigned i = 0; i < count; ++i) {
		const uint8_t *row   = r + 69 + 34 * i;
		unsigned       color = (row[15] & 1) ? ACCENT : INK;
		int            y     = panel == 3 ? 27 + 13 * i : 11 + 16 * i;
		snprintf(line, sizeof(line), "%2u", i + 1);
		label(c, 268, y, line, 2, ACCENT);
		pascal(c, 292, y, row, 14, 14, color);
		if (panel == 3) {
			snprintf(line, sizeof(line), "%" PRId64, signed_le(row + 16, 8));
			label(c, 408, y, line, 20, color);
		}
		else {
			snprintf(line, sizeof(line), "%-5u   %u", lod_word(row + 24), lod_word(row + 30));
			label(c, 436, y, line, 16, color);
			snprintf(line, sizeof(line), "Attr %" PRId64 "  Complete %u%%", signed_le(row + 26, 4),
			    lod_word(row + 32));
			label(c, 292, y + 8, line, 34, color);
		}
	}
}

static void
panel(struct canvas *c)
{
	struct lod_state *s    = c->screen->state;
	unsigned          view = c->screen->panel;
	char              key[9];
	if (view == 1 || (!view && !s->combat[582] && !s->general[750])) {
		label(c, 268, 8, "Equipment", 35, ACCENT);
		for (unsigned i = 0; i < 6; ++i)
			item(c, 18 + i, 268, 16 + 31 * i);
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
			label(c, 268 + i * 150, 8, i ? "Player" : "Enemy", 18, ACCENT);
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

static void
song(struct canvas *c)
{
	const struct lod_screen *s = c->screen;
	label(c, 654, 210, "Song", 4, ACCENT);
	label(c, 702, 210, *s->song ? s->song : "None", 8, INK);
	if (!s->channels && *s->song)
		label(c, 654, 222, "No local playback", 18, INK);
	for (unsigned i = 0; i < s->channels; ++i) {
		char channel[] = {'C', (char)('1' + i), 0};
		int  y         = 222 + 10 * i;
		label(c, 654, y, channel, 2, INK);
		rect(c, 678, y + 1, 108, 5, TRACK);
		rect(c, 678, y + 1, s->levels[i] * 108 / 255, 5, GREEN);
	}
}

int
lod_paint_song(void *ctx, const struct st_pixel_buffer *pixels, struct st_console_rect *damage)
{
	struct canvas c = {ctx, pixels};
	if (pixels->width != LOD_WIDTH || pixels->height != LOD_HEIGHT)
		return IO_ERROR_INVALID_ARGUMENT;
	rect(&c, 640, LOD_TEXT_Y, 160, 60, PAPER);
	song(&c);
	*damage = (struct st_console_rect) {640, LOD_TEXT_Y, 160, 60};
	return 0;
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
	rect(c, 262, 0, 1, LOD_TEXT_Y, TRACK);
	rect(c, 568, 0, 1, LOD_TEXT_Y, TRACK);
	rect(c, 569, 41, 231, 1, TRACK);
	rect(c, 569, 83, 231, 1, TRACK);
	rect(c, 569, 175, 231, 1, TRACK);
	rect(c, 0, 203, 800, 1, TRACK);
	rect(c, 640, 264, 160, 1, TRACK);
	rect(c, 0, 405, 800, 1, TRACK);
	label(c, 4, 6, "Wasteland", 30, ACCENT);
	map(c, 4, 22, false);
	vitals(c);
	panel(c);
	/* Keep the original on-screen credit legible even with a custom BBS font. */
	label_with_font(c, lod_FONT8X8_FNT.bytes, 656, 2, "SyncTERM", 8, ACCENT);
	label_with_font(c, lod_FONT8X8_FNT.bytes, 652, 12, "For L.O.D", 9, ACCENT);
	label_with_font(c, lod_FONT8X8_FNT.bytes, 648, 22, "LoD assets", 10, 0x9090ff);
	label_with_font(c, lod_FONT8X8_FNT.bytes, 628, 32, "(c) Scott Baker", 15, 0x9090ff);
	player_status(c);
	song(c);
	label(c, 654, 266, "Mapper", 16, ACCENT);
	if (s->have_mapper && (g[649] & 8)) {
		static const unsigned colors[] = {0, 0xaaaaaa, 0x5555ff, 0xffffff};
		for (unsigned x = 0; x < 125; ++x)
			for (unsigned y = 0; y < 125; ++y)
				pixel(c, 654 + x, 277 + y,
				    colors[(s->mapper[4 + x / 4 * 125 + y] >> (2 * (x % 4))) & 3]);
		unsigned scale = lod_word(s->mapper);
		if (!scale)
			scale = 1;
		unsigned x = (g[82] - 1u) * scale, y = (g[83] - 1u) * scale;
		if (s->have_map && g[81] == lod_word(s->mapper + 2) && x < 125 && y < 125)
			pixel(c, 654 + x, 277 + y, 0xff5555);
	}
	else if (s->have_status)
		label(c, 654, 280, (g[649] & 8) ? "Awaiting map data" : "No mapper device", 18, INK);
	label(c, 4, 411, "Inventory", 23, ACCENT);
	for (unsigned i = 0; i < 18; ++i)
		item(c, i, 4 + 106 * (i / 3), 427 + 58 * (i % 3));
	label(c, 644, 411, "Commands", 19, ACCENT);
	const char *keys[] = {"F1  Equipment", "F2  Rank profile", "F3  Standings", "F4  Scores",
	    "F5  Last LR scan", "F10 Return to ANSI"};
	for (unsigned i = 0; i < 6; ++i)
		label(c, 644, 427 + i * 20, keys[i], 19, INK);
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
