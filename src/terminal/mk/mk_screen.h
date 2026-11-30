// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_SCREEN_H
#define ST_MK_SCREEN_H
#include "mk_assets.h"
#include "mk_game.h"
#include "st_console.h"

enum mk_overview {
	MK_NO_OVERVIEW,
	MK_RADAR,
	MK_SATELLITE
};

enum mk_layout {
	MK_SPLASH,
	MK_DIALOG,
	MK_PROMPT,
	MK_FIELD,
	MK_LOBBY,
	MK_SUMMARY,
	MK_DOCUMENT,
	MK_BASE,
	MK_CITY,
	MK_INFO,
	MK_BUDGET,
	MK_FACILITIES,
	MK_SHOP,
	MK_SITE,
	MK_TREATIES,
	MK_STATISTICS,
	MK_VICTORY
};

struct mk_box {
	int x, y, width, height;
};

struct mk_screen {
	struct mk_map     *map;
	struct mk_game    *game;
	struct mk_picture *atlas, *frame, *scene;
	struct mk_overlay *overlay;
	const uint8_t     *font;
	enum mk_layout     layout;
	bool               battlefield, territory, inspect;
	struct mk_box      panel, rows[25];
	unsigned           inspect_slot, shop_start, shop_selected;
	unsigned           bars[10];
	enum mk_overview   overview;
	unsigned           left, top, x, y;
	int                pan_x, pan_y; /* Displayed pixel offset from the logical viewport. */
	char               lines[25][41];
};

void mk_screen_layout(struct mk_screen *);
int  mk_screen_paint(void *, const struct st_pixel_buffer *, struct st_console_rect *);
#endif
