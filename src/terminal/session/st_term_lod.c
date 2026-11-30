/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "lod_music.h"
#include "lod_screen.h"
#include "lod_stock.h"
#include "st_builtin_fonts.h"
#include "st_term_lod.h"
#include "st_time.h"
#include "st_utf8.h"

struct lod_session {
	st_term_session_t           *session;
	const struct st_term_config *config;
	struct lod_client            client;
	struct lod_assets            assets;
	struct lod_screen            screen;
	st_console_t                *window;
	st_font_catalog_t           *fonts;
	st_cterm_t                  *text;
	struct st_tracker           *music;
	int                          output_error;
	bool                         close, done;
};

static void
output(void *ctx, enum st_cterm_output_origin origin, const uint8_t *p, size_t n)
{
	struct lod_session *s = ctx;
	(void)origin;
	while (n && !s->output_error) {
		ssize_t sent = st_connection_send_bytes(s->config->connection, p, n, 10000);
		if (sent <= 0)
			s->output_error = sent ? (int)sent : IO_ERROR_NOT_CONNECTED;
		else {
			n -= (size_t)sent;
			p += sent;
		}
	}
}

static int
reply(void *ctx, uint8_t b)
{
	output(ctx, ST_CTERM_OUTPUT_RESPONSE, &b, 1);
	return ((struct lod_session *)ctx)->output_error;
}

static int
text(void *ctx, const uint8_t *p, size_t n)
{
	struct lod_session *s = ctx;
	size_t              used;
	int                 status = st_cterm_write(s->text, p, n, &used);
	if (!status && used != n)
		return IO_ERROR_IO;
	return status ? status : s->output_error;
}

static int
local_text(void *ctx, const uint8_t *p, size_t n)
{
	struct lod_session    *s        = ctx;
	enum st_cterm_encoding encoding = st_cterm_encoding(s->text);
	int status = st_cterm_set_encoding(s->text, ST_CTERM_ENCODING_CODEPAGE, ST_CODEPAGE_CP437);
	if (!status)
		status = text(s, p, n);
	int restore = st_cterm_set_encoding(s->text, encoding, ST_CODEPAGE_CP437);
	return status ? status : restore;
}

static const uint8_t *
ansi(void *ctx, const char *name, unsigned checksum, size_t *size)
{
	return lod_ansi(&((struct lod_session *)ctx)->assets, name, checksum, size);
}

static void
music(void *ctx, const char *name)
{
	struct lod_session *s = ctx;
	if (!strcmp(s->screen.song, name))
		return;
	st_tracker_destroy(s->music);
	s->music = NULL;
	strcpy(s->screen.song, name);
	s->client.state.dirty = true;
	if (s->config->audio && *name)
		s->music = lod_music_play(&s->assets, s->config->audio, name);
}

static bool
music_levels(struct lod_session *s)
{
	uint8_t  levels[ST_TRACKER_METER_CHANNELS] = {0};
	unsigned channels                          = st_tracker_levels(s->music, levels);
	if (channels > sizeof(s->screen.levels))
		channels = sizeof(s->screen.levels);
	if (s->screen.channels == channels && !memcmp(s->screen.levels, levels, sizeof(s->screen.levels)))
		return false;
	s->screen.channels = channels;
	memcpy(s->screen.levels, levels, sizeof(s->screen.levels));
	return true;
}

