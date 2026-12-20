/* Atari Thieves' Guild Emulator V2.0 serial front end.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cterm.h"
#include "cterm_vt52.h"
#include "io_error.h"
#include "st_builtin_fonts.h"
#include "st_igs_psg.h"
#include "st_screen_mode.h"
#include "st_thieves_guild.h"
#include "st_time.h"

struct sample {
	unsigned offset, length, rate;
};

#include "tg_assets.inc"
#include "tg_tables.inc"

_Static_assert(sizeof(scenes) == 31 * 8000 && sizeof(enemies) == 28 * 4480 && sizeof(atlas) == 128 + 32000
		   && sizeof(title_image) == 32000 && sizeof(samples) == 94041,
    "Unexpected TG resource size");

struct st_thieves_guild {
	struct st_tg_device      device;
	bool                     online, field, unregistered, special_route, redraw;
	unsigned                 matched, digits, command;
	unsigned                 town, destination, hours, wind, view, scene, object, action, pose, tick;
	unsigned                 potion_shape, potion_x, impact_x, impact_y, foe_palette, ship;
	uint32_t                 random;
	uint16_t                 colors[16], panel_base;
	uint32_t                 original_palette[4];
	uint16_t                 text_indices[4];
	unsigned                 text_colors;
	bool                     intro;
	unsigned                 intro_tick, pulse_phase, sea_phase;
	uint64_t                 next_draw, palette_due, completion_due;
	audio_stream_t          *effects, *ocean;
	struct st_igs_psg        sea_psg;
	st_console_snapshot_t   *saved;
	struct st_console_config original;
	st_console_t            *window;
	st_cterm_t              *text;
	st_font_catalog_t       *fonts;
	size_t                   word_length;
	uint8_t                  word[40];
	uint8_t                  panel[120][320];
};

static uint16_t
text_pen(const st_cterm_t *text, unsigned pen)
{
	unsigned offset = text->screen.capabilities & ST_CONSOLE_CAP_EXTENDED_PALETTE ? 16 : 0;
	return (uint16_t)(text->screen.mode_palette[pen] + offset);
}

static unsigned
pick(struct st_thieves_guild *tg, unsigned count)
{
	tg->random = tg->random * UINT32_C(1664525) + UINT32_C(1013904223);
	return (tg->random >> 8) % count;
}

static int
text_screen(struct st_thieves_guild *tg)
{
	if (tg->intro) {
		audio_stream_destroy(tg->effects);
		tg->effects = NULL;
		tg->intro = false;
	}
	if (!tg->saved)
		return 0;
	st_cterm_destroy(&tg->text);
	st_font_catalog_destroy(tg->fonts);
	tg->fonts = NULL;
	st_console_destroy(tg->window);
	tg->window            = NULL;
	st_console_t *console = tg->device.config->console;
	int           status  = st_console_replace_page(console, &tg->original, NULL);
	if (!status)
		status = st_console_snapshot_restore(console, tg->saved, NULL);
	if (!status) {
		st_console_snapshot_destroy(tg->saved);
		tg->saved       = NULL;
		tg->view        = 0;
		tg->palette_due = 0;
		tg->word_length = 0;
	}
	return status;
}

static int
graphics_screen(struct st_thieves_guild *tg)
{
	if (tg->saved)
		return 0;
	st_console_t *console = tg->device.config->console;
	int           status  = st_cterm_text_boundary(tg->device.terminal);
	if (!status)
		status = st_console_get_config(console, &tg->original);
	if (!status)
		status = st_console_snapshot_create(&tg->saved, console);
	if (status)
		return status;
	struct st_console_config page = st_screen_mode_get(ST_SCREEN_MODE_ATARIST_40X25)->console;
	page.preserve_window_size     = tg->original.preserve_window_size;
	status                        = st_console_replace_page(console, &page, NULL);
	if (!status)
		status = st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_UNDERLINE);
	if (!status)
		status = st_console_create_raster_view(&tg->window, console, 40, 10, 8, 8, 0, 120);
	if (!status)
		status = st_font_catalog_create(&tg->fonts, tg->window);
	struct st_cterm_config config   = *tg->device.config;
	config.console                  = tg->window;
	config.fonts                    = tg->fonts;
	config.font_selector            = 44;
	config.status_line              = false;
	config.terminal_rows            = 0;
	config.scrollback_lines         = 0;
	config.history_display          = NULL;
	static const uint16_t indices[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
	config.palette_mapping          = indices;
	config.palette_override         = NULL;
	config.size_changed             = NULL;
	config.escape_extension         = NULL;
	if (!status)
		status = st_cterm_create(&tg->text, &config);
	if (!status)
		status = st_cterm_start_text(tg->text);
	if (!status)
		status = st_console_raster_view_adopt_indexed(tg->window);
	if (!status) {
		tg->panel_base            = text_pen(tg->text, 0);
		static const char white[] = "\033b?\033c0\033E";
		size_t            used;
		status = st_cterm_write(tg->text, white, sizeof(white) - 1, &used);
	}
	if (status)
		(void)text_screen(tg);
	return status;
}

static uint8_t
planar_pixel(const uint8_t *image, unsigned width, unsigned x, unsigned y)
{
	const uint8_t *group = image + y * (width / 2) + (x / 16) * 8 + (x % 16) / 8;
	unsigned       mask  = 128u >> (x % 8);
	return (group[0] & mask ? 1 : 0) | (group[2] & mask ? 2 : 0) | (group[4] & mask ? 4 : 0)
	       | (group[6] & mask ? 8 : 0);
}

static void
blit(struct st_thieves_guild *tg, unsigned x, unsigned y, const uint8_t *image, unsigned stride, unsigned sx,
    unsigned sy, unsigned width, unsigned height, bool transparent)
{
	for (unsigned dy = 0; dy < height && y + dy < 120; ++dy) {
		for (unsigned dx = 0; dx < width && x + dx < 320; ++dx) {
			uint8_t color = planar_pixel(image, stride, sx + dx, sy + dy);
			if (color || !transparent)
				tg->panel[y + dy][x + dx] = color;
		}
	}
}

static void
tile(struct st_thieves_guild *tg, unsigned id, unsigned x, unsigned y, bool transparent)
{
	const uint16_t *r = tile_rect[id];
	blit(tg, x, y, atlas + 128, 320, r[0], r[1], r[2], r[3], transparent);
}

static unsigned
route(struct st_thieves_guild *tg)
{
	unsigned a = tg->town, b = tg->destination;
	if (a > b) {
		a = tg->destination;
		b = tg->town;
	}
	tg->special_route = a == 13 && b == 20;
	if ((a == 2 && b == 3) || (a == 3 && b == 14))
		return 17;
	if ((a == 11 && b == 22) || (a == 6 && b == 19) || (a == 4 && b == 5))
		return 18;
	if ((a == 9 && (b == 21 || b == 10)) || (a == 20 && b == 21) || tg->special_route)
		return 20;
	return 19;
}

static void
caption(struct st_thieves_guild *tg)
{
	const char *label = scene_labels[tg->scene - 1];
	char        stable[40];
	if (tg->scene == 9) {
		snprintf(stable, sizeof(stable), "%s%s", label, towns[tg->town - 1][0]);
		label = stable;
	}
	else if (*label >= '1' && *label <= '6')
		label = towns[tg->town - 1][*label - '1'];
	else if (*label == '0')
		label = tg->view == 3 ? "BATTLE PHASE" : tg->scene >= 26 ? "EXPLORING" : "TRAVELING";
	struct st_console_font font;
	if (!st_builtin_font_get(44, 8, 8, &font))
		return;
	unsigned x = (320 - (unsigned)strlen(label) * 8) / 2;
	for (; *label; ++label, x += 8) {
		const uint8_t *glyph = font.bitmap + (unsigned char)*label * font.glyph_stride;
		for (unsigned row = 0; row < 8; ++row)
			for (unsigned bit = 0; bit < 8; ++bit)
				if (glyph[row] & (128u >> bit))
					tg->panel[109 + row][x + bit] = 15;
	}
}

static void
actor(struct st_thieves_guild *tg)
{
	unsigned obj = tg->object;
	if (obj <= 24) {
		unsigned first = obj >= 20 && obj < 24 ? 3 : 0;
		memcpy(tg->colors + 8 + first, enemy_palettes[tg->foe_palette] + first,
		    (7 - first) * sizeof(uint16_t));
		blit(tg, 144, 48, enemies + 4480 * obj, 160, tg->pose * 32, 0, 32, 56, true);
	}
	else if (obj == 25 || obj == 26) {
		for (unsigned half = 0; half < 2; ++half) {
			unsigned sx = tg->pose * 64 + half * 32;
			blit(tg, 113 + half * 32, 38, enemies + 4480 * (25 + sx / 160), 160, sx % 160, 0, 32, 56,
			    true);
		}
	}
	else if (obj >= 43 && obj <= 64) {
		memcpy(tg->colors + 8, potion_palettes[obj - 43], 5 * sizeof(uint16_t));
		tg->colors[13] = 0x432;
		tg->colors[14] = 0x543;
		tile(tg, tg->potion_shape, tg->potion_x, 88, true);
	}
	else if (obj == 86 || obj == 87) {
		static const uint16_t vial[] = {0, 0x100, 0x200, 0x300, 0x400, 0x420, 0x630};
		if (obj == 87)
			memcpy(tg->colors + 8, vial, sizeof(vial));
		else {
			static const uint16_t ring[]    = {0x715, 0x332, 0x443, 0x554, 0x665, 0x531, 0x753};
			static const uint16_t flashes[] = {0x715, 0x070, 0x007};
			memcpy(tg->colors + 8, ring, sizeof(ring));
			tg->colors[8] = flashes[tg->tick % 3];
		}
		tile(tg, (obj == 86 ? 4 : 8) + (tg->action == 2 ? tg->tick % 4 : 0), 144, 80, true);
	}
	else if (obj == 88 || obj == 89)
		tile(tg, obj == 88 ? 59 : 60, obj == 88 ? 136 : 132, obj == 88 ? 91 : 31, true);
	else if (obj >= 90 && obj <= 93) {
		static const unsigned art[] = {35, 36, 37, 42};
		memcpy(tg->colors + 8, quest_palettes[obj - 90], 7 * sizeof(uint16_t));
		if (obj == 92) {
			for (unsigned i = 0; i < 7; ++i)
				tg->colors[8 + i] = quest_palettes[2][(i + tg->tick) % 7];
		}
		const uint16_t *r = tile_rect[art[obj - 90]];
		for (unsigned y = 0; y < r[3]; ++y) {
			for (unsigned x = 0; x < r[2]; ++x) {
				if (!planar_pixel(atlas + 128, 320, r[0] + x, r[1] + y))
					continue;
				tg->panel[91 + y][170 + x] = tg->panel[93 + y][170 + x] = 0;
				tg->panel[92 + y][169 + x] = tg->panel[92 + y][171 + x] = 0;
			}
		}
		tile(tg, art[obj - 90], 170, 92, true);
	}
	else if (obj == 94 && tg->tick < 30) {
		static const uint8_t parts[][3] = {
		    {0,   0,  56},
                    {32,  0,  56},
                    {64,  0,  34},
                    {64,  34, 22},
                    {96,  0,  29},
                    {96,  29, 27},
                    {128, 0,  22},
		    {128, 22, 11},
                    {128, 33, 23}
                };
		const uint8_t *part = parts[tg->tick * 3 / 10];
		unsigned       x = 144 + tg->tick * 32 / 100, y = 49 - tg->tick;
		for (unsigned dy = 0; dy < part[2]; ++dy)
			for (unsigned dx = 0; dx < 32; ++dx)
				tg->panel[y + dy][x + dx] &=
				    ~planar_pixel(enemies + 4480 * 27, 160, part[0] + dx, part[1] + dy);
	}
	if ((tg->action == 5 || tg->action == 6) && obj <= 26)
		tile(tg, tg->action == 5 ? 38 : 39, tg->impact_x, tg->impact_y, true);
}

static int
paint_panel(void *context, const struct st_pixel_buffer *pixels, struct st_console_rect *changed)
{
	struct st_thieves_guild *tg = context;
	if (pixels->width < 320 || pixels->height < 120)
		return IO_ERROR_OUT_OF_RANGE;
	for (unsigned y = 0; y < 120; ++y)
		for (unsigned x = 0; x < 320; ++x)
			st_pixel_buffer_set_solid(pixels, (size_t)y * pixels->width + x,
			    tg->panel_base + tg->panel[y][x]);
	*changed = (struct st_console_rect) {0, 0, 320, 120};
	return 0;
}

/* The game's clock counts down. Several scenes use different boundaries
 * for dusk, night and dawn; sky colors are shared by the coast and sea. */
