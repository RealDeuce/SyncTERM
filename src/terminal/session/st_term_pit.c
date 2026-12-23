/* Own the decoded channel and a temporary EGA page for one PIT session.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "pit_client.h"
#include "st_codepage.h"
#include "st_mouse_paint.h"
#include "st_music.h"
#include "st_term_pit.h"
#include "st_threads.h"
#include "st_time.h"

struct pit_session {
	st_term_session_t                *session;
	const struct st_term_config      *config;
	const bool                        *stop_requested;
	const struct pit_screen          *screen;
	int                               keys[64];
	unsigned                          head, count, displayed_page;
	uint64_t                          next_draw_ms;
	bool                              close, mouse, wait_mouse_release;
	int                               pointer_x, pointer_y;
	struct st_mouse_paint             pointer_paint;
	struct st_console_indexed_pointer pointer;
	array_list_t                      effects;
};

static const uint32_t ega[] = {0, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa, 0x555555,
    0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff};

/* A scene draw applies visibility immediately. During input waits, keep the
 * newest logical position and wake for it even if no further motion arrives. */
static int
update_pointer(struct pit_session *p, uint64_t *wake)
{
	bool visible = p->mouse && p->screen && !p->screen->pointer_hidden && (unsigned)p->pointer_x < PIT_WIDTH
	               && (unsigned)p->pointer_y < PIT_HEIGHT;
	int x = visible ? p->pointer_x : -1, y = visible ? p->pointer_y : -1;
	uint64_t due = st_mouse_paint_deadline(&p->pointer_paint, x, y);
	if (due == UINT64_MAX)
		return 0;
	uint64_t now;
	int      status = st_time_monotonic_ms(&now);
	if (status)
		return status;
	if (wake && now < due) {
		if (*wake > due)
			*wake = due;
		return 0;
	}
	status = st_console_set_indexed_pointer(p->config->console, x, y, visible ? &p->pointer : NULL);
	if (!status)
		st_mouse_paint_record(&p->pointer_paint, x, y, now);
	return status;
}

static int
paint(void *ctx, const struct st_pixel_buffer *pixels, struct st_console_rect *damage)
{
	const struct pit_session *p = ctx;
	const struct pit_screen  *s = p->screen;
	if (pixels->width != PIT_WIDTH || pixels->height != PIT_HEIGHT)
		return IO_ERROR_INVALID_ARGUMENT;
	for (unsigned y = 0; y < PIT_HEIGHT; ++y)
		for (unsigned x = 0; x < PIT_WIDTH; ++x)
			st_pixel_buffer_set_solid(pixels, (size_t)y * PIT_WIDTH + x, s->pixels[s->visible][y][x]);
	*damage = (struct st_console_rect) {0, 0, PIT_WIDTH, PIT_HEIGHT};
	return 0;
}

static int
draw(void *ctx, const struct pit_screen *screen)
{
	struct pit_session *p = ctx;
	/* The DOS page-select routine returns on the next VGA retrace. A
	 * scripted hold or a wire wait can already have covered that interval. */
	uint64_t now;
	int status = st_time_monotonic_ms(&now);
	while (!status && now < p->next_draw_ms) {
		st_thread_sleep(&(struct timespec){0, (long)(p->next_draw_ms - now) * 1000000L}, NULL);
		status = st_time_monotonic_ms(&now);
	}
	if (status)
		return status;
	bool flip = !p->next_draw_ms || p->displayed_page != screen->visible;
	p->screen = screen;
	status = update_pointer(p, NULL);
	if (!status)
		status = st_console_modify_pixels(p->config->console, paint, p);
	if (!status)
		status = st_console_present(p->config->console);
	if (!status && flip) {
		status = st_time_monotonic_ms(&now);
		p->displayed_page = screen->visible;
		p->next_draw_ms = now + 14;
	}
	return status;
}

