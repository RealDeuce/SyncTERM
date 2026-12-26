/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <st_console.h>
#include <st_pixels.h>

#define CHECK(test) do { \
	if (!(test)) { \
		fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #test); \
		goto cleanup; \
	} \
} while (false)

int
main(int argc, char **argv)
{
	const struct st_console_display_config backend = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config grid = {.columns = 20, .rows = 10, .cell_width = 8, .cell_height = 8};
	const struct st_console_rect location = {2, 1, 1, 1};
	const uint8_t bitmap[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0x18, 0x24, 0x42, 0x42, 0x7e, 0x42, 0x42, 0};
	const struct st_console_font font = {.bitmap = bitmap, .bitmap_size = sizeof(bitmap),
	    .width = 8, .height = 8, .glyph_count = 2, .row_stride = 1, .glyph_stride = 8};
	struct st_console_cell cell = {.glyph = 1, .foreground = 7, .background = 1};
	const struct st_console_rect region = {32, 32, 4, 3};
	const struct st_pixel_blit blit = {.destination_x = 32, .destination_y = 32,
	    .width = 4, .height = 3, .scale_x = 1, .scale_y = 1};
	const uint32_t colour = ST_PIXEL_COLOR_RGB_VALUE(12, 34, 56);
	st_console_display_t *display = NULL;
	st_console_t *console = NULL;
	struct st_pixel_buffer *patch = NULL, *pixels = NULL;
	struct st_console_cell readback;
	int result = EXIT_FAILURE;

	(void)argc;
	(void)argv;
	CHECK(st_console_display_create(&display, &backend) == 0);
	CHECK(st_console_create_on_display(&console, display, &grid) == 0);
	CHECK(st_console_register_font_copy(console, &font, &cell.font) == 0);
	cell.glyph_font = cell.font;
	CHECK(st_console_write_cells(console, &location, &cell, 1) == 0);
	CHECK(st_pixel_buffer_create(&patch, region.width, region.height, false) == 0);
	CHECK(st_pixel_buffer_fill(patch, colour, colour) == 0);
	CHECK(st_console_blit_pixels(console, patch, NULL, &blit) == 0);

	CHECK(st_console_read_cells(console, &location, &readback, 1) == 0);
	CHECK(readback.glyph == cell.glyph && readback.foreground == cell.foreground
	    && readback.background == cell.background);
	CHECK(st_console_get_pixels(&pixels, console, &region, false) == 0);
	CHECK(pixels->width == region.width && pixels->height == region.height);
	for (size_t i = 0; i < region.width * region.height; ++i)
		CHECK(pixels->primary[i] == colour);
	result = EXIT_SUCCESS;

cleanup:
	st_pixel_buffer_destroy(pixels);
	st_pixel_buffer_destroy(patch);
	st_console_destroy(console);
	st_console_display_destroy(display);
	return result;
}