static void
scene_colors(struct st_thieves_guild *tg, uint16_t colors[14])
{
	unsigned scene = tg->scene, h = tg->hours, w = tg->wind, town = tg->town;
	bool     late = h >= 7 && h <= 17;
	unsigned row  = scene;
	if (late)
		row = scene == 1 ? 32 : scene == 9 ? 34 : scene == 12 ? 33 : scene;
	memcpy(colors, scene_palettes[row - 1], 14 * sizeof(*colors));
	if (scene == 5 || scene == 19) {
		static const uint16_t sky[][2][3] = {
		    {{0x277, 0x577, 0x777}, {0x444, 0x555, 0x666}},
                    {{0x367, 0x567, 0x667}, {0x333, 0x444, 0x555}},
		    {{0x002, 0x002, 0x003}, {0x222, 0x333, 0x444}},
		    {{0x002, 0x002, 0x003}, {0x111, 0x222, 0x333}}
                };
		unsigned band = h <= 2 || h >= 22 ? 0 : h <= 5 || h >= 19 ? 1 : h <= 7 || h >= 15 ? 2 : 3;
		if (h >= 1 && h <= 24)
			memcpy(colors + (scene == 5 ? 8 : 7), sky[band][w > 7], sizeof(sky[0][0]));
	}
	else if (scene == 17) {
		static const uint16_t sky[][3] = {
		    {0x323, 0x223, 0x223},
                    {0x445, 0x334, 0x334},
                    {0x577, 0x077, 0x077},
                    {0x730, 0x750, 0x770}
                };
		unsigned band = h >= 9 && h <= 15 ? 0 : h > 20 || h < 4 ? (w > 6 ? 1 : 2) : 3;
		memcpy(colors + 4, sky[band], sizeof(sky[0]));
	}
	else if (scene == 18 || scene == 20) {
		static const uint16_t land[][2][7] = {
		    {{0x022, 0x033, 0x043, 0x053, 0x322, 0x433, 0x333},
                     {0x011, 0x021, 0x022, 0x032, 0x211, 0x322, 0x774}},
		    {{0x022, 0x032, 0x042, 0x244, 0x254, 0x133, 0x077},
                     {0x011, 0x022, 0x033, 0x122, 0x133, 0x011, 0x111}},
		    {{0x021, 0x146, 0x367, 0x777, 0x577, 0x377, 0x467},
                     {0x224, 0x335, 0x446, 0x446, 0x335, 0x335, 0x004}}
                };
		memcpy(colors, land[scene == 18 ? 0 : tg->special_route ? 2 : 1][late], sizeof(land[0][0]));
		if (scene == 20 && !late && w > 6)
			colors[6] = 0x444;
	}
	else if (scene == 22 || scene == 31) {
		static const struct {
			unsigned town;
			uint16_t pair[2][2];
		} streets[] = {
		    {14, {{0x333, 0x444}, {0x222, 0x333}}},
                    {6,  {{0x543, 0x654}, {0x221, 0x332}}},
		    {22, {{0x032, 0x042}, {0x010, 0x020}}},
                    {13, {{0x556, 0x667}, {0x345, 0x456}}},
		    {19, {{0x432, 0x542}, {0x212, 0x213}}},
                    {10, {{0x332, 0x343}, {0x121, 0x110}}},
		    {18, {{0x022, 0x132}, {0x020, 0x022}}}
                };

		bool night = h >= (scene == 22 ? 7u : 9u) && h <= 15;
		for (unsigned i = scene == 22 ? 0 : 4; i < (scene == 22 ? 4u : 7u); ++i)
			if (town == streets[i].town)
				memcpy(colors + 4, streets[i].pair[night], sizeof(streets[i].pair[0]));
		colors[6] = night ? 0x111 : scene == 22 ? 0x077 : w > 7 ? 0x444 : 0x177;
	}
	else if (scene == 23) {
		static const uint16_t street[][7] = {
		    {0x320, 0x432, 0x420, 0x543, 0x222, 0x333, 0x444},
		    {0x210, 0x322, 0x310, 0x433, 0x112, 0x223, 0x334},
		    {0x100, 0x210, 0x200, 0x321, 0x001, 0x112, 0x223},
		    {0x310, 0x433, 0x410, 0x532, 0x211, 0x322, 0x433}
                };
		unsigned band = (h >= 1 && h <= 3) || (h >= 19 && h <= 24) ? 0
		                : h >= 4 && h <= 6                         ? 1
		                : h >= 7 && h <= 15                        ? 2
		                                                           : 3;
		memcpy(colors, street[band], sizeof(street[0]));
	}
	else if (scene == 29) {
		static const uint16_t sky[][3] = {
		    {0x557, 0x567, 0x577},
                    {0x427, 0x437, 0x447},
                    {0x535, 0x434, 0x334},
                    {0x111, 0x212, 0x323}
                };
		unsigned band = h <= 2 || h >= 22 ? 0 : h >= 19 ? 1 : h <= 7 || h >= 15 ? 2 : 3;
		if (h && h <= 24 && !(h >= 3 && h <= 5))
			memcpy(colors + 6, sky[band], sizeof(sky[0]));
	}
}