static int
event(struct lod_session *s, const struct st_console_event *e)
{
	bool consumed;
	int status = st_term_session_door_event(s->session, e, &consumed);
	if (status || consumed)
		return status;
	switch (e->type) {
		case ST_CONSOLE_EVENT_CLOSE:
			s->close = s->done = true;
			break;
		case ST_CONSOLE_EVENT_KEY_CODE:
		{
			unsigned key = e->data.key.code;
			if (key == ST_CONSOLE_KEY_F10)
				s->done = true;
			else if (key >= ST_CONSOLE_KEY_F1 && key <= ST_CONSOLE_KEY_F5) {
				unsigned panel        = 1 + key - ST_CONSOLE_KEY_F1;
				s->screen.panel       = panel == s->screen.panel ? LOD_PANEL_DETAILS : panel;
				s->client.state.dirty = true;
			}
			else if (key >= ST_CONSOLE_KEY_UP && key <= ST_CONSOLE_KEY_RIGHT)
				return reply(s, "8246"[key - ST_CONSOLE_KEY_UP]);
			else
				st_cterm_handle_key(s->text, key, e->data.key.modifiers);
			break;
		}
		case ST_CONSOLE_EVENT_TEXT:
			if (st_cterm_encoding(s->text) == ST_CTERM_ENCODING_UTF8
			    && e->data.text.codepoint >= 128) {
				char      bytes[4];
				ptrdiff_t n = st_utf8_encode_one(bytes, sizeof(bytes), e->data.text.codepoint);
				if (n > 0)
					output(s, ST_CTERM_OUTPUT_USER, (const uint8_t *)bytes, (size_t)n);
			}
			else
				st_cterm_handle_text_key(s->text, e->data.text.codepoint);
			break;
		case ST_CONSOLE_EVENT_CODEPAGE_BYTE:
			st_cterm_handle_codepage_key(s->text, e->data.codepage_byte);
			break;
		case ST_CONSOLE_EVENT_MOUSE:
			if (e->data.mouse.action == ST_CONSOLE_MOUSE_BUTTON
			    && (e->data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT)) {
				uint8_t b = lod_mouse(&s->client.state, e->data.mouse.pixel_x, e->data.mouse.pixel_y);
				if (b)
					return reply(s, b);
			}
			break;
		default:
			break;
	}
	return s->output_error;
}

static const uint8_t *
font_bytes(const struct lod_assets *assets, const char *name, const struct lod_resource *stock, uint8_t *buffer)
{
	const uint8_t *bytes = stock->bytes;
	FILE *file = lod_asset_open(assets, name);
	if (file) {
		if (fread(buffer, 1, stock->size, file) == stock->size && fgetc(file) == EOF && !ferror(file))
			bytes = buffer;
		fclose(file);
	}
	return bytes;
}

static int
load_font(struct lod_session *s, struct st_cterm_config *tty, uint8_t hud_font[256 * 8])
{
	struct st_console_font font;
	if (!st_builtin_font_get(0, 8, 8, &font))
		return IO_ERROR_NOT_SUPPORTED;
	s->screen.font = font_bytes(&s->assets, "FONT8X8.FNT", &lod_FONT8X8_FNT, hud_font);
	font.bitmap = s->screen.font;
	uint8_t text_font[256 * 14];
	if (s->screen.text_height == 12)
		font.bitmap = font_bytes(&s->assets, "FONT8X12.FNT", &lod_FONT8X12_FNT, text_font);
	else if (s->screen.text_height == 14)
		font.bitmap = font_bytes(&s->assets, "FONT8X14.FNT", &lod_FONT8X14_FNT, text_font);
	font.height               = s->screen.text_height;
	font.glyph_stride         = font.height;
	font.bitmap_size          = font.height * 256;
	font.raster_family        = NULL;
	font.raster_common_glyphs = 0;
	tty->font_selector = ST_FONT_CATALOG_FIRST_CUSTOM;
	return st_font_catalog_load_bitmap(s->fonts, tty->font_selector, &font, ST_CODEPAGE_CP437);
}

static int
feed(void *ctx, const uint8_t *wire, size_t size, size_t *consumed)
{
	struct lod_session *s = ctx;
	return lod_feed(&s->client, wire, size, consumed);
}

static int
run(struct lod_session *s)
{
	/* Unreceived inventory uses the DOS empty picture and no-uses sentinels. */
	memset(s->client.state.general + 97, 0xff, 96);
	s->screen.state  = &s->client.state;
	s->screen.assets = &s->assets;
	s->client.host   = (struct lod_host) {s, reply, text, ansi, local_text, music};
	int status       = st_console_modify_pixels(s->config->console, lod_paint, &s->screen);
	if (!status)
		status = st_console_present(s->config->console);
	if (!status)
		status = reply(s, 0xaf);
	uint64_t last = 0;
	while (!status && !s->done) {
		struct st_console_event e;
		while (!s->done && !(status = st_console_event_try(s->config->console, &e))) {
			status = event(s, &e);
			if (status)
				return status;
		}
		if (s->done || status != IO_ERROR_WOULD_BLOCK)
			break;
		uint64_t now;
		status = st_time_monotonic_ms(&now);
		if (status)
			break;
		ssize_t n = st_term_session_feed_wire(s->session, s, feed);
		if (n > 0) {
			last = now;
			if (s->client.door_closed)
				break;
		}
		else if (n != IO_ERROR_WOULD_BLOCK)
			return n ? (int)n : 0;
		else if ((s->client.total || s->client.discard) && now - last >= 2000) {
			status = lod_timeout(&s->client);
			if (status)
				break;
		}
		bool meters = music_levels(s);
		bool redraw = s->client.state.dirty;
		if (!status && redraw) {
			status = st_console_modify_pixels(s->config->console, lod_paint, &s->screen);
			s->client.state.dirty = false;
		}
		else if (!status && meters)
			status = st_console_modify_pixels(s->config->console, lod_paint_song, &s->screen);
		if (!status && n > 0)
			status = st_console_present(s->window);
		if (!status && (redraw || meters || n > 0))
			status = st_console_present(s->config->console);
		if (!status && n == IO_ERROR_WOULD_BLOCK) {
			struct timespec deadline;
			status = st_time_utc_deadline_after_ms(&deadline, 100);
			if (!status)
				status = st_console_wait_activity(s->config->console,
				    st_connection_activity(s->config->connection), &deadline);
			if (status == IO_ERROR_TIMED_OUT)
				status = 0;
		}
	}
	return status;
}

