/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_SCREEN_H
#define ST_PIT_SCREEN_H
#include <stdbool.h>

#include "pit_resources.h"

enum {
	PIT_WIDTH  = 640,
	PIT_HEIGHT = 200
};

struct pit_screen {
	uint8_t         pixels[4][PIT_HEIGHT][PIT_WIDTH];
	unsigned        visible, drawing, menu;
	struct pit_data font;
	unsigned        text_mode, shadow_fg, shadow_bg;
	int             shadow_depth;
};
struct pit_data pit_entry_index(struct pit_data library, unsigned index);
struct pit_data pit_entry(struct pit_data library, const char *name);
void pit_sprite(struct pit_screen *, int x, int y, struct pit_data library, unsigned index, unsigned cell);
int  pit_scene(struct pit_screen *, struct pit_data library, unsigned scene);
int  pit_image(struct pit_screen *, unsigned page, int x, int y, struct pit_data image, unsigned operation);
void pit_text(struct pit_screen *, unsigned page, int x, int y, const uint8_t *, size_t, unsigned fg, unsigned bg);
int  pit_mouse_key(const struct pit_screen *, int x, int y);
#endif