static uint32_t
st_rgb(unsigned p)
{
	return ((p >> 8 & 7) * 34 << 16) | ((p >> 4 & 7) * 34 << 8) | ((p & 7) * 34);
}

static int
set_panel_colors(struct st_thieves_guild *tg, unsigned first, const uint16_t *colors, unsigned count)
{
	uint32_t rgb[16];
	for (unsigned i = 0; i < count; ++i)
		rgb[i] = st_rgb(colors[i]);
	return st_console_set_palette(tg->device.config->console, (uint16_t)(tg->panel_base + first), rgb, count);
}

static void
sea_colors(struct st_thieves_guild *tg)
{
	for (unsigned i = 0; i < 6; ++i)
		tg->colors[1 + i] = scene_palettes[18][(i + 6 - tg->sea_phase) % 6];
}

static int
paint_intro(void *context, const struct st_pixel_buffer *pixels, struct st_console_rect *changed)
{
	struct st_thieves_guild *tg = context;
	if (pixels->width != 320 || pixels->height != 200)
		return IO_ERROR_OUT_OF_RANGE;
	/* The original PUTs an opaque 32x43 tile over the title at (0,53). */
	*changed = tg->intro_tick ? (struct st_console_rect){0, 53, 32, 43}
	                          : (struct st_console_rect){0, 0, 320, 200};
	unsigned torch = 64 + 32 * ((tg->intro_tick + 1) % 4);
	for (unsigned y = changed->y; y < changed->y + changed->height; ++y) {
		for (unsigned x = 0; x < changed->width; ++x) {
			unsigned pen = x < 32 && y >= 53 && y < 96
			    ? planar_pixel(atlas + 128, 320, torch + x, 60 + y - 53)
			    : planar_pixel(title_image, 320, x, y);
			st_pixel_buffer_set_solid(pixels, y * 320 + x, tg->panel_base + pen);
		}
	}
	return 0;
}

