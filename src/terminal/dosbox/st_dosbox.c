/* SyncTERM owns the display and connection throughout a synchronous DOS run. */
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#include <libdosbox/libdosbox.h>

#include "filesystem.h"
#include "path.h"
#include "st_audio_runtime.h"
#include "st_ddofx.h"
#include "st_dos_text.h"
#include "st_dosbox.h"
#include "st_music.h"
#include "st_settings.h"
#include "st_threads.h"
#include "st_time.h"
#include "string_util.h"

#ifdef ST_HAVE_LITERM
 #include "literm.inc"
#endif

struct guest {
	st_console_t                *console;
	const struct st_dosbox_host *host;
	st_term_session_t           *session;
	bool                         close, physical, local_mouse;
	struct dos_text              text;
	audio_stream_t              *pcm, *synth;
	st_music_t                  *midi;
	struct st_console_config     config;
	int                          error;
	uint32_t                     width, height;
	const uint32_t              *frame;
	size_t                       stride;
};

static uint32_t
ticks_ms(void *context)
{
	struct guest *g = context;
	uint64_t now = 0;
	int status = st_time_monotonic_ms(&now);
	if (status && !g->error)
		g->error = status;
	return (uint32_t)now;
}

static void
wait_ms(void *context, uint32_t milliseconds)
{
	(void)context;
	if (milliseconds == 0) {
		st_thread_yield();
		return;
	}
	const struct timespec duration = {
	    .tv_sec = milliseconds / 1000,
	    .tv_nsec = (long)(milliseconds % 1000) * 1000000L,
	};
	(void)st_thread_sleep(&duration, NULL);
}

static int
paint(void *context, const struct st_pixel_buffer *pixels, struct st_console_rect *damage)
{
	struct guest *g = context;
	if (pixels->height != g->height || pixels->width != g->width)
		return IO_ERROR_INVALID_ARGUMENT;
	for (uint32_t y = 0; y < pixels->height; ++y) {
		for (uint32_t x = 0; x < pixels->width; ++x) {
			uint32_t rgb = g->frame[y * g->stride + x];
			st_pixel_buffer_set_solid(pixels, (size_t)y * pixels->width + x,
			    ST_PIXEL_COLOR_RGB_TAG | (rgb & 0xffffff));
		}
	}
	*damage = (struct st_console_rect) {0, 0, pixels->width, pixels->height};
	return 0;
}

static void
frame(void *context, const libdosbox_video_mode *mode, const uint32_t *pixels)
{
	struct guest *g = context;
	if (g->error)
		return;
	if (mode->width != g->width || mode->height != g->height) {
		struct st_console_config config = g->config;
		config.columns                  = 1;
		config.rows                     = 1;
		config.cell_width               = 8;
		config.cell_height              = 16;
		config.pixel_width              = mode->width;
		config.pixel_height             = mode->height;
		config.aspect_width             = (uint32_t)(mode->display_aspect * 1000 + 0.5);
		config.aspect_height            = 1000;
		config.preserve_window_size     = true;
		g->error                        = st_console_reconfigure(g->console, &config);
		if (!g->error)
			g->error = st_console_set_cursor(g->console, false, ST_CONSOLE_CURSOR_BLOCK);
		g->width  = mode->width;
		g->height = mode->height;
	}
	g->frame  = pixels;
	g->stride = mode->pitch_bytes / sizeof(*pixels);
	if (!g->error)
		g->error = st_console_modify_pixels(g->console, paint, g);
	if (!g->error)
		g->error = st_console_present(g->console);
	g->frame = NULL;
}

static void
write_pcm(void *context, const int16_t *samples, uint32_t frames)
{
	struct guest *g = context;
	if (audio_stream_buffered_frames(g->pcm) < AUDIO_SAMPLE_RATE / 4)
		(void)audio_stream_append(g->pcm, samples, frames, NULL);
}

static int
write_midi(void *context, uint8_t byte, uint64_t time_us)
{
	struct guest *g = context;
	(void)time_us;
	return st_music_queue_midi(g->midi, &byte, 1) != IO_ERROR_BUSY;
}

