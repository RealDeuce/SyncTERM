/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */

#ifndef ST_EMOJI_FONTS_H
#define ST_EMOJI_FONTS_H

#include <stdint.h>

#include "st_console.h"

/* Raster banks used to augment presentation fonts, not standalone fonts. */
extern const struct st_console_font st_emoji_8_font;
extern const struct st_console_font st_emoji_14_font;
extern const struct st_console_font st_emoji_16_font;

/* Shared glyph IDs at or above this boundary have only wide colour artwork. */
extern const uint32_t st_emoji_first_color_only;

#endif