static int
draw_intro(struct st_thieves_guild *tg)
{
	uint16_t colors[16];
	memcpy(colors, title_colors, sizeof(colors));
	colors[4] = pick(tg, 3) == 1 ? 0x333 : 0x222;
	/* The two highlight registers move in opposite directions through
	 * entries 16..28, holding the endpoints between sweeps. */
	int index = 6 + abs((int)((tg->intro_tick + 23) % 64) - 32);
	index = index < 16 ? 16 : index > 28 ? 28 : index;
	colors[9] = title_colors[index];
	colors[10] = title_colors[44 - index];
	int status = set_panel_colors(tg, 0, colors, 16);
	if (!status)
		status = st_console_modify_pixels(tg->device.config->console, paint_intro, tg);
	return status;
}

static int
draw(struct st_thieves_guild *tg)
{
	if (!tg->view || !tg->scene || tg->scene > 31)
		return 0;
	unsigned s = tg->scene;
	uint16_t colors[14];
	scene_colors(tg, colors);
	unsigned count = tg->view == 1 || s == 1 || s == 3 || s == 8 || s == 11 || s == 12 || s == 28 || s == 30
	                     ? 14
	                 : s == 19 ? 10
	                           : 7;
	memcpy(tg->colors + 1, colors, count * sizeof(uint16_t));
	tg->colors[15] = 0x777;
	memset(tg->panel, 0, sizeof(tg->panel));
	blit(tg, 80, 8, scenes + 8000 * (s - 1), 160, 0, 0, 160, 100, false);
	char     frame = towns[tg->town - 1][6][0];
	unsigned style = !scene_frame_flags[s - 1] ? 0 : frame == '1' || frame == '2' ? 3 : frame == '3' ? 2 : 1;
	tile(tg, 12 + style, 72, 0, false);
	tile(tg, 16 + style * 2, 72, 8, false);
	tile(tg, 17 + style * 2, 240, 8, false);
	caption(tg);
	if (s == 3 && tg->action >= 10 && tg->action <= 12)
		tile(tg, 42 + tg->action, 98, 39, false);
	if (s == 22 && (tg->town == 6 || tg->town == 13 || tg->town == 22))
		tile(tg, tg->town == 6 ? 56 : tg->town == 13 ? 57 : 58, 112, 48, false);
	if (s == 31 && (tg->town == 10 || tg->town == 18))
		tile(tg, tg->town == 10 ? 64 : 65, 160, 45, false);
	if (s == 19 && tg->view == 3 && (tg->object == 20 || tg->object == 23))
		tile(tg, tg->object == 20 ? 55 : 43, 80, 92, false);
	if (tg->view == 3)
		actor(tg);
	if (s == 19) {
		sea_colors(tg);
		if (tg->view == 2)
			tile(tg, 61 + tg->ship, 80 + tg->tick % 140, 76, true);
	}
	int status = set_panel_colors(tg, 0, tg->colors, 16);
	if (!status)
		status = st_console_modify_pixels(tg->device.config->console, paint_panel, tg);
	return status;
}

static int
display(struct st_thieves_guild *tg, const uint8_t *bytes, size_t size, size_t *used)
{
	if (!tg->text)
		return tg->device.pass(tg->device.context, bytes, size, used);
	*used = 0;
	while (*used < size) {
		uint8_t c         = bytes[*used];
		bool    printable = !tg->text->accumulator && c > ' ' && c < 127;
		if (printable && tg->text->xpos == 40 && tg->word_length && tg->word_length < 39) {
			/* Move the displayed prefix without offering the same host
			 * bytes to receive hooks or capture a second time. */
			uint8_t move[84];
			size_t  n = tg->word_length;
			memset(move, '\b', n);
			memset(move + n, ' ', n);
			memcpy(move + 2 * n, "\r\n", 2);
			int status = cterm_vt52_output(tg->text, move, 2 * n + 2);
			if (!status)
				status = cterm_vt52_output(tg->text, tg->word, n);
			if (status)
				return status;
			tg->word_length = 0;
		}
		if (printable && tg->word_length < sizeof(tg->word))
			tg->word[tg->word_length++] = c;
		else
			tg->word_length = 0;
		size_t n;
		int    status = st_cterm_write(tg->text, bytes + *used, 1, &n);
		*used += n;
		if (status || n != 1)
			return status ? status : IO_ERROR_IO;
	}
	int status = st_console_present(tg->window);
	return status;
}

