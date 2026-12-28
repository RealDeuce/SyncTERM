/* Focused policy tests for the minimal connected-session loop. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cterm.h"
#include "cterm_apc.h"
#include "io_error.h"
#include "st_controller.h"
#include "st_pixels.h"
#include "st_rip154.h"
#include "st_term.h"
#include "st_threads.h"
#include "st_time.h"

#define CHECK(expression)                                                                                \
	do {                                                                                             \
		if (!(expression)) {                                                                     \
			fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return EXIT_FAILURE;                                                             \
		}                                                                                        \
	} while (0)

static int
test_paste_preparation(void)
{
	static const char input[]     = "A\nB\r\n\x1b[201~\xc3\xa9";
	static const char plain[]     = "A\rB\r\x1b[201~\xc3\xa9";
	static const char bracketed[] = "\x1b[200~A\rB\r\xc3\xa9\x1b[201~";
	char             *prepared    = NULL;
	size_t            size        = 0;

	CHECK(st_term_prepare_paste(&prepared, &size, input, sizeof(input) - 1, false) == 0);
	CHECK(size == sizeof(plain) - 1 && memcmp(prepared, plain, size) == 0);
	free(prepared);
	prepared = NULL;
	CHECK(st_term_prepare_paste(&prepared, &size, input, sizeof(input) - 1, true) == 0);
	CHECK(size == sizeof(bracketed) - 1 && memcmp(prepared, bracketed, size) == 0);
	free(prepared);
	return 0;
}

#if !SYNCTERM_PLATFORM_WINDOWS
static bool
screen_contains(st_console_t *console, const char *wanted, bool diagnose)
{
	const struct st_console_rect area = {0, 0, 40, 4};
	struct st_console_cell       cells[160];
	char                         text[161];

	if (st_console_read_cells(console, &area, cells, 40) != 0)
		return false;
	for (size_t i = 0; i < 160; ++i) {
		char   glyph[8];
		size_t size;

		text[i] =
		    st_console_font_glyph_text(console, cells[i].glyph_font, cells[i].glyph, glyph, sizeof(glyph),
			&size) == 0
		            && size == 1 && glyph[0] != '\0'
		        ? glyph[0]
		        : ' ';
	}
	text[160] = '\0';
	if (diagnose && strstr(text, wanted) == NULL)
		fprintf(stderr, "terminal contents: [%s]\n", text);
	return strstr(text, wanted) != NULL;
}

struct ooii_observed {
	bool    text;
	bool    wire_command;
	uint8_t marker_end;
};

static int
ooii_text_observed(void *context, uint32_t scalar, bool *consumed, char *replacement, size_t capacity,
    size_t *replacement_size)
{
	struct ooii_observed *observed = context;
	(void)replacement;
	(void)capacity;
	if (scalar == 'S')
		observed->text = true;
	*consumed         = false;
	*replacement_size = 0;
	return 0;
}

static int
ooii_wire_observed(void *context, const uint8_t *bytes, size_t size)
{
	struct ooii_observed *observed = context;
	if (memchr(bytes, observed->marker_end, size) != NULL)
		observed->wire_command = true;
	return 0;
}

static int
test_ooii_session(enum st_cterm_encoding encoding, bool suppress)
{
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config geometry = {.columns = 80, .rows = 25, .cell_width = 8, .cell_height = 16};
	st_console_t                  *console  = NULL;
	st_font_catalog_t             *fonts    = NULL;
	st_connection_t               *connection = NULL;
	st_term_session_t             *session    = NULL;
	struct st_profile              profile;
	enum st_term_disposition       disposition;
	bool                           finished = false;
	struct ooii_observed           observed = {.marker_end = encoding == ST_CTERM_ENCODING_UTF8 ? 0xbd : 0xab};
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	snprintf(profile.address, sizeof(profile.address), "sh term-fixture.sh ooii %s %s",
	    suppress ? "suppress" : "normal", encoding == ST_CTERM_ENCODING_UTF8 ? "utf8" : "cp437");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console              = console,
	    .connection           = connection,
	    .fonts                = fonts,
	    .encoding             = encoding,
	    .codepage             = ST_CODEPAGE_CP437,
	    .hide_status          = true,
	    .suppress_responses   = suppress,
	    .input_filter         = ooii_text_observed,
	    .input_filter_context = &observed,
	    .wire_capture         = ooii_wire_observed,
	    .capture_context      = &observed,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	st_term_session_set_ooii_mode(session, 1);
	for (unsigned i = 0; i < 100 && !screen_contains(console, "Supply Room", false); ++i)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && !finished);
	CHECK(screen_contains(console, "Supply Room", true));
	CHECK(st_term_session_ooii_mode(session) == 3);
	CHECK(observed.text && observed.wire_command);
	if (!suppress)
		CHECK(screen_contains(console, "af327c", true));
	CHECK(st_term_session_send_text(session, "U", 1) == 0);
	for (unsigned i = 0; i < 100 && !finished; ++i)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
	CHECK(finished && st_term_session_ooii_mode(session) == 0);
	struct st_console_cell       cells[80 * 25];
	const struct st_console_rect area = {0, 0, 80, 25};
	char                         text[80 * 25 + 1];
	CHECK(st_console_read_cells(console, &area, cells, 80) == 0);
	for (size_t i = 0; i < 80 * 25; ++i) {
		char   glyph[8];
		size_t size;
		text[i] =
		    st_console_font_glyph_text(console, cells[i].glyph_font, cells[i].glyph, glyph, sizeof(glyph),
			&size) == 0
		            && size == 1
		        ? glyph[0]
		        : ' ';
	}
	text[80 * 25] = 0;
	CHECK(strstr(text, "55AFTER") != NULL);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static unsigned controller_polls;

static bool
count_controller_poll(struct st_port_sample *sample)
{
	(void)sample;
	++controller_polls;
	return false;
}

static int
test_controller_demand(void)
{
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config geometry = {.columns = 40, .rows = 4, .cell_width = 8, .cell_height = 16};
	st_console_t *console = NULL;
	st_font_catalog_t *fonts = NULL;
	st_connection_t *connection = NULL;
	st_term_session_t *session = NULL;
	struct st_profile profile;
	enum st_term_disposition disposition;
	bool finished;
	struct st_controllers *hub = st_controllers_create(NULL, count_controller_poll);
	CHECK(hub != NULL);
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	strcpy(profile.address, "sh term-fixture.sh responses");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {.console = console, .connection = connection, .fonts = fonts,
	    .controllers = hub, .encoding = ST_CTERM_ENCODING_UTF8, .suppress_responses = true};
	CHECK(st_term_session_create(&session, &config) == 0);
	st_cterm_t *term = st_term_session_cterm(session);
	size_t used;
	const char *commands[] = {"text\x1b[<0c\x1b[=6$p", "\x1b[=6h", "\x1b[=6l", "\x1b[=6h", "\033c"};
	const bool polling[] = {false, true, false, true, false};
	CHECK(controller_polls == 0);
	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
		CHECK(st_cterm_write(term, commands[i], strlen(commands[i]), &used) == 0 && used == strlen(commands[i]));
		unsigned before = controller_polls;
		CHECK(i != 0 || before == 0);
		CHECK(st_term_session_service(session, &disposition, &finished) == 0 && !finished);
		CHECK((controller_polls != before) == polling[i]);
	}
	st_term_session_set_controller_hook(session, true);
	unsigned before = controller_polls;
	CHECK(st_term_session_service(session, &disposition, &finished) == 0 && !finished);
	CHECK(controller_polls > before);
	st_term_session_set_controller_hook(session, false);
	before = controller_polls;
	CHECK(st_term_session_service(session, &disposition, &finished) == 0 && !finished);
	CHECK(controller_polls == before);
	st_term_session_set_controller_menu(session, true);
	CHECK(st_term_session_service(session, &disposition, &finished) == 0 && !finished);
	CHECK(controller_polls > before && st_term_session_local_start(session));
	st_term_session_set_suspended(session, true);
	CHECK(!st_term_session_local_start(session));
	st_term_session_set_suspended(session, false);
	/* Ignore a held Start while resampling controls on return. */
	CHECK(!st_term_session_local_start(session));
	CHECK(st_term_session_service(session, &disposition, &finished) == 0 && !finished);
	CHECK(st_term_session_local_start(session));
	before = controller_polls;
	CHECK(st_cterm_write(term, "\x1b[=6h", 5, &used) == 0 && used == 5);
	CHECK(controller_polls > before && !st_term_session_local_start(session));
	CHECK(st_cterm_write(term, "\x1b[=6l", 5, &used) == 0 && used == 5);
	CHECK(st_term_session_local_start(session));
	st_term_session_set_controller_menu(session, false);
	CHECK(!st_term_session_local_start(session));
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_controllers_destroy(hub);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
test_response_policy(void)
{
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config geometry = {.columns = 40, .rows = 4, .cell_width = 8, .cell_height = 16};
	for (unsigned suppress = 0; suppress < 2; ++suppress) {
		st_console_t            *console    = NULL;
		st_font_catalog_t       *fonts      = NULL;
		st_connection_t         *connection = NULL;
		st_term_session_t       *session    = NULL;
		struct st_profile        profile;
		enum st_term_disposition disposition;
		bool                     finished;
		CHECK(st_console_create(&console, &display, &geometry) == 0);
		CHECK(st_font_catalog_create(&fonts, console) == 0);
		st_profile_init(&profile);
		profile.connection_type = ST_CONNECTION_SHELL;
		strcpy(profile.address, "sh term-fixture.sh responses");
		CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
		const struct st_term_config config = {
		    .console            = console,
		    .connection         = connection,
		    .fonts              = fonts,
		    .encoding           = ST_CTERM_ENCODING_UTF8,
		    .hide_status        = true,
		    .suppress_responses = suppress != 0,
		};
		CHECK(st_term_session_create(&session, &config) == 0);
		for (unsigned attempt = 0; attempt < 100 && !screen_contains(console, "READY", false); ++attempt)
			CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
		CHECK(screen_contains(console, "READY", true));
		size_t consumed;
		CHECK(
		    st_cterm_write(st_term_session_cterm(session), "\x1b[5n", 4, &consumed) == 0 && consumed == 4);
		CHECK(st_term_session_send_text(session, "U", 1) == 0);
		for (unsigned attempt = 0;
		    attempt < 100 && !screen_contains(console, suppress ? "55" : "1b", false); ++attempt)
			CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
		CHECK(screen_contains(console, suppress ? "55" : "1b", true));
		st_term_session_destroy(&session);
		CHECK(st_connection_close(connection) == 0);
		st_profile_dispose(&profile);
		st_font_catalog_destroy(fonts);
		st_console_destroy(console);
	}
	return 0;
}

