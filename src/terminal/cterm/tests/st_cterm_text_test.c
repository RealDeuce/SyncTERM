/* Encoding-independent input, grapheme placement, and display ownership. */
/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cterm.h"
#include "cterm_internal.h"
#include "io_error.h"
#include "st_builtin_fonts.h"
#include "st_cterm.h"
#include "st_presentation_font.h"
#include "st_session_history.h"
#include "st_utf8.h"

#define CHECK(expression)                                                                \
	do {                                                                             \
		if (!(expression)) {                                                     \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
			exit(EXIT_FAILURE);                                              \
		}                                                                        \
	} while (false)

struct result {
	struct st_console_cell cells[80];
	struct st_cterm_state  state;
	struct st_console_cell history[160];
	size_t                 history_rows;
	uint8_t                response[256];
	size_t                 response_size;
};

static void
capture(void *context, enum st_cterm_output_origin origin, const uint8_t *bytes, size_t size)
{
	struct result *result = context;
	(void)origin;
	CHECK(size <= sizeof(result->response) - result->response_size);
	memcpy(result->response + result->response_size, bytes, size);
	result->response_size += size;
}

static void
run_mode(struct result *result, enum st_cterm_encoding encoding, const char *input, size_t split, bool status_line,
    enum st_cterm_emulation emulation, enum st_codepage codepage)
{
	const struct st_console_display_config display = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config geometry = {
	    .columns     = 20,
	    .rows        = 4,
	    .cell_width  = 8,
	    .cell_height = 16,
	    .wrap        = true,
	};
	const struct st_console_rect full     = {0, 0, 20, 4};
	st_console_t                *console  = NULL;
	st_font_catalog_t           *fonts    = NULL;
	st_cterm_t                  *terminal = NULL;
	struct st_console_font       base;
	struct st_presentation_font  presentation = {0};
	uint16_t                     identifier;
	size_t                       length = strlen(input);
	size_t                       consumed;

	*result = (struct result) {0};
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_builtin_font_get(0, 8, 16, &base));
	CHECK(st_presentation_font_create(&presentation, &base) == 0);
	CHECK(st_console_register_static_font(console, &presentation.font, &identifier) == 0);
	CHECK(identifier == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	/* Give the codepage sweep a font registered with each tested mapping. */
	uint8_t ansi_font = 0;
	if (emulation == ST_CTERM_ANSI_BBS && codepage != ST_CODEPAGE_CP437) {
		ansi_font = ST_FONT_CATALOG_FIRST_CUSTOM;
		CHECK(st_font_catalog_load_bitmap(fonts, ansi_font, &base, codepage) == 0);
	}
	const struct st_cterm_config config = {
	    .console          = console,
	    .fonts            = fonts,
	    .emulation        = emulation,
	    .encoding         = encoding,
	    .codepage         = codepage,
	    .force_lcf        = true,
	    .font_selector    = emulation == ST_CTERM_ATARI_ST_VT52 ? 44
	                        : emulation == ST_CTERM_ATASCII     ? 36
	                        : emulation == ST_CTERM_PRESTEL || emulation == ST_CTERM_BBC ? 43
	                                                            : ansi_font,
	    .status_line      = status_line,
	    .scrollback_lines = 4,
	    .output           = capture,
	    .output_context   = result,
	    .quiet            = true,
	};
	CHECK(st_cterm_create(&terminal, &config) == 0);
	if (split == SIZE_MAX) {
		for (size_t offset = 0; offset < length; ++offset) {
			int status = st_cterm_write(terminal, input + offset, 1, &consumed);
			if (status != 0)
				fprintf(stderr, "write encoding=%d emulation=%d byte=%zu (%02x): %d\n",
				    (int)encoding, (int)emulation, offset, (unsigned char)input[offset], status);
			CHECK(status == 0);
			CHECK(consumed == 1);
		}
	}
	else {
		CHECK(split <= length);
		CHECK(st_cterm_write(terminal, input, split, &consumed) == 0);
		CHECK(consumed == split);
		CHECK(st_cterm_write(terminal, input + split, length - split, &consumed) == 0);
		CHECK(consumed == length - split);
	}
	CHECK(st_cterm_finish(terminal) == 0);
	CHECK(st_console_read_cells(console, &full, result->cells, 20) == 0);
	CHECK(st_cterm_state(terminal, &result->state) == 0);
	struct st_console_cell *history = NULL;
	uint32_t                columns;
	CHECK(st_cterm_copy_history(terminal, &history, &columns, &result->history_rows) == 0);
	CHECK(columns == 20 && result->history_rows <= 8);
	memcpy(result->history, history, result->history_rows * columns * sizeof(*history));
	free(history);
	st_cterm_destroy(&terminal);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	st_presentation_font_destroy(&presentation);
}

static void
run(struct result *result, enum st_cterm_encoding encoding, const char *input, size_t split, bool status_line)
{
	run_mode(result, encoding, input, split, status_line, ST_CTERM_ANSI_BBS, ST_CODEPAGE_CP437);
}

static void
compare(const struct result *expected, const struct result *actual)
{
	CHECK(memcmp(expected->cells, actual->cells, sizeof(expected->cells)) == 0);
	CHECK(expected->state.x == actual->state.x);
	CHECK(expected->state.y == actual->state.y);
	CHECK(expected->state.last_column_flag.set == actual->state.last_column_flag.set);
	CHECK(expected->state.scrollback_pos == actual->state.scrollback_pos);
	CHECK(expected->state.top_margin == actual->state.top_margin);
	CHECK(expected->state.bottom_margin == actual->state.bottom_margin);
	CHECK(expected->state.left_margin == actual->state.left_margin);
	CHECK(expected->state.right_margin == actual->state.right_margin);
	CHECK(expected->state.attr == actual->state.attr);
	CHECK(expected->history_rows == actual->history_rows);
	CHECK(
	    memcmp(expected->history, actual->history, expected->history_rows * 20 * sizeof(expected->history[0]))
	    == 0);
	CHECK(expected->response_size == actual->response_size);
	CHECK(memcmp(expected->response, actual->response, expected->response_size) == 0);
}

static void
test_codepages(void)
{
	char encoded[225];
	for (int codepage = 0; codepage < ST_CODEPAGE_ATASCII; ++codepage) {
		char          utf8[900];
		size_t        count = 0, length = 0;
		struct result expected, actual;
		for (unsigned byte = 0x20; byte <= 0xff; ++byte) {
			if (byte == 0x7f)
				continue;
			encoded[count++] = (char)byte;
			ptrdiff_t size   = st_utf8_encode_one(utf8 + length, sizeof(utf8) - length,
			    st_codepage_to_unicode((enum st_codepage)codepage, (uint8_t)byte, true));
			CHECK(size > 0);
			length += (size_t)size;
		}
		encoded[count] = '\0';
		utf8[length]   = '\0';
		run_mode(&expected, ST_CTERM_ENCODING_CODEPAGE, encoded, count, false, ST_CTERM_ANSI_BBS,
		    (enum st_codepage)codepage);
		run_mode(&actual, ST_CTERM_ENCODING_CODEPAGE, encoded, SIZE_MAX, false, ST_CTERM_ANSI_BBS,
		    (enum st_codepage)codepage);
		compare(&expected, &actual);
		run_mode(&actual, ST_CTERM_ENCODING_UTF8, utf8, SIZE_MAX, false, ST_CTERM_ANSI_BBS,
		    (enum st_codepage)codepage);
		compare(&expected, &actual);
	}
}

/* Reaching column 80 differs from writing it, including a trailing space.
 * Check immediate/deferred/disabled wrap in partial and full-height regions. */
static void
test_region_wrap_modes(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		for (int rows = 25; rows <= 43; rows += 18) {
			for (int bottom = rows - 2; bottom < rows; ++bottom) {
				for (int policy = 0; policy < 3; ++policy) {
					for (size_t written = 79; written <= 80; ++written) {
						char input[85];
						memset(input, 'Q', written);
						if (written == 80)
							input[79] = ' ';
						memcpy(input + written, "\x1b[5n", 5);
						const size_t length   = written + 4;
						const size_t splits[] = {0, 78, 79, 80, length};
						for (size_t part = 0; part < sizeof(splits) / sizeof(splits[0]);
						    ++part) {
							const size_t       split    = splits[part];
							st_console_t      *console  = NULL;
							st_font_catalog_t *fonts    = NULL;
							st_cterm_t        *terminal = NULL;
							const struct st_console_display_config display = {
							    .backend = ST_CONSOLE_BACKEND_HEADLESS};
							const struct st_console_config geometry = {.columns = 80,
							    .rows        = (uint32_t)rows,
							    .cell_width  = 8,
							    .cell_height = 16};
							struct result                  result   = {0};
							CHECK(
							    st_console_create(&console, &display, &geometry) == 0);
							CHECK(st_font_catalog_create(&fonts, console) == 0);
							const struct st_cterm_config config = {.console = console,
							    .fonts                                      = fonts,
							    .emulation        = ST_CTERM_ANSI_BBS,
							    .encoding         = encoding,
							    .codepage         = ST_CODEPAGE_CP437,
							    .terminal_rows    = (uint32_t)(rows - 1),
							    .scrollback_lines = 16,
							    .force_lcf        = policy == 1,
							    .output           = capture,
							    .output_context   = &result,
							    .quiet            = true};
							CHECK(st_cterm_create(&terminal, &config) == 0);
							char setup[48];
							int  count = snprintf(setup, sizeof(setup),
							    "\x1b[2;%dr\x1b[%d;1H%s", bottom, bottom,
							    policy == 2 ? "\x1b[?7l" : "");
							CHECK(count > 0 && (size_t)count < sizeof(setup));
							size_t consumed;
							CHECK(st_cterm_write(terminal, setup, (size_t)count,
								  &consumed)
							          == 0
							      && consumed == (size_t)count);
							CHECK(
							    st_cterm_write(terminal, input, split, &consumed) == 0
							    && consumed == split);
							CHECK(st_cterm_write(terminal, input + split,
								  length - split, &consumed)
							          == 0
							      && consumed == length - split);
							struct st_cterm_state state;
							const bool scrolled = written == 80 && policy == 0;
							CHECK(st_cterm_state(terminal, &state) == 0);
							CHECK(state.x == (scrolled ? 1 : 80) && state.y == bottom);
							CHECK(state.last_column_flag.set
							      == (written == 80 && policy == 1));
							CHECK(terminal->backfilled == (scrolled ? 1 : 0));
							struct st_console_cell       cells[80];
							const struct st_console_rect row = {0,
							    (uint32_t)(bottom - 1 - (scrolled ? 1 : 0)), 80, 1};
							CHECK(
							    st_console_read_cells(console, &row, cells, 80) == 0);
							for (size_t x = 0; x < 80; ++x) {
								char   text[8];
								size_t size;
								CHECK(st_console_font_glyph_text(console,
									  cells[x].glyph_font, cells[x].glyph,
									  text, sizeof(text), &size)
								          == 0
								      && size == 1
								      && text[0] == (x == 79 ? ' ' : 'Q'));
							}
							CHECK(result.response_size == 4
							      && memcmp(result.response, "\x1b[0n", 4) == 0);
							CHECK(st_cterm_write(terminal, "\n", 1, &consumed) == 0
							      && consumed == 1);
							CHECK(terminal->backfilled == (scrolled ? 2 : 1));
							CHECK(st_cterm_state(terminal, &state) == 0
							      && state.x == (scrolled ? 1 : 80)
							      && state.y == bottom && !state.last_column_flag.set);
							st_cterm_destroy(&terminal);
							st_font_catalog_destroy(fonts);
							st_console_destroy(console);
						}
					}
				}
			}
		}
	}
}