static uint16_t
mouse_position(int32_t value, uint32_t extent)
{
	if (value <= 0 || extent < 2)
		return 0;
	if ((uint32_t)value >= extent - 1)
		return UINT16_MAX;
	return (uint16_t)((uint64_t)value * UINT16_MAX / (extent - 1));
}

/* Match the physical navigation keys emitted alongside translated key events. */
static unsigned
viewer_key(uint16_t evdev)
{
	switch (evdev) {
		case 1:
			return 27;
		case 102:
			return ST_CONSOLE_KEY_HOME;
		case 103:
			return ST_CONSOLE_KEY_UP;
		case 104:
			return ST_CONSOLE_KEY_PAGE_UP;
		case 107:
			return ST_CONSOLE_KEY_END;
		case 108:
			return ST_CONSOLE_KEY_DOWN;
		case 109:
			return ST_CONSOLE_KEY_PAGE_DOWN;
		default:
			return 0;
	}
}

static unsigned
text_coordinate(int32_t pixel, uint32_t extent, unsigned cells)
{
	if (pixel <= 0 || !extent || !cells)
		return 0;
	if ((uint32_t)pixel >= extent)
		return cells - 1;
	return (unsigned)((uint64_t)pixel * cells / extent);
}

static int
local_mouse(struct guest *g, const struct st_console_event *event, bool from_guest)
{
	struct dos_text *t    = &g->text;
	bool             left = (event->data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT) != 0;
	if (!t->visible) {
		if (!left || event->data.mouse.action != ST_CONSOLE_MOUSE_BUTTON || !t->live)
			return 0;
		int status = dos_text_open(t, true);
		if (status)
			return status;
	}
	if (event->data.mouse.wheel_y && !t->transient)
		return dos_text_key(t, event->data.mouse.wheel_y > 0 ? ST_CONSOLE_KEY_UP : ST_CONSOLE_KEY_DOWN);
	unsigned x, y;
	if (from_guest || t->transient) {
		x = text_coordinate(event->data.mouse.pixel_x, from_guest ? g->width : t->pixel_width,
		    t->view_columns);
		y = text_coordinate(event->data.mouse.pixel_y, from_guest ? g->height : t->pixel_height,
		    t->view_rows);
	}
	else {
		x = event->data.mouse.x < 0 ? 0 : (unsigned)event->data.mouse.x;
		y = event->data.mouse.y < 0 ? 0 : (unsigned)event->data.mouse.y;
	}
	if (!t->selecting && (event->data.mouse.action != ST_CONSOLE_MOUSE_BUTTON || y >= t->view_rows))
		return 0;
	return dos_text_mouse(t, x, y, left, (event->data.mouse.modifiers & ST_CONSOLE_MODIFIER_ALT) != 0);
}