static int
test_shell_apc(void)
{
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config geometry   = {.columns = 40, .rows = 4, .cell_width = 8, .cell_height = 16};
	st_console_t                  *console    = NULL;
	st_font_catalog_t             *fonts      = NULL;
	st_connection_t               *connection = NULL;
	st_term_session_t             *session    = NULL;
	struct st_profile              profile;
	enum st_term_disposition       disposition;
	bool                           finished = false;

	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	strcpy(profile.address, "sh term-fixture.sh apc");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console             = console,
	    .connection          = connection,
	    .fonts               = fonts,
	    .screen_mode         = ST_SCREEN_MODE_80X25,
	    .encoding            = ST_CTERM_ENCODING_UTF8,
	    .codepage            = ST_CODEPAGE_CP437,
	    .hide_status         = true,
	    .apc_directory       = ST_TERM_APC_TEST_DIRECTORY,
	    .application_version = "X",
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	for (unsigned attempt = 0; attempt < 500 && !screen_contains(console, "READY", false); ++attempt)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && !finished);
	CHECK(screen_contains(console, "1b5f53796e635445524d3a5645523b581b5c", true));
	CHECK(screen_contains(console, "READY", true));
	/* White-box completion setup: an observed running channel has just
	 * stopped. No incoming data remains to trigger another parser write.
	 * The suspended session must nevertheless poll and send its report. */
	st_cterm_t *terminal     = st_term_session_cterm(session);
	terminal->apc->notify[2] = terminal->apc->was_running[2] = true;
	st_term_session_set_suspended(session, true);
	CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && !finished);
	CHECK(!terminal->apc->notify[2]);
	st_term_session_set_suspended(session, false);
	for (unsigned attempt = 0; attempt < 500 && !finished; ++attempt)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
	CHECK(finished && disposition == ST_TERM_RETURN_TO_PICKER);
	CHECK(screen_contains(console, "1b5b3d373b323b306e", true));
	/* An already-closed peer must not turn a due notification into a
	 * send error, even if the owner pumps again during disconnect UI. */
	CHECK(!st_connection_is_connected(connection));
	terminal->apc->notify[2] = terminal->apc->was_running[2] = true;
	CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && finished);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
test_prestel_keyboard_session(void)
{
	const struct st_console_display_config display  = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         geometry = {
	    .columns     = 40,
	    .rows        = 4,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	st_console_t            *console    = NULL;
	st_font_catalog_t       *fonts      = NULL;
	st_connection_t         *connection = NULL;
	st_term_session_t       *session    = NULL;
	struct st_profile        profile;
	enum st_term_disposition disposition;
	bool                     finished = false;

	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.encoding        = ST_CODEPAGE_PRESTEL;
	strcpy(profile.address, "sh term-fixture.sh prestel");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console     = console,
	    .connection  = connection,
	    .fonts       = fonts,
	    .screen_mode = ST_SCREEN_MODE_PRESTEL,
	    .encoding    = ST_CTERM_ENCODING_CODEPAGE,
	    .codepage    = ST_CODEPAGE_PRESTEL,
	    .hide_status = true,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	const uint8_t concealed[] = {0x1b, 'X', 'A'};
	size_t        consumed;
	CHECK(st_cterm_write(st_term_session_cterm(session), concealed, sizeof(concealed), &consumed) == 0
	      && consumed == sizeof(concealed));
	for (unsigned attempt = 0; attempt < 500 && !screen_contains(console, "READY", false); ++attempt)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && !finished);
	CHECK(screen_contains(console, "READY", true));
	const struct st_console_event events[] = {
	    {.type = ST_CONSOLE_EVENT_TEXT,            .data.text.codepoint = '#'           },
	    {.type = ST_CONSOLE_EVENT_TEXT,            .data.text.codepoint = '_'           },
	    {.type = ST_CONSOLE_EVENT_TEXT,            .data.text.codepoint = '`'           },
	    {.type = ST_CONSOLE_EVENT_KEY_CODE,        .data.key.code = '\r'                },
	    {.type        = ST_CONSOLE_EVENT_KEY_CODE,
	     .data.key = {.code = '\r', .modifiers = ST_CONSOLE_MODIFIER_CONTROL}           },
	    {.type        = ST_CONSOLE_EVENT_KEY_CODE,
	     .data.key = {.code = ST_CONSOLE_KEY_F1, .modifiers = ST_CONSOLE_MODIFIER_SHIFT}},
	    {.type = ST_CONSOLE_EVENT_KEY_CODE,        .data.key.code = ST_CONSOLE_KEY_F3   },
	};
	for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); ++i)
		CHECK(st_console_post_event(console, &events[i]) == 0);
	for (unsigned attempt = 0; attempt < 500 && !finished; ++attempt)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
	CHECK(finished && disposition == ST_TERM_RETURN_TO_PICKER);
	CHECK(screen_contains(console, "5f60235f0d91", true));
	const struct st_console_rect concealed_cell = {1, 0, 1, 1};
	struct st_console_cell       cell;
	CHECK(st_console_read_cells(console, &concealed_cell, &cell, 1) == 0);
	CHECK((cell.flags & (ST_CONSOLE_CELL_CONCEAL | ST_CONSOLE_CELL_REVEAL))
	      == (ST_CONSOLE_CELL_CONCEAL | ST_CONSOLE_CELL_REVEAL));
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
test_wire_filter(void *context, uint8_t byte, bool *consumed, uint8_t *replacement, size_t capacity,
    size_t *replacement_size)
{
	(void)context;
	*consumed         = byte == 'A' || byte == '#' || byte == 'Z';
	*replacement_size = 0;
	if (byte == 'A') {
		if (capacity < 1)
			return IO_ERROR_OUT_OF_RANGE;
		replacement[0]    = 'C';
		*replacement_size = 1;
	}
	else if (byte == '#') {
		static const uint8_t colour[] = "\x1b[31m";

		if (capacity < sizeof(colour) - 1)
			return IO_ERROR_OUT_OF_RANGE;
		memcpy(replacement, colour, sizeof(colour) - 1);
		*replacement_size = sizeof(colour) - 1;
	}
	return 0;
}