static int
event_key(struct pit_session *p, const struct st_console_event *e)
{
	bool consumed;
	int status = st_term_session_door_event(p->session, e, &consumed);
	if (consumed)
		p->pointer_paint.valid = false;
	if (*p->stop_requested)
		return IO_ERROR_CANCELLED;
	if (status || consumed)
		return status;
	switch (e->type) {
		case ST_CONSOLE_EVENT_CLOSE:
			p->close = true;
			return IO_ERROR_CANCELLED;
		case ST_CONSOLE_EVENT_KEY_CODE:
			if (e->data.key.code == 27 && (e->data.key.modifiers & ST_CONSOLE_MODIFIER_CONTROL))
				return IO_ERROR_CANCELLED;
			switch (e->data.key.code) {
				case ST_CONSOLE_KEY_UP:
					return '8';
				case ST_CONSOLE_KEY_DOWN:
					return '2';
				case ST_CONSOLE_KEY_RIGHT:
					return '6';
				case ST_CONSOLE_KEY_LEFT:
					return '4';
				case ST_CONSOLE_KEY_HOME:
					return '7';
				case ST_CONSOLE_KEY_END:
					return '1';
				case ST_CONSOLE_KEY_PAGE_UP:
					return '9';
				case ST_CONSOLE_KEY_PAGE_DOWN:
					return '3';
				default:
					return e->data.key.code < 128 ? e->data.key.code : 0;
			}
		case ST_CONSOLE_EVENT_TEXT:
		{
			uint32_t scalar = e->data.text.codepoint;
			if (scalar < 128)
				return (int)scalar;
			/* CP437 display glyphs below 0x80 would inject control keys
			 * or ASCII commands. Only accept extended byte mappings. */
			uint8_t byte;
			return st_codepage_from_unicode(&byte, ST_CODEPAGE_CP437, scalar) && byte >= 128 ? byte : 0;
		}
		case ST_CONSOLE_EVENT_CODEPAGE_BYTE:
			return e->data.codepage_byte;
		case ST_CONSOLE_EVENT_MOUSE:
			if (e->data.mouse.buttons != ST_CONSOLE_MOUSE_BUTTON_LEFT)
				p->wait_mouse_release = false;
			if (e->data.mouse.action == ST_CONSOLE_MOUSE_MOVE && p->pointer_x == e->data.mouse.pixel_x
			    && p->pointer_y == e->data.mouse.pixel_y)
				return 0;
			p->pointer_x = e->data.mouse.pixel_x;
			p->pointer_y = e->data.mouse.pixel_y;
			if (p->mouse && p->screen && !p->screen->pointer_hidden && !p->wait_mouse_release
			    && (e->data.mouse.action == ST_CONSOLE_MOUSE_BUTTON || e->data.mouse.action == ST_CONSOLE_MOUSE_MOVE)
			    && (e->data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT)) {
				int key = pit_mouse_key(p->screen, e->data.mouse.pixel_x, e->data.mouse.pixel_y);
				if (key) {
					/* PTERM's menu redraw waits while only left is held. Raw editors
					 * skip that redraw and can poll the same hitbox again. */
					p->wait_mouse_release = !p->screen->editing
					    && e->data.mouse.buttons == ST_CONSOLE_MOUSE_BUTTON_LEFT;
					return PIT_MOUSE_KEY | key;
				}
			}
			return 0;
		default:
			return 0;
	}
}

static int
queue_event(struct pit_session *p, const struct st_console_event *event)
{
	int key = event_key(p, event);
	if (key < 0)
		return key;
	if (key && p->count < 64)
		p->keys[(p->head + p->count++) % 64] = key;
	return 0;
}

static int
events(struct pit_session *p)
{
	struct st_console_event e;
	/* Yield to the wire and pointer deadline during continuous motion. */
	for (unsigned i = 0; i < 64; ++i) {
		int status = st_console_event_try(p->config->console, &e);
		if (status)
			return status == IO_ERROR_WOULD_BLOCK ? 0 : status;
		status = queue_event(p, &e);
		if (status)
			return status;
	}
	return 0;
}

static int
flush_keys(void *ctx)
{
	struct pit_session *p = ctx;
	p->count = 0;
	for (;;) {
		struct st_console_event event;
		int status = st_console_event_try(p->config->console, &event);
		if (status)
			return status == IO_ERROR_WOULD_BLOCK ? 0 : status;
		int key = event_key(p, &event);
		if (key < 0)
			return key;
	}
}

static int
wait_release(void *ctx)
{
	struct pit_session *p = ctx;
	while (p->wait_mouse_release) {
		if (*p->stop_requested)
			return IO_ERROR_CANCELLED;
		if (!st_connection_is_connected(p->config->connection))
			return IO_ERROR_NOT_CONNECTED;
		struct timespec deadline;
		int status = st_time_utc_deadline_after_ms(&deadline, 100);
		struct st_console_event event;
		if (!status)
			status = st_console_event_timedwait(p->config->console, &event, &deadline);
		if (status == IO_ERROR_TIMED_OUT)
			continue;
		if (status)
			return status;
		status = queue_event(p, &event);
		if (status)
			return status;
	}
	return 0;
}