int
st_term_lod_run(st_term_session_t *session, const struct st_term_config *cfg, bool *door_closed)
{
	struct lod_session s = {.session = session, .config = cfg};
	s.screen.text_height = cfg->lod_font_height == 12 || cfg->lod_font_height == 14 ? cfg->lod_font_height : 8;
	int status = st_term_session_claim_wire(session, &s);
	if (status)
		return status;
	bool binary = st_connection_binary_mode(cfg->connection), installed = false;
	status = st_connection_set_binary_mode(cfg->connection, true);
	struct st_console_config original;
	st_console_snapshot_t   *saved = NULL;
	if (!status)
		status = st_cterm_text_boundary(st_term_session_cterm(session));
	if (!status)
		status = st_console_get_config(cfg->console, &original);
	if (!status)
		status = st_console_snapshot_create(&saved, cfg->console);
	if (!status) {
		struct st_console_config page = original;
		page.columns                  = 100;
		page.rows                     = 75;
		page.cell_width = page.cell_height = 8;
		page.pixel_width                   = LOD_WIDTH;
		page.pixel_height                  = LOD_HEIGHT;
		page.aspect_width                  = 4;
		page.aspect_height                 = 3;
		page.preserve_window_size          = true;
		status                             = st_console_replace_page(cfg->console, &page, &installed);
	}
	if (!status)
		status = st_console_set_cursor(cfg->console, false, ST_CONSOLE_CURSOR_BLOCK);
	if (!status)
		status = st_console_create_raster_view(&s.window, cfg->console, 80, 25, 8,
		    s.screen.text_height, 0, LOD_TEXT_Y);
	if (!status)
		status = st_font_catalog_create(&s.fonts, s.window);
	struct st_cterm_config tty = {.console = s.window,
	    .fonts                             = s.fonts,
	    .emulation                         = ST_CTERM_ANSI_BBS,
	    .encoding                          = cfg->encoding,
	    .codepage                          = ST_CODEPAGE_CP437,
	    .output                            = output,
	    .output_context                    = &s,
	    .force_lcf                         = cfg->force_lcf,
	    .expand_lf                         = cfg->expand_lf};
	uint8_t hud_font[256 * 8];
	if (!status) {
		lod_assets_open(&s.assets, cfg->lod_directory);
		status = load_font(&s, &tty, hud_font);
	}
	if (!status)
		status = st_cterm_create(&s.text, &tty);
	if (!status)
		status = st_cterm_start_text(s.text);
	if (!status)
		status = st_console_raster_view_adopt(s.window);
	if (!status)
		status = run(&s);
	*door_closed = s.client.door_closed;
	st_tracker_destroy(s.music);
	lod_assets_close(&s.assets);
	st_cterm_destroy(&s.text);
	st_font_catalog_destroy(s.fonts);
	st_console_destroy(s.window);
	if (installed) {
		int restore = st_console_replace_page(cfg->console, &original, NULL);
		if (!restore)
			restore = st_console_snapshot_restore(cfg->console, saved, NULL);
		if (restore)
			status = restore;
	}
	st_console_snapshot_destroy(saved);
	int restore = st_connection_set_binary_mode(cfg->connection, binary);
	st_term_session_release_wire(session, &s);
	if (s.close)
		st_console_post_event(cfg->console, &(struct st_console_event) {.type = ST_CONSOLE_EVENT_CLOSE});
	return status ? status : restore;
}
