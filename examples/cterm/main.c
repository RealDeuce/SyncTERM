/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <io_error.h>
#include <st_console.h>
#include <st_cterm.h>
#include <st_font_catalog.h>
#include <st_history.h>
#include <st_pixels.h>

#define CHECK(test) do { \
	if (!(test)) { \
		fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #test); \
		goto cleanup; \
	} \
} while (false)

struct replies {
	uint8_t bytes[64];
	size_t size;
	bool failed;
};

static void
record(void *context, enum st_cterm_output_origin origin, const uint8_t *bytes, size_t size)
{
	struct replies *out = context;

	if (origin != ST_CTERM_OUTPUT_RESPONSE || size > sizeof(out->bytes) - out->size) {
		out->failed = true;
		return;
	}
	memcpy(out->bytes + out->size, bytes, size);
	out->size += size;
}

static bool
feed(st_cterm_t *terminal, const char *text)
{
	size_t remaining = strlen(text);

	while (remaining) {
		size_t used;
		if (st_cterm_write(terminal, text, remaining, &used) != 0 || !used || used > remaining)
			return false;
		text += used;
		remaining -= used;
	}
	return st_cterm_poll(terminal) == 0;
}

/* The event-loop owner pauses input and palette changes for the snapshot.
 * The host can keep the resulting frame across reset and destruction. */
static struct st_rgb_buffer *
capture(st_console_t *console, bool slow_phase, bool fast_phase)
{
	struct st_console_rect area = {0};
	struct st_pixel_buffer *pixels = NULL;
	struct st_rgb_buffer *frame = NULL;
	uint32_t *palette = malloc(65536 * sizeof(*palette));

	if (!palette || st_console_pixel_size(console, &area.width, &area.height) != 0
	    || st_console_get_pixels(&pixels, console, &area, false) != 0
	    || st_console_get_palette(console, 0, palette, 65536) != 0
	    || st_rgb_buffer_create(&frame, area.width, area.height) != 0)
		goto done;
	for (size_t i = 0; i < (size_t)area.width * area.height; ++i) {
		bool alternate = st_pixel_bit(pixels->fast_blink, i) ? fast_phase : slow_phase;
		uint32_t sample = alternate && pixels->alternate ? pixels->alternate[i] : pixels->primary[i];

		frame->pixels[i] = ST_PIXEL_COLOR_IS_RGB(sample) ? sample & 0xffffff : palette[sample];
	}
done:
	st_pixel_buffer_destroy(pixels);
	free(palette);
	return frame;
}

int
main(void)
{
	const struct st_console_display_config backend = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config grid = {.columns = 20, .rows = 10, .cell_width = 8, .cell_height = 16};
	const struct st_console_rect location = {2, 1, 1, 1};
	const char expected[] = "\033[2;4R";
	st_console_display_t *display = NULL;
	st_console_t *console = NULL, *other = NULL;
	st_font_catalog_t *fonts = NULL;
	st_cterm_t *terminal = NULL;
	struct st_rgb_buffer *frame = NULL;
	struct replies output = {0};
	struct st_history_row row = {0};
	struct st_cterm_config config = {
	    .emulation = ST_CTERM_ANSI_BBS, .encoding = ST_CTERM_ENCODING_CODEPAGE,
	    .codepage = ST_CODEPAGE_CP437, .quiet = true, .apc_directory = NULL,
	    .output = record, .output_context = &output,
	};
	int result = EXIT_FAILURE;

	CHECK(st_console_display_create(&display, &backend) == 0);
	CHECK(st_console_create_on_display(&console, display, &grid) == 0);
	CHECK(st_console_create_on_display(&other, display, &grid) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	config.fonts = fonts;
	config.console = other;
	CHECK(st_cterm_create(&terminal, &config) == IO_ERROR_INVALID_ARGUMENT && terminal == NULL);
	config.console = console;

	for (int variant = 0; variant < 2; ++variant) {
		struct st_console_cell cell;
		struct st_cterm_state state;
		uint32_t columns, rows;
		const uint32_t ink = 0xb04040, paper = 0x102080;
		bool saw_ink = false, saw_paper = false;

		output = (struct replies){0};
		config.encoding = variant ? ST_CTERM_ENCODING_UTF8 : ST_CTERM_ENCODING_CODEPAGE;
		CHECK(st_cterm_create(&terminal, &config) == 0);
		CHECK(st_cterm_resize(terminal, 24, 12) == 0);
		CHECK(st_cterm_size(terminal, &columns, &rows) == 0 && columns == 24 && rows == 12);
		CHECK(feed(terminal, "\033[2;"));
		CHECK(feed(terminal, "3H\033[31;44m"));
		/* U+00E9 maps to glyph 130 in the default CP437 font. */
		if (variant)
			CHECK(feed(terminal, "\xc3") && feed(terminal, "\xa9"));
		else
			CHECK(feed(terminal, "\x82"));
		CHECK(feed(terminal, "\033[6n"));
		CHECK(st_console_read_cells(console, &location, &cell, 1) == 0);
		CHECK(cell.glyph == 130 && cell.foreground == 17 && cell.background == 20);
		CHECK(st_cterm_state(terminal, &state) == 0);
		CHECK(state.x == 4 && state.y == 2 && state.attr == 0x14);
		CHECK(st_cterm_history_row(terminal, 1, &row) == 0);
		CHECK(row.geometry.columns == 24 && row.cells[2].glyph == 130);
		st_history_row_clear(&row);
		CHECK(st_console_set_palette(console, 17, &ink, 1) == 0);
		CHECK(st_console_set_palette(console, 20, &paper, 1) == 0);
		CHECK(st_cterm_poll(terminal) == 0);
		frame = capture(console, false, false);
		CHECK(frame && frame->width == columns * 8 && frame->height == rows * 16);
		CHECK(st_cterm_reset_terminal(terminal) == 0);
		CHECK(st_cterm_state(terminal, &state) == 0 && state.x == 1 && state.y == 1);
		CHECK(st_cterm_finish(terminal) == 0);
		st_cterm_destroy(&terminal);
		for (size_t y = 16; y < 32; ++y) {
			for (size_t x = 16; x < 24; ++x) {
				uint32_t rgb = frame->pixels[y * frame->width + x];
				CHECK(rgb == ink || rgb == paper);
				saw_ink |= rgb == ink;
				saw_paper |= rgb == paper;
			}
		}
		CHECK(saw_ink && saw_paper);
		st_rgb_buffer_destroy(frame);
		frame = NULL;
		CHECK(!output.failed && output.size == sizeof(expected) - 1);
		CHECK(memcmp(output.bytes, expected, output.size) == 0);
	}
	result = EXIT_SUCCESS;

cleanup:
	st_rgb_buffer_destroy(frame);
	st_history_row_clear(&row);
	if (terminal) {
		(void)st_cterm_finish(terminal);
		st_cterm_destroy(&terminal);
	}
	st_font_catalog_destroy(fonts);
	st_console_destroy(other);
	st_console_destroy(console);
	st_console_display_destroy(display);
	return result;
}
