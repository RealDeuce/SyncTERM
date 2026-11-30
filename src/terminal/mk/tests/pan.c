// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include "mk_screen.h"

int
main(void)
{
	static struct mk_map map = {.width = 17, .height = 14};
	static struct mk_picture atlas;
	static uint32_t primary[64000], alternate[64000];
	struct st_pixel_buffer buf = {.width = 320, .height = 200, .primary = primary, .alternate = alternate};
	struct st_console_rect damage;
	struct mk_screen s = {.layout = MK_FIELD, .map = &map, .atlas = &atlas, .left = 2, .top = 2};
	for (unsigned i = 0; i < 256; ++i)
		atlas.palette[i] = i;
	for (unsigned y = 0; y < 15; ++y)
		for (unsigned x = 0; x < 30; ++x)
			atlas.pixels[y * 320 + x] = 1 + x + 5 * y;
	for (unsigned y = 0; y < map.height; ++y)
		for (unsigned x = 0; x < map.width; ++x)
			map.tiles[y * map.width + x] = (x + y) % 2;
	s.x = 16;
	s.y = 13;
	/* Pan diagonally to the bottom-right limit, checking newly exposed tile
	 * edges, selection and the stationary frame on both blink planes. */
	for (int offset = -30; offset <= 0; ++offset) {
		s.pan_x = offset;
		s.pan_y = offset / 2;
		if (mk_screen_paint(&s, &buf, &damage))
			return 1;
		for (int y = 0; y < 200; ++y)
			for (int x = 0; x < 320; ++x) {
				uint32_t color = 0x101820;
				if (x >= 5 && x < 230 && y >= 5 && y < 185) {
					int mx = 30 + offset + x - 5, my = 30 + offset / 2 + y - 5;
					color = 1 + mx % 15 + 5 * (my % 15) + 15 * ((mx / 15 + my / 15) % 2);
					if (mx / 15 == 16 && my / 15 == 13
					    && (mx % 15 == 0 || mx % 15 == 14 || my % 15 == 0 || my % 15 == 14))
						color = 0xffffff;
				}
				unsigned at = y * 320 + x;
				if (primary[at] != (ST_PIXEL_COLOR_RGB_TAG | color) || alternate[at] != primary[at]) {
					fprintf(stderr, "offset %d, pixel (%d,%d)\n", offset, x, y);
					return 1;
				}
			}
	}
	return 0;
}