static int
wait_deadline(struct pit_session *p, uint64_t end, unsigned max_wait_ms, struct timespec *deadline)
{
	uint64_t now, wake = end;
	int      status = update_pointer(p, &wake);
	if (!status)
		status = st_time_monotonic_ms(&now);
	if (status || now >= end)
		return status ? status : IO_ERROR_TIMED_OUT;
	uint64_t delay = wake > now ? wake - now : 0;
	return st_time_utc_deadline_after_ms(deadline, delay > max_wait_ms ? max_wait_ms : (int64_t)delay);
}

/* The frame has already been submitted. Keep the owner thread available
 * for console events and queue game keys until the scripted hold ends. */
static int
hold_until(struct pit_session *p, uint64_t end)
{
	for (;;) {
		if (*p->stop_requested)
			return IO_ERROR_CANCELLED;
		struct timespec deadline;
		int status = wait_deadline(p, end, 100, &deadline);
		if (status)
			return status == IO_ERROR_TIMED_OUT ? 0 : status;
		struct st_console_event event;
		status = st_console_event_timedwait(p->config->console, &event, &deadline);
		if (status == IO_ERROR_TIMED_OUT)
			continue;
		if (!status)
			status = queue_event(p, &event);
		if (status)
			return status;
	}
}

static int
display_frame(void *ctx, const struct pit_screen *s, unsigned milliseconds)
{
	int status = draw(ctx, s);
	struct st_deadline stop;
	if (!status)
		status = st_deadline_start(&stop, milliseconds);
	return status ? status : hold_until(ctx, stop.end_ms);
}

static int
display_frame_until(void *ctx, const struct pit_screen *s, uint64_t deadline)
{
	uint64_t now;
	int status = st_time_monotonic_ms(&now);
	if (status || now >= deadline)
		return status;
	status = draw(ctx, s);
	return status ? status : hold_until(ctx, deadline);
}

static int
wait_ready(struct pit_session *p, uint64_t end)
{
	struct timespec deadline;
	/* Poll for EOF on transports that can disconnect without a queued byte. */
	size_t available;
	int status = st_term_session_wire_available(p->session, p, &available);
	if (status || available)
		return status;
	status = wait_deadline(p, end, 100, &deadline);
	if (status)
		return status;
	status =
	    st_console_wait_activity(p->config->console, st_connection_activity(p->config->connection), &deadline);
	return status == IO_ERROR_TIMED_OUT ? 0 : status;
}

static int
read_byte(void *ctx, uint8_t *byte, uint64_t end, bool consume)
{
	struct pit_session *p = ctx;
	for (;;) {
		int status = events(p);
		if (status)
			return status;
		ssize_t n = st_term_session_read_wire(p->session, p, byte, 1, consume);
		if (n == 1)
			return 0;
		if (!n)
			return IO_ERROR_NOT_CONNECTED;
		if (n != IO_ERROR_WOULD_BLOCK)
			return (int)n;
		status = wait_ready(p, end);
		if (status)
			return status;
	}
}

static int
send_bytes(void *ctx, const uint8_t *bytes, size_t size)
{
	struct pit_session *p = ctx;
	while (size) {
		ssize_t n = st_connection_send_bytes(p->config->connection, bytes, size, 10000);
		if (n <= 0)
			return n ? (int)n : IO_ERROR_NOT_CONNECTED;
		size -= (size_t)n;
		bytes += n;
	}
	return 0;
}

static int
queued_key(struct pit_session *p, const struct pit_screen *s, bool mouse)
{
	while (p->count) {
		int key = p->keys[p->head];
		p->head = (p->head + 1) % 64;
		p->count--;
		if ((mouse && !s->pointer_hidden) || !(key & PIT_MOUSE_KEY))
			return key;
	}
	return 0;
}

static int
local_wait(void *ctx, const struct pit_screen *s, bool mouse, unsigned milliseconds)
{
	struct pit_session *p = ctx;
	struct st_deadline  stop;
	int                 status = st_deadline_start(&stop, milliseconds);
	if (status)
		return status;
	p->screen = s;
	p->mouse  = mouse;
	if (queued_key(p, s, mouse))
		return 0;
	for (;;) {
		struct timespec deadline;
		status = wait_deadline(p, stop.end_ms, milliseconds, &deadline);
		if (status)
			return status == IO_ERROR_TIMED_OUT ? 0 : status;
		/* The BBS may already have sent its prompt. Wait only for console input. */
		struct st_console_event event;
		status = st_console_event_timedwait(p->config->console, &event, &deadline);
		if (status == IO_ERROR_TIMED_OUT)
			continue;
		if (status)
			return status;
		int key = event_key(p, &event);
		if (key)
			return key < 0 ? key : 0;
	}
}