static void
test_scrollback_text(void)
{
	static const char *const input[] = {
	    "\xc3\xa9 one\r\n\xc3\xa9 two\r\n\xc3\xa9 three\r\n\xc3\xa9 four\r\n"
	    "\xc3\xa9 five\r\n\xc3\xa9 six\r\n\xc3\xa9 seven\r\n\xc3\xa9 eight",
	    "\x82 one\r\n\x82 two\r\n\x82 three\r\n\x82 four\r\n"
	    "\x82 five\r\n\x82 six\r\n\x82 seven\r\n\x82 eight",
	};
	static const char *const labels[] = {
	    "one",
	    "two",
	    "three",
	    "four",
	    "five",
	    "six",
	    "seven",
	    "eight",
	};
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct result actual;
		run(&actual, (enum st_cterm_encoding)encoding, "A", SIZE_MAX, false);
		CHECK(actual.history_rows == 4); /* No pre-session console rows. */
		run(&actual, (enum st_cterm_encoding)encoding, input[encoding == ST_CTERM_ENCODING_UTF8 ? 0 : 1],
		    SIZE_MAX, false);
		CHECK(actual.history_rows == 8);
		for (size_t row = 0; row < 8; ++row) {
			CHECK(actual.history[row * 20].glyph == 0x82);
			for (size_t column = 0; column < strlen(labels[row]); ++column)
				CHECK(actual.history[row * 20 + column + 2].glyph
				      == (unsigned char)labels[row][column]);
		}
		char   numbered[2048];
		size_t used = 0;
		for (unsigned line = 0; line < 45; ++line) {
			int length = snprintf(numbered + used, sizeof(numbered) - used, "%s %02u%s",
			    encoding == ST_CTERM_ENCODING_UTF8 ? "\xc3\xa9" : "\x82", line,
			    line == 44 ? "" : "\r\n");
			CHECK(length > 0 && (size_t)length < sizeof(numbered) - used);
			used += (size_t)length;
		}
		run(&actual, (enum st_cterm_encoding)encoding, numbered, SIZE_MAX, false);
		CHECK(actual.history_rows == 8);
		for (size_t row = 0; row < 8; ++row) {
			unsigned line = 37 + (unsigned)row;
			CHECK(actual.history[row * 20 + 2].glyph == '0' + line / 10);
			CHECK(actual.history[row * 20 + 3].glyph == '0' + line % 10);
		}
	}
}

static void
test_scrollback_clears(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct result actual;
		/* Preserve whole cleared pages, including trailing blank rows. */
		run(&actual, (enum st_cterm_encoding)encoding, "A\r\nB\033[2JC", SIZE_MAX, false);
		CHECK(actual.history_rows == 8);
		CHECK(actual.history[0].glyph == 'A');
		CHECK(actual.history[20].glyph == 'B');
		CHECK(actual.history[40].glyph == ' ');
		CHECK(actual.history[60].glyph == ' ');
		CHECK(actual.history[80].glyph == 'C');
		/* Repeated clears on a uniform page leave the previous page in the ring. */
		run(&actual, (enum st_cterm_encoding)encoding, "A\033[2J\033[2JC", SIZE_MAX, false);
		CHECK(actual.history_rows == 8);
		CHECK(actual.history[0].glyph == 'A');
		for (size_t row = 1; row < 4; ++row)
			CHECK(actual.history[row * 20].glyph == ' ');
		CHECK(actual.history[80].glyph == 'C');
		/* Internal spacing also survives page archival. */
		run(&actual, (enum st_cterm_encoding)encoding, "A\033[3;1HB\033[2JC", SIZE_MAX, false);
		CHECK(actual.history_rows == 8);
		CHECK(actual.history[0].glyph == 'A');
		CHECK(actual.history[20].glyph == ' ');
		CHECK(actual.history[40].glyph == 'B');
		CHECK(actual.history[60].glyph == ' ');
		CHECK(actual.history[80].glyph == 'C');
		/* A scrolling margin alone does not move the display's origin. */
		run(&actual, (enum st_cterm_encoding)encoding, "A\r\nB\r\nC\r\nD\033[2;3r\033[2JE", SIZE_MAX,
		    false);
		CHECK(actual.history_rows == 8);
		for (size_t row = 0; row < 5; ++row)
			CHECK(actual.history[row * 20].glyph == 'A' + row);
		/* Origin mode archives only the erased rows, followed by the live
		 * page with its untouched header and footer. */
		run(&actual, (enum st_cterm_encoding)encoding, "A\r\nB\r\nC\r\nD\033[2;3r\033[?6h\033[2JE",
		    SIZE_MAX, false);
		CHECK(actual.history_rows == 6);
		CHECK(actual.history[0].glyph == 'B');
		CHECK(actual.history[20].glyph == 'C');
		CHECK(actual.history[40].glyph == 'A');
		CHECK(actual.history[60].glyph == 'E');
		CHECK(actual.history[80].glyph == ' ');
		CHECK(actual.history[100].glyph == 'D');
		/* A uniform page can have any background. One different space makes a real page. */
		run(&actual, (enum st_cterm_encoding)encoding, "\033[41m\033[2J\033[40m\033[2J", SIZE_MAX, false);
		CHECK(actual.history_rows == 4);
		run(&actual, (enum st_cterm_encoding)encoding, "\033[2J\033[4;20H\033[41m \033[2J", SIZE_MAX,
		    false);
		CHECK(actual.history_rows == 8);
		CHECK(actual.history[79].glyph == ' '
		      && actual.history[79].background != actual.history[0].background);
	}
}

static void
test_scrollback_resets(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct result actual;
		/* RIS must preserve a partly filled ring's write position. Otherwise
		 * F overwrites A and the reported history includes an unwritten row. */
		run(&actual, (enum st_cterm_encoding)encoding, "A\r\nB\r\nC\r\nD\r\nE\033cF\r\nG\r\nH\r\nI\r\nJ",
		    SIZE_MAX, false);
		CHECK(actual.history_rows == 6);
		CHECK(actual.history[0].glyph == 'A');
		CHECK(actual.history[20].glyph == 'F');
		for (size_t row = 2; row < 6; ++row)
			CHECK(actual.history[row * 20].glyph == 'E' + row);
		/* After wrap, resetting just the write position mixes older and
		 * newer pages even though every retained slot contains real text. */
		run(&actual, (enum st_cterm_encoding)encoding,
		    "A\r\nB\r\nC\r\nD\r\nE\r\nF\r\nG\r\nH\r\nI"
		    "\033cJ\r\nK\r\nL\r\nM\r\nN",
		    SIZE_MAX, false);
		CHECK(actual.history_rows == 8);
		CHECK(actual.history[0].glyph == 'C');
		CHECK(actual.history[20].glyph == 'D');
		CHECK(actual.history[40].glyph == 'E');
		for (size_t row = 3; row < 8; ++row)
			CHECK(actual.history[row * 20].glyph == 'G' + row);
	}
}