struct wire_capture {
	uint8_t bytes[256];
	size_t  size;
};

static int
capture_wire(void *context, const uint8_t *bytes, size_t size)
{
	struct wire_capture *capture = context;
	CHECK(size <= sizeof(capture->bytes) - capture->size);
	memcpy(capture->bytes + capture->size, bytes, size);
	capture->size += size;
	return 0;
}

struct transfer_handoff {
	st_transfer_t     *worker;
	st_term_session_t *session;
	st_connection_t   *connection;
	unsigned           starts;
	bool               aborting;
};

static ssize_t
transfer_write(void *context, const void *data, size_t size, int64_t timeout)
{
	return st_connection_send(context, data, size, timeout);
}

static int
claim_transfer(void *context, uint8_t byte, bool *consumed, uint8_t *replacement, size_t capacity, size_t *size)
{
	struct transfer_handoff *h = context;
	(void)replacement;
	(void)capacity;
	*consumed = byte == '~';
	*size     = 0;
	if (byte != '~')
		return 0;
	struct st_transfer_config config = {.protocol = ST_TRANSFER_ZMODEM,
	    .directory                                = ".",
	    .send                                     = transfer_write,
	    .send_context                             = h->connection};
	CHECK(st_transfer_create(&h->worker, &config) == 0);
	CHECK(st_term_session_begin_transfer(h->session, h->worker) == 0);
	st_term_session_set_suspended(h->session, true);
	CHECK(st_transfer_launch(h->worker) == 0);
	if (h->aborting)
		CHECK(st_transfer_request_abort(h->worker));
	++h->starts;
	return 0;
}

