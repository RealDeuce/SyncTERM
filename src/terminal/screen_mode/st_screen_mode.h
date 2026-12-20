/* Authoritative SyncTERM screen-mode descriptions. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_SCREEN_MODE_H_
#define ST_SCREEN_MODE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "st_console.h"
#include "st_profile.h"

enum st_screen_palette {
	ST_SCREEN_PALETTE_MONO,
	ST_SCREEN_PALETTE_GREYSCALE,
	ST_SCREEN_PALETTE_COLOUR,
	ST_SCREEN_PALETTE_C64,
	ST_SCREEN_PALETTE_ATARI,
	ST_SCREEN_PALETTE_PRESTEL,
	ST_SCREEN_PALETTE_ATARI_ST_16,
	ST_SCREEN_PALETTE_ATARI_ST_4,
	ST_SCREEN_PALETTE_ATARI_ST_2,
	ST_SCREEN_PALETTE_P31,
	ST_SCREEN_PALETTE_APPLE_IIGS,
	ST_SCREEN_PALETTE_VIC20,
};

struct st_screen_mode_descriptor {
	enum st_screen_mode      mode;
	const char              *name;
	const char              *ini_name;
	struct st_console_config console;
	enum st_screen_palette   palette;
	uint8_t                  palette_count;
	const uint32_t          *palette_rgb;
	uint8_t                  default_attribute;
	uint8_t                  font_selector;
};

struct st_console_gl_style st_screen_mode_gl_style(bool enabled, const char *scaler);
size_t                                  st_screen_mode_count(void);
const struct st_screen_mode_descriptor *st_screen_mode_at(size_t index);
/* Picker order; the returned descriptor retains its stable mode value. */
const struct st_screen_mode_descriptor *st_screen_mode_choice_at(size_t index);
const struct st_screen_mode_descriptor *st_screen_mode_get(enum st_screen_mode mode);
int st_screen_mode_custom(struct st_screen_mode_descriptor *result, uint32_t columns, uint32_t rows,
    uint32_t font_height, uint32_t aspect_width, uint32_t aspect_height);
/* Resolve a connected ScreenMode payload against the actual display. */
bool st_screen_mode_resolve(const char *text, size_t size, const struct st_console_config *live,
    unsigned live_aspect, struct st_screen_mode_descriptor *result, unsigned *aspect);
/* Convert the descriptor's DOS attribute order to console palette indexes. */
void st_screen_mode_console_palette(const struct st_screen_mode_descriptor *mode, uint32_t result[16]);
/* Map DOS attribute nibbles to canonical console palette entries. */
void st_screen_mode_palette_mapping(const struct st_screen_mode_descriptor *mode, uint16_t result[16]);
/* Expand an abbreviated profile palette in its mode's native colour order. */
void st_screen_mode_profile_palette(const struct st_screen_mode_descriptor *mode, const uint32_t *palette,
    size_t count, uint32_t result[16]);

#endif