static void
test_emulations(void)
{
	static const struct {
		enum st_cterm_emulation emulation;
		enum st_codepage        codepage;
		const char             *stream;
	} fixtures[] = {
	    {ST_CTERM_ATASCII,       ST_CODEPAGE_ATASCII,       "A\301\001\201\033\034\033\234\033\033\033\233B"},
	    {ST_CTERM_PETSCII,       ST_CODEPAGE_PETSCII_UPPER, "A\022B\222C\034D\016A\317\216A\317"            },
	    {ST_CTERM_PRESTEL,       ST_CODEPAGE_PRESTEL,
	     "A\177\033Q\033Z!\033^\033Y\033R\033_#\r\t\t\t\t\""},
	    {ST_CTERM_BBC,           ST_CODEPAGE_PRESTEL,       "A\033QB\177C\034\001\002"                      },
	    {ST_CTERM_ATARI_ST_VT52, ST_CODEPAGE_ATARI_ST,
	     "A\033b\001B\033Y\042\043C\033EA\033v\033Y 3"
		"\x0e\x0f\x1c\x1d\x1e\x1f"                                                                      },
	};

	for (size_t i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
		struct result expected, actual;
		size_t        length = strlen(fixtures[i].stream);
		run_mode(&expected, ST_CTERM_ENCODING_CODEPAGE, fixtures[i].stream, length, false,
		    fixtures[i].emulation, fixtures[i].codepage);
		CHECK(expected.cells[0].glyph == 'A');
		for (size_t split = 0; split <= length; ++split) {
			run_mode(&actual, ST_CTERM_ENCODING_CODEPAGE, fixtures[i].stream, split, false,
			    fixtures[i].emulation, fixtures[i].codepage);
			compare(&expected, &actual);
		}
		run_mode(&actual, ST_CTERM_ENCODING_CODEPAGE, fixtures[i].stream, SIZE_MAX, false,
		    fixtures[i].emulation, fixtures[i].codepage);
		compare(&expected, &actual);
		if (fixtures[i].emulation == ST_CTERM_ATARI_ST_VT52) {
			/* After clear/home, the two Fuji cells straddle the right edge. */
			static const uint8_t pieces[] = {14, 15, 28, 29, 30, 31};
			for (size_t piece = 0; piece < sizeof(pieces); ++piece) {
				const struct st_console_cell *cell = &expected.cells[19 + piece];
				CHECK(cell->glyph == pieces[piece] && cell->glyph_font == cell->font);
			}
			CHECK(expected.state.x == 6 && expected.state.y == 2);
			CHECK(expected.cells[1].glyph == ' ' && expected.cells[43].glyph == ' ');
			CHECK(expected.response_size == 0);
		}
		if (fixtures[i].emulation == ST_CTERM_ATASCII) {
			static const uint8_t glyphs[] = {'A', 'A', 1, 1, 28, 28, 27};
			for (size_t x = 0; x < sizeof(glyphs); ++x) {
				const struct st_console_cell *cell = &expected.cells[x];
				CHECK(cell->glyph == glyphs[x] && cell->glyph_font == cell->font);
				CHECK(((cell->flags & ST_CONSOLE_CELL_REVERSE) != 0) == (x % 2 != 0));
			}
			CHECK(expected.cells[20].glyph == 'B');
			CHECK(expected.state.x == 2 && expected.state.y == 2);
			CHECK(expected.response_size == 0);
		}
		if (fixtures[i].emulation == ST_CTERM_PETSCII) {
			CHECK(expected.cells[1].foreground == expected.cells[0].background);
			CHECK(expected.cells[1].background != expected.cells[0].background);
			for (size_t x = 4; x < 8; ++x) {
				CHECK(expected.cells[x].glyph == (x % 2 == 0 ? 0x41 : 0x6f));
				CHECK(expected.cells[x].glyph_font == expected.cells[x].font);
			}
			CHECK(expected.cells[4].font != expected.cells[6].font);
			CHECK(expected.state.x == 9 && expected.state.y == 1 && expected.response_size == 0);
		}
		if (fixtures[i].emulation == ST_CTERM_PRESTEL) {
			CHECK(expected.cells[1].glyph == 0x7f);
			/* Overwriting ! with " also replaces the mosaic repeated by each
			 * control through Release. Contiguous takes effect on the next graphic. */
			for (size_t x = 4; x <= 8; ++x) {
				CHECK(expected.cells[x].glyph == 0xa2);
				CHECK(expected.cells[x].flags & ST_CONSOLE_CELL_SEPARATED);
			}
			CHECK(expected.cells[5].flags & ST_CONSOLE_CELL_SAA5050_CONTROL_MASK);
			CHECK(expected.cells[9].glyph == 0xa3);
			CHECK(!(expected.cells[9].flags & ST_CONSOLE_CELL_SEPARATED));
			CHECK(expected.state.x == 6 && expected.state.y == 1 && expected.response_size == 0);
		}
	}

	struct result margin;
	run_mode(&margin, ST_CTERM_ENCODING_CODEPAGE,
	    "\x9b\x9b\x9b"
	    "1234567890123456789\xc1\x1b\xc2",
	    SIZE_MAX, false, ST_CTERM_ATASCII, ST_CODEPAGE_ATASCII);
	CHECK(margin.state.x == 2 && margin.state.y == 4);
	CHECK(margin.cells[59].glyph == 'A' && (margin.cells[59].flags & ST_CONSOLE_CELL_REVERSE));
	CHECK(margin.cells[60].glyph == 'B' && (margin.cells[60].flags & ST_CONSOLE_CELL_REVERSE));
	CHECK(margin.cells[61].glyph == ' ' && !(margin.cells[61].flags & ST_CONSOLE_CELL_REVERSE));

	/* A selected CP437 wire encoding uses all eight bits for its glyph. */
	struct result cp437;
	run_mode(&cp437, ST_CTERM_ENCODING_CODEPAGE, "\xdb\x1b\xdb", SIZE_MAX, false, ST_CTERM_ATASCII,
	    ST_CODEPAGE_CP437);
	for (size_t x = 0; x < 2; ++x) {
		CHECK(cp437.cells[x].glyph == 0xa0); /* Solid block in the Atari font */
		CHECK(!(cp437.cells[x].flags & ST_CONSOLE_CELL_REVERSE));
	}
}

struct rig {
	st_console_t      *console;
	st_font_catalog_t *fonts;
	st_cterm_t        *terminal;
};

static void
open_mapped_rig(struct rig *rig, enum st_cterm_encoding encoding, size_t lines, const uint16_t *palette)
{
	const struct st_console_display_config display  = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         geometry = {
	    .columns     = 20,
	    .rows        = 4,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	*rig = (struct rig) {0};
	CHECK(st_console_create(&rig->console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&rig->fonts, rig->console) == 0);
	const struct st_cterm_config config = {
	    .console          = rig->console,
	    .fonts            = rig->fonts,
	    .emulation        = ST_CTERM_ANSI_BBS,
	    .encoding         = encoding,
	    .codepage         = ST_CODEPAGE_CP437,
	    .force_lcf        = true,
	    .quiet            = true,
	    .scrollback_lines = lines,
	    .palette_mapping  = palette,
	};
	CHECK(st_cterm_create(&rig->terminal, &config) == 0);
}

static void
open_history_rig(struct rig *rig, enum st_cterm_encoding encoding, size_t lines)
{
	open_mapped_rig(rig, encoding, lines, NULL);
}

static void
open_rig(struct rig *rig, enum st_cterm_encoding encoding)
{
	open_history_rig(rig, encoding, 4);
}

static void
close_rig(struct rig *rig)
{
	st_cterm_destroy(&rig->terminal);
	st_font_catalog_destroy(rig->fonts);
	st_console_destroy(rig->console);
}

static void
feed(struct rig *rig, const void *bytes, size_t size)
{
	size_t consumed;
	CHECK(st_cterm_write(rig->terminal, bytes, size, &consumed) == 0);
	CHECK(consumed == size);
}

struct tab_report {
	char   expected[8192];
	size_t size;
	size_t received;
};

static void
check_tab_report(void *context, enum st_cterm_output_origin origin, const uint8_t *bytes, size_t size)
{
	struct tab_report *report = context;
	CHECK(origin == ST_CTERM_OUTPUT_RESPONSE);
	/* Validate every chunk against a separately constructed expected reply. */
	CHECK(size <= report->size - report->received);
	CHECK(memcmp(report->expected + report->received, bytes, size) == 0);
	report->received += size;
}

static void
test_default_tabstops(void)
{
	const int widths[] = {1, 8, 9, 20, 80, 132, 145, 160, 8192};
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		CHECK(rig.terminal->tab_count == 3);
		for (size_t w = 0; w < sizeof(widths) / sizeof(widths[0]); w++) {
			int width = widths[w];
			CHECK(st_cterm_resize(rig.terminal, (uint32_t)width, 4) == 0);
			CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
			CHECK(rig.terminal->tab_count == (width - 1) / 8 + 1);
			for (int i = 0; i < rig.terminal->tab_count; i++)
				CHECK(rig.terminal->tabs[i] == 1 + 8 * i);
			struct tab_report report = {0};
			report.size = (size_t)snprintf(report.expected, sizeof(report.expected), "\033P2$u");
			for (int column = 1; column <= width; column += 8)
				report.size += (size_t)snprintf(report.expected + report.size,
				    sizeof(report.expected) - report.size, "%s%d", column == 1 ? "" : "/", column);
			CHECK(report.size + 2 < sizeof(report.expected));
			memcpy(report.expected + report.size, "\033\\", 2);
			report.size += 2;
			rig.terminal->api_output         = check_tab_report;
			rig.terminal->api_output_context = &report;
			feed(&rig, "\033[2$w", 5);
			CHECK(report.received == report.size);
			rig.terminal->api_output         = NULL;
			rig.terminal->api_output_context = NULL;
			char stream[64];
			int  length = snprintf(stream, sizeof(stream), "\033[1;%dH\t", width);
			feed(&rig, stream, (size_t)length);
			struct st_cterm_state state;
			CHECK(st_cterm_state(rig.terminal, &state) == 0);
			CHECK(state.x == 1 && state.y == 2);
		}
		/* Growth supplies defaults in new columns; shrink/grow must not
		 * resurrect a deleted default or lose a custom stop. */
		CHECK(st_cterm_resize(rig.terminal, 20, 4) == 0);
		CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
		static const char customize[] = "\033[1;9H\033[g\033[1;13H\033H";
		feed(&rig, customize, sizeof(customize) - 1);
		CHECK(st_cterm_resize(rig.terminal, 40, 4) == 0);
		const int expected[] = {1, 13, 17, 25, 33};
		CHECK(rig.terminal->tab_count == 5);
		CHECK(memcmp(rig.terminal->tabs, expected, sizeof(expected)) == 0);
		CHECK(st_cterm_resize(rig.terminal, 8, 4) == 0);
		CHECK(st_cterm_resize(rig.terminal, 40, 4) == 0);
		CHECK(rig.terminal->tab_count == 5);
		CHECK(memcmp(rig.terminal->tabs, expected, sizeof(expected)) == 0);
		CHECK(st_cterm_resize(rig.terminal, 320, 4) == 0);
		CHECK(rig.terminal->tab_count == 40);
		CHECK(memcmp(rig.terminal->tabs, expected, sizeof(expected)) == 0);
		CHECK(rig.terminal->tabs[5] == 41 && rig.terminal->tabs[39] == 313);
		static const char wide_tab[] = "\033[1;305H\t";
		feed(&rig, wide_tab, sizeof(wide_tab) - 1);
		struct st_cterm_state state;
		CHECK(st_cterm_state(rig.terminal, &state) == 0);
		CHECK(state.x == 313 && state.y == 1);
		CHECK(st_cterm_resize(rig.terminal, 40, 4) == 0);
		for (int clear = 3; clear <= 5; clear += 2) {
			CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
			char stream[16];
			int  length = snprintf(stream, sizeof(stream), "\033[%dg\033[1;5H\033H", clear);
			feed(&rig, stream, (size_t)length);
			CHECK(st_cterm_resize(rig.terminal, 80, 4) == 0);
			CHECK(rig.terminal->tab_count == 1 && rig.terminal->tabs[0] == 5);
			CHECK(st_cterm_resize(rig.terminal, 40, 4) == 0);
		}
		close_rig(&rig);
	}
	/* ATASCII shares these stops; they must not be stored in escbuf. */
	struct rig rig;
	open_rig(&rig, ST_CTERM_ENCODING_CODEPAGE);
	st_cterm_destroy(&rig.terminal);
	CHECK(st_console_resize(rig.console, 8192, 4) == 0);
	const struct st_cterm_config config = {
	    .console   = rig.console,
	    .fonts     = rig.fonts,
	    .emulation = ST_CTERM_ATASCII,
	    .encoding  = ST_CTERM_ENCODING_CODEPAGE,
	    .codepage  = ST_CODEPAGE_ATASCII,
	    .quiet     = true,
	};
	CHECK(st_cterm_create(&rig.terminal, &config) == 0);
	CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
	CHECK(rig.terminal->tab_count == 1024 && rig.terminal->tabs[1023] == 8185);
	feed(&rig, "\177", 1);
	struct st_cterm_state state;
	CHECK(st_cterm_state(rig.terminal, &state) == 0);
	CHECK(state.x == 9 && state.y == 1);
	close_rig(&rig);
}