static int
input(void *context, libdosbox_input_event *out)
{
	struct guest           *g = context;
	struct st_console_event event;
	if (g->error || g->text.error || g->close)
		return 0;
	/* Events queued before a display switch still belong to the old console. */
	st_console_t *active = g->text.visible ? g->text.viewer : g->console;
	st_console_t *source = g->text.visible ? g->console : g->text.viewer;
	if (!source || st_console_event_try(source, &event)) {
		source = active;
		if (st_console_event_try(source, &event))
			return 0;
	}
	*out = (libdosbox_input_event) {0};
	switch (event.type) {
		case ST_CONSOLE_EVENT_CLOSE:
			g->close = true;
			return 0;
		case ST_CONSOLE_EVENT_FOCUS:
			if (event.data.focus.focused)
				return 0;
			g->physical = false;
			if (g->text.transient)
				g->error = dos_text_close(&g->text);
			else if (g->text.selecting)
				g->error = dos_text_cancel_selection(&g->text);
			out->type = LIBDOSBOX_INPUT_RELEASE_ALL;
			break;
		case ST_CONSOLE_EVENT_PHYSICAL_KEY:
		{
			g->physical = event.data.physical_key.pressed;
			if (event.data.physical_key.evdev == 1
			    && (event.data.physical_key.modifiers & ST_CONSOLE_MODIFIER_CONTROL)) {
				g->error = IO_ERROR_CANCELLED;
				return 0;
			}
			uint16_t code = event.data.physical_key.evdev;
			uint32_t mods = event.data.physical_key.modifiers
			                & ~(ST_CONSOLE_MODIFIER_CAPS_LOCK | ST_CONSOLE_MODIFIER_NUM_LOCK);
			if (mods == DOS_COMMAND_MODIFIER && (code == 24 || code == 48)) {
				if (!g->physical || event.data.physical_key.repeat)
					return 0;
				if (code == 24) {
					g->local_mouse = !g->local_mouse;
					if (g->text.transient)
						g->error = dos_text_close(&g->text);
				}
				else if (!g->text.visible)
					g->error = dos_text_open(&g->text, false);
				out->type = LIBDOSBOX_INPUT_RELEASE_ALL;
				break;
			}
			if (g->text.visible) {
				if (g->physical)
					g->error = dos_text_key(&g->text, viewer_key(code));
				return 0;
			}
			out->type             = LIBDOSBOX_INPUT_KEY;
			out->data.key.evdev   = event.data.physical_key.evdev;
			out->data.key.pressed = event.data.physical_key.pressed;
			break;
		}
		case ST_CONSOLE_EVENT_TEXT:
		case ST_CONSOLE_EVENT_KEY_CODE:
		case ST_CONSOLE_EVENT_CODEPAGE_BYTE:
		case ST_CONSOLE_EVENT_DOORWAY_KEY:
			if (event.type == ST_CONSOLE_EVENT_KEY_CODE && event.data.key.code == 27
			    && (event.data.key.modifiers & ST_CONSOLE_MODIFIER_CONTROL)) {
				g->error = IO_ERROR_CANCELLED;
				return 0;
			}
			if (g->physical
			    && (event.type == ST_CONSOLE_EVENT_TEXT || event.type == ST_CONSOLE_EVENT_KEY_CODE))
				return 0;
			if (g->text.visible) {
				if (event.type == ST_CONSOLE_EVENT_KEY_CODE)
					g->error = dos_text_key(&g->text, event.data.key.code);
				return 0;
			}
			out->type          = LIBDOSBOX_INPUT_BIOS_KEY;
			out->data.bios_key = st_ddofx_bios_key(&event, 0);
			break;
		case ST_CONSOLE_EVENT_MOUSE:
		{
			if (g->local_mouse || g->text.visible) {
				bool visible = g->text.visible;
				g->error     = local_mouse(g, &event, source == g->console);
				if (!visible && g->text.visible) {
					out->type = LIBDOSBOX_INPUT_RELEASE_ALL;
					break;
				}
				return 0;
			}
			uint32_t buttons  = event.data.mouse.buttons;
			out->type         = LIBDOSBOX_INPUT_MOUSE;
			out->data.mouse.x = mouse_position(event.data.mouse.pixel_x, g->width);
			out->data.mouse.y = mouse_position(event.data.mouse.pixel_y, g->height);
			out->data.mouse.buttons =
			    ((buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT) ? LIBDOSBOX_MOUSE_LEFT : 0)
			    | ((buttons & ST_CONSOLE_MOUSE_BUTTON_RIGHT) ? LIBDOSBOX_MOUSE_RIGHT : 0)
			    | ((buttons & ST_CONSOLE_MOUSE_BUTTON_MIDDLE) ? LIBDOSBOX_MOUSE_MIDDLE : 0);
			out->data.mouse.wheel_y = event.data.mouse.wheel_y > 0   ? 1
			                          : event.data.mouse.wheel_y < 0 ? -1
			                                                         : 0;
			break;
		}
		default:
			return 0;
	}
	return 1;
}

static int
carrier(void *context)
{
	struct guest *g = context;
	return st_connection_is_connected(g->host->connection);
}

static int
stop(void *context)
{
	struct guest *g = context;
	return g->error || g->text.error || g->close || (g->session && !carrier(g));
}