static int
menu(struct st_thieves_guild *tg, unsigned command)
{
	tg->word_length         = 0;
	const char *const *town = towns[tg->town - 1];
	char               stars[64];
	size_t             count = strlen(town[0]) + 4;
	memset(stars, '*', count);
	stars[count]     = 0;
	const char *mark = tg->unregistered ? "*" : " ";

	const struct {
		const char *name, *value;
	} fields[] = {
	    {"{stars}",       stars				       },
            {"{town}",        town[0]                                     },
            {"{tavern}",      town[1]                                     },
            {"{bank}",        town[4]                                     },
	    {"{shop}",        town[5]				     },
            {"{town_option}", town[7]                                     },
            {"{mark}",        mark                                        },
	    {"{option_mark}", tg->town == 2 || tg->town == 17 ? " " : mark},
	    {"{legend}",      tg->unregistered ? legend : ""              }
        };

	const char *p = menu_text[command - 1053];
	/* Send a local menu straight to the VT52. Its text must not feed the
	 * connection's signature recognizer or negotiate other graphics modes. */
	st_cterm_t *text = tg->text ? tg->text : tg->device.terminal;
	while (*p) {
		const char *part   = p;
		size_t      length = strcspn(p, "{");
		p += length;
		if (!length) {
			bool found = false;
			for (size_t i = 0; i < sizeof(fields) / sizeof(*fields); ++i) {
				size_t n = strlen(fields[i].name);
				if (strncmp(p, fields[i].name, n))
					continue;
				part   = fields[i].value;
				length = strlen(part);
				p += n;
				found = true;
				break;
			}
			if (!found)
				return IO_ERROR_PROTOCOL;
		}
		size_t used;
		int    status = st_cterm_write(text, part, length, &used);
		if (status || used != length)
			return status ? status : IO_ERROR_IO;
	}
	return tg->window ? st_console_present(tg->window) : 0;
}

static bool
audio_open(struct st_thieves_guild *tg, audio_stream_t **stream, float gain)
{
	if (*stream)
		return true;
	audio_engine_t *engine;
	return !tg->device.config->quiet && (!tg->device.terminal || !tg->device.terminal->quiet)
	       && tg->device.config->audio && st_audio_runtime_acquire(tg->device.config->audio, &engine) == 0
	       && audio_stream_create(stream, engine, gain, gain) == 0;
}

static unsigned
play_clip(struct st_thieves_guild *tg, unsigned offset, unsigned length, bool fast)
{
	if (!audio_open(tg, &tg->effects, 0))
		return 0;
	for (size_t i = 0; i < sizeof(clips) / sizeof(*clips); ++i) {
		const struct sample *clip = clips + i;
		if (clip->offset != offset || (length && clip->length != length) || fast != (clip->rate == 7680))
			continue;
		/* ST timer A uses 24576/5 or 7680 Hz. Each source byte indexes
		 * the release's three YM2149 volume writes. */
		unsigned rate  = clip->rate == 7680 ? 7680 : 24576;
		unsigned clock = ST_IGS_PSG_RATE * (rate == 7680 ? 1 : 5);
		size_t   count = (size_t)clip->length * clock / rate;
		int16_t *pcm   = malloc(count * AUDIO_FRAME_SIZE);
		if (!pcm)
			return 0;
		struct st_igs_psg psg;
		st_igs_psg_init(&psg);
		st_igs_psg_write(&psg, 7, 0xff);
		size_t written = 0;
		for (unsigned j = 0; j < clip->length; ++j) {
			const uint8_t *v = ym_volumes + 3 * samples[offset + j];
			for (unsigned k = 0; k < 3; ++k)
				st_igs_psg_write(&psg, 8 + k, v[k]);
			size_t next = (size_t)(j + 1) * clock / rate;
			st_igs_psg_render(&psg, pcm + 2 * written, next - written);
			written = next;
		}
		if (audio_stream_append_take(tg->effects, pcm, count, NULL)) {
			free(pcm);
			return 0;
		}
		return (unsigned)(count * 1000 / ST_IGS_PSG_RATE);
	}
	return 0;
}

static unsigned
play(struct st_thieves_guild *tg, unsigned offset, unsigned length)
{
	return play_clip(tg, offset, length, false);
}

static int
start_intro(struct st_thieves_guild *tg)
{
	tg->intro = true;
	tg->intro_tick = 0;
	if (tg->device.terminal) {
		int status = graphics_screen(tg);
		if (!status)
			status = st_time_monotonic_ms(&tg->next_draw);
		if (!status) {
			tg->next_draw += 105;
			status = draw_intro(tg);
		}
		if (status) {
			(void)text_screen(tg);
			return status;
		}
	}
	/* Local startup samples never generate a serial completion byte. */
	(void)play(tg, 0xd59c, 4500);
	(void)play(tg, 0xebd4, 3800);
	return 0;
}

static void
set_envelope(struct st_igs_psg *psg, unsigned period, unsigned noise, unsigned mixer)
{
	st_igs_psg_init(psg);
	for (unsigned i = 0; i < 3; ++i) {
		unsigned shift = 2 + 2 * i;
		unsigned tone  = (0x11c2 + (1u << (shift - 1))) >> shift;
		st_igs_psg_write(psg, 2 * i, (uint8_t)tone);
		st_igs_psg_write(psg, 2 * i + 1, (uint8_t)(tone >> 8));
		st_igs_psg_write(psg, 8 + i, 16);
	}
	st_igs_psg_write(psg, 6, (uint8_t)noise);
	st_igs_psg_write(psg, 7, (uint8_t)mixer);
	st_igs_psg_write(psg, 11, (uint8_t)period);
	st_igs_psg_write(psg, 12, (uint8_t)(period >> 8));
	st_igs_psg_write(psg, 13, 14);
}

static size_t
ocean_sound(void *context, int16_t *pcm, size_t frames)
{
	st_igs_psg_render(context, pcm, frames);
	return frames;
}