static void
test_tabstop_insertion(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		/* Clear preserves the old allocation. Inactive entries must not
		 * suppress insertion or be read past the active list. */
		static const char first[] = "\033[3g\033[1;9H\033H";
		feed(&rig, first, sizeof(first) - 1);
		CHECK(rig.terminal->tab_count == 1 && rig.terminal->tabs[0] == 9);
		static const char more[] = "\033[1;20H\033H\033[1;5H\033H\033[1;17H\033H\033H";
		feed(&rig, more, sizeof(more) - 1);
		CHECK(rig.terminal->tab_count == 4);
		const int expected[] = {5, 9, 17, 20};
		CHECK(memcmp(rig.terminal->tabs, expected, sizeof(expected)) == 0);
		static const char clear[] = "\033[3g\033[1;5H\033H";
		feed(&rig, clear, sizeof(clear) - 1);
		CHECK(rig.terminal->tab_count == 1 && rig.terminal->tabs[0] == 5);
		close_rig(&rig);
	}
}

static void
test_cursor_and_blink_background(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		for (unsigned style = 1; style <= 4; ++style) {
			char sequence[32];
			int  size = snprintf(sequence, sizeof(sequence), "\033[%u qPrompt\r\n", style);
			CHECK(size > 0 && (size_t)size < sizeof(sequence));
			feed(&rig, sequence, (size_t)size);
			struct st_console_custom_cursor cursor;
			CHECK(st_console_get_custom_cursor(rig.console, &cursor) == 0);
			CHECK(cursor.visible && cursor.blink == (style % 2 != 0));
			CHECK(cursor.start == (style <= 2 ? 0U : 14U) && cursor.end == 15U);
		}
		CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
		struct st_console_custom_cursor cursor;
		CHECK(st_console_get_custom_cursor(rig.console, &cursor) == 0 && cursor.blink);
		CHECK(st_console_get_default_cursor(rig.console, &cursor) == 0);
		cursor.blink = false;
		cursor.start = 0;
		CHECK(st_console_set_default_cursor(rig.console, &cursor) == 0);
		CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
		feed(&rig, "default", 7);
		CHECK(st_console_get_custom_cursor(rig.console, &cursor) == 0 && !cursor.blink);
		feed(&rig, "\033[4 qsteady", 11);
		CHECK(st_console_get_custom_cursor(rig.console, &cursor) == 0);
		CHECK(cursor.start == 14 && !cursor.blink);
		close_rig(&rig);
		struct result actual;
		run(&actual, (enum st_cterm_encoding)encoding,
		    "\033[0;5;41m \033[1;1;1;1;1;1*y"
		    "\033[?33h\033[1;1H\033[0;5;41m \033[1;1;1;1;1;1*y"
		    "\033[?33l\033[1;1H\033[0;5;41m \033[1;1;1;1;1;1*y",
		    SIZE_MAX, false);
		size_t reply = strlen("\033P1!~0000\033\\");
		CHECK(actual.response_size == 3 * reply);
		CHECK(memcmp(actual.response, actual.response + reply, reply) != 0);
		CHECK(memcmp(actual.response, actual.response + 2 * reply, reply) == 0);
	}
}

static void
test_mapped_palette_policy(void)
{
	static const uint16_t palette[16] = {
	    63,
	    2,
	    181,
	    44,
	    207,
	    5,
	    98,
	    19,
	    109,
	    47,
	    31,
	    213,
	    11,
	    76,
	    148,
	    233,
	};
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_mapped_rig(&rig, (enum st_cterm_encoding)encoding, 4, palette);
		const struct st_console_rect first = {0, 0, 1, 1};
		struct st_console_cell       normal, bright;
		static const char            base[] = "\033[0;5;41m ";
		feed(&rig, base, sizeof(base) - 1);
		CHECK(st_console_read_cells(rig.console, &first, &normal, 1) == 0);
		static const char enable[] = "\033[?33h\033[1;1H ";
		feed(&rig, enable, sizeof(enable) - 1);
		CHECK(st_console_read_cells(rig.console, &first, &bright, 1) == 0);
		/* Intensity selects another logical colour before mapping; physical
		 * palette entries need not be adjacent or in any particular bank. */
		CHECK((int)bright.background - (int)normal.background == (int)palette[12] - (int)palette[4]);
		CHECK(
		    (bright.flags & (ST_CONSOLE_CELL_LEGACY_FOREGROUND | ST_CONSOLE_CELL_LEGACY_BACKGROUND)) == 0);
		static const char disable[] = "\033[?33l\033[1;1H ";
		feed(&rig, disable, sizeof(disable) - 1);
		CHECK(st_console_read_cells(rig.console, &first, &bright, 1) == 0);
		CHECK(bright.background == normal.background);
		static const char rgb[] = "\033[48;2;9;17;33m\033[?33h\033[1;1H ";
		feed(&rig, rgb, sizeof(rgb) - 1);
		CHECK(st_console_read_cells(rig.console, &first, &bright, 1) == 0);
		CHECK(bright.background == ST_CONSOLE_COLOR_RGB_VALUE(9, 17, 33));
		close_rig(&rig);
	}
}

static void
test_scrollback_termtest_reset(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_history_rig(&rig, (enum st_cterm_encoding)encoding, 2000);
		CHECK(st_cterm_resize(rig.terminal, 80, 25) == 0);
		for (unsigned line = 0; line < 200; ++line) {
			char text[32];
			int  size = snprintf(text, sizeof(text), "Test %03u\r\n", line);
			CHECK(size > 0 && (size_t)size < sizeof(text));
			feed(&rig, text, (size_t)size);
		}
		struct st_console_cell *before = NULL;
		uint32_t                columns;
		size_t                  rows;
		CHECK(st_cterm_copy_history(rig.terminal, &before, &columns, &rows) == 0);
		CHECK(columns == 80 && rows == 201);
		int filled   = rig.terminal->backfilled;
		int start    = rig.terminal->backstart;
		int position = rig.terminal->backpos;
		/* termtest.js sends RIS after main(), then clears the display and
		 * prints the summary. RIS itself must leave every history byte and
		 * ring coordinate unchanged. The following clear sees the blank reset page. */
		feed(&rig, "\033c", 2);
		CHECK(rig.terminal->backfilled == filled);
		CHECK(rig.terminal->backstart == start && rig.terminal->backpos == position);
		for (int row = 0; row < filled; ++row) {
			struct st_console_cell saved[80];
			CHECK(st_cterm_copy_scrollback_rows(rig.terminal, saved, 80, 1, row, 1, 0) == 1);
			CHECK(memcmp(saved, before + row * columns, sizeof(saved)) == 0);
		}
		feed(&rig, "\033[2J", 4);
		for (unsigned line = 0; line < 100; ++line) {
			char text[32];
			int  size = snprintf(text, sizeof(text), "Summary %03u\r\n", line);
			CHECK(size > 0 && (size_t)size < sizeof(text));
			feed(&rig, text, (size_t)size);
		}
		struct st_console_cell *after = NULL;
		CHECK(st_cterm_copy_history(rig.terminal, &after, &columns, &rows) == 0);
		CHECK(rows == (size_t)filled + 101);
		CHECK(memcmp(after, before, (size_t)filled * columns * sizeof(*before)) == 0);
		for (unsigned line = 0; line < 100; ++line) {
			char text[32];
			int  size = snprintf(text, sizeof(text), "Summary %03u", line);
			CHECK(size > 0 && (size_t)size < sizeof(text));
			for (int col = 0; col < size; ++col)
				CHECK(after[((size_t)filled + line) * columns + (size_t)col].glyph
				      == (unsigned char)text[col]);
		}
		free(after);
		free(before);
		close_rig(&rig);
	}
}

static void
test_scrollback_odd_width(void)
{
	struct rig rig;
	open_history_rig(&rig, ST_CTERM_ENCODING_UTF8, 32);
	CHECK(st_cterm_resize(rig.terminal, 80, 4) == 0);
	feed(&rig, "\033[1;52HABC\033[1;80HZ\033[2J", 22);
	CHECK(st_cterm_resize(rig.terminal, 53, 4) == 0);
	feed(&rig, "\033[1;53HN\033[2J", 12);
	CHECK(st_cterm_resize(rig.terminal, 132, 4) == 0);
	struct st_console_cell cells[132];
	CHECK(st_cterm_copy_scrollback_rows(rig.terminal, cells, 132, 1, 0, 1, 0) == 1);
	CHECK(cells[51].glyph == 'A' && cells[52].glyph == 'B' && cells[53].glyph == 'C');
	CHECK(cells[79].glyph == 'Z');
	CHECK(st_cterm_copy_scrollback_rows(rig.terminal, cells, 132, 1, 4, 1, 0) == 1);
	CHECK(cells[52].glyph == 'N' && cells[53].glyph == 0);
	CHECK(rig.terminal->backfilled == 8);
	close_rig(&rig);
}

