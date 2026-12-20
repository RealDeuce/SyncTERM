/* Screen-mode contract tests. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdio.h>
#include <string.h>

#include "st_screen_mode.h"

#define CHECK(expression)                                                                                \
	do {                                                                                             \
		if (!(expression)) {                                                                     \
			fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                                        \
		}                                                                                        \
	} while (0)

int
main(void)
{
	const struct st_screen_mode_descriptor *mode;
	struct st_screen_mode_descriptor        custom;
	uint32_t                                console_palette[16];
	uint16_t                                palette_mapping[16];
	static const uint32_t                   palette[] = {0x123456, 0x789abc, 0xdef012};

	CHECK(ST_SCREEN_MODE_AMIGA_640X200 == 30);
	CHECK(ST_SCREEN_MODE_AMIGA_640X400 == 31);
	CHECK(ST_SCREEN_MODE_EGA_80X25 == 23 && ST_SCREEN_MODE_VGA_80X25 == 24);
	CHECK(ST_SCREEN_MODE_CGA_80X25 == 32);
	CHECK(st_screen_mode_count() == 36);
	CHECK(!st_screen_mode_gl_style(false, "LCD3x").bezel);
	CHECK(st_screen_mode_gl_style(false, "LCD3x").monitor == ST_MONITOR_LCD);
	CHECK(st_screen_mode_gl_style(true, "LCD3x").bezel);
	CHECK(st_screen_mode_gl_style(true, "Green phosphor").monitor == ST_MONITOR_MDA);
	CHECK(st_screen_mode_gl_style(true, "Amber phosphor").monitor == ST_MONITOR_AMBER);
	CHECK(st_screen_mode_gl_style(true, NULL).monitor == ST_MONITOR_AUTO);
	CHECK(st_screen_mode_gl_style(true, "CRT Lottes").monitor == ST_MONITOR_AUTO);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_C64)->console.monitor == ST_MONITOR_1702);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_C128_40)->console.monitor == ST_MONITOR_1084);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_C128_80)->console.monitor == ST_MONITOR_1084);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_AMIGA_640X400)->console.monitor == ST_MONITOR_1084);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_80X25)->console.monitor == ST_MONITOR_AUTO);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_ATARIST_80X25)->console.monitor == ST_MONITOR_SC1224);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_ATARIST_80X25_MONO)->console.monitor == ST_MONITOR_SM124);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_ATARI)->console.monitor == ST_MONITOR_TV);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_BEEB)->console.monitor == ST_MONITOR_TV);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_PRESTEL)->console.monitor == ST_MONITOR_TV);
	CHECK(st_screen_mode_get(ST_SCREEN_MODE_VIC20)->console.monitor == ST_MONITOR_TV);
	static const unsigned choices[] = {0, 1, 4, 8, 17, 20, 25, 26, 28, 30, 33, 34, 22,
	    3, 5, 6, 7, 10, 11, 12, 13, 14, 15, 9, 16, 32, 23, 24, 2, 18, 19, 35, 21, 27, 29, 31};
	CHECK(sizeof(choices) / sizeof(*choices) == st_screen_mode_count());
	for (size_t i = 0; i < sizeof(choices) / sizeof(*choices); ++i) {
		mode = st_screen_mode_choice_at(i);
		CHECK(mode != NULL && (unsigned)mode->mode == choices[i]);
	}
	CHECK(st_screen_mode_choice_at(st_screen_mode_count()) == NULL);
	CHECK(st_screen_mode_choice_at(SIZE_MAX) == NULL);
	for (size_t i = 0; i < st_screen_mode_count(); ++i) {
		mode = st_screen_mode_at(i);
		CHECK(mode != NULL);
		CHECK(mode->mode == (enum st_screen_mode)i);
		CHECK(mode->name != NULL && mode->ini_name != NULL);
		CHECK(mode->palette_rgb != NULL && mode->palette_count > 0 && mode->palette_count <= 16);
		st_screen_mode_profile_palette(mode, palette, 3, console_palette);
		for (size_t colour = 0; colour < 16; ++colour) {
			size_t index = colour;
			switch (mode->palette) {
				case ST_SCREEN_PALETTE_ATARI:
				case ST_SCREEN_PALETTE_P31:
				case ST_SCREEN_PALETTE_APPLE_IIGS:
				case ST_SCREEN_PALETTE_MONO:
					index = colour != 0;
					break;
				case ST_SCREEN_PALETTE_GREYSCALE:
					index = colour == 0 ? 0 : colour < 8 ? 1 : colour == 8 ? 2 : 3;
					break;
				case ST_SCREEN_PALETTE_PRESTEL:
					index %= 8;
					break;
				case ST_SCREEN_PALETTE_ATARI_ST_4:
					index %= 4;
					break;
				case ST_SCREEN_PALETTE_ATARI_ST_2:
					index %= 2;
					break;
				default:
					break;
			}
			CHECK(console_palette[colour] == palette[index % 3]);
		}
	}
	CHECK(st_screen_mode_at(st_screen_mode_count()) == NULL);
	CHECK(st_screen_mode_get((enum st_screen_mode) - 1) == NULL);
	mode = st_screen_mode_get(ST_SCREEN_MODE_VIC20);
	CHECK(strcmp(mode->ini_name, "VIC-20") == 0 && mode->default_attribute == 0x0f);
	CHECK(mode->console.columns == 22 && mode->console.rows == 23);
	CHECK(mode->console.aspect_width == 223 && mode->console.aspect_height == 155);
	mode = st_screen_mode_get(ST_SCREEN_MODE_PROTERM_IIC);
	CHECK(mode->console.monitor == ST_MONITOR_APPLE);
	CHECK(strcmp(mode->name, "ProTERM (Apple IIc)") == 0 && mode->font_selector == 46);
	CHECK(mode->palette_count == 2 && mode->palette_rgb[0] == 0 && mode->palette_rgb[1] == 0x00ff7c);
	mode = st_screen_mode_get(ST_SCREEN_MODE_PROTERM_IIGS);
	CHECK(mode->console.monitor == ST_MONITOR_APPLE);
	CHECK(strcmp(mode->name, "ProTERM (Apple IIgs)") == 0 && mode->font_selector == 47);
	CHECK(mode->palette_count == 2 && mode->palette_rgb[0] == 0x2222ff && mode->palette_rgb[1] == 0xffffff);
	CHECK(mode->console.columns == 80 && mode->console.rows == 24);
	CHECK(mode->console.cell_width == 7 && mode->console.cell_height == 8);
	CHECK(mode->console.pixel_width == 560 && mode->console.pixel_height == 192);
	CHECK(mode->console.aspect_width == 4 && mode->console.aspect_height == 3);

	mode = st_screen_mode_get(ST_SCREEN_MODE_CGA_80X25);
	CHECK(mode != NULL);
	CHECK(strcmp(mode->name, "CGA 80x25") == 0);
	CHECK(strcmp(mode->ini_name, "CGA80x25") == 0);
	CHECK(mode->console.columns == 80 && mode->console.rows == 25);
	CHECK(mode->console.cell_width == 8 && mode->console.cell_height == 8);
	CHECK(mode->console.pixel_width == 640 && mode->console.pixel_height == 200);
	CHECK(mode->console.aspect_width == 4 && mode->console.aspect_height == 3);
	CHECK(mode->console.default_cursor.start == 6 && mode->console.default_cursor.end == 7
	      && mode->console.default_cursor.range == 8);
	CHECK(mode->console.blink_mode == ST_CONSOLE_BLINK_PC && mode->console.video_flags == 0);
	CHECK(mode->font_selector == 0 && mode->default_attribute == 7);
	CHECK(mode->palette == ST_SCREEN_PALETTE_COLOUR && mode->palette_count == 16);
	mode = st_screen_mode_get(ST_SCREEN_MODE_AMIGA_640X400);
	CHECK(strcmp(mode->name, "Amiga 640x400") == 0);
	CHECK(strcmp(mode->ini_name, "Amiga640x400") == 0);
	CHECK(mode->console.columns == 80 && mode->console.rows == 50);
	CHECK(mode->console.cell_width == 8 && mode->console.cell_height == 8);
	CHECK(mode->console.pixel_width == 640 && mode->console.pixel_height == 400);
	CHECK(mode->console.aspect_width == 4 && mode->console.aspect_height == 3);
	CHECK(mode->console.default_cursor.start == 7 && mode->console.default_cursor.end == 7
	      && mode->console.default_cursor.range == 8 && mode->console.default_cursor.visible
	      && mode->console.default_cursor.blink);
	CHECK(mode->console.blink_mode == ST_CONSOLE_BLINK_PC && mode->console.video_flags == 0);
	CHECK(mode->font_selector == 0 && mode->default_attribute == 7);
	CHECK(mode->palette == ST_SCREEN_PALETTE_COLOUR && mode->palette_count == 16);

	mode = st_screen_mode_get(ST_SCREEN_MODE_ATARI_XEP80);
	CHECK(mode->console.columns == 80 && mode->console.rows == 25);
	CHECK(mode->palette == ST_SCREEN_PALETTE_GREYSCALE);
	CHECK(mode->palette_count == 4);
	mode = st_screen_mode_get(ST_SCREEN_MODE_PRESTEL);
	CHECK(mode->console.columns == 40 && mode->console.rows == 25);
	CHECK(mode->console.cell_width == 12 && mode->console.cell_height == 20);
	CHECK(mode->font_selector == 43 && mode->palette_count == 8);
	CHECK(mode->palette_rgb[1] == 0x0000ff);
	mode = st_screen_mode_get(ST_SCREEN_MODE_C64);
	CHECK(mode->default_attribute == 0x6e && mode->font_selector == 32);
	CHECK(mode->palette_rgb[1] == 0xffffff);
	st_screen_mode_console_palette(mode, console_palette);
	CHECK(console_palette[4] == 0xffffff);
	st_screen_mode_palette_mapping(mode, palette_mapping);
	CHECK(palette_mapping[0] == 256 && palette_mapping[15] == 271);
	mode = st_screen_mode_get(ST_SCREEN_MODE_80X25);
	st_screen_mode_palette_mapping(mode, palette_mapping);
	CHECK(palette_mapping[1] == 4 && palette_mapping[4] == 1 && palette_mapping[15] == 15);
	mode = st_screen_mode_get(ST_SCREEN_MODE_ATARIST_80X25_MONO);
	CHECK(mode->palette_count == 2);
	CHECK(mode->palette_rgb[0] == 0xffffff);
	CHECK(mode->palette_rgb[1] == 0x000000);

	CHECK(st_screen_mode_custom(&custom, 100, 40, 14, 4, 3) == 0);
	CHECK(custom.mode == ST_SCREEN_MODE_CUSTOM);
	mode = st_screen_mode_get(ST_SCREEN_MODE_CUSTOM);
	CHECK(mode->palette == ST_SCREEN_PALETTE_COLOUR && mode->palette == custom.palette);
	CHECK(mode->palette_rgb == custom.palette_rgb && mode->palette_count == custom.palette_count);
	CHECK(custom.console.columns == 100 && custom.console.rows == 40);
	CHECK(custom.console.cell_width == 8 && custom.console.cell_height == 14);
	CHECK(custom.console.pixel_width == 0 && custom.console.pixel_height == 0);
	CHECK(custom.console.default_cursor.start == 12);
	CHECK(custom.console.default_cursor.end == 13);
	CHECK(strcmp(custom.name, "Custom") == 0);

	struct st_console_config live = st_screen_mode_get(ST_SCREEN_MODE_80X25)->console;
	unsigned                 aspect;
	CHECK(st_screen_mode_resolve("1", 1, &live, 0, &custom, &aspect));
	CHECK(custom.console.columns == 71 && custom.console.pixel_width == 640 && custom.console.cell_width == 9);
	const char square[] = "0;425;350;8;1";
	CHECK(st_screen_mode_resolve(square, sizeof(square) - 1, &live, 0, &custom, &aspect));
	CHECK(aspect == 1 && custom.console.aspect_width == 0 && custom.console.aspect_height == 0);
	CHECK(custom.console.columns == 53 && custom.console.rows == 43);
	const char ratio[] = "0;;;;2;3077;2400";
	CHECK(st_screen_mode_resolve(ratio, sizeof(ratio) - 1, &live, 0, &custom, &aspect));
	CHECK(aspect == 2 && custom.console.aspect_width == 3077 && custom.console.aspect_height == 2400);
	live = custom.console;
	CHECK(st_screen_mode_resolve("0;;;;;;3", 8, &live, 2, &custom, &aspect));
	CHECK(custom.console.aspect_width == 3077 && custom.console.aspect_height == 3);
	const char fixed_square[] = "21;ignored;0;99;1";
	CHECK(st_screen_mode_resolve(fixed_square, sizeof(fixed_square) - 1, &live, 2, &custom, &aspect));
	CHECK(custom.mode == ST_SCREEN_MODE_ATARIST_80X25 && custom.console.cell_height == 8);
	CHECK(aspect == 1 && custom.console.aspect_width == 0 && custom.console.aspect_height == 0);
	CHECK(st_screen_mode_resolve("30", 2, &live, 2, &custom, &aspect));
	CHECK(aspect == 2 && custom.console.aspect_width == 6 && custom.console.aspect_height == 5);
	const char fixed_ratio[] = "30;;;;2;;7";
	CHECK(st_screen_mode_resolve(fixed_ratio, sizeof(fixed_ratio) - 1, &live, 2, &custom, &aspect));
	CHECK(aspect == 2 && custom.console.aspect_width == 6 && custom.console.aspect_height == 7);
	CHECK(st_screen_mode_resolve("50;;;;0", 7, &live, 2, &custom, &aspect));
	CHECK(aspect == 0 && custom.console.aspect_width == 4 && custom.console.aspect_height == 3);
	const char *bad[] = {"", "20x", "0;;;;2;5", "1;0", "0;;2;16", "0;4294967296", "1;2304", "0;;;65",
	    "0;;;;-1", "0;;;;2;2;0", "0;;;;;;;", "21;;;;2;5", "10;;;;3", "50;;;;2;0;1", "31;;;;bad"};
	for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
		CHECK(!st_screen_mode_resolve(bad[i], strlen(bad[i]), &live, 0, &custom, &aspect));
	return 0;
}