static int
test_transfer_handoff(bool aborting)
{
	static const char expected[] =
	    "BEFORE~**\030B0800000000022d\r\nOOBETWEEN~**\030B0800000000022d\r\nOOAFTER";
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config geometry = {.columns = 40, .rows = 4, .cell_width = 8, .cell_height = 16};
	st_console_t                  *console  = NULL;
	st_font_catalog_t             *fonts    = NULL;
	struct st_profile              profile;
	struct transfer_handoff        handoff  = {.aborting = aborting};
	struct wire_capture            captured = {0};
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	strcpy(profile.address, "sh term-fixture.sh transfer");
	CHECK(st_term_connect_profile(&handoff.connection, &profile, console, NULL, NULL) == 0);
	CHECK(st_connection_set_binary_mode(handoff.connection, false) == 0);
	const struct st_term_config config = {.console = console,
	    .connection                                = handoff.connection,
	    .fonts                                     = fonts,
	    .encoding                                  = ST_CTERM_ENCODING_UTF8,
	    .hide_status                               = true,
	    .wire_filter                               = claim_transfer,
	    .wire_filter_context                       = &handoff,
	    .wire_capture                              = capture_wire,
	    .capture_context                           = &captured};
	CHECK(st_term_session_create(&handoff.session, &config) == 0);
	/* This case tests handoff within one buffered read, including discard
	 * of its suffix on cancellation. A shell printf can use several writes. */
	struct st_deadline    deadline;
	int64_t               remaining;
	const struct timespec delay = {.tv_nsec = 1000000L};
	CHECK(st_deadline_start(&deadline, 5000) == 0);
	while (st_connection_pending_raw(handoff.connection) < sizeof(expected) - 1) {
		CHECK(st_deadline_remaining_ms(&deadline, &remaining) == 0 && remaining != 0);
		CHECK(st_connection_is_connected(handoff.connection));
		(void)st_thread_sleep(&delay, NULL);
	}
	enum st_term_disposition disposition;
	bool                     finished      = false;
	bool                     peer_released = false;
	CHECK(st_deadline_start(&deadline, 5000) == 0);
	while (!finished) {
		CHECK(st_deadline_remaining_ms(&deadline, &remaining) == 0);
		if (remaining == 0)
			break;
		CHECK(st_term_session_pump(handoff.session, &disposition, &finished) == 0);
		if (handoff.worker != NULL && st_transfer_done(handoff.worker)) {
			CHECK(st_transfer_result(handoff.worker) == (aborting ? IO_ERROR_CANCELLED : 0));
			CHECK(st_term_session_end_transfer(handoff.session) == 0);
			if (!aborting) {
				uint8_t     peeked[128];
				size_t      available;
				const char *suffix =
				    handoff.starts == 1 ? "BETWEEN~**\030B0800000000022d\r\nOOAFTER" : "AFTER";
				CHECK(st_term_session_claim_wire(handoff.session, &handoff) == 0);
				CHECK(st_term_session_wire_available(handoff.session, &handoff, &available) == 0);
				CHECK(available == strlen(suffix));
				CHECK(st_term_session_read_wire(handoff.session, &handoff, peeked, sizeof(peeked),
					  false)
				      == (ssize_t)available);
				CHECK(memcmp(peeked, suffix, available) == 0);
				CHECK(st_term_session_release_wire(handoff.session, &handoff));
			}
			CHECK(!st_connection_binary_mode(handoff.connection));
			st_transfer_destroy(&handoff.worker);
			st_term_session_set_suspended(handoff.session, false);
		}
		if (!peer_released && handoff.worker == NULL && handoff.starts == (aborting ? 1U : 2U)) {
			CHECK(st_connection_send(handoff.connection, "!", 1, 1000) == 1);
			peer_released = true;
		}
		(void)st_thread_sleep(&delay, NULL);
	}
	if (!finished || handoff.starts != (aborting ? 1U : 2U) || handoff.worker != NULL)
		fprintf(stderr, "transfer handoff: abort=%d finished=%d starts=%u worker_active=%d captured=%zu\n",
		    aborting, finished, handoff.starts, handoff.worker != NULL, captured.size);
	CHECK(finished && handoff.starts == (aborting ? 1U : 2U) && handoff.worker == NULL);
	CHECK(screen_contains(console, aborting ? "BEFORE" : "BEFOREBETWEENAFTER", true));
	CHECK(captured.size == sizeof(expected) - 1 && memcmp(captured.bytes, expected, captured.size) == 0);
	st_term_session_destroy(&handoff.session);
	CHECK(st_connection_close(handoff.connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
test_wire_capture(enum st_cterm_encoding encoding, bool rip)
{
	const struct st_console_display_config display  = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         geometry = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	static const uint8_t     expected[] = "A#XZ\033[32m\x80\xff\x00\xef\xbf\xbd\xc3";
	struct wire_capture      captured   = {0};
	struct st_profile        profile;
	st_console_t            *console    = NULL;
	st_connection_t         *connection = NULL;
	st_font_catalog_t       *fonts      = NULL;
	st_term_session_t       *session    = NULL;
	enum st_term_disposition disposition;
	bool                     finished = false;

	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.encoding = encoding == ST_CTERM_ENCODING_UTF8 ? ST_PROFILE_ENCODING_UTF8 : ST_CODEPAGE_CP437;
	strcpy(profile.address, "sh term-fixture.sh capture");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console       = console,
	    .connection    = connection,
	    .fonts         = fonts,
	    .screen_mode   = ST_SCREEN_MODE_80X25,
	    .encoding      = encoding,
	    .graphics_mode = rip ? ST_GRAPHICS_RIP_1 : ST_GRAPHICS_NONE,
	    .codepage      = ST_CODEPAGE_CP437,
	    .hide_status   = true,
	    /* Replacements and drops must never change the captured wire. */
	    .wire_filter     = rip ? test_wire_filter : NULL,
	    .wire_capture    = capture_wire,
	    .capture_context = &captured,
	    /* Exercise both bulk input and byte-at-a-time presentation. */
	    .throttle_supported = rip,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	for (size_t attempt = 0; attempt < 100 && !finished; ++attempt)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
	CHECK(finished);
	CHECK(
	    captured.size == sizeof(expected) - 1 && memcmp(captured.bytes, expected, sizeof(expected) - 1) == 0);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
check_musicomm_ownership(st_term_session_t *session, st_connection_t *connection)
{
	const struct st_console_event keys[] = {
	    {.type = ST_CONSOLE_EVENT_TEXT,          .data.text.codepoint = 0x1f600   },
	    {.type = ST_CONSOLE_EVENT_CODEPAGE_BYTE, .data.codepage_byte = 0          },
	    {.type = ST_CONSOLE_EVENT_KEY_CODE,      .data.key.code = 'x'             },
	    {.type = ST_CONSOLE_EVENT_PHYSICAL_KEY,  .data.physical_key.pressed = true},
	    {.type = ST_CONSOLE_EVENT_DOORWAY_KEY,   .data.doorway_key.scan_code = 1  }
        };
	CHECK(st_term_session_reserve_transfer(session, true) == 0);
	CHECK(st_term_session_start_musicomm(session) == IO_ERROR_BUSY);
	CHECK(st_term_session_set_graphics_mode(session, ST_GRAPHICS_DDOFX_20) == IO_ERROR_BUSY);
	CHECK(st_term_session_reserve_transfer(session, false) == 0);
	CHECK(st_term_session_claim_wire(session, keys) == 0);
	CHECK(st_term_session_start_musicomm(session) == IO_ERROR_BUSY);
	CHECK(st_term_session_set_graphics_mode(session, ST_GRAPHICS_DDOFX_20) == IO_ERROR_BUSY);
	CHECK(st_term_session_release_wire(session, keys));
	CHECK(st_term_session_graphics_mode(session) == ST_GRAPHICS_NONE);
	CHECK(st_term_session_set_graphics_mode(session, ST_GRAPHICS_TURBO56K) == IO_ERROR_NOT_SUPPORTED);
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
		bool original = i % 2 != 0;
		CHECK(st_connection_set_binary_mode(connection, original) == 0);
		CHECK(st_term_session_start_musicomm(session) == 0 && st_connection_binary_mode(connection));
		CHECK(st_term_session_claim_wire(session, keys) == IO_ERROR_BUSY);
		CHECK(st_term_session_reserve_transfer(session, true) == IO_ERROR_BUSY);
		CHECK(st_term_session_reserve_rip_transfer(session) == IO_ERROR_BUSY);
		bool handled;
		CHECK(st_term_session_send_key(session, &keys[i], &handled) == 0 && handled);
		CHECK(st_term_session_musicomm_state(session) == ST_MUSICOMM_END_DRAIN);
		CHECK((i % 2 ? st_term_session_reset_display(session) : st_term_session_finish_display(session))
		      == 0);
		CHECK(st_term_session_musicomm_state(session) == ST_MUSICOMM_OFF);
		CHECK(st_connection_binary_mode(connection) == original);
	}
	return 0;
}

static int
test_shell_wire_filter(void)
{
	const struct st_console_display_config display = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config console_config = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	struct wire_capture      captured = {0};
	struct st_profile        profile;
	st_console_t            *console    = NULL;
	st_connection_t         *connection = NULL;
	st_font_catalog_t       *fonts      = NULL;
	st_term_session_t       *session    = NULL;
	struct st_console_rect   row        = {0, 0, 3, 1};
	struct st_console_cell   cells[3];
	enum st_term_disposition disposition;
	bool                     finished;
	bool                     found = false;
	char                     text[8];
	size_t                   required;

	CHECK(st_console_create(&console, &display, &console_config) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.screen_mode     = ST_SCREEN_MODE_80X25;
	strcpy(profile.address, "printf 'A#XZ'; sleep 1");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console         = console,
	    .connection      = connection,
	    .fonts           = fonts,
	    .screen_mode     = ST_SCREEN_MODE_80X25,
	    .encoding        = ST_CTERM_ENCODING_UTF8,
	    .codepage        = ST_CODEPAGE_CP437,
	    .font_selector   = 0,
	    .hide_status     = true,
	    .wire_filter     = test_wire_filter,
	    .wire_capture    = capture_wire,
	    .capture_context = &captured,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	for (size_t attempt = 0; attempt < 100 && !found; ++attempt) {
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
		CHECK(st_console_read_cells(console, &row, cells, 3) == 0);
		found = st_console_font_glyph_text(console, cells[0].glyph_font, cells[0].glyph, text,
			    sizeof(text), &required)
		            == 0
		        && required == 1 && text[0] == 'C'
		        && st_console_font_glyph_text(console, cells[1].glyph_font, cells[1].glyph, text,
			       sizeof(text), &required)
		               == 0
		        && required == 1 && text[0] == 'X';
	}
	CHECK(found);
	CHECK(captured.size == 4 && memcmp(captured.bytes, "A#XZ", 4) == 0);
	CHECK(cells[1].foreground == 17);
	CHECK(
	    st_console_font_glyph_text(console, cells[2].glyph_font, cells[2].glyph, text, sizeof(text), &required)
	    == 0);
	CHECK(required == 1 && text[0] == ' ');
	CHECK(check_musicomm_ownership(session, connection) == 0);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

struct speed_response {
	uint8_t bytes[64];
	size_t  size;
};

static void
capture_speed_response(void *context, enum st_cterm_output_origin origin, const uint8_t *bytes, size_t size)
{
	struct speed_response *response = context;

	if (origin == ST_CTERM_OUTPUT_RESPONSE && size <= sizeof(response->bytes) - response->size) {
		memcpy(response->bytes + response->size, bytes, size);
		response->size += size;
	}
}

static int
check_speed_reply(st_cterm_t *terminal, unsigned code)
{
	static const char          query[]       = "\x1bP$q*r\x1b\\";
	struct speed_response      response      = {0};
	st_cterm_output_callback_t saved_output  = terminal->api_output;
	void                      *saved_context = terminal->api_output_context;
	char                       expected[32];
	size_t                     consumed;
	int                        length = snprintf(expected, sizeof(expected), "\x1bP1$r;%u*r\x1b\\", code);

	CHECK(length > 0 && (size_t)length < sizeof(expected));
	terminal->api_output         = capture_speed_response;
	terminal->api_output_context = &response;
	for (size_t i = 0; i < sizeof(query) - 1; ++i) {
		CHECK(st_cterm_write(terminal, query + i, 1, &consumed) == 0);
		CHECK(consumed == 1);
	}
	terminal->api_output         = saved_output;
	terminal->api_output_context = saved_context;
	CHECK(response.size == (size_t)length);
	CHECK(memcmp(response.bytes, expected, response.size) == 0);
	return 0;
}

static int
test_remote_speed_transition(enum st_cterm_encoding encoding, bool close_early)
{
	const struct st_console_display_config display  = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         geometry = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	st_console_t         *console    = NULL;
	st_connection_t      *connection = NULL;
	st_font_catalog_t    *fonts      = NULL;
	st_term_session_t    *session    = NULL;
	struct st_profile     profile;
	struct speed_response response = {0};
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.screen_mode     = ST_SCREEN_MODE_80X25;
	/* One write contains both speed changes and termtest's thirty NULs. */
	int command_size = snprintf(profile.address, sizeof(profile.address),
	    "printf '\\33[;1*r%%030d\\33[*r\\33[6n'|tr 0 '\\0'%s", close_early ? "" : "; sleep 3");
	CHECK(command_size > 0 && (size_t)command_size < sizeof(profile.address));
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console            = console,
	    .connection         = connection,
	    .fonts              = fonts,
	    .screen_mode        = ST_SCREEN_MODE_80X25,
	    .encoding           = encoding,
	    .codepage           = ST_CODEPAGE_CP437,
	    .hide_status        = true,
	    .throttle_supported = true,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	st_cterm_t *terminal         = st_term_session_cterm(session);
	terminal->api_output         = capture_speed_response;
	terminal->api_output_context = &response;
	uint64_t start, now;
	CHECK(st_time_monotonic_ms(&start) == 0);
	do {
		enum st_term_disposition disposition;
		bool                     finished;
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
		CHECK(!finished || (close_early && response.size != 0));
		CHECK(st_time_monotonic_ms(&now) == 0);
	} while (response.size == 0 && now - start < 5000);
	CHECK(response.size != 0 && now - start >= 800);
	CHECK(st_term_session_throttle_speed(session) == 0);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
count_test_key(void *context, const struct st_console_event *event, struct st_term_event_result *result)
{
	result->consumed = event->type == ST_CONSOLE_EVENT_KEY_CODE && event->data.key.code == 'K';
	if (result->consumed)
		++*(unsigned *)context;
	return 0;
}

static int
test_shell_throttle(enum st_cterm_encoding encoding)
{
	const struct st_console_display_config display = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config console_config = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	struct st_profile        profile;
	st_console_t            *console    = NULL;
	st_connection_t         *connection = NULL;
	st_font_catalog_t       *fonts      = NULL;
	st_term_session_t       *session    = NULL;
	struct st_console_rect   row        = {0, 0, 4, 1};
	struct st_console_cell   cells[4];
	enum st_term_disposition disposition;
	bool                     finished;
	bool                     first    = false;
	bool                     complete = false;

	CHECK(st_console_create(&console, &display, &console_config) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.screen_mode     = ST_SCREEN_MODE_80X25;
	profile.bps_rate        = 300;
	strcpy(profile.address, "sleep 1; printf ABCD; read line");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	unsigned              keys   = 0;
	struct st_term_config config = {
	    .event_hook           = count_test_key,
	    .event_hook_context   = &keys,
	    .console              = console,
	    .connection           = connection,
	    .fonts                = fonts,
	    .screen_mode          = ST_SCREEN_MODE_80X25,
	    .encoding             = encoding,
	    .codepage             = ST_CODEPAGE_CP437,
	    .hide_status          = true,
	    .throttle_supported   = true,
	    .initial_throttle_bps = profile.bps_rate,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	CHECK(st_term_session_throttle_speed(session) == 300);
	st_cterm_t *terminal = st_term_session_cterm(session);
	CHECK(check_speed_reply(terminal, 1) == 0);
	CHECK(st_cterm_reset_terminal(terminal) == 0);
	CHECK(check_speed_reply(terminal, 1) == 0);
	/* A burst arriving after a long idle wait gets one initial byte at
	 * 300 bps. The time spent waiting for input earns no catch-up burst. */
	uint64_t start, now;
	CHECK(st_time_monotonic_ms(&start) == 0);
	do {
		CHECK(st_term_session_service(session, &disposition, &finished) == 0 && !finished);
		CHECK(st_console_read_cells(console, &row, cells, 4) == 0);
		first = cells[0].glyph == 'A';
		if (!first)
			CHECK(st_term_session_wait(session, 1000) == 0);
		CHECK(st_time_monotonic_ms(&now) == 0);
	} while (!first && now - start < 3000);
	CHECK(first && cells[1].glyph != 'B');
	st_term_session_set_throttle_speed(session, 0);
	CHECK(st_term_session_throttle_speed(session) == 0);
	CHECK(check_speed_reply(terminal, 0) == 0);
	for (size_t attempt = 0; attempt < 100 && !complete; ++attempt) {
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
		CHECK(st_console_read_cells(console, &row, cells, 4) == 0);
		complete = cells[0].glyph == 'A' && cells[1].glyph == 'B' && cells[2].glyph == 'C'
		           && cells[3].glyph == 'D';
	}
	CHECK(complete);
	/* The peer is silent. Each posted event must be dispatched without
	 * paying a network receive timeout first. Measure a batch to allow
	 * scheduler jitter on individual calls. */
	uint64_t start_ns, end_ns;
	CHECK(st_time_monotonic_ns(&start_ns) == 0);
	for (unsigned n = 0; n < 12; ++n) {
		const struct st_console_event event = {.type = ST_CONSOLE_EVENT_KEY_CODE, .data.key.code = 'K'};
		CHECK(st_console_post_event(console, &event) == 0);
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && !finished);
		CHECK(keys == n + 1 && !st_console_events_pending(console));
	}
	CHECK(st_time_monotonic_ns(&end_ns) == 0);
	fprintf(stderr, "12 ready console events on a silent connection: %.3f ms\n",
	    (double)(end_ns - start_ns) / 1000000.0);
	CHECK(end_ns - start_ns < UINT64_C(180000000));

	static const uint32_t speeds[] = {
	    0,
	    300,
	    600,
	    1200,
	    2400,
	    4800,
	    9600,
	    19200,
	    38400,
	    57600,
	    76800,
	    115200,
	};
	for (size_t code = 0; code < sizeof(speeds) / sizeof(speeds[0]); ++code) {
		st_term_session_set_throttle_speed(session, speeds[code]);
		CHECK(check_speed_reply(terminal, (unsigned)code) == 0);
	}
	st_term_session_set_throttle_speed(session, UINT32_MAX);
	CHECK(check_speed_reply(terminal, 0) == 0);
	size_t            consumed;
	static const char set_speed[] = "\x1b[;2*r";
	CHECK(st_cterm_write(terminal, set_speed, sizeof(set_speed) - 1, &consumed) == 0
	      && consumed == sizeof(set_speed) - 1);
	CHECK(st_term_session_throttle_speed(session) == 600);
	CHECK(check_speed_reply(terminal, 2) == 0);
	static const char invalid[] = "\x1b[2;1*r\x1b[;12*r";
	CHECK(st_cterm_write(terminal, invalid, sizeof(invalid) - 1, &consumed) == 0
	      && consumed == sizeof(invalid) - 1);
	CHECK(st_term_session_throttle_speed(session) == 600);
	CHECK(check_speed_reply(terminal, 2) == 0);
	static const char status_display[] = "\x1b[2$~\x1b[1$}";
	CHECK(st_cterm_write(terminal, status_display, sizeof(status_display) - 1, &consumed) == 0
	      && consumed == sizeof(status_display) - 1);
	CHECK(check_speed_reply(terminal, 2) == 0);
	static const char status_speed[] = "\x1b[;3*r\x1b[0$}";
	CHECK(st_cterm_write(terminal, status_speed, sizeof(status_speed) - 1, &consumed) == 0
	      && consumed == sizeof(status_speed) - 1);
	CHECK(st_term_session_throttle_speed(session) == 1200);
	CHECK(check_speed_reply(terminal, 3) == 0);
	st_term_session_destroy(&session);
	/* Connections without emulated throttling must report their effective
	 * speed even when the profile or peer requests emulation. */
	config.throttle_supported = false;
	CHECK(st_term_session_create(&session, &config) == 0);
	terminal = st_term_session_cterm(session);
	CHECK(check_speed_reply(terminal, 0) == 0);
	CHECK(st_cterm_write(terminal, set_speed, sizeof(set_speed) - 1, &consumed) == 0
	      && consumed == sizeof(set_speed) - 1);
	CHECK(st_term_session_throttle_speed(session) == 0);
	CHECK(check_speed_reply(terminal, 0) == 0);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

struct utf8_resize {
	st_console_t *console;
	bool          posted;
};

static int
resize_between_utf8_bytes(void *context, uint8_t byte, bool *consumed, uint8_t *replacement, size_t capacity,
    size_t *replacement_size)
{
	struct utf8_resize *resize = context;
	(void)replacement;
	(void)capacity;
	*consumed         = false;
	*replacement_size = 0;
	if (byte == 0xc3 && !resize->posted) {
		const struct st_console_event event = {
		    .type        = ST_CONSOLE_EVENT_RESIZE,
		    .data.resize = {.columns = 90, .rows = 30},
		};
		int status     = st_console_post_event(resize->console, &event);
		resize->posted = status == 0;
		return status;
	}
	return 0;
}

static int
test_shell_utf8_boundary(void)
{
	const struct st_console_display_config display = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config console_config = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	struct st_profile        profile;
	st_console_t            *console    = NULL;
	st_connection_t         *connection = NULL;
	st_font_catalog_t       *fonts      = NULL;
	st_term_session_t       *session    = NULL;
	struct st_console_rect   range      = {6, 0, 5, 1};
	struct st_console_cell   cells[5];
	enum st_term_disposition disposition;
	bool                     finished;
	uint32_t                 columns;
	uint32_t                 rows;
	char                     text[8];
	size_t                   required;
	bool                     found = false;
	int                      status;

	CHECK(st_console_create(&console, &display, &console_config) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.screen_mode     = ST_SCREEN_MODE_80X25;
	profile.encoding        = ST_PROFILE_ENCODING_UTF8;
	strcpy(profile.address, "sh term-fixture.sh utf8");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	struct utf8_resize          resize = {.console = console};
	const struct st_term_config config = {
	    .console       = console,
	    .connection    = connection,
	    .fonts         = fonts,
	    .screen_mode   = ST_SCREEN_MODE_80X25,
	    .encoding      = st_term_profile_encoding(&profile),
	    .codepage      = ST_CODEPAGE_CP437,
	    .font_selector = 0,
	    .hide_status   = true,
	    /* Queue resize after the first byte is received, so this pump
		 * handles it while the decoder is waiting for the continuation. */
	    .wire_filter         = resize_between_utf8_bytes,
	    .wire_filter_context = &resize,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	uint64_t start, now;
	CHECK(st_time_monotonic_ms(&start) == 0);
	do {
		status = st_term_session_pump(session, &disposition, &finished);
		CHECK(status == 0);
		CHECK(st_console_read_cells(console, &range, cells, 5) == 0);
		if (st_console_font_glyph_text(console, cells[4].glyph_font, cells[4].glyph, text, sizeof(text),
			&required)
		        == 0
		    && required == 1 && text[0] == 'Z')
			found = true;
		CHECK(st_time_monotonic_ms(&now) == 0);
	} while (!found && now - start < 3000);
	CHECK(found);
	for (size_t i = 0; i <= 2; i += 2) {
		CHECK(st_console_font_glyph_text(console, cells[i].glyph_font, cells[i].glyph, text, sizeof(text),
			  &required)
		          == 0
		      && required == 2 && memcmp(text, "\xc3\xa9", 2) == 0);
	}
	uint32_t error_glyph;
	CHECK(st_console_font_lookup_decode_error(console, &error_glyph) == 0 && cells[3].glyph == error_glyph);
	CHECK(resize.posted);
	CHECK(st_console_size(console, &columns, &rows) == 0);
	CHECK(columns == 90 && rows == 30);
	struct st_term_encoded_text encoded = {0};
	CHECK(st_term_session_encode_text(session, "e\xcc\x81\r\n\0Z", 7, &encoded) == 0);
	CHECK(encoded.utf8 && encoded.size == 6);
	CHECK(memcmp(encoded.bytes, "\xc3\xa9\r\n\0Z", 6) == 0);
	free(encoded.bytes);
	encoded = (struct st_term_encoded_text) {.size = 99};
	CHECK(st_term_session_encode_text(session, "\xc3", 1, &encoded) == IO_ERROR_INVALID_ENCODING);
	CHECK(encoded.bytes == NULL && encoded.size == 99);
	CHECK(st_term_session_encode_text(session, "A\xff", 2, &encoded) == IO_ERROR_INVALID_ENCODING);
	CHECK(encoded.bytes == NULL && encoded.size == 99);
	st_term_session_t    *legacy        = NULL;
	struct st_term_config legacy_config = config;
	legacy_config.encoding              = ST_CTERM_ENCODING_CODEPAGE;
	CHECK(st_term_session_create(&legacy, &legacy_config) == 0);
	CHECK(st_term_session_encode_text(legacy, "e\xcc\x81\r\n\0Z", 7, &encoded) == 0);
	CHECK(!encoded.utf8 && encoded.size == 5);
	CHECK(memcmp(encoded.bytes, "\x82\r\n\0Z", 5) == 0);
	free(encoded.bytes);
	encoded = (struct st_term_encoded_text) {.size = 99};
	CHECK(st_term_session_encode_text(legacy, "A\xe4\xb8\xad", 4, &encoded) == IO_ERROR_INVALID_ENCODING);
	CHECK(encoded.bytes == NULL && encoded.size == 99);
	st_term_session_destroy(&legacy);
	st_term_session_request_end(session, false);
	CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
	CHECK(finished && disposition == ST_TERM_RETURN_TO_PICKER);
	CHECK(!st_term_session_remote_closed(session));
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
test_remote_disconnect(bool hide_status, bool ddofx, bool clear_final_page)
{
	const struct st_console_display_config display  = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         geometry = {
	    .columns     = 40,
	    .rows        = 4,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	struct st_profile     profile;
	st_console_t         *console    = NULL;
	st_connection_t      *connection = NULL;
	st_font_catalog_t    *fonts      = NULL;
	st_term_session_t    *session    = NULL;
	st_session_history_t *history    = NULL;
	CHECK(st_console_create(&console, &display, &geometry) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	CHECK(st_session_history_create(&history, 20) == 0);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	if (ddofx)
		snprintf(profile.address, sizeof(profile.address), "printf '\\035{0SETFUL,%d}completed session'",
		    hide_status ? 1 : 2);
	else
		strcpy(profile.address, "printf 'completed session'");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console       = console,
	    .connection    = connection,
	    .fonts         = fonts,
	    .history       = history,
	    .screen_mode   = ST_SCREEN_MODE_80X25,
	    .encoding      = ST_CTERM_ENCODING_UTF8,
	    .codepage      = ST_CODEPAGE_CP437,
	    .hide_status   = hide_status,
	    .graphics_mode = ddofx ? ST_GRAPHICS_DDOFX_20 : ST_GRAPHICS_NONE,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	enum st_term_disposition disposition;
	bool                     finished = false;
	for (unsigned attempt = 0; attempt < 500 && !finished; ++attempt)
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
	CHECK(finished && disposition == ST_TERM_RETURN_TO_PICKER);
	CHECK(st_term_session_remote_closed(session));
	/* Auxiliary work can retain a terminal after EOF, and releasing its
	 * owner-thread hold must take the ordinary return-to-picker path. */
	st_term_session_set_auxiliary_active(session, true);
	/* A final queued terminal query has no shell to reply to. It must not
	 * turn EOF into an output failure that kills side-band work. */
	size_t written;
	CHECK(st_cterm_write(st_term_session_cterm(session), "\x1b[5n", 4, &written) == 0 && written == 4);
	CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && !finished);
	st_term_session_set_auxiliary_active(session, false);
	CHECK(st_term_session_pump(session, &disposition, &finished) == 0 && finished);
	if (clear_final_page)
		CHECK(st_cterm_write(st_term_session_cterm(session), "\033[2J", 4, &written) == 0 && written == 4);
	struct st_console_cell *before = NULL, *after = NULL;
	uint32_t                before_columns;
	size_t                  before_rows;
	CHECK(st_cterm_copy_history(st_term_session_cterm(session), &before, &before_columns, &before_rows) == 0);
	if (clear_final_page) {
		uint32_t width, height;
		CHECK(st_cterm_size(st_term_session_cterm(session), &width, &height) == 0);
		CHECK(before_rows == 2 * height);
		before_rows -= height;
	}
	CHECK(st_term_session_status_visible(session) == (ddofx ? hide_status : !hide_status));
	CHECK(st_connection_close(connection) == 0);
	/* Preparation and history publication must not touch the freed connection. */
	CHECK(st_term_session_prepare_disconnect(session) == 0);
	uint32_t            columns;
	size_t              rows;
	enum st_screen_mode mode;
	bool                has_status;
	CHECK(st_session_history_copy(history, &after, &columns, &rows, &mode, &has_status) == 0);
	CHECK(st_term_session_status_visible(session) == !hide_status);
	CHECK(columns == before_columns && rows == before_rows
	      && has_status == (ddofx ? hide_status : !hide_status));
	CHECK(memcmp(before, after, before_rows * columns * sizeof(*before)) == 0);
	/* The notice and its viewer may draw on the console, but must not enter
	 * the completed session's history when the terminal is finally destroyed. */
	struct st_console_cell       blank  = {.glyph = 'X'};
	const struct st_console_rect notice = {0, 3, 40, 1};
	CHECK(st_console_fill(console, &notice, &blank) == 0);
	st_term_session_destroy(&session);
	struct st_console_cell *retained = NULL;
	size_t                  retained_rows;
	CHECK(st_session_history_copy(history, &retained, &columns, &retained_rows, &mode, &has_status) == 0);
	CHECK(retained_rows == rows && columns == before_columns);
	CHECK(memcmp(after, retained, rows * columns * sizeof(*after)) == 0);
	free(retained);
	free(before);
	free(after);
	st_session_history_destroy(history);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_console_destroy(console);
	return 0;
}

static int
test_shell_rip_cp437_boundary(void)
{
	const struct st_console_display_config display = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config screen = {
	    .columns      = 80,
	    .rows         = 43,
	    .cell_width   = 8,
	    .cell_height  = 8,
	    .pixel_width  = 640,
	    .pixel_height = 350,
	};
	const struct st_console_rect glyph = {50, 50, 8, 8};
	struct st_profile            profile;
	st_console_t                *console = NULL, *reference = NULL;
	st_font_catalog_t           *fonts = NULL, *reference_fonts = NULL;
	st_connection_t             *connection         = NULL;
	st_term_session_t           *session            = NULL;
	st_cterm_t                  *reference_terminal = NULL;
	struct st_pixel_buffer      *expected = NULL, *actual = NULL;
	uint32_t                     expected_palette[256], actual_palette[256];
	enum st_term_disposition     disposition;
	bool                         finished, matched = false;
	size_t                       mismatch          = 0;
	uint32_t                     mismatch_expected = 0, mismatch_actual = 0;
	size_t                       consumed;
	static const char            raw[] = "!|c0F\r\n!|@1E1E\x82\r\n";

	CHECK(st_console_create(&console, &display, &screen) == 0);
	CHECK(st_console_create(&reference, &display, &screen) == 0);
	CHECK(st_font_catalog_create(&fonts, console) == 0);
	CHECK(st_font_catalog_create(&reference_fonts, reference) == 0);
	const struct st_cterm_config reference_config = {
	    .console       = reference,
	    .fonts         = reference_fonts,
	    .emulation     = ST_CTERM_ANSI_BBS,
	    .encoding      = ST_CTERM_ENCODING_CODEPAGE,
	    .graphics_mode = ST_CTERM_GRAPHICS_RIP_1,
	    .codepage      = ST_CODEPAGE_CP437,
	};
	struct st_rip154 *reference_rip = NULL;
	CHECK(st_rip154_open(&reference_rip, &reference_terminal, &reference_config, NULL) == 0);
	CHECK(st_rip154_feed(reference_rip, raw, sizeof(raw) - 1, &consumed) == 0 && consumed == sizeof(raw) - 1);
	CHECK(st_console_get_pixels(&expected, reference, &glyph, false) == 0);
	CHECK(st_console_get_palette(reference, 0, expected_palette, 256) == 0);
	bool painted = false;
	for (size_t i = 0; i < 64; i++)
		painted |= expected_palette[expected->primary[i]] != expected_palette[0];
	CHECK(painted);
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_SHELL;
	profile.graphics_mode   = ST_GRAPHICS_RIP_1;
	strcpy(profile.address, "printf '!|c0F\\r\\n!|@1E1E\\202\\r\\n'; sleep 2");
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == 0);
	const struct st_term_config config = {
	    .console       = console,
	    .connection    = connection,
	    .fonts         = fonts,
	    .screen_mode   = ST_SCREEN_MODE_80X43,
	    .encoding      = ST_CTERM_ENCODING_CODEPAGE,
	    .graphics_mode = ST_GRAPHICS_RIP_1,
	    .codepage      = ST_CODEPAGE_CP437,
	    .hide_status   = true,
	};
	CHECK(st_term_session_create(&session, &config) == 0);
	for (size_t attempt = 0; attempt < 100 && !matched; attempt++) {
		CHECK(st_term_session_pump(session, &disposition, &finished) == 0);
		CHECK(st_console_get_pixels(&actual, console, &glyph, false) == 0);
		CHECK(st_console_get_palette(console, 0, actual_palette, 256) == 0);
		matched = true;
		for (size_t i = 0; i < 64; i++) {
			if (expected_palette[expected->primary[i]] != actual_palette[actual->primary[i]]) {
				matched           = false;
				mismatch          = i;
				mismatch_expected = expected_palette[expected->primary[i]];
				mismatch_actual   = actual_palette[actual->primary[i]];
				break;
			}
		}
		st_pixel_buffer_destroy(actual);
		actual = NULL;
	}
	if (!matched)
		fprintf(stderr, "RIP CP437 glyph mismatch at %zu: %#x != %#x\n", mismatch, mismatch_expected,
		    mismatch_actual);
	CHECK(matched);
	st_term_session_destroy(&session);
	CHECK(st_connection_close(connection) == 0);
	st_rip154_destroy(reference_rip);
	st_cterm_destroy(&reference_terminal);
	st_pixel_buffer_destroy(expected);
	st_profile_dispose(&profile);
	st_font_catalog_destroy(fonts);
	st_font_catalog_destroy(reference_fonts);
	st_console_destroy(console);
	st_console_destroy(reference);
	return 0;
}

#endif

int
st_term_test_main(void)
{
	CHECK(test_paste_preparation() == 0);
	const struct st_console_display_config display = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config console_config = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	struct st_profile    profile;
	st_console_t        *console    = NULL;
	st_connection_t     *connection = NULL;
	st_term_session_t   *session    = NULL;
	char                 decoded[8];
	size_t               decoded_size;
	static const uint8_t rip_wire[] = {'!', '|', 0x82, '\r'};

	CHECK(st_term_rip_wire_to_utf8(decoded, sizeof(decoded), &decoded_size, rip_wire, sizeof(rip_wire),
		  ST_CODEPAGE_CP437)
	      == 0);
	CHECK(decoded_size == 5 && memcmp(decoded, "!|\xc3\xa9\r", 5) == 0);

	for (unsigned value = 0x80; value <= 0xff; value++) {
		uint8_t  encoded = 0;
		uint32_t scalar  = st_codepage_to_unicode(ST_CODEPAGE_CP437, (uint8_t)value, false);

		CHECK(st_codepage_from_unicode(&encoded, ST_CODEPAGE_CP437, scalar) && encoded == value);
	}

	CHECK(st_console_create(&console, &display, &console_config) == 0);
	st_profile_init(&profile);
	CHECK(st_term_profile_graphics_mode(NULL) == ST_GRAPHICS_NONE);
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_NONE);
	profile.graphics_mode = ST_GRAPHICS_RIP_1;
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_RIP_1);
	profile.graphics_mode = ST_GRAPHICS_RIP_3;
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_RIP_3);
	profile.graphics_mode = ST_GRAPHICS_IGS_221;
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_IGS_221);
	profile.graphics_mode = ST_GRAPHICS_BIG_103;
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_BIG_103);
	profile.graphics_mode = ST_GRAPHICS_DDOFX_20;
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_DDOFX_20);
	profile.graphics_mode = -1;
	CHECK(st_term_profile_graphics_mode(&profile) == ST_GRAPHICS_NONE);
	CHECK(st_term_profile_screen_mode(NULL) == ST_SCREEN_MODE_CURRENT);

	const enum st_screen_mode inputs[] = {ST_SCREEN_MODE_CURRENT, ST_SCREEN_MODE_80X25,
	    ST_SCREEN_MODE_CGA_80X25, ST_SCREEN_MODE_EGA_80X25, ST_SCREEN_MODE_80X30, ST_SCREEN_MODE_VGA_80X25,
	    ST_SCREEN_MODE_ATARIST_40X25, ST_SCREEN_MODE_CUSTOM};

	const enum st_screen_mode expected[] = {ST_SCREEN_MODE_EGA_80X25, ST_SCREEN_MODE_EGA_80X25,
	    ST_SCREEN_MODE_CGA_80X25, ST_SCREEN_MODE_EGA_80X25, ST_SCREEN_MODE_80X30, ST_SCREEN_MODE_EGA_80X25,
	    ST_SCREEN_MODE_EGA_80X25, ST_SCREEN_MODE_EGA_80X25};

	profile.graphics_mode = ST_GRAPHICS_BIG_103;
	for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); ++i) {
		profile.screen_mode = inputs[i];
		CHECK(st_term_profile_screen_mode(&profile) == expected[i]);
	}
	profile.graphics_mode = ST_GRAPHICS_NONE;
	CHECK(st_term_profile_screen_mode(&profile) == ST_SCREEN_MODE_CUSTOM);
	profile.screen_mode = ST_SCREEN_MODE_CURRENT;
	for (int type = ST_CONNECTION_UNKNOWN; type <= ST_CONNECTION_DMODEM; ++type) {
		bool telnet = type == ST_CONNECTION_TELNET || type == ST_CONNECTION_TELNET_TLS
		    || type == ST_CONNECTION_TELNET_WS || type == ST_CONNECTION_TELNET_WSS;
		bool configurable = telnet || type == ST_CONNECTION_RAW || type == ST_CONNECTION_SERIAL
		    || type == ST_CONNECTION_SERIAL_3WIRE || type == ST_CONNECTION_MODEM || type == ST_CONNECTION_DMODEM;
		profile.connection_type = type;
		profile.local_echo = true;
		CHECK(st_term_profile_local_echo(&profile) == configurable);
		profile.local_echo = false;
		CHECK(!st_term_profile_local_echo(&profile));
	}
	profile.connection_type = ST_CONNECTION_TELNET;
	CHECK(st_term_profile_encoding(&profile) == ST_CTERM_ENCODING_CODEPAGE);
	profile.connection_type = ST_CONNECTION_SHELL;
	CHECK(st_term_profile_encoding(&profile) == ST_CTERM_ENCODING_CODEPAGE);
	profile.encoding = ST_PROFILE_ENCODING_UTF8;
	CHECK(st_term_profile_encoding(&profile) == ST_CTERM_ENCODING_UTF8);
	profile.connection_type = ST_CONNECTION_UNKNOWN;
	profile.encoding        = ST_CODEPAGE_COUNT;
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == IO_ERROR_INVALID_ARGUMENT);
	profile.encoding = ST_PROFILE_ENCODING_UTF8;
	CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL) == IO_ERROR_INVALID_ARGUMENT);
	CHECK(connection == NULL);
	{
		const int types[] = {ST_CONNECTION_TELNET, ST_CONNECTION_TELNET_TLS, ST_CONNECTION_SSH,
		    ST_CONNECTION_SSH_NO_AUTH, ST_CONNECTION_MBBS_GHOST, ST_CONNECTION_MQTT};
		for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
			profile.connection_type = types[i];
			CHECK(st_term_connect_profile(&connection, &profile, console, NULL, NULL)
			      == IO_ERROR_INVALID_ARGUMENT);
			CHECK(connection == NULL);
		}
	}
	CHECK(st_term_session_create(&session, NULL) == IO_ERROR_INVALID_ARGUMENT && session == NULL);
	st_profile_dispose(&profile);
	st_console_destroy(console);