static void
test_scrollback_partial_geometry(void)
{
	struct rig rig;
	open_history_rig(&rig, ST_CTERM_ENCODING_CODEPAGE, 4);
	CHECK(st_cterm_resize(rig.terminal, 80, 4) == 0);
	static const char wide[] = "W\033[4;1H\n";
	feed(&rig, wide, sizeof(wide) - 1);
	CHECK(st_cterm_resize(rig.terminal, 53, 4) == 0);
	struct st_pixel_buffer *strip;
	CHECK(st_pixel_buffer_create(&strip, 424, 18, true) == 0);
	for (size_t i = 0; i < 424 * 18; ++i) {
		strip->primary[i]   = ST_PIXEL_COLOR_RGB_TAG | (uint32_t)(1 + i / 424);
		strip->alternate[i] = ST_PIXEL_COLOR_RGB_TAG | (uint32_t)(20 + i / 424);
	}
	CHECK(cterm_history_append_pixels(rig.terminal, strip, 16) == 0);
	st_pixel_buffer_destroy(strip);
	CHECK(rig.terminal->backpartial_rows == 2 && cterm_history_rows(rig.terminal) == 3);
	struct st_console_config invalid = {.columns = 132,
	    .rows                                    = 4,
	    .cell_width                              = 8,
	    .cell_height                             = 16,
	    .pixel_width                             = 1};
	CHECK(cterm_reconfigure_console(rig.terminal, &invalid) != 0);
	CHECK(rig.terminal->backpartial_rows == 2 && cterm_history_rows(rig.terminal) == 3);
	CHECK(st_cterm_resize(rig.terminal, 132, 4) == 0);
	CHECK(!rig.terminal->backpartial_rows && cterm_history_rows(rig.terminal) == 3);
	struct st_history_row row = {0};
	CHECK(st_cterm_history_row(rig.terminal, 0, &row) == 0 && row.geometry.columns == 80);
	CHECK(row.cells[0].glyph == 'W');
	CHECK(!row.graphics && row.pixels == NULL);
	st_history_row_clear(&row);
	for (size_t i = 0; i < 2; ++i) {
		CHECK(st_cterm_history_row(rig.terminal, i + 1, &row) == 0 && row.geometry.columns == 53);
		CHECK(row.pixels && row.pixels->width == 424 && row.pixels->height == 16);
		for (unsigned y = 0; y < 16; ++y) {
			unsigned scan = (unsigned)i * 16 + y;
			CHECK(row.pixels->primary[y * 424]
			      == (ST_PIXEL_COLOR_RGB_TAG | (scan < 14 ? 0 : scan - 13)));
			CHECK(row.pixels->alternate[y * 424]
			      == (ST_PIXEL_COLOR_RGB_TAG | (scan < 14 ? 0 : scan + 6)));
		}
		st_history_row_clear(&row);
	}
	close_rig(&rig);
}

static void
test_scrollback_pixel_flag(void)
{
	struct rig rig;
	open_history_rig(&rig, ST_CTERM_ENCODING_CODEPAGE, 4);
	static const char text[] = "text\r\nmixed";
	feed(&rig, text, sizeof(text) - 1);
	uint32_t colour = ST_CONSOLE_COLOR_RGB_VALUE(1, 2, 3);
	CHECK(st_console_set_pixel(rig.console, 159, 31, colour) == 0);
	for (unsigned pass = 0; pass < 3; ++pass) {
		struct st_history_row row = {0};
		CHECK(st_cterm_history_row(rig.terminal, 0, &row) == 0);
		CHECK(row.cells[0].glyph == 't' && !row.graphics && !row.pixels);
		st_history_row_clear(&row);
		CHECK(st_cterm_history_row(rig.terminal, 1, &row) == 0);
		CHECK(row.cells[0].glyph == 'm' && (row.cells[19].flags & ST_CONSOLE_CELL_PIXEL_GRAPHICS));
		CHECK(row.graphics && row.pixels && row.pixels->width == 160 && row.pixels->height == 16);
		CHECK(row.pixels->primary[159 + 15 * 160] == colour
		      && row.pixels->alternate[159 + 15 * 160] == colour);
		st_history_row_clear(&row);
		if (pass == 0)
			CHECK(cterm_history_archive_strip(rig.terminal, &(struct st_console_rect) {0, 0, 160, 32},
				  16)
			      == 0);
		else if (pass == 1)
			feed(&rig, "\033[2J", 4);
	}
	close_rig(&rig);
}

static void
test_blank_page_history(void)
{
	struct rig rig;
	open_history_rig(&rig, ST_CTERM_ENCODING_CODEPAGE, 2);
	feed(&rig, "\033[2J", 4);
	CHECK(rig.terminal->backfilled == 0);
	/* An ordinary line feed still contributes a blank row. */
	feed(&rig, "\033[4;1H\n", 7);
	CHECK(rig.terminal->backfilled == 1);
	/* A single pixel on a page of spaces requires the full page archive. */
	uint32_t colour = ST_CONSOLE_COLOR_RGB_VALUE(3, 2, 1);
	CHECK(st_console_set_pixel(rig.console, 159, 63, colour) == 0);
	feed(&rig, "\f", 1);
	CHECK(rig.terminal->backfilled == 2);
	struct st_history_row row = {0};
	CHECK(st_cterm_history_row(rig.terminal, 1, &row) == 0 && row.pixels);
	CHECK(row.pixels->primary[159 + 15 * 160] == colour);
	st_history_row_clear(&row);
	/* A mode change decides on the whole page even with a two-row ring. */
	struct cterm_history_page page = {0};
	CHECK(cterm_history_prepare_page(rig.terminal, &page) == 0 && page.count == 0);
	cterm_history_finish_page(rig.terminal, &page, true);
	feed(&rig, "X", 1);
	page = (struct cterm_history_page) {0};
	CHECK(cterm_history_prepare_page(rig.terminal, &page) == 0 && page.count == 2);
	CHECK(page.rows[0].cells[0].glyph == ' ' && page.rows[1].cells[0].glyph == ' ');
	cterm_history_finish_page(rig.terminal, &page, true);
	/* The semantic space can have any glyph index in a downloaded font. */
	static const uint8_t bitmap[] = {0x80, 0};
	static const struct st_console_font_mapping mapping[] = {{0, 1}, {' ', 1}, {'X', 0}};
	const struct st_console_font font = {
		.bitmap = bitmap, .bitmap_size = sizeof(bitmap), .width = 8, .height = 1,
		.glyph_count = 2, .row_stride = 1, .glyph_stride = 1,
		.mapping = mapping, .mapping_count = sizeof(mapping) / sizeof(mapping[0]),
	};
	const struct st_console_rect grid = {0, 0, 20, 4};
	struct st_console_cell cell = {.glyph = 1};
	CHECK(st_console_register_static_font(rig.console, &font, &cell.font) == 0);
	cell.glyph_font = cell.font;
	CHECK(st_console_fill(rig.console, &grid, &cell) == 0);
	page = (struct cterm_history_page) {0};
	CHECK(cterm_history_prepare_page(rig.terminal, &page) == 0 && page.count == 0);
	cterm_history_finish_page(rig.terminal, &page, true);
	close_rig(&rig);
}

static void
test_scrollback_read_failure(void)
{
	struct rig rig;
	open_rig(&rig, ST_CTERM_ENCODING_CODEPAGE);
	static const char text[] = "A\r\nB\r\nC\r\nD\r\nE\r\nF\r\nG\r\nH\r\nI";
	feed(&rig, text, sizeof(text) - 1);
	struct st_console_cell before[80];
	CHECK(rig.terminal->backfilled == 4);
	CHECK(st_cterm_copy_scrollback_rows(rig.terminal, before, 20, 4, 0, 4, 0) == 4);
	struct st_console_cell after[80];
	int start    = rig.terminal->backstart;
	int position = rig.terminal->backpos;
	CHECK(position != 0);
	/* The local reset API preserves the same ring state as wire RIS. */
	CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
	CHECK(rig.terminal->backfilled == 4);
	CHECK(rig.terminal->backstart == start && rig.terminal->backpos == position);
	CHECK(st_cterm_copy_scrollback_rows(rig.terminal, after, 20, 4, 0, 4, 0) == 4);
	CHECK(memcmp(before, after, sizeof(before)) == 0);
	/* Simulate a console geometry change before CTerm's resize reaches it. */
	CHECK(st_console_resize(rig.console, 20, 1) == 0);
	rig.terminal->top_margin = 2;
	cterm_scrollup(rig.terminal);
	CHECK(rig.terminal->backfilled == 4);
	CHECK(rig.terminal->backstart == start);
	CHECK(rig.terminal->backpos == position);
	CHECK(st_cterm_copy_scrollback_rows(rig.terminal, after, 20, 4, 0, 4, 0) == 4);
	CHECK(memcmp(before, after, sizeof(before)) == 0);
	CHECK(st_cterm_finish(rig.terminal) == IO_ERROR_OUT_OF_RANGE);
	close_rig(&rig);
}

static void
expect_text(struct rig *rig, uint32_t x, uint32_t y, const char *expected)
{
	struct st_console_cell       cell;
	const struct st_console_rect area = {x, y, 1, 1};
	char                         text[32];
	size_t                       size;
	CHECK(st_console_read_cells(rig->console, &area, &cell, 1) == 0);
	CHECK(
	    st_console_font_glyph_text(rig->console, cell.glyph_font, cell.glyph, text, sizeof(text), &size) == 0);
	CHECK(size == strlen(expected) && memcmp(text, expected, size) == 0);
}

static void
test_echo_decoders(void)
{
	struct rig rig;
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	feed(&rig, "\033[12l", 5);
	/* A local and a host scalar can both be incomplete at the same time. */
	feed(&rig, "\xc3", 1);
	CHECK(st_cterm_echo_input(rig.terminal, (const uint8_t *)"\xe2\x82", 2) == 0);
	feed(&rig, "\xa9", 1);
	CHECK(st_cterm_echo_input(rig.terminal, (const uint8_t *)"\xac", 1) == 0);
	expect_text(&rig, 0, 0, "\xc3\xa9");
	expect_text(&rig, 1, 0, "\xe2\x82\xac");
	/* Cancel a partial local sequence while the host's next CSI is split. */
	CHECK(st_cterm_echo_input(rig.terminal, (const uint8_t *)"\033[", 2) == 0);
	feed(&rig, "\033[12h\033[12l\033[", 12);
	CHECK(st_cterm_echo_input(rig.terminal, (const uint8_t *)"J", 1) == 0);
	expect_text(&rig, 2, 0, "J");
	feed(&rig, "2;3HA", 5);
	expect_text(&rig, 2, 1, "A");
	close_rig(&rig);
}