static int
next(void *ctx, const struct pit_screen *s, bool mouse, uint64_t deadline)
{
	struct pit_session *p = ctx;
	p->screen             = s;
	if (p->mouse != mouse) {
		p->mouse = mouse;
		int status = update_pointer(p, NULL);
		if (status)
			return status;
	}
	for (;;) {
		int status = events(p);
		if (status)
			return status;
		size_t available;
		status = st_term_session_wire_available(p->session, p, &available);
		if (status)
			return status;
		if (available)
			return PIT_REMOTE;
		if (!st_connection_is_connected(p->config->connection))
			return IO_ERROR_NOT_CONNECTED;
		int key = queued_key(p, s, mouse);
		if (key)
			return key;
		status = wait_ready(p, deadline);
		if (status)
			return status;
	}
}

static audio_stream_t *
effect_channel(array_list_t *channels, audio_engine_t *engine)
{
	for (size_t i = 0; i < array_list_count(*channels); ++i) {
		audio_stream_t *stream = (*channels)[i];
		if (audio_stream_is_idle(stream))
			return stream;
	}
	audio_stream_t *stream;
	if (audio_stream_create(&stream, engine, 0, 0))
		return NULL;
	if (!array_list_append(channels, stream)) {
		audio_stream_destroy(stream);
		return NULL;
	}
	return stream;
}

audio_stream_t *
st_term_pit_play_effect(array_list_t *channels, audio_engine_t *engine, unsigned index)
{
	size_t   count;
	unsigned rate;
	int16_t *mono = pit_decode_voice(index, &count, &rate);
	if (!mono)
		return NULL;
	audio_stream_t *stream = NULL;
	size_t   frames = (size_t)((uint64_t)count * AUDIO_SAMPLE_RATE / rate);
	int16_t *stereo = malloc(frames * AUDIO_FRAME_SIZE);
	if (stereo) {
		for (size_t i = 0; i < frames; ++i) {
			uint64_t position = (uint64_t)i * rate;
			size_t   j        = (size_t)(position / AUDIO_SAMPLE_RATE);
			int      frac     = (int)(position % AUDIO_SAMPLE_RATE);
			int      a = mono[j], b = j + 1 < count ? mono[j + 1] : a;
			int16_t  sample = (int16_t)(a + (int64_t)(b - a) * frac / AUDIO_SAMPLE_RATE);
			stereo[2 * i] = stereo[2 * i + 1] = sample;
		}
		stream = effect_channel(channels, engine);
		if (!stream || audio_stream_append_take(stream, stereo, frames, NULL)) {
			free(stereo);
			stream = NULL;
		}
	}
	free(mono);
	return stream;
}

void
st_term_pit_free_effects(array_list_t *channels)
{
	for (size_t i = 0; i < array_list_count(*channels); ++i)
		audio_stream_destroy((*channels)[i]);
	array_list_free(channels);
}

static bool
sound_configured(void *ctx)
{
	const struct pit_session *p = ctx;
	return st_audio_runtime_is_pull(p->config->audio) || st_audio_runtime_allowed(p->config->audio) != 0;
}

static void
sound(void *ctx, unsigned index, bool wait)
{
	struct pit_session *p = ctx;
	audio_engine_t     *engine;
	if (p->config->audio && !st_audio_runtime_acquire(p->config->audio, &engine)) {
		audio_stream_t *stream = st_term_pit_play_effect(&p->effects, engine, index);
		if (wait && stream)
			(void)audio_stream_drain(stream);
	}
}

static int
play(void *ctx, const uint8_t *track, size_t size)
{
	struct pit_session *p = ctx;
	if (size < 4 || size > 512)
		return IO_ERROR_INVALID_FORMAT;
	st_music_t *music = st_cterm_music_player(st_term_session_cterm(p->session), true);
	if (!music)
		return 0;
	char text[512];
	memcpy(text, track + 3, size - 4);
	text[size - 4] = 0;
	struct st_music_note      *notes;
	size_t                     count;
	bool                       foreground;
	struct st_ansi_music_state state;
	st_ansi_music_init(&state);
	if (!st_ansi_music_parse(text, true, &state, &notes, &count, &foreground)) {
		/* Signup plays track 1 with DOS normal articulation at BIOS tick resolution. */
		for (size_t i = 0; i < count; ++i) {
			notes[i].sound_frames = (uint64_t)5 * PIT_BIOS_TICK_US * AUDIO_SAMPLE_RATE / 1000000;
			notes[i].pause_frames = (uint64_t)PIT_BIOS_TICK_US * AUDIO_SAMPLE_RATE / 1000000;
		}
		if (!count || st_music_queue_notes(music, notes, count))
			free(notes);
	}
	return 0;
}

