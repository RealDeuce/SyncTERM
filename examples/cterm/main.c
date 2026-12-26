/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <st_console.h>
#include <st_cterm.h>
#include <st_font_catalog.h>
#include <st_history.h>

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
	CHECK(st_cterm_create(&terminal, &config) != 0 && terminal == NULL);
	config.console = console;

	for (int variant = 0; variant < 2; ++variant) {
		struct st_console_cell cell;
		struct st_cterm_state state;
		uint32_t columns, rows;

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
		CHECK(st_cterm_reset_terminal(terminal) == 0);
		CHECK(st_cterm_state(terminal, &state) == 0 && state.x == 1 && state.y == 1);
		CHECK(st_cterm_finish(terminal) == 0);
		st_cterm_destroy(&terminal);
		CHECK(!output.failed && output.size == sizeof(expected) - 1);
		CHECK(memcmp(output.bytes, expected, output.size) == 0);
	}
	result = EXIT_SUCCESS;

cleanup:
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