static void
test_macro_retirement(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		static const char setup[] = "M\033[2$~\033[1$}S";
		feed(&rig, setup, sizeof(setup) - 1);
		/* Define the executing macro on the status subterminal. It hides
		 * its own display and creates a replacement before returning. */
		static const char macro[] =
		    "\033P0;0;1!z1B5B30247E4E1B5B32247E1B5B31247D541B5B30247D4F\033\\\033[0*z";
		for (size_t i = 0; i < sizeof(macro) - 1; ++i)
			feed(&rig, macro + i, 1);
		CHECK(st_cterm_finish(rig.terminal) == 0);
		CHECK(rig.terminal->retired_status == NULL);
		CHECK(rig.terminal->status_sub != NULL);
		expect_text(&rig, 0, 0, "M");
		expect_text(&rig, 1, 0, "N");
		expect_text(&rig, 2, 0, "O");
		expect_text(&rig, 0, 3, "T");
		close_rig(&rig);
	}
	struct rig rig;
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	/* A replay ending in ESC must leave its sequence open for wire input. */
	static const char partial[] = "\033P0;0;1!z1B\033\\\033[0*z[31mA";
	feed(&rig, partial, sizeof(partial) - 1);
	struct st_console_cell       cell;
	const struct st_console_rect first = {0, 0, 1, 1};
	CHECK(st_console_read_cells(rig.console, &first, &cell, 1) == 0);
	CHECK(cell.glyph == 'A' && cell.foreground == 17);
	/* Reset frees the definition being played; its copied input survives. */
	static const char reset[] = "\033P0;0;1!z1B6351\033\\\033[0*z";
	feed(&rig, reset, sizeof(reset) - 1);
	expect_text(&rig, 0, 0, "Q");
	close_rig(&rig);
}

/* The keycap fills the last two columns. An attached mark has no mapped
 * cluster glyph and revises it to the one-column fallback. */
static void
test_narrowing_at_bottom_margin(void)
{
	for (int deferred = 0; deferred <= 1; ++deferred) {
		struct rig rig;
		open_rig(&rig, ST_CTERM_ENCODING_UTF8);
		static const char setup[] = "TOP\033[2;1HSECOND\033[4;18HZAB\033[4;19H\033[1;31;44m";
		feed(&rig, setup, sizeof(setup) - 1);
		rig.terminal->last_column_flag = deferred ? CTERM_LCF_ENABLED : 0;
		static const char keycap[]     = "1\xef\xb8\x8f\xe2\x83\xa3";
		feed(&rig, keycap, sizeof(keycap) - 1);
		const uint32_t               row  = deferred ? 3 : 2;
		const struct st_console_rect tail = {17, row, 3, 1};
		struct st_console_cell       cells[3];
		CHECK(st_console_read_cells(rig.console, &tail, cells, 3) == 0);
		CHECK(cells[2].flags & ST_CONSOLE_CELL_CONTINUATION);
		feed(&rig, "\xcc\x81", 2);
		CHECK(st_console_read_cells(rig.console, &tail, cells, 3) == 0);
		CHECK(cells[0].glyph == 'Z' && cells[2].glyph == ' ');
		CHECK(!(cells[2].flags & ST_CONSOLE_CELL_CONTINUATION));
		CHECK(cells[2].flags & ST_CONSOLE_CELL_BRIGHT);
		CHECK(cells[2].foreground == cells[1].foreground && cells[2].background == cells[1].background);
		CHECK(rig.terminal->xpos == 20 && rig.terminal->ypos == (int)row + 1);
		CHECK(!(rig.terminal->last_column_flag & CTERM_LCF_SET));
		CHECK(rig.terminal->backfilled == (deferred ? 0 : 1));
		expect_text(&rig, 0, 0, deferred ? "T" : "S");
		feed(&rig, "X", 1);
		expect_text(&rig, 19, row, "X");
		close_rig(&rig);
	}
}

static void
test_graphemes_and_boundaries(void)
{
	struct result expected, actual;
	run(&expected, ST_CTERM_ENCODING_UTF8, "\xc3\xa9\033[2b", SIZE_MAX, false);
	run(&actual, ST_CTERM_ENCODING_UTF8, "e\xcc\x81\033[2b", SIZE_MAX, false);
	compare(&expected, &actual);
	struct rig rig;
	open_rig(&rig, ST_CTERM_ENCODING_CODEPAGE);
	feed(&rig, "e", 1);
	/* Another writer can update the same row while the cluster is open. */
	const struct st_console_rect neighbour = {1, 0, 1, 1};
	const struct st_console_cell marker    = {.glyph = 'M'};
	CHECK(st_console_write_cells(rig.console, &neighbour, &marker, 1) == 0);
	size_t consumed;
	CHECK(st_cterm_write_utf8(rig.terminal, "\xcc\x81", 2, &consumed) == 0 && consumed == 2);
	expect_text(&rig, 0, 0, "\xc3\xa9");
	expect_text(&rig, 1, 0, "M");
	CHECK(st_cterm_set_encoding(rig.terminal, ST_CTERM_ENCODING_UTF8, ST_CODEPAGE_CP437) == 0);
	feed(&rig, "\xc3", 1);
	CHECK(st_cterm_set_encoding(rig.terminal, ST_CTERM_ENCODING_CODEPAGE, ST_CODEPAGE_CP437) == 0);
	CHECK(rig.terminal->xpos == 3); /* One replacement for the truncated scalar. */
	feed(&rig, "\x82", 1);
	expect_text(&rig, 2, 0, "\xc3\xa9");
	CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
	CHECK(rig.terminal->last_text == NULL && rig.terminal->last_text_size == 0);
	close_rig(&rig);
	/* A missing wide glyph still occupies a pair and wraps as one unit. */
	run(&actual, ST_CTERM_ENCODING_UTF8, "\033[1;20H\xe4\xb8\x80", SIZE_MAX, false);
	CHECK(actual.state.x == 3 && actual.state.y == 2);
	CHECK((actual.cells[21].flags & ST_CONSOLE_CELL_CONTINUATION) != 0);
	/* The prefix overwrites A. Widening leaves a space in the new style. */
	run(&actual, ST_CTERM_ENCODING_UTF8, "\033[1;19HZA\033[1;20H\033[1;31;44m1\xef\xb8\x8f\xe2\x83\xa3",
	    SIZE_MAX, false);
	CHECK(actual.state.x == 3 && actual.state.y == 2);
	CHECK((actual.cells[21].flags & ST_CONSOLE_CELL_CONTINUATION) != 0);
	CHECK(actual.cells[18].glyph == 'Z' && actual.cells[19].glyph == ' ');
	CHECK(actual.cells[19].foreground == actual.cells[20].foreground);
	CHECK(actual.cells[19].background == actual.cells[20].background);
	CHECK(actual.cells[19].flags & ST_CONSOLE_CELL_BRIGHT);
	run(&actual, ST_CTERM_ENCODING_UTF8, "\xc3", SIZE_MAX, false);
	struct st_console_font base;
	CHECK(st_builtin_font_get(0, 8, 16, &base));
	CHECK(actual.cells[0].glyph_font == 0 && actual.cells[0].glyph == base.glyph_count + 1);
	CHECK(actual.state.x == 2 && actual.state.y == 1);
	/* Immediate wrapping can scroll the provisional drawable before a
	 * combining scalar arrives. Revision must follow that drawable. */
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	rig.terminal->last_column_flag = 0;
	static const char scroll[]     = "1\r\n2\r\n3\r\n4\033[4;20He";
	feed(&rig, scroll, sizeof(scroll) - 1);
	feed(&rig, "\xcc\x81", 2);
	expect_text(&rig, 0, 0, "2");
	expect_text(&rig, 19, 2, "\xc3\xa9");
	CHECK(rig.terminal->xpos == 1 && rig.terminal->ypos == 4);
	close_rig(&rig);
	/* Origin mode uses coordinates relative to both margin pairs. */
	run(&actual, ST_CTERM_ENCODING_UTF8, "\033[?69h\033[4;8s\033[?6h\033[1;1H12345Z", SIZE_MAX, false);
	CHECK(actual.cells[23].glyph == 'Z');
}

struct payload_hooks {
	size_t  calls;
	size_t  captured;
	size_t  protocol;
	uint8_t bytes[2304];
	size_t  size;
};

static int
reject_payload(void *context, uint32_t scalar, bool *consumed, char *replacement, size_t capacity, size_t *size)
{
	struct payload_hooks *hooks = context;
	(void)replacement;
	(void)capacity;
	++hooks->calls;
	*consumed = scalar == 'Q';
	*size     = 0;
	return 0;
}

static int
capture_payload(void *context, const char *text, size_t size, bool protocol)
{
	struct payload_hooks *hooks = context;
	CHECK(size <= sizeof(hooks->bytes) - hooks->size);
	memcpy(hooks->bytes + hooks->size, text, size);
	hooks->size += size;
	if (protocol)
		hooks->protocol += size;
	else
		hooks->captured += size;
	return 0;
}

static void
test_raw_payloads(void)
{
	struct rig           rig;
	struct payload_hooks hooks = {0};
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	rig.terminal->api_input_filter         = reject_payload;
	rig.terminal->api_input_filter_context = &hooks;
	rig.terminal->api_capture              = capture_payload;
	rig.terminal->api_capture_context      = &hooks;
	static const char intro[]              = "\033[=255;2{";
	uint8_t           payload[2048];
	for (size_t i = 0; i < sizeof(payload); ++i)
		payload[i] = (uint8_t)i;
	feed(&rig, intro, sizeof(intro) - 1);
	for (size_t i = 0; i < sizeof(payload); ++i)
		feed(&rig, payload + i, 1);
	CHECK(rig.terminal->font_size == 0);
	CHECK(memcmp(payload, rig.terminal->fontbuf, sizeof(payload)) == 0);
	static const char    macro[]    = "\033P0;0;1!z001B80FF\033\\";
	static const uint8_t expected[] = {0, 0x1b, 0x80, 0xff};
	feed(&rig, macro, sizeof(macro) - 1);
	CHECK(rig.terminal->macro_lens[0] == sizeof(expected));
	CHECK(memcmp(rig.terminal->macros[0], expected, sizeof(expected)) == 0);
	CHECK(hooks.calls == 2 && hooks.captured == 2);
	CHECK(hooks.protocol == sizeof(intro) + sizeof(payload) + sizeof(macro) - 4);
	CHECK(hooks.size == sizeof(intro) + sizeof(payload) + sizeof(macro) - 2);
	CHECK(memcmp(hooks.bytes, intro, sizeof(intro) - 1) == 0);
	CHECK(memcmp(hooks.bytes + sizeof(intro) - 1, payload, sizeof(payload)) == 0);
	CHECK(memcmp(hooks.bytes + sizeof(intro) - 1 + sizeof(payload), macro, sizeof(macro) - 1) == 0);
	feed(&rig, "QZ", 2);
	CHECK(hooks.calls == 4 && hooks.captured == 3);
	expect_text(&rig, 0, 0, "Z");
	close_rig(&rig);
}