static unsigned
psg_effect(struct st_thieves_guild *tg, unsigned code)
{
	/* Destroy quiesces the mixer callback before its state is reused. */
	if (code == 131 || code == 132) {
		audio_stream_destroy(tg->ocean);
		tg->ocean = NULL;
		if (code == 131 && audio_open(tg, &tg->ocean, -12)) {
			set_envelope(&tg->sea_psg, 0x7d41, 10, 0xf7);
			if (!audio_stream_set_source(tg->ocean, ocean_sound, &tg->sea_psg))
				(void)audio_stream_source_active(tg->ocean, true);
		}
		return 0;
	}
	if (!audio_open(tg, &tg->effects, 0))
		return 0;
	size_t   count = ST_IGS_PSG_RATE * 269 / 50;
	int16_t *pcm   = malloc(count * AUDIO_FRAME_SIZE);
	if (!pcm)
		return 0;
	struct st_igs_psg psg;
	set_envelope(&psg, 0x5631, 0x3f, 0xf8);
	st_igs_psg_render(&psg, pcm, count);
	const struct audio_buffer_options volume = {.volume_left_db = -12, .volume_right_db = -12};
	if (audio_stream_append_take(tg->effects, pcm, count, &volume)) {
		free(pcm);
		return 0;
	}
	return 5380;
}

static unsigned
combat_sound(struct st_thieves_guild *tg, unsigned action)
{
	unsigned obj = tg->object;
	if (obj > 26 || tg->view != 3)
		return 0;
	if (action == 7) {
		static const unsigned fall[][4] = {
		    {0xb9e8, 0xbd54, 0xc048, 0xc364},
                    {0x84a,  0xb3e,  0xe32,  0x1126}
                };
		const unsigned *steps = fall[obj == 3 || obj == 24];
		unsigned        ms    = 0;
		for (unsigned i = 0; i < 4; ++i)
			ms += play(tg, steps[i], 0);
		return ms;
	}
	if (action < 4 || action > 6)
		return 0;
	unsigned offset;
	if (obj == 0 || obj == 2 || obj == 3)
		offset = 0x1a02;
	else if (obj == 1)
		offset = 0x14c28;
	else if (obj == 23)
		offset = action == 4 ? 0x94fa : 0x1a02;
	else if (obj == 21 || obj == 22 || obj == 25 || obj == 26)
		offset = action == 4 ? 0x15374 : 0x1a02;
	else if (action != 4)
		offset = obj == 24 ? 0x1a02 : 4;
	else if (obj == 18 || obj == 19 || obj == 24)
		offset = obj == 24 ? 0x94fa : 0x82a8;
	else {
		static const unsigned attacks[] = {0x5d0a, 0x689d, 0x7663};
		offset                          = attacks[pick(tg, 3)];
	}
	bool fast = (action != 4 && (obj == 0 || obj == 1 || obj == 2 || obj == 3 || obj == 23))
	            || (action == 4 && obj == 24);
	return play_clip(tg, offset, 0, fast);
}

static int
completion(struct st_thieves_guild *tg, unsigned duration)
{
	if (!duration)
		return tg->device.reply(tg->device.context, (const uint8_t *)"\021", 1);
	uint64_t now;
	int      status = st_time_monotonic_ms(&now);
	if (!status)
		tg->completion_due = now + duration;
	return status;
}

bool
st_tg_waiting(const struct st_thieves_guild *tg)
{
	return tg && tg->completion_due;
}

bool
st_tg_graphics(const struct st_thieves_guild *tg)
{
	return tg && tg->text;
}

static bool
animate(const struct st_thieves_guild *tg)
{
	return (tg->view == 2 && tg->scene == 19)
	       || (tg->view == 3
		   && (tg->object <= 26 || tg->object == 86 || tg->object == 87 || tg->object == 92
		       || (tg->object == 94 && tg->tick < 30)));
}

static int
save_text_palette(struct st_thieves_guild *tg)
{
	if (tg->text_colors)
		return 0;
	st_cterm_t *text = tg->device.terminal;
	unsigned count = text_pen(text, 0) == text_pen(text, 2) ? 2 : 4;
	for (unsigned i = 0; i < count; ++i) {
		tg->text_indices[i] = text_pen(text, i);
		int status = st_console_get_palette(tg->device.config->console, tg->text_indices[i],
		    tg->original_palette + i, 1);
		if (status)
			return status;
	}
	tg->text_colors = count;
	return 0;
}

static int
text_polarity(struct st_thieves_guild *tg, bool inverted)
{
	int status = save_text_palette(tg);
	if (status)
		return status;
	uint32_t white = tg->text_colors == 2 ? 0xffffff : st_rgb(0x777);
	uint32_t first = inverted ? white : 0, last = inverted ? 0 : white;
	st_console_t *console = tg->device.config->console;
	status = st_console_set_palette(console, tg->text_indices[0], &first, 1);
	return status ? status : st_console_set_palette(console, tg->text_indices[tg->text_colors - 1], &last, 1);
}

static bool
palette_animates(const struct st_thieves_guild *tg)
{
	if (tg->view)
		return tg->scene == 19 && !tg->redraw;
	st_cterm_t *text = tg->device.terminal;
	return tg->online && !tg->intro && text && text_pen(text, 0) != text_pen(text, 2);
}

