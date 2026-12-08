/* Headless PSE vector replay. The Python driver compares MAME captures. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cterm.h"
#include "cterm_proterm.h"
#include "st_builtin_fonts.h"

#define CHECK(e)                                             \
	do {                                                 \
		if (!(e)) {                                  \
			fprintf(stderr, "failed: %s\n", #e); \
			return 1;                            \
		}                                            \
	} while (0)

static void
reply(void *context, enum st_cterm_output_origin origin, const uint8_t *bytes, size_t count)
{
	(void)context;
	(void)origin;
	for (size_t i = 0; i < count; ++i)
		printf("%02x", (unsigned)bytes[i]);
}

static void
edge(void *context, unsigned cycle)
{
	(void)context;
	printf("%u ", cycle);
}

int
st_cterm_proterm_test_main(int argc, char **argv)
{
	if (argc == 6 && !strcmp(argv[1], "tone")) {
		unsigned duration =
		    cterm_proterm_tone(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), edge, NULL);
		printf("%u\n", duration);
		return 0;
	}
	CHECK(argc >= 4);
	bool                                   bar     = atoi(argv[1]) != 0;
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         grid    = {.columns = 80,
		       .rows                                       = bar ? 25 : 24,
		       .cell_width                                 = 7,
		       .cell_height                                = 8};
	st_console_t                          *console;
	st_font_catalog_t                     *fonts;
	st_cterm_t                            *terminal;
	st_audio_runtime_t                    *audio;
	CHECK(st_console_create(&console, &display, &grid) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	CHECK(st_audio_runtime_create_pull(&audio) == 0);
	const struct st_cterm_config config = {.console = console,
	    .fonts                                      = fonts,
	    .audio                                      = audio,
	    .emulation                                  = ST_CTERM_PROTERM,
	    .encoding                                   = ST_CTERM_ENCODING_CODEPAGE,
	    .codepage                                   = ST_CODEPAGE_CP437, /* Legacy caller */
	    .font_selector                              = ST_BUILTIN_FONT_APPLE_IIC,
	    .output                                     = reply,
	    .status_line                                = bar,
	    .proterm_destructive_backspace              = atoi(argv[2]) != 0};
	CHECK(st_cterm_create(&terminal, &config) == 0);
	CHECK(st_cterm_codepage(terminal) == ST_CODEPAGE_APPLE_IIC);
	CHECK(st_cterm_set_encoding(terminal, ST_CTERM_ENCODING_CODEPAGE, ST_CODEPAGE_APPLE_IIGS) != 0);
	CHECK(st_cterm_codepage(terminal) == ST_CODEPAGE_APPLE_IIC);
	size_t used;
	/* Reset midway through an inverse repeat. Its operands must be discarded. */
	CHECK(st_cterm_write(terminal, "\x0f\x12", 2, &used) == 0 && used == 2);
	CHECK(st_cterm_reset_terminal(terminal) == 0);
	for (int i = 3; i < argc; ++i) {
		size_t   size  = strlen(argv[i]) / 2;
		uint8_t *chunk = malloc(size);
		CHECK(chunk != NULL);
		for (size_t k = 0; k < size; ++k) {
			unsigned value;
			CHECK(sscanf(argv[i] + k * 2, "%2x", &value) == 1);
			chunk[k] = (uint8_t)value;
		}
		CHECK(st_cterm_write(terminal, chunk, size, &used) == 0 && used == size);
		free(chunk);
	}
	printf("\n%d %d\n", terminal->xpos - 1, terminal->ypos - 1);
	struct st_console_cell cells[80 * 24];
	CHECK(st_console_read_cells(console, &(struct st_console_rect) {0, 0, 80, 24}, cells, 80) == 0);
	for (size_t i = 0; i < 80 * 24; ++i) {
		unsigned glyph = cells[i].glyph;
		if (cells[i].flags & ST_CONSOLE_CELL_REVERSE)
			glyph = glyph >= 64 && glyph <= 95 ? glyph - 64 : glyph;
		else
			glyph ^= 128;
		printf("%02x", glyph);
	}
	putchar('\n');
	if (terminal->fx_stream) {
		size_t   frames = audio_stream_buffered_frames(terminal->fx_stream);
		int16_t *pcm    = calloc(frames, AUDIO_FRAME_SIZE);
		CHECK(pcm && st_audio_runtime_pull(audio, pcm, frames) == 0);
		for (size_t i = 0; i < frames; ++i) {
			CHECK(pcm[2 * i] == pcm[2 * i + 1]);
			putchar(pcm[2 * i] > 0 ? '+' : pcm[2 * i] < 0 ? '-' : '0');
		}
		free(pcm);
	}
	putchar('\n');
	st_cterm_destroy(&terminal);
	st_audio_runtime_destroy(audio);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}