static void
test_resize_pending_utf8(void)
{
	static const char *const scalars[] = {
	    "\xc3\xa9",
	    "\xe2\x94\x80",
	    "\xf0\x9d\x84\x9e",
	};
	for (size_t index = 0; index < sizeof(scalars) / sizeof(scalars[0]); ++index) {
		size_t length = strlen(scalars[index]);
		for (size_t split = 1; split < length; ++split) {
			for (unsigned status = 0; status < 2; ++status) {
				struct rig           rig;
				struct payload_hooks captured = {0};
				open_rig(&rig, ST_CTERM_ENCODING_UTF8);
				if (status != 0)
					feed(&rig, "\033[2$~\033[1$}", 10);
				rig.terminal->api_capture         = capture_payload;
				rig.terminal->api_capture_context = &captured;
				feed(&rig, scalars[index], split);
				CHECK(captured.size == 0);
				CHECK(st_cterm_resize(rig.terminal, 24, 5) == 0);
				CHECK(captured.size == 0);
				feed(&rig, scalars[index] + split, length - split);
				CHECK(st_cterm_finish(rig.terminal) == 0);
				CHECK(captured.size == length && captured.protocol == 0);
				CHECK(memcmp(captured.bytes, scalars[index], length) == 0);
				close_rig(&rig);
			}
		}
	}
}

static int
fail_protocol_capture(void *context, const char *bytes, size_t size, bool protocol)
{
	(void)context;
	(void)bytes;
	(void)size;
	return protocol ? IO_ERROR_IO : 0;
}

static void
test_shutdown_and_errors(void)
{
	struct rig rig;
	size_t     consumed = 99;
	CHECK(st_cterm_write(NULL, "x", 1, &consumed) == IO_ERROR_INVALID_ARGUMENT && consumed == 0);
	consumed = 99;
	CHECK(st_cterm_write_utf8(NULL, "x", 1, &consumed) == IO_ERROR_INVALID_ARGUMENT && consumed == 0);
	uint32_t glyph = UINT32_MAX;
	CHECK(st_console_font_lookup_decode_error(NULL, &glyph) == IO_ERROR_INVALID_ARGUMENT);
	CHECK(glyph == UINT32_MAX);
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	rig.terminal->api_capture = fail_protocol_capture;
	CHECK(st_cterm_write(rig.terminal, "\033[31mZ", 6, &consumed) == IO_ERROR_IO && consumed == 2);
	rig.terminal->api_capture = NULL;
	feed(&rig, "31mZ", 4);
	expect_text(&rig, 0, 0, "Z");
	close_rig(&rig);
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	static const char status[] = "\033[2$~\033[1$}\xc3";
	feed(&rig, status, sizeof(status) - 1);
	CHECK(st_cterm_finish(rig.terminal) == 0);
	CHECK(rig.terminal->status_sub->xpos == 2);
	close_rig(&rig);
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		CHECK(st_console_resize(rig.console, 1, 1) == 0);
		CHECK(st_cterm_write(rig.terminal, "x", 1, &consumed) != 0 && consumed == 1);
		close_rig(&rig);
	}
}

static int
replace_status(void *context, uint32_t scalar, bool *consumed, char *replacement, size_t capacity, size_t *size)
{
	static const char text[] = "\033[0$~N\033[2$~\033[1$}Y\033[0$}O";
	(void)context;
	*consumed = scalar == 'X';
	*size     = 0;
	if (*consumed) {
		CHECK(sizeof(text) - 1 <= capacity);
		memcpy(replacement, text, sizeof(text) - 1);
		*size = sizeof(text) - 1;
	}
	return 0;
}

static void
test_reentrant_replacement(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		static const char setup[] = "M\033[2$~\033[1$}S";
		feed(&rig, setup, sizeof(setup) - 1);
		rig.terminal->api_input_filter = replace_status;
		feed(&rig, "X", 1);
		CHECK(rig.terminal->retired_status == NULL);
		expect_text(&rig, 0, 0, "M");
		expect_text(&rig, 1, 0, "N");
		expect_text(&rig, 2, 0, "O");
		expect_text(&rig, 0, 3, "Y");
		close_rig(&rig);
	}
}

static void
test_shared_text_rendition(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		const char setup[] = "\033[2$~\033[31m\033[2 qM\033[1$}\033[32m\033[?25lS\033[0$}";
		feed(&rig, setup, sizeof(setup) - 1);
		CHECK(st_console_set_position(rig.console, 5, 3) == 0);
		CHECK(st_console_set_cursor(rig.console, false, ST_CONSOLE_CURSOR_BAR) == 0);
		CHECK(st_console_set_style(rig.console, &(struct st_console_style) {0}) == 0);
		feed(&rig, "N", 1);
		struct st_console_cell cells[2], status;
		CHECK(st_console_read_cells(rig.console, &(struct st_console_rect) {0, 0, 2, 1}, cells, 2) == 0);
		CHECK(st_console_read_cells(rig.console, &(struct st_console_rect) {0, 3, 1, 1}, &status, 1) == 0);
		CHECK(cells[0].glyph == 'M' && cells[1].glyph == 'N' && status.glyph == 'S');
		CHECK(cells[0].foreground == cells[1].foreground && cells[1].foreground != status.foreground);
		struct st_console_style style;
		CHECK(st_console_get_style(rig.console, &style) == 0 && style.foreground == cells[1].foreground);
		struct st_console_custom_cursor cursor;
		CHECK(st_console_get_custom_cursor(rig.console, &cursor) == 0 && cursor.visible && !cursor.blink
		      && cursor.start == 0 && cursor.end == cursor.range - 1);
		uint32_t x, y;
		CHECK(st_console_get_position(rig.console, &x, &y) == 0 && x == 2 && y == 0);
		close_rig(&rig);
	}
}

/* A plain-text run keeps going while another console user changes its
 * rendition, cursor and window. Both cached and newly selected banks matter. */
static void
test_interrupted_plain_text(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		const char setup[] = "\033[1;31;44mAB";
		feed(&rig, setup, sizeof(setup) - 1);
		struct st_console_style expected;
		CHECK(st_console_get_style(rig.console, &expected) == 0);
		CHECK(expected.foreground != expected.background && (expected.flags & ST_CONSOLE_CELL_BRIGHT));
		const struct st_console_style other = {.flags = ST_CONSOLE_CELL_REVERSE, .hyperlink = 123};
		CHECK(st_console_set_style(rig.console, &other) == 0);
		CHECK(st_console_set_cursor(rig.console, false, ST_CONSOLE_CURSOR_BAR) == 0);
		feed(&rig, "C", 1);
		struct st_console_style restored;
		CHECK(st_console_get_style(rig.console, &restored) == 0);
		CHECK(restored.font == expected.font && restored.flags == expected.flags
		      && restored.foreground == expected.foreground && restored.background == expected.background
		      && restored.hyperlink == expected.hyperlink);
		struct st_console_custom_cursor cursor;
		CHECK(st_console_get_custom_cursor(rig.console, &cursor) == 0 && cursor.visible);
		CHECK(st_console_set_window(rig.console, &(struct st_console_rect) {8, 2, 4, 1}) == 0);
		unsigned selector = 1;
		while (selector < 256
		       && (!rig.terminal->screen.font_valid[selector]
			   || rig.terminal->screen.font_identifiers[selector] == expected.font))
			++selector;
		CHECK(selector < 256);
		rig.terminal->screen.selectors[2] = selector;
		uint32_t flags;
		CHECK(st_console_get_video_flags(rig.console, &flags) == 0);
		CHECK(st_console_set_video_flags(rig.console, flags | ST_CONSOLE_VIDEO_ALT_CHARS) == 0);
		feed(&rig, "DE", 2);
		struct st_console_cell cells[3];
		CHECK(st_console_read_cells(rig.console, &(struct st_console_rect) {2, 0, 3, 1}, cells, 3) == 0);
		CHECK(cells[0].glyph == 'C' && cells[0].font == expected.font);
		for (unsigned i = 0; i < 3; ++i) {
			CHECK(cells[i].flags == expected.flags && cells[i].foreground == expected.foreground
			      && cells[i].background == expected.background
			      && cells[i].hyperlink == expected.hyperlink);
			if (i != 0)
				CHECK(cells[i].font == rig.terminal->screen.font_identifiers[selector]);
		}
		uint32_t x, y;
		CHECK(st_console_get_position(rig.console, &x, &y) == 0 && x == 5 && y == 0);
		close_rig(&rig);
	}
}

static void
test_font_selection(void)
{
	for (int encoding = ST_CTERM_ENCODING_UTF8; encoding <= ST_CTERM_ENCODING_CODEPAGE; ++encoding) {
		struct rig rig;
		open_rig(&rig, (enum st_cterm_encoding)encoding);
		unsigned selector = 1;
		while (selector < 256 && !rig.terminal->screen.font_valid[selector])
			++selector;
		CHECK(selector < 256);
		char sequence[32];
		int  size = snprintf(sequence, sizeof(sequence), "\033[0;%u D", selector);
		CHECK(size > 0 && (size_t)size < sizeof(sequence));
		feed(&rig, sequence, (size_t)size);
		if (encoding == ST_CTERM_ENCODING_UTF8)
			feed(&rig, "\xc3\xa9", 2);
		else
			feed(&rig, "\x82", 1);
		struct st_console_cell       cell;
		const struct st_console_rect first = {0, 0, 1, 1};
		CHECK(st_console_read_cells(rig.console, &first, &cell, 1) == 0);
		CHECK(cell.font == rig.terminal->screen.font_identifiers[selector]);
		close_rig(&rig);
	}
}

struct diagnostics {
	unsigned                count;
	enum st_cterm_log_level level;
	char                    text[8192];
};

static void
diagnostic(void *context, enum st_cterm_log_level level, const char *message)
{
	struct diagnostics *log = context;
	++log->count;
	log->level  = level;
	size_t used = strlen(log->text);
	CHECK(snprintf(log->text + used, sizeof(log->text) - used, "%s\n", message) > 0);
}