static int
peek(void *context, uint32_t offset, uint8_t *byte)
{
	struct guest *g = context;
	/* COM1 has at most a 16-byte receive FIFO. Leave all lookahead in the session. */
	uint8_t bytes[17];
	if (offset >= sizeof(bytes))
		return 0;
	if (st_term_session_read_wire(g->session, g, bytes, offset + 1, false) != (ssize_t)offset + 1)
		return 0;
	*byte = bytes[offset];
	return 1;
}

static void
consume(void *context)
{
	struct guest *g = context;
	uint8_t       byte;
	if (st_term_session_read_wire(g->session, g, &byte, 1, true) != 1)
		g->error = IO_ERROR_IO;
}

static int
transmit(void *context, uint8_t byte)
{
	struct guest *g = context;
	ssize_t       n = st_connection_send_bytes(g->host->connection, &byte, 1, 0);
	if (n < 0 && n != IO_ERROR_WOULD_BLOCK)
		g->error = (int)n;
	return n == 1;
}

static int
run_mapped(const struct st_dosbox_host *host, st_term_session_t *session, const char *program,
    const char *arguments, unsigned baud, const libdosbox_drive *drives, unsigned count)
{
	const libdosbox_api_v2 *api      = libdosbox_get_api(LIBDOSBOX_ABI_V2);
	struct guest            g        = {.host = host, .session = session};
	st_console_t           *previous = host->console;
	uint32_t                caps     = 0, cols, rows;
	if (!api || !host->display || (!previous && st_console_display_active(host->display, &previous))
	    || !previous || st_console_capabilities(previous, &caps) || !(caps & ST_CONSOLE_CAP_PIXELS))
		return IO_ERROR_NOT_SUPPORTED;
	int status;
	struct st_console_config config;
	status = st_console_get_config(previous, &config);
	if (status)
		return status;
	g.config = config;
	cols     = config.columns;
	rows     = config.rows;
	status   = st_console_create_on_display(&g.console, host->display, &config);
	if (status)
		return status;
	g.text.display = host->display;
	g.text.guest   = g.console;
	g.text.limit = st_settings.scrollback_lines > 0 ? (size_t)st_settings.scrollback_lines : 0;
	if (session && host->profile->no_aspect_correction)
		status = st_console_set_aspect_correction(g.console, false);
	if (!status && session)
		status = st_term_session_claim_wire(session, &g);
	if (!status)
		status = st_console_display_activate(host->display, g.console);
	if (!status) {
		audio_engine_t *engine;
		if ((st_audio_runtime_allowed(host->audio) || st_audio_runtime_is_pull(host->audio))
		    && !st_audio_runtime_acquire(host->audio, &engine))
			(void)audio_stream_create(&g.pcm, engine, 0, 0);
		if (st_audio_runtime_midi_allowed(host->audio))
			(void)st_music_create(&g.midi, host->audio, &g.synth);
		const libdosbox_audio  audio  = {.context = &g,
		      .write_pcm                          = g.pcm ? write_pcm : NULL,
		      .write_midi                         = g.midi ? write_midi : NULL};
		const libdosbox_input  keys   = {.next_event = input, .context = &g};
		const libdosbox_video  video  = {.frame_ready = frame,
		      .context                                = &g,
		      .initial_columns                        = cols <= UINT16_MAX ? cols : 0,
		      .initial_rows                           = rows <= UINT16_MAX ? rows : 0};
		const libdosbox_serial serial = {.context = &g,
		    .baud_rate                            = baud,
		    .carrier_present                      = carrier,
		    .peek_rx                              = peek,
		    .consume_rx                           = consume,
		    .write_tx                             = transmit};
		const libdosbox_text   text   = {
		    .context        = &g.text,
		    .screen_changed = dos_screen_changed,
		    .line_scrolled  = dos_line_scrolled,
		};
		const libdosbox_clock clock = {.context = &g, .ticks_ms = ticks_ms, .wait_ms = wait_ms};
		const libdosbox_launch launch = {
		    .flags             = program ? 0 : LIBDOSBOX_LAUNCH_PROMPT,
		    .initial_directory = program ? NULL : "S:\\",
		    .program           = program,
		    .arguments         = arguments,
		    .drives            = drives,
		    .drive_count       = count,
		    .clock             = &clock,
		    .audio             = &audio,
		    .input             = &keys,
		    .video             = &video,
		    .text              = &text,
		    .serial            = session ? &serial : NULL,
		    .context           = &g,
		    .stop_requested    = stop,
#ifdef ST_HAVE_LITERM
		    .files      = runtime,
		    .file_count = sizeof(runtime) / sizeof(runtime[0]),
#endif
		};
		libdosbox_result result;
		libdosbox_status dos = api->run(&launch, &result);
		st_music_destroy(g.midi);
		audio_stream_destroy(g.pcm);
		status = st_console_display_activate(host->display, previous);
		if (!status && g.error != IO_ERROR_CANCELLED)
			status = g.error ? g.error : g.text.error;
		if (!status) {
			switch (dos) {
				case LIBDOSBOX_OK:
				case LIBDOSBOX_STOPPED: break;
				case LIBDOSBOX_INVALID_ARGUMENT: status = IO_ERROR_INVALID_ARGUMENT; break;
				case LIBDOSBOX_BUSY: status = IO_ERROR_BUSY; break;
				case LIBDOSBOX_SERIAL_DISCONNECTED: status = IO_ERROR_NOT_CONNECTED; break;
				case LIBDOSBOX_LOAD_FAILED:
					/* DOS loader errors 2 and 3 mean missing file and missing path. */
					status = result.dos_error == 2 || result.dos_error == 3
					             ? IO_ERROR_NOT_FOUND : IO_ERROR_INVALID_FORMAT;
					break;
				default: status = IO_ERROR_IO; break;
			}
		}
		if (g.close)
			st_console_post_event(previous,
			    &(struct st_console_event) {.type = ST_CONSOLE_EVENT_CLOSE});
	}
	if (session)
		st_term_session_release_wire(session, &g);
	dos_text_dispose(&g.text);
	st_console_destroy(g.console);
	return status;
}


