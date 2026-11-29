/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_LOD_SCREEN_H
#define ST_LOD_SCREEN_H
#include "lod_assets.h"
#include "st_console.h"

enum {
	LOD_WIDTH         = 800,
	LOD_HEIGHT        = 600,
	LOD_TEXT_Y        = 218,
	LOD_PANEL_DETAILS = 6
};

struct lod_screen {
	struct lod_state  *state;
	struct lod_assets *assets;
	const uint8_t     *font;
	int                text_height; /* pixels per ANSI row */
	unsigned           panel;
	char               song[9];
	uint8_t            levels[4];
	unsigned           channels;
};

int     lod_paint(void *, const struct st_pixel_buffer *, struct st_console_rect *);
int     lod_paint_song(void *, const struct st_pixel_buffer *, struct st_console_rect *);
uint8_t lod_mouse(const struct lod_state *, int x, int y);
#endif