#if !SYNCTERM_PLATFORM_WINDOWS
	CHECK(test_shell_apc() == 0);
	CHECK(test_prestel_keyboard_session() == 0);
	CHECK(test_shell_wire_filter() == 0);
	CHECK(test_transfer_handoff(false) == 0);
	CHECK(test_transfer_handoff(true) == 0);
	CHECK(test_wire_capture(ST_CTERM_ENCODING_UTF8, false) == 0);
	CHECK(test_wire_capture(ST_CTERM_ENCODING_CODEPAGE, false) == 0);
	CHECK(test_wire_capture(ST_CTERM_ENCODING_UTF8, true) == 0);
	CHECK(test_wire_capture(ST_CTERM_ENCODING_CODEPAGE, true) == 0);
	CHECK(test_shell_throttle(ST_CTERM_ENCODING_UTF8) == 0);
	CHECK(test_shell_throttle(ST_CTERM_ENCODING_CODEPAGE) == 0);
	CHECK(test_remote_speed_transition(ST_CTERM_ENCODING_UTF8, false) == 0);
	CHECK(test_remote_speed_transition(ST_CTERM_ENCODING_CODEPAGE, false) == 0);
	CHECK(test_remote_speed_transition(ST_CTERM_ENCODING_UTF8, true) == 0);
	CHECK(test_remote_speed_transition(ST_CTERM_ENCODING_CODEPAGE, true) == 0);
	CHECK(test_shell_utf8_boundary() == 0);
	CHECK(test_remote_disconnect(false, false, false) == 0);
	CHECK(test_remote_disconnect(false, false, true) == 0);
	CHECK(test_remote_disconnect(true, false, false) == 0);
	CHECK(test_remote_disconnect(false, true, false) == 0);
	CHECK(test_remote_disconnect(true, true, false) == 0);
	CHECK(test_shell_rip_cp437_boundary() == 0);
	CHECK(test_controller_demand() == 0);
	CHECK(test_response_policy() == 0);
	CHECK(test_ooii_session(ST_CTERM_ENCODING_UTF8, false) == 0);
	CHECK(test_ooii_session(ST_CTERM_ENCODING_CODEPAGE, false) == 0);
	CHECK(test_ooii_session(ST_CTERM_ENCODING_UTF8, true) == 0);
	CHECK(test_ooii_session(ST_CTERM_ENCODING_CODEPAGE, true) == 0);
#endif
	return EXIT_SUCCESS;
}