static void
test_diagnostics(void)
{
	struct rig         rig;
	struct diagnostics log = {0};
	open_rig(&rig, ST_CTERM_ENCODING_UTF8);
	st_cterm_destroy(&rig.terminal);
	const struct st_cterm_config config = {
	    .console            = rig.console,
	    .fonts              = rig.fonts,
	    .emulation          = ST_CTERM_ANSI_BBS,
	    .encoding           = ST_CTERM_ENCODING_UTF8,
	    .codepage           = ST_CODEPAGE_CP437,
	    .quiet              = true,
	    .log_level          = ST_CTERM_LOG_DEBUG,
	    .diagnostic         = diagnostic,
	    .diagnostic_context = &log,
	};
	CHECK(st_cterm_create(&rig.terminal, &config) == 0);
	/* Newsletter padding split at every byte must retain the NBSP glyph.
	 * The trailing non-joiner must also preserve a supported emoji variation. */
	static const char padding[] =
	    "\xc2\xa0\xe2\x80\x8c\xe2\x80\x8c"
	    "\xe2\x9d\xa4\xef\xb8\x8f\xe2\x80\x8c";
	for (size_t i = 0; i < sizeof(padding) - 1; ++i)
		feed(&rig, padding + i, 1);
	CHECK(st_cterm_finish(rig.terminal) == 0 && log.count == 0);
	CHECK(rig.terminal->xpos == 4 && rig.terminal->ypos == 1);
	const struct st_console_rect first = {0, 0, 3, 1};
	struct st_console_cell       cells[3];
	CHECK(st_console_read_cells(rig.console, &first, cells, 3) == 0);
	CHECK(cells[0].glyph == 255 && !(cells[0].flags & ST_CONSOLE_CELL_CONTINUATION));
	CHECK(cells[1].glyph == cells[2].glyph && (cells[2].flags & ST_CONSOLE_CELL_CONTINUATION));
	/* An unsuccessful retry reports the original unmodified cluster. */
	feed(&rig, "\xf4\x8f\xbf\xbf\xe2\x80\x8c", 7);
	CHECK(st_cterm_finish(rig.terminal) == 0 && log.count == 1);
	CHECK(strstr(log.text, "U+10FFFF U+200C") != NULL);
	log = (struct diagnostics) {0};
	CHECK(st_cterm_reset_terminal(rig.terminal) == 0);
	/* A mapped glyph may deliberately have the same index as .noglyph.
	 * A font-zero match is also a real glyph, not a missing one. */
	struct st_console_font               font;
	const struct st_console_font_mapping mapping[] = {
	    {.codepoint = 'A', .glyph = 0}
        };
	uint16_t identifier;
	CHECK(st_builtin_font_get(0, 8, 16, &font));
	font.mapping        = mapping;
	font.mapping_count  = 1;
	font.fallback_glyph = 0;
	CHECK(st_console_register_static_font(rig.console, &font, &identifier) == 0);
	rig.terminal->screen.font_identifiers[48] = identifier;
	rig.terminal->screen.font_valid[48]       = true;
	feed(&rig, "\033[0;48 DAB", sizeof("\033[0;48 DAB") - 1);
	CHECK(st_cterm_finish(rig.terminal) == 0 && log.count == 0);
	const char missing[] = "\xf4\x8f\xbf\xbf\xcc\x81"; /* U+10FFFF + U+0301 */
	for (size_t i = 0; i < sizeof(missing) - 1; ++i)
		feed(&rig, missing + i, 1);
	CHECK(log.count == 0); /* provisional clusters do not create records */
	CHECK(st_cterm_finish(rig.terminal) == 0);
	CHECK(log.count == 1 && log.level == ST_CTERM_LOG_DEBUG);
	CHECK(strstr(log.text, "Missing glyph (.noglyph)") != NULL);
	CHECK(strstr(log.text, "U+10FFFF U+0301") != NULL);
	CHECK(strstr(log.text, "column=3 row=1") != NULL);
	log = (struct diagnostics) {0};
	/* Status subterminals route diagnostics to their parent's callback. */
	feed(&rig, "\033[2$~\033[1$}", sizeof("\033[2$~\033[1$}") - 1);
	feed(&rig, missing, sizeof(missing) - 1);
	feed(&rig, "\033[0$}", sizeof("\033[0$}") - 1);
	CHECK(log.count == 1 && strstr(log.text, "row=4") != NULL);
	log = (struct diagnostics) {0};
	feed(&rig, "\033[12345;67~", sizeof("\033[12345;67~") - 1);
	CHECK(log.level == ST_CTERM_LOG_WARNING);
	CHECK(strstr(log.text, "Unsupported sequence: ESC [12345;67~") != NULL);
	feed(&rig, "\033[1?m", sizeof("\033[1?m") - 1);
	CHECK(strstr(log.text, "Invalid sequence") != NULL);
	feed(&rig, "\033[0;99*r", sizeof("\033[0;99*r") - 1);
	CHECK(strstr(log.text, "Invalid DECSCS parameters: ESC [0;99*r") != NULL);
	feed(&rig, "\033[=999;1{", sizeof("\033[=999;1{") - 1);
	CHECK(strstr(log.text, "Invalid font slot") != NULL);
	char oversized[256];
	memset(oversized, ';', sizeof(oversized));
	memcpy(oversized, "\033[", 2);
	oversized[sizeof(oversized) - 1] = 'm';
	feed(&rig, oversized, sizeof(oversized));
	CHECK(strstr(log.text, "Invalid sequence parameters (limit exceeded)") != NULL);
	feed(&rig, "\xff", 1);
	CHECK(strstr(log.text, "Invalid UTF-8 input") != NULL);
	log                         = (struct diagnostics) {0};
	rig.terminal->api_log_level = ST_CTERM_LOG_ERROR;
	feed(&rig, missing, sizeof(missing) - 1);
	feed(&rig, "\033[12345~", sizeof("\033[12345~") - 1);
	CHECK(st_cterm_finish(rig.terminal) == 0 && log.count == 0);
	cterm_render_record_error(rig.terminal, IO_ERROR_OUT_OF_MEMORY);
	CHECK(log.count == 1 && log.level == ST_CTERM_LOG_ERROR);
	CHECK(cterm_render_take_error(rig.terminal) == IO_ERROR_OUT_OF_MEMORY);
	rig.terminal->api_diagnostic = NULL;
	cterm_render_record_error(rig.terminal, IO_ERROR_IO);
	CHECK(log.count == 1);
	CHECK(cterm_render_take_error(rig.terminal) == IO_ERROR_IO);
	close_rig(&rig);
}

int
st_cterm_text_test_main(void)
{
	test_region_wrap_modes();
	test_default_tabstops();
	test_tabstop_insertion();
	test_diagnostics();
	test_codepages();
	test_scrollback_text();
	test_scrollback_clears();
	test_scrollback_resets();
	test_scrollback_termtest_reset();
	test_scrollback_odd_width();
	test_scrollback_pixel_flag();
	test_blank_page_history();
	test_scrollback_partial_geometry();
	test_scrollback_read_failure();
	test_cursor_and_blink_background();
	test_mapped_palette_policy();
	test_emulations();
	test_echo_decoders();
	test_macro_retirement();
	test_graphemes_and_boundaries();
	test_narrowing_at_bottom_margin();
	test_raw_payloads();
	test_resize_pending_utf8();
	test_shutdown_and_errors();
	test_reentrant_replacement();
	test_font_selection();
	test_shared_text_rendition();
	test_interrupted_plain_text();

	static const struct {
		const char *codepage;
		const char *utf8;
		bool        status_line;
	} fixtures[] = {
	    {"\033]0;\x82",                                                    "\033]0;\xc3\xa9",                      false},
	    {"\033P0;0;1!z4D1B5B32247E1B5B31247D821B5B30247D4E\033\\\033[0*z",
	     "\033P0;0;1!z4D1B5B32247E1B5B31247DC3A91B5B30247D4E\033\\\033[0*z",                                       true },
	    {"A\x82\033[3b",                                                   "A\xc3\xa9\033[3b",                     false},
	    {"M\033[2$~\033[1$}\x82\033[0$}N",                                 "M\033[2$~\033[1$}\xc3\xa9\033[0$}N",   true },
	    {"M\033[2$~\033[1$}\x82\033[0$~N\033[2$~\033[1$}T\033[0$}O",
	     "M\033[2$~\033[1$}\xc3\xa9\033[0$~N\033[2$~\033[1$}T\033[0$}O",                                           true },
	    {"1234567890123456789\x82Z\033[6n",                                "1234567890123456789\xc3\xa9Z\033[6n",  false},
	    {"\033[2;3r\033[3;1Habc\n\x82\nXYZ",                               "\033[2;3r\033[3;1Habc\n\xc3\xa9\nXYZ", false},
	    {"\033[31m\x82\033[44mQ\bX\rY\nZ",                                 "\033[31m\xc3\xa9\033[44mQ\bX\rY\nZ",   false},
	};

	for (size_t fixture = 0; fixture < sizeof(fixtures) / sizeof(fixtures[0]); ++fixture) {
		struct result expected;
		struct result actual;

		run(&expected, ST_CTERM_ENCODING_CODEPAGE, fixtures[fixture].codepage,
		    strlen(fixtures[fixture].codepage), fixtures[fixture].status_line);
		run(&actual, ST_CTERM_ENCODING_CODEPAGE, fixtures[fixture].codepage, SIZE_MAX,
		    fixtures[fixture].status_line);
		compare(&expected, &actual);
		run(&actual, ST_CTERM_ENCODING_UTF8, fixtures[fixture].utf8, SIZE_MAX,
		    fixtures[fixture].status_line);
		compare(&expected, &actual);
		for (size_t split = 0; split <= strlen(fixtures[fixture].codepage); ++split) {
			run(&actual, ST_CTERM_ENCODING_CODEPAGE, fixtures[fixture].codepage, split,
			    fixtures[fixture].status_line);
			compare(&expected, &actual);
		}
		for (size_t split = 0; split <= strlen(fixtures[fixture].utf8); ++split) {
			run(&actual, ST_CTERM_ENCODING_UTF8, fixtures[fixture].utf8, split,
			    fixtures[fixture].status_line);
			compare(&expected, &actual);
		}
	}
	return EXIT_SUCCESS;
}