static bool
tcp_stream(enum st_connection_type type)
{
	switch (type) {
		case ST_CONNECTION_RAW:
		case ST_CONNECTION_TELNET:
		case ST_CONNECTION_TELNET_TLS:
		case ST_CONNECTION_TELNET_WS:
		case ST_CONNECTION_TELNET_WSS:
		case ST_CONNECTION_RLOGIN:
		case ST_CONNECTION_RLOGIN_REVERSED:
		case ST_CONNECTION_SSH:
		case ST_CONNECTION_SSH_NO_AUTH:
		case ST_CONNECTION_MBBS_GHOST:
			return true;
		default:
			return false;
	}
}

int
st_term_pit_run(st_term_session_t *session, const struct st_term_config *config, const bool *stop_requested)
{
	struct pit_session       p = {.session = session, .config = config, .stop_requested = stop_requested};
	struct st_console_config original;
	st_console_snapshot_t   *snapshot = NULL;
	const char              *exit_notice = NULL;
	uint32_t                 caps;

	int status = st_console_capabilities(config->console, &caps);
	if (status || !(caps & ST_CONSOLE_CAP_PIXELS))
		return status ? status : IO_ERROR_NOT_SUPPORTED;
	if (!st_connection_is_connected(config->connection))
		return IO_ERROR_NOT_CONNECTED;
	status = st_term_session_claim_wire(session, &p);
	if (status)
		return status;
	bool binary = st_connection_binary_mode(config->connection);
	status      = st_connection_set_binary_mode(config->connection, true);
	if (!status)
		status = st_cterm_text_boundary(st_term_session_cterm(session));
	if (!status)
		status = st_console_get_config(config->console, &original);
	if (!status)
		status = st_console_snapshot_create(&snapshot, config->console);
	bool installed = false, pointer_saved = false, pointer_visible = false;
	if (!status) {
		struct pit_pointer arrow;
		status = pit_load_pointer(&arrow);
		if (!status) {
			memset(p.pointer.and_mask, 255, sizeof(p.pointer.and_mask));
			memcpy(p.pointer.and_mask, arrow.mask, sizeof(arrow.mask));
			memcpy(p.pointer.xor_mask, arrow.arrow, sizeof(arrow.arrow));
		}
	}
	if (!status)
		status = st_term_session_open_door_page(session, &original, PIT_WIDTH, PIT_HEIGHT, &installed);
	if (!status)
		status = st_console_set_palette(config->console, 0, ega, sizeof(ega) / sizeof(ega[0]));
	if (!status)
		status = st_console_set_cursor(config->console, false, ST_CONSOLE_CURSOR_BLOCK);
	if (!status) {
		status = st_console_get_pointer_visible(config->console, &pointer_visible);
		if (!status) {
			pointer_saved = true;
			status = st_console_set_pointer_visible(config->console, false);
			if (status == IO_ERROR_NOT_SUPPORTED)
				status = 0;
		}
	}
	if (!status) {
		const struct pit_host host = {
		    .wire = {.context = &p, .read = read_byte, .write = send_bytes,
		        .window_activation = tcp_stream(config->connection_type)},
		    .frame       = display_frame,
		    .frame_until = display_frame_until,
		    .draw        = draw,
		    .next        = next,
		    .sound       = sound,
		    .sound_configured = sound_configured,
		    .flush_keys  = flush_keys,
		    .wait_release = wait_release,
		    .music       = play,
		    .local_wait  = local_wait
                };
		status = pit_client_run(&host, &exit_notice);
		if (status == IO_ERROR_CANCELLED)
			status = 0;
	}
	if (installed) {
		int restore = st_console_replace_page(config->console, &original, NULL);
		if (!restore)
			restore = st_console_snapshot_restore(config->console, snapshot, NULL);
		if (restore)
			status = restore;
	}
	if (pointer_saved) {
		int restore = st_console_set_pointer_visible(config->console, pointer_visible);
		if (!status && restore != IO_ERROR_NOT_SUPPORTED)
			status = restore;
	}
	if (!status && exit_notice) {
		size_t length = strlen(exit_notice), used;
		status = st_cterm_write(st_term_session_cterm(session), exit_notice, length, &used);
		if (!status && used != length)
			status = IO_ERROR_IO;
	}
	st_term_pit_free_effects(&p.effects);
	st_console_snapshot_destroy(snapshot);
	int restore = st_connection_set_binary_mode(config->connection, binary);
	st_term_session_release_wire(session, &p);
	if (p.close)
		st_console_post_event(config->console,
		    &(struct st_console_event) {.type = ST_CONSOLE_EVENT_CLOSE});
	return status ? status : restore;
}