static int
animate_palette(struct st_thieves_guild *tg, uint64_t now)
{
	st_console_t *console = tg->device.config->console;
	if (tg->view) {
		/* The sea routine rotates register 6 into 1 after 11 ST clock ticks. */
		tg->palette_due = now + 55;
		tg->sea_phase = (tg->sea_phase + 1) % 6;
		sea_colors(tg);
		return set_panel_colors(tg, 1, tg->colors + 1, 6);
	}

	/* EMULATOR.PRG 90fe..9198 adjusts two fractional levels per online
	 * loop. These register pairs and idle dwell times come from an 8 MHz
	 * ST trace, including the single-iteration crossings at the extremes. */
	static const struct {
		unsigned red, green, ms;
	} pulse[] = {
		{4, 5, 132}, {3, 6, 132}, {2, 7, 131}, {1, 7, 1}, {2, 7, 131}, {3, 6, 132}, {4, 5, 132},
		{5, 5, 1}, {5, 4, 132}, {6, 3, 132}, {7, 2, 1}, {6, 3, 132}, {5, 4, 132}, {5, 5, 1}
	};
	int status = save_text_palette(tg);
	if (status)
		return status;
	unsigned phase = tg->pulse_phase;
	uint32_t red = st_rgb(pulse[phase].red << 8), green = st_rgb(pulse[phase].green << 4);
	status = st_console_set_palette(console, tg->text_indices[1], &red, 1);
	if (!status)
		status = st_console_set_palette(console, tg->text_indices[2], &green, 1);
	tg->palette_due = now + pulse[phase].ms;
	tg->pulse_phase = (phase + 1) % (sizeof(pulse) / sizeof(*pulse));
	return status;
}

uint32_t
st_tg_wait_ms(const struct st_thieves_guild *tg)
{
	if (!tg)
		return UINT32_MAX;
	uint64_t due = tg->completion_due;
	if (((tg->intro && tg->saved) || (tg->view && (tg->redraw || animate(tg)))) && (!due || tg->next_draw < due))
		due = tg->next_draw;
	if (palette_animates(tg)) {
		if (!tg->palette_due)
			return 0;
		if (!due || tg->palette_due < due)
			due = tg->palette_due;
	}
	if (!due)
		return UINT32_MAX;
	uint64_t now;
	if (st_time_monotonic_ms(&now) || now >= due)
		return 0;
	return (uint32_t)(due - now);
}

int
st_tg_poll(struct st_thieves_guild *tg)
{
	if (!tg || (!tg->intro && !tg->view && !tg->completion_due && !palette_animates(tg)))
		return 0;
	uint64_t now;
	int      status = st_time_monotonic_ms(&now);
	if (status)
		return status;
	if (tg->intro && tg->saved && now >= tg->next_draw) {
		tg->next_draw = now + 105;
		++tg->intro_tick;
		return draw_intro(tg);
	}
	if (tg->completion_due && now >= tg->completion_due) {
		status = tg->device.reply(tg->device.context, (const uint8_t *)"\021", 1);
		if (status)
			return status;
		tg->completion_due = 0;
	}
	if (palette_animates(tg) && now >= tg->palette_due) {
		status = animate_palette(tg, now);
		if (status)
			return status;
	}
	if (!tg->view || now < tg->next_draw || (!tg->redraw && !animate(tg)))
		return 0;
	tg->next_draw = now + 145;
	++tg->tick;
	if (tg->view == 3 && tg->object <= 26) {
		static const unsigned attack[] = {0, 1, 2, 2, 1, 0};
		if (tg->action == 4) {
			tg->pose = attack[tg->tick % 6];
			if (tg->tick >= 5)
				tg->action = 1;
		}
		else if (tg->action == 7)
			tg->pose = tg->tick < 4 ? tg->tick : 4;
		else if (tg->action == 2 || tg->action == 3)
			tg->pose = 3;
		else {
			tg->pose = tg->tick % 2;
			if (tg->tick >= 2)
				tg->action = 1;
		}
	}
	tg->redraw = false;
	return draw(tg);
}

static int
restore_palette(struct st_thieves_guild *tg)
{
	int status = 0;
	for (unsigned i = 0; !status && i < tg->text_colors; ++i)
		status = st_console_set_palette(tg->device.config->console, tg->text_indices[i],
		    tg->original_palette + i, 1);
	if (!status)
		tg->text_colors = 0;
	return status;
}

int
st_tg_leave_page(struct st_thieves_guild *tg)
{
	if (!tg)
		return 0;
	int status = text_screen(tg);
	return status ? status : restore_palette(tg);
}

void
st_tg_set_terminal(struct st_thieves_guild *tg, st_cterm_t *terminal)
{
	if (tg)
		tg->device.terminal = terminal;
}

