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

struct mk_screen {
	struct mk_map     *map;
	struct mk_game    *game;
	struct mk_picture *atlas, *frame, *scene;
	struct mk_overlay *overlay;
	const uint8_t     *font;
	bool               field, territory, inspect;
	unsigned           inspect_slot;
	unsigned           bars[10];
	enum mk_overview   overview;
	unsigned           left, top, x, y;
	char               lines[25][41];
};

int mk_screen_paint(void *, const struct st_pixel_buffer *, struct st_console_rect *);
#endif