int
st_dosbox_run(const struct st_dosbox_host *host, st_term_session_t *session, const char *program,
    const char *arguments, unsigned baud)
{
	const char *download = host->profile->download_directory;
	if (!download || !*download)
		download = host->paths->download_directory;
	/* The local shell and locally installed programs can update the shared
	 * installation. BBS-supplied clients launch from the per-entry cache. */
	bool shared_writable = !program || ascii_case_starts_with(program, "S:\\");
	const char     *upload   = host->profile->upload_directory;
	libdosbox_drive drives[] = {
	    {.letter = 'C', .path = host->cache},
	    {.letter = 'D', .path = download},
	    {.letter   = 'S',
             .path  = host->paths->dosbox_directory,
             .flags = shared_writable ? 0 : LIBDOSBOX_DRIVE_READ_ONLY},
	    {.letter = 'U', .path = upload, .flags = LIBDOSBOX_DRIVE_READ_ONLY},
	};
	unsigned count = upload && *upload ? 4 : 3;
	char *absolute[4] = {0};
	int status = 0;
	for (unsigned i = 0; i < count && !status; ++i) {
		const char *path = drives[i].path;
		if (!path || !*path) {
			status = IO_ERROR_NOT_FOUND;
			break;
		}
		ptrdiff_t length = path_make_absolute(NULL, 0, path);
		if (length < 0) {
			status = (int)length;
			break;
		}
		absolute[i] = malloc((size_t)length + 1);
		if (!absolute[i]) {
			status = IO_ERROR_OUT_OF_MEMORY;
			break;
		}
		if (path_make_absolute(absolute[i], (size_t)length + 1, path) != length) {
			status = IO_ERROR_INVALID_ARGUMENT;
			break;
		}
		drives[i].path = absolute[i];
		if (drives[i].letter != 'U')
			status = fs_create_directories(drives[i].path);
	}
	if (!status)
		status = run_mapped(host, session, program, arguments, baud, drives, count);
	for (unsigned i = 0; i < count; ++i)
		free(absolute[i]);
	return status;
}