static int
command(struct st_thieves_guild *tg, unsigned code)
{
	if (code == 0) {
		tg->online = tg->unregistered = false;
		tg->completion_due            = 0;
		audio_stream_destroy(tg->effects);
		audio_stream_destroy(tg->ocean);
		tg->effects = tg->ocean = NULL;
		return st_tg_leave_page(tg);
	}
	if (code <= 25)
		tg->town = code;
	else if (code >= 200 && code < 250)
		tg->hours = code - 200;
	else if (code >= 250 && code < 300)
		tg->wind = code - 250;
	else if (code == 300) {
		bool graphics = tg->saved != NULL;
		int status = text_screen(tg);
		return !status && graphics ? text_polarity(tg, false) : status;
	}
	else if (code >= 301 && code <= 303) {
		int status = graphics_screen(tg);
		if (status)
			return status;
		tg->view = code - 300;
		if (code == 302 && !(tg->scene >= 17 && tg->scene <= 20) && tg->scene != 26 && tg->scene != 27)
			tg->scene = route(tg);
		tg->pose = 1;
		tg->tick = 0;
		if (code == 302 && tg->scene == 19)
			tg->ship = pick(tg, 3);
		uint64_t now;
		status = st_time_monotonic_ms(&now);
		if (status)
			return status;
		tg->next_draw = now + 145;
		tg->palette_due = now + 55;
		tg->redraw    = false;
		status        = draw(tg);
		if (!status && code == 301
		    && (tg->scene == 1 || tg->scene == 4 || (tg->scene >= 14 && tg->scene <= 16))) {
			unsigned ms = play(tg, 0xd59c, 4500);
			if (tg->scene == 1 || tg->scene == 4)
				ms += play(tg, tg->scene == 1 ? 0xe678 : 0xfa49, 0);
			else {
				static const unsigned greetings[] = {0x11fb0, 0x12aa0, 0x134ce};
				ms += play(tg, 0x10ebe, 0);
				ms += play(tg, greetings[tg->scene - 14], 0);
			}
			return completion(tg, ms);
		}
		return status;
	}
	else if (code >= 400 && code < 500) {
		tg->scene = code - 400;
		if (code == 423) {
			if (tg->town == 6 || tg->town == 13 || tg->town == 14 || tg->town == 22)
				tg->scene = 22;
			else if (tg->town == 10 || tg->town == 18 || tg->town == 19)
				tg->scene = 31;
		}
	}
	else if (code >= 500 && code < 600) {
		tg->action = code - 500;
		tg->tick   = 0;
		if (code == 504)
			tg->pose = 0;
		if (code == 505 || code == 506) {
			bool dragon  = tg->object == 25 || tg->object == 26;
			tg->impact_x = dragon ? 120 + pick(tg, 60) : 139 + pick(tg, 30);
			tg->impact_y = dragon ? 60 + pick(tg, 30) : 65 + pick(tg, 20);
		}
		int status = draw(tg);
		if (!status
		    && ((code >= 503 && code <= 507) || code == 511 || (code == 502 && tg->object == 87))) {
			unsigned duration  = combat_sound(tg, tg->action);
			unsigned animation = code == 504 ? 6 * 145 : code == 507 ? 5 * 145 : 145;
			return completion(tg, duration > animation ? duration : animation);
		}
		return status;
	}
	else if (code >= 600 && code < 700) {
		if (code <= 642) {
			tg->object      = encounter_translation[code - 600];
			tg->foe_palette = tg->object;
			if (tg->object == 1 || tg->object == 19) {
				unsigned alt = tg->object == 1 ? 26 : 29;
				if (pick(tg, 2))
					tg->foe_palette = alt;
				else if (pick(tg, 2))
					tg->foe_palette = alt + 1;
			}
			else if (tg->object == 3 && pick(tg, 2))
				tg->foe_palette = 28;
			tg->action = 1;
		}
		else {
			if (tg->object != code - 600 && code <= 664) {
				tg->potion_shape = 25 + pick(tg, 9);
				tg->potion_x     = 122 + pick(tg, 60);
			}
			tg->object = code - 600;
		}
	}
	else if (code >= 1000 && code <= 1050)
		tg->destination = code - 1000;
	else if ((code == 1051 || code == 1052) && !tg->view && tg->device.terminal)
		return text_polarity(tg, code == 1051);
	else if (code == 1069) {
		tg->ship = 0;
		tg->tick = 0;
	}
	else if (code >= 1053 && code <= 1071) {
		if (code == 1068)
			tg->unregistered = true;
		return menu(tg, code);
	}
	else {
		unsigned ms = 0;
		switch (code) {
			case 104:
				ms = play(tg, 0x214e, 0);
				break;
			case 107:
				ms = play(tg, pick(tg, 10) < 9 ? 0x51d5 : 0x4700, 0);
				break;
			case 113:
				ms = play(tg, 0xa73c, 0);
				break;
			case 115:
				ms = play(tg, 0xd59c, 2800);
				break;
			case 133:
				ms = play(tg, 0x142f8, 0);
				break;
			case 124:
				break;
			case 130:
			case 131:
			case 132:
				ms = psg_effect(tg, code);
				break;
			default:
				return 0;
		}
		return completion(tg, ms);
	}
	tg->redraw = true;
	return 0;
}

int
st_tg_create(struct st_thieves_guild **result, const struct st_tg_device *device)
{
	struct st_thieves_guild *tg = calloc(1, sizeof(*tg));
	if (!tg)
		return IO_ERROR_OUT_OF_MEMORY;
	tg->device = *device;
	tg->town   = 1;
	tg->hours  = 24;
	tg->random = 1;
	*result    = tg;
	return 0;
}

int
st_tg_close(struct st_thieves_guild **ptr)
{
	struct st_thieves_guild *tg = *ptr;
	if (!tg)
		return 0;
	int status = st_tg_leave_page(tg);
	st_console_snapshot_destroy(tg->saved);
	audio_stream_destroy(tg->ocean);
	audio_stream_destroy(tg->effects);
	free(tg);
	*ptr = NULL;
	return status;
}

int
st_tg_feed(struct st_thieves_guild *tg, const uint8_t *bytes, size_t size, size_t *used)
{
	static const char signature[] = "ading the Scrolls...\r\n";
	*used                         = 0;
	while (*used < size) {
		uint8_t c = bytes[*used];
		if (tg->intro) {
			int status = text_screen(tg);
			if (status)
				return status;
		}
		if (tg->online && c == 0x12) {
			tg->field   = true;
			tg->command = tg->digits = 0;
		}
		else if (tg->field) {
			if (c == 0x14) {
				tg->field = false;
				if (tg->digits && tg->digits <= 4) {
					int status = command(tg, tg->command);
					if (status)
						return status;
				}
			}
			else if (c >= '0' && c <= '9' && tg->digits < 4) {
				tg->command = tg->command * 10 + c - '0';
				++tg->digits;
			}
			else
				tg->digits = 5;
		}
		else {
			size_t n;
			int    status = display(tg, bytes + *used, 1, &n);
			*used += n;
			if (status || n != 1)
				return status ? status : IO_ERROR_IO;
			if (!tg->online) {
				tg->matched = c == (uint8_t)signature[tg->matched] ? tg->matched + 1 : c == 'a';
				if (tg->matched == sizeof(signature) - 1) {
					static const uint8_t ident[] = {0x12, '0', '0', '0', '1', 0x12};
					tg->matched = 0;
					status = tg->device.reply(tg->device.context, ident, sizeof(ident));
					if (status)
						return status;
					tg->online = true;
					status = start_intro(tg);
					if (status)
						return status;
				}
			}
			continue;
		}
		++*used;
	}
	return 0;
}

bool
st_tg_audio(struct st_thieves_guild *tg, bool flush)
{
	if (!tg)
		return false;
	bool busy = !audio_stream_is_idle(tg->effects) || !audio_stream_is_idle(tg->ocean);
	if (flush) {
		audio_stream_destroy(tg->ocean);
		tg->ocean = NULL;
		(void)audio_stream_clear(tg->effects);
	}
	return busy;
}
