/* Wayland backend failure-path tests which do not require a compositor. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <poll.h>
#include <stddef.h>
#include <sys/mman.h>

static size_t       unmapped_size;
static unsigned int unmap_count;
static int          test_munmap(void *, size_t);
static int          test_poll(struct pollfd *, nfds_t, int);

#define munmap                  test_munmap
#define poll                    test_poll
#define st_console_wayland_init st_console_wayland_test_unused_init
#include "../console_wayland.c"
#undef st_console_wayland_init
#undef munmap
#undef poll

#include <signal.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/wait.h>

#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
 #include "xdg-decoration-unstable-v1-client.h"
#endif

#define CHECK(expression)                                                                                \
	do {                                                                                             \
		if (!(expression)) {                                                                     \
			fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                                        \
		}                                                                                        \
	} while (0)

enum marshal_mode {
	MARSHAL_OK,
	MARSHAL_POOL_FAIL,
	MARSHAL_BUFFER_FAIL,
	MARSHAL_LISTENER_FAIL,
};

static enum marshal_mode marshal_mode;
static unsigned int      marshal_count;
static int               display_descriptor;
static int               pending_result;
static int               flush_result;
static int               flush_error;
static int               dispatch_result;
static bool              prepare_again;
static unsigned int      prepared_reads, cancelled_reads, completed_reads;
static struct pollfd     waited_fds[3];
static nfds_t            waited_count;
static int               waited_timeout;
static bool              record_wait;

static int
test_poll(struct pollfd *fds, nfds_t count, int timeout)
{
	if (record_wait) {
		waited_count   = count;
		waited_timeout = timeout;
		if (count <= 3)
			memcpy(waited_fds, fds, count * sizeof(*fds));
	}
	return poll(fds, count, timeout);
}

static int
test_munmap(void *address, size_t size)
{
	++unmap_count;
	unmapped_size = size;
	return munmap(address, size);
}

static struct wl_proxy *
fake_marshal(struct wl_proxy *proxy, uint32_t opcode, const struct wl_interface *interface, uint32_t version,
    uint32_t flags, ...)
{
	unsigned int call = ++marshal_count;

	(void)proxy;
	(void)opcode;
	(void)interface;
	(void)version;
	(void)flags;
	if (marshal_mode == MARSHAL_POOL_FAIL)
		return NULL;
	if (marshal_mode == MARSHAL_BUFFER_FAIL && call == 2)
		return NULL;
	return (struct wl_proxy *)(uintptr_t)1;
}

static int
fake_add_listener(struct wl_proxy *proxy, void (**listener)(void), void *data)
{
	(void)proxy;
	(void)listener;
	(void)data;
	return marshal_mode == MARSHAL_LISTENER_FAIL ? -1 : 0;
}

static uint32_t
fake_get_version(struct wl_proxy *proxy)
{
	(void)proxy;
	return 1;
}

static int
fake_get_fd(struct wl_display *display)
{
	(void)display;
	return display_descriptor;
}

static int
fake_dispatch_pending(struct wl_display *display)
{
	(void)display;
	return pending_result;
}

static int
fake_flush(struct wl_display *display)
{
	(void)display;
	if (flush_result < 0)
		errno = flush_error;
	return flush_result;
}

static int
fake_prepare_read(struct wl_display *display)
{
	(void)display;
	if (prepare_again) {
		prepare_again = false;
		errno = EAGAIN;
		return -1;
	}
	++prepared_reads;
	return 0;
}

static void
fake_cancel_read(struct wl_display *display)
{
	(void)display;
	++cancelled_reads;
}

static int
fake_read_events(struct wl_display *display)
{
	(void)display;
	++completed_reads;
	return dispatch_result;
}

static int
fake_dispatch(struct wl_display *display)
{
	(void)display;
	return dispatch_result;
}

static void
install_buffer_fakes(struct st_wayland_api *saved, enum marshal_mode mode)
{
	*saved = st_wayland_api;
	memset(&st_wayland_api, 0, sizeof(st_wayland_api));
	marshal_mode                       = mode;
	marshal_count                      = 0;
	st_wayland_api.proxy_marshal_flags = fake_marshal;
	st_wayland_api.proxy_add_listener  = fake_add_listener;
	st_wayland_api.proxy_get_version   = fake_get_version;
}

static void
fake_destroy_pointer(struct wl_proxy *proxy)
{
	(void)proxy;
}

static int
test_mouse_presence(void)
{
	struct st_wayland_api      saved;
	struct state               state   = {0};
	const st_console_display_t display = {.backend_state = &state};
	struct wl_seat            *seat    = (struct wl_seat *)(uintptr_t)1;

	atomic_init(&state.mouse_present, false);
	install_buffer_fakes(&saved, MARSHAL_OK);
	st_wayland_api.proxy_destroy = fake_destroy_pointer;
	CHECK(!mouse_present(&display));
	seat_capabilities(&state, seat, WL_SEAT_CAPABILITY_POINTER);
	CHECK(mouse_present(&display) && marshal_count == 1);
	seat_capabilities(&state, seat, 0);
	CHECK(!mouse_present(&display) && state.pointer == NULL);
	marshal_mode = MARSHAL_LISTENER_FAIL;
	seat_capabilities(&state, seat, WL_SEAT_CAPABILITY_POINTER);
	CHECK(!mouse_present(&display) && state.pointer == NULL && marshal_count == 2);
	marshal_mode = MARSHAL_OK;
	seat_capabilities(&state, seat, WL_SEAT_CAPABILITY_POINTER);
	CHECK(mouse_present(&display) && marshal_count == 3);
	seat_capabilities(&state, seat, 0);
	st_wayland_api = saved;
	return 0;
}

static int
test_background_buffer(void)
{
	struct st_wayland_api saved;
	struct state          state  = {.shm = (struct wl_shm *)(uintptr_t)1};
	struct buffer         buffer = {.state = &state};

	install_buffer_fakes(&saved, MARSHAL_OK);
	CHECK(buffer_create(&state, &buffer, 8, 4, WL_SHM_FORMAT_XRGB8888) == 0);
	for (size_t i = 0; i < 8U * 4U; ++i)
		CHECK(buffer.pixels[i] == 0);
	buffer_destroy(&buffer);
	st_wayland_api = saved;
	return 0;
}

static int
test_mapping_cleanup(void)
{
	static const enum marshal_mode modes[] = {
	    MARSHAL_POOL_FAIL,
	    MARSHAL_BUFFER_FAIL,
	    MARSHAL_LISTENER_FAIL,
	};

	for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
		struct st_wayland_api saved;
		struct state          state  = {.shm = (struct wl_shm *)(uintptr_t)1};
		struct buffer         buffer = {.state = &state};

		install_buffer_fakes(&saved, modes[i]);
		unmap_count   = 0;
		unmapped_size = 0;
		CHECK(buffer_create(&state, &buffer, 8, 4, WL_SHM_FORMAT_XRGB8888) == IO_ERROR_IO);
		CHECK(unmap_count == 1);
		CHECK(unmapped_size == 8U * 4U * sizeof(uint32_t));
		CHECK(buffer.pixels == NULL);
		CHECK(buffer.size == 0);
		CHECK(buffer.state == &state);
		st_wayland_api = saved;
	}
	return 0;
}

static atomic_uint prepared_frames;
static atomic_bool frame_shown;

static int
count_prepared_frame(st_console_t *console)
{
	struct state *state = console->display->backend_state;
	atomic_fetch_add(&prepared_frames, 1);
	return st_console_bitmap_prepare_frame(state->presenter, console, now_ms());
}

static int
show_counted_frame(st_console_display_t *display)
{
	int status = draw(display->backend_state, NULL, false);
	atomic_store(&frame_shown, status == 0);
	return status;
}

static int
test_busy_buffers_skip(void)
{
	const struct st_console_display_config display_config = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config console_config = {
	    .columns      = 2,
	    .rows         = 2,
	    .cell_width   = 1,
	    .cell_height  = 1,
	    .wrap         = true,
	};
	static const struct st_console_backend_ops ops = {
	    .presents_pixels  = true,
	    .deferred_present = true,
	    .prepare_frame    = count_prepared_frame,
	    .show_frame       = show_counted_frame,
	};
	struct st_wayland_api saved;
	struct state          state   = {0};
	struct buffer        *result  = (struct buffer *)(uintptr_t)1;
	st_console_t         *console = NULL;

	state.buffers[0].busy = true;
	state.buffers[1].busy = true;
	state.window_width    = 2;
	state.window_height   = 2;
	CHECK(get_buffer(&state, 8, 16, &result) == IO_ERROR_WOULD_BLOCK);
	CHECK(result == NULL);
	CHECK(st_console_create(&console, &display_config, &console_config) == 0);
	CHECK(st_console_bitmap_presenter_create(&state.presenter, console) == 0);
	install_buffer_fakes(&saved, MARSHAL_OK);
	st_wayland_api.display_flush = fake_flush;
	state.console_display        = console->display;
	state.shm                    = (struct wl_shm *)(uintptr_t)1;
	state.video_surface          = (struct wl_surface *)(uintptr_t)1;
	state.surface                = (struct wl_surface *)(uintptr_t)1;
	state.video_subsurface       = (struct wl_subsurface *)(uintptr_t)1;
	state.buffers[0].state = state.buffers[1].state = &state;
	CHECK(draw(&state, console, true) == 0);
	CHECK(state.waiting_for_buffer && console->display->frame_pending);
	buffer_release(&state.buffers[0], NULL);
	CHECK(!state.waiting_for_buffer && !console->display->frame_pending);
	CHECK(console->display->presentation_requested && console->display->repaint_requested);
	buffer_release(&state.buffers[1], NULL);
	CHECK(draw(&state, console, true) == 0);
	CHECK(state.buffers[0].busy && !console->display->frame_pending);

	/* Keep the previous black background attached while committing a resized one. */
	buffer_release(&state.buffers[0], NULL);
	top_configure(&state, NULL, 3, 2, &(struct wl_array) {0});
	CHECK(draw(&state, console, true) == 0);
	CHECK(state.backgrounds[0].busy && state.backgrounds[1].busy && !console->display->frame_pending);
	top_configure(&state, NULL, 2, 2, &(struct wl_array) {0});
	CHECK(console->display->frame_pending);
	buffer_release(&state.buffers[0], NULL);
	CHECK(console->display->frame_pending);
	buffer_release(&state.backgrounds[0], NULL);
	CHECK(!console->display->frame_pending);
	CHECK(draw(&state, console, true) == 0);
	CHECK(draw(&state, console, true) == 0);
	CHECK(state.buffers[1].busy && console->display->frame_pending);
	buffer_release(&state.backgrounds[0], NULL);
	CHECK(console->display->frame_pending);

	console->display->repaint_requested = false;
	console->display->backend_state     = &state;
	console->display->backend_ops       = &ops;
	console->display->window_presenter  = state.presenter;
	CHECK(st_console_start_presentation_worker(console) == 0);
	for (unsigned i = 1; i <= 10; ++i)
		CHECK(st_console_set_pixel(console, 1, 1, ST_CONSOLE_COLOR_RGB_VALUE(i, 0, 0)) == 0);
	(void)st_thread_sleep(&(struct timespec) {.tv_nsec = 50000000}, NULL);
	CHECK(atomic_load(&prepared_frames) == 0);
	buffer_release(&state.buffers[0], NULL);
	for (unsigned i = 0; i < 200 && !atomic_load(&frame_shown); ++i)
		(void)st_thread_sleep(&(struct timespec) {.tv_nsec = 10000000}, NULL);
	CHECK(atomic_load(&frame_shown) && atomic_load(&prepared_frames) == 1);
	CHECK((state.buffers[0].pixels[3] & 0xffffff) == (10U << 16));
	st_console_destroy(console);
	for (size_t i = 0; i < 2; ++i) {
		buffer_destroy(&state.buffers[i]);
		buffer_destroy(&state.backgrounds[i]);
	}
	st_console_bitmap_presenter_destroy(state.presenter);
	st_wayland_api = saved;
	return 0;
}

static int
prepare_worker_state(struct state *state, int display_pair[2])
{
	memset(state, 0, sizeof(*state));
	state->display = (struct wl_display *)(uintptr_t)1;
	state->wake[0] = state->wake[1] = -1;
	if (pipe(state->wake) != 0)
		return -1;
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, display_pair) != 0) {
		(void)close(state->wake[0]);
		(void)close(state->wake[1]);
		state->wake[0] = state->wake[1] = -1;
		return -1;
	}
	display_descriptor = display_pair[0];
	pending_result     = 0;
	flush_result       = 0;
	flush_error        = 0;
	dispatch_result    = 0;
	memset(&st_wayland_api, 0, sizeof(st_wayland_api));
	st_wayland_api.display_get_fd           = fake_get_fd;
	st_wayland_api.display_prepare_read     = fake_prepare_read;
	st_wayland_api.display_cancel_read      = fake_cancel_read;
	st_wayland_api.display_read_events      = fake_read_events;
	st_wayland_api.display_dispatch_pending = fake_dispatch_pending;
	st_wayland_api.display_flush            = fake_flush;
	st_wayland_api.display_dispatch         = fake_dispatch;
	return 0;
}

static void
close_worker_state(struct state *state, int display_pair[2])
{
	if (state->wake[0] >= 0) {
		(void)close(state->wake[0]);
		(void)close(state->wake[1]);
	}
	if (display_pair[0] >= 0)
		(void)close(display_pair[0]);
	if (display_pair[1] >= 0)
		(void)close(display_pair[1]);
}

static int
test_worker_waits(void)
{
	struct st_wayland_api saved = st_wayland_api;
	struct state          state;
	int                   display_pair[2], clipboard_pipe[2];
	static char           clipboard[65538];

	CHECK(prepare_worker_state(&state, display_pair) == 0);
	/* A readable display ends each wait through fake_read_events(). */
	CHECK(write(display_pair[1], "x", 1) == 1);
	dispatch_result = -1;
	record_wait = true;
	prepare_again = true;
	prepared_reads = cancelled_reads = completed_reads = 0;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	CHECK(!prepare_again && prepared_reads == 1 && completed_reads == 1 && cancelled_reads == 0);
	CHECK(waited_count == 2 && waited_timeout == -1);
	CHECK(waited_fds[0].events == POLLIN && waited_fds[1].events == POLLIN);

	flush_result = -1;
	flush_error  = EAGAIN;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	CHECK(waited_timeout == -1 && waited_fds[0].events == (POLLIN | POLLOUT));

	flush_result      = 0;
	state.repeat_key  = 1;
	state.repeat_rate = 5;
	state.repeat_next = now_ms() + 60000;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	CHECK(waited_timeout > 2000 && waited_timeout <= 60000);

	memset(clipboard, 'x', sizeof(clipboard) - 1);
	state.clipboard = clipboard;
	CHECK(pipe(clipboard_pipe) == 0);
	source_send(&state, NULL, "text/plain", clipboard_pipe[1]);
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	CHECK(waited_count == 3 && waited_timeout > 0 && waited_timeout <= 2000);
	CHECK(waited_fds[2].fd == clipboard_pipe[1] && waited_fds[2].events == POLLOUT);
	close_clipboard_send(state.clipboard_sends);
	state.clipboard_sends = NULL;
	(void)close(clipboard_pipe[0]);

	state.repeat_next = now_ms() - 500;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	CHECK(waited_count == 2 && waited_timeout > 0 && waited_timeout <= 200);
	state.repeat_key = 0;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	CHECK(waited_timeout == -1);
	record_wait = false;
	close_worker_state(&state, display_pair);
	st_wayland_api = saved;
	return 0;
}

static int
test_worker_failures(void)
{
	struct st_wayland_api saved = st_wayland_api;
	struct state          state;
	int                   display_pair[2] = {-1, -1};
	char                  byte            = 0;

	CHECK(prepare_worker_state(&state, display_pair) == 0);
	pending_result = -1;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	close_worker_state(&state, display_pair);

	display_pair[0] = display_pair[1] = -1;
	CHECK(prepare_worker_state(&state, display_pair) == 0);
	flush_result = -1;
	flush_error  = EPIPE;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	close_worker_state(&state, display_pair);

	display_pair[0] = display_pair[1] = -1;
	CHECK(prepare_worker_state(&state, display_pair) == 0);
	CHECK(write(display_pair[1], &byte, 1) == 1);
	dispatch_result = -1;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	close_worker_state(&state, display_pair);

	display_pair[0] = display_pair[1] = -1;
	CHECK(prepare_worker_state(&state, display_pair) == 0);
	(void)close(display_pair[1]);
	display_pair[1] = -1;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	close_worker_state(&state, display_pair);

	display_pair[0] = display_pair[1] = -1;
	CHECK(prepare_worker_state(&state, display_pair) == 0);
	(void)close(display_pair[0]);
	display_pair[0] = -1;
	CHECK(worker_loop(&state) == IO_ERROR_IO);
	close_worker_state(&state, display_pair);

	CHECK(prepared_reads == completed_reads + cancelled_reads);
	CHECK(cancelled_reads > 0);
	CHECK(!terminal_poll_event(0));
	CHECK(!terminal_poll_event(POLLIN));
	CHECK(terminal_poll_event(POLLHUP));
	CHECK(terminal_poll_event(POLLERR));
	CHECK(terminal_poll_event(POLLNVAL));
	st_wayland_api = saved;
	return 0;
}

struct reader_state {
	int    descriptor;
	char  *text;
	size_t capacity;
	size_t used;
};

static int
read_clipboard(void *argument)
{
	struct reader_state *reader = argument;

	while (reader->used < reader->capacity) {
		ssize_t amount =
		    read(reader->descriptor, reader->text + reader->used, reader->capacity - reader->used);

		if (amount > 0)
			reader->used += (size_t)amount;
		else if (amount == 0)
			break;
		else if (errno != EINTR)
			break;
	}
	(void)close(reader->descriptor);
	return 0;
}

static int
test_pointer_surface_coordinates(void)
{
	const struct st_console_display_config display_config = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config geometry = {
	    .columns     = 80,
	    .rows        = 25,
	    .cell_width  = 8,
	    .cell_height = 16,
	};
	st_console_display_t   *display = NULL;
	st_console_t           *console = NULL;
	struct st_console_event event;
	struct state            state = {
	    .surface       = (struct wl_surface *)(uintptr_t)1,
	    .video_surface = (struct wl_surface *)(uintptr_t)2,
	    .frame =
		{
			.destination   = {.x = 20, .y = 30, .width = 1280, .height = 800},
			.source_width  = 640,
			.source_height = 400,
			.cell_width    = 8,
			.cell_height   = 16,
			},
	};
	CHECK(st_console_display_create(&display, &display_config) == 0);
	CHECK(st_console_create_on_display(&console, display, &geometry) == 0);
	state.console_display = display;
	/* Entry can be followed by a click without any motion event. */
	pointer_enter(&state, NULL, 1, state.video_surface, wl_fixed_from_int(160), wl_fixed_from_int(64));
	pointer_button(&state, NULL, 2, 0, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
	CHECK(st_console_event_try(console, &event) == 0);
	CHECK(event.type == ST_CONSOLE_EVENT_MOUSE && event.data.mouse.x == 10 && event.data.mouse.y == 2
	      && event.data.mouse.pixel_x == 80 && event.data.mouse.pixel_y == 32);
	pointer_motion(&state, NULL, 0, wl_fixed_from_int(176), wl_fixed_from_int(96));
	CHECK(st_console_event_try(console, &event) == 0);
	CHECK(event.data.mouse.x == 11 && event.data.mouse.y == 3);
	pointer_button(&state, NULL, 3, 0, 0x110, WL_POINTER_BUTTON_STATE_RELEASED);
	CHECK(st_console_event_try(console, &event) == 0);
	CHECK(event.data.mouse.x == 11 && event.data.mouse.y == 3 && event.data.mouse.buttons == 0);
	pointer_axis(&state, NULL, 0, WL_POINTER_AXIS_VERTICAL_SCROLL, wl_fixed_from_int(1));
	CHECK(st_console_event_try(console, &event) == 0);
	CHECK(event.data.mouse.x == 11 && event.data.mouse.y == 3);
	pointer_leave(&state, NULL, 4, state.video_surface);
	/* Background coordinates already include the video offset. */
	pointer_enter(&state, NULL, 5, state.surface, wl_fixed_from_int(180), wl_fixed_from_int(94));
	pointer_button(&state, NULL, 6, 0, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
	CHECK(st_console_event_try(console, &event) == 0);
	CHECK(event.data.mouse.x == 10 && event.data.mouse.y == 2);
	st_console_destroy(console);
	st_console_display_destroy(display);
	return 0;
}

static int
test_clipboard_send(void)
{
	pid_t child = fork();
	int   status;

	CHECK(child >= 0);
	if (child == 0) {
		char         text[] = "clipboard";
		struct state state  = {.clipboard = text};
		int          descriptors[2];

		if (signal(SIGPIPE, SIG_DFL) == SIG_ERR || pipe(descriptors) != 0)
			_exit(2);
		(void)close(descriptors[0]);
		source_send(&state, NULL, "text/plain;charset=utf-8", descriptors[1]);
		service_clipboard_sends(&state);
		if (state.clipboard_sends != NULL)
			_exit(3);
		_exit(0);
	}
	CHECK(waitpid(child, &status, 0) == child);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);

	{
		const size_t        length      = 1024U * 1024U;
		char               *source      = malloc(length + 1);
		char               *destination = malloc(length);
		struct state        state       = {.clipboard = source};
		struct reader_state reader;
		st_thread_t         thread;
		int                 descriptors[2];

		CHECK(source != NULL && destination != NULL);
		for (size_t i = 0; i < length; ++i)
			source[i] = (char)('A' + i % 23);
		source[length] = '\0';
		CHECK(pipe(descriptors) == 0);
		reader = (struct reader_state) {
		    .descriptor = descriptors[0],
		    .text       = destination,
		    .capacity   = length,
		};
		CHECK(st_thread_create(&thread, read_clipboard, &reader) == ST_THREAD_SUCCESS);
		source_send(&state, NULL, "text/plain;charset=utf-8", descriptors[1]);
		while (state.clipboard_sends != NULL)
			service_clipboard_sends(&state);
		CHECK(st_thread_join(thread, NULL) == ST_THREAD_SUCCESS);
		CHECK(reader.used == length);
		CHECK(memcmp(source, destination, length) == 0);
		free(destination);
		free(source);
	}
	return 0;
}

static struct {
	unsigned int  sources;
	unsigned int  regular_sets, utf8, plain;
	uint32_t      regular_serial;
	bool          invalid;
	struct state *hold_state;
	int           held_fd;
} clipboard_calls;

static void
clipboard_destroy(struct wl_proxy *proxy)
{
	(void)proxy;
}

static int
clipboard_listener(struct wl_proxy *proxy, void (**listener)(void), void *data)
{
	(void)proxy;
	(void)listener;
	(void)data;
	return 0;
}

static struct wl_proxy *
clipboard_marshal(struct wl_proxy *proxy, uint32_t opcode, const struct wl_interface *interface, uint32_t version,
    uint32_t flags, ...)
{
	va_list   args;
	uintptr_t object = (uintptr_t)proxy;
	(void)version;
	if (interface != NULL) {
		if (interface == &wl_data_source_interface)
			return (struct wl_proxy *)(uintptr_t)(100 + ++clipboard_calls.sources);
		clipboard_calls.invalid = true;
		return NULL;
	}
	if ((flags & WL_MARSHAL_FLAG_DESTROY) != 0) {
		clipboard_destroy(proxy);
		return NULL;
	}
	va_start(args, flags);
	if (object >= 100 && opcode == WL_DATA_SOURCE_OFFER) {
		const char *mime = va_arg(args, const char *);
		if (strcmp(mime, "text/plain;charset=utf-8") == 0)
			++clipboard_calls.utf8;
		else if (strcmp(mime, "text/plain") == 0)
			++clipboard_calls.plain;
		else
			clipboard_calls.invalid = true;
	}
	else if (object == 2 && opcode == WL_DATA_DEVICE_SET_SELECTION) {
		(void)va_arg(args, struct wl_data_source *);
		clipboard_calls.regular_serial = va_arg(args, uint32_t);
		++clipboard_calls.regular_sets;
	}
	else if (object == 10) {
		const char *mime = va_arg(args, const char *);
		int         fd   = va_arg(args, int);
		const char *text = "clipboard peer";
		if (clipboard_calls.hold_state != NULL) {
			struct state *state = clipboard_calls.hold_state;
			(void)st_mutex_lock(&state->mutex);
			clipboard_calls.held_fd = dup(fd);
			(void)st_condition_broadcast(&state->changed);
			(void)st_mutex_unlock(&state->mutex);
		}
		else if (strcmp(mime, "text/plain;charset=utf-8") != 0
		         || write(fd, text, strlen(text)) != (ssize_t)strlen(text))
			clipboard_calls.invalid = true;
	}
	else {
		clipboard_calls.invalid = true;
	}
	va_end(args);
	return NULL;
}

static int
test_clipboard_protocol(void)
{
	struct st_wayland_api saved = st_wayland_api;
	struct state          state = {
	    .data_manager = (struct wl_data_device_manager *)(uintptr_t)1,
	    .data_device  = (struct wl_data_device *)(uintptr_t)2,
	    .wake         = {-1, -1},
	};
	char *result = NULL;
	int   display_pair[2];
	CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, display_pair) == 0);
	display_descriptor = display_pair[0];
	memset(&clipboard_calls, 0, sizeof(clipboard_calls));
	st_wayland_api.proxy_marshal_flags = clipboard_marshal;
	st_wayland_api.proxy_add_listener  = clipboard_listener;
	st_wayland_api.proxy_get_version   = fake_get_version;
	st_wayland_api.proxy_destroy       = clipboard_destroy;
	st_wayland_api.display_get_fd      = fake_get_fd;
	st_wayland_api.display_flush       = fake_flush;
	flush_result                       = 0;
	CHECK(set_clipboard(&state, "no input") == IO_ERROR_NOT_SUPPORTED);
	CHECK(clipboard_calls.regular_sets == 0);
	pointer_button(&state, NULL, 51, 0, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
	pointer_button(&state, NULL, 52, 0, 0x110, WL_POINTER_BUTTON_STATE_RELEASED);
	CHECK(set_clipboard(&state, "Caf\xc3\xa9") == 0);
	CHECK(clipboard_calls.regular_sets == 1);
	CHECK(clipboard_calls.utf8 == 1 && clipboard_calls.plain == 1);
	CHECK(clipboard_calls.regular_serial == 52);
	CHECK(get_clipboard(&state, &result) == 0 && strcmp(result, "Caf\xc3\xa9") == 0);
	free(result);
	source_cancelled(&state, state.selection_source);
	CHECK(state.selection_source == NULL);
	device_offer(&state, NULL, (struct wl_data_offer *)(uintptr_t)10);
	offer_mime(state.pending_offers, state.pending_offers->object, "text/plain;charset=utf-8");
	device_selection(&state, NULL, state.pending_offers->object);
	CHECK(get_clipboard(&state, &result) == 0 && strcmp(result, "clipboard peer") == 0);
	free(result);
	objects_destroy(&state);
	CHECK(!clipboard_calls.invalid);
	CHECK(close(display_pair[0]) == 0 && close(display_pair[1]) == 0);
	st_wayland_api = saved;
	return 0;
}

static int
one_command(void *context)
{
	pending(context);
	return 0;
}

static int
test_clipboard_wait_commands(void)
{
	struct st_wayland_api saved = st_wayland_api;
	for (unsigned outcome = 0; outcome < 3; ++outcome) {
		struct state    state;
		struct offer    offer        = {.object = (struct wl_data_offer *)(uintptr_t)10, .utf8 = true};
		char           *text         = NULL;
		struct command  read_command = {.type = CMD_GET_CLIPBOARD, .data.text_result = &text};
		struct command  activate     = {.type = CMD_ACTIVATE, .data.console = NULL};
		int             display_pair[2];
		st_thread_t     worker_thread;
		struct timespec deadline;

		CHECK(prepare_worker_state(&state, display_pair) == 0);
		CHECK(st_mutex_init(&state.mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
		CHECK(st_condition_init(&state.changed) == ST_THREAD_SUCCESS);
		memset(&clipboard_calls, 0, sizeof(clipboard_calls));
		clipboard_calls.hold_state         = &state;
		clipboard_calls.held_fd            = -1;
		st_wayland_api.proxy_marshal_flags = clipboard_marshal;
		st_wayland_api.proxy_get_version   = fake_get_version;
		state.selection_offer              = &offer;
		state.command                      = &read_command;
		CHECK(write(state.wake[1], "x", 1) == 1);
		CHECK(st_thread_create(&worker_thread, one_command, &state) == ST_THREAD_SUCCESS);
		CHECK(st_time_utc_deadline_after_ms(&deadline, 3000) == 0);
		CHECK(st_mutex_lock(&state.mutex) == ST_THREAD_SUCCESS);
		while (clipboard_calls.held_fd < 0)
			CHECK(
			    st_condition_timedwait(&state.changed, &state.mutex, &deadline) == ST_THREAD_SUCCESS);
		CHECK(st_mutex_unlock(&state.mutex) == ST_THREAD_SUCCESS);
		/* Use the same native queue as PRESENT, without a real compositor. */
		CHECK(submit(&state, &activate) == 0);
		CHECK(st_mutex_lock(&state.mutex) == ST_THREAD_SUCCESS);
		CHECK(!read_command.done);
		CHECK(st_mutex_unlock(&state.mutex) == ST_THREAD_SUCCESS);
		if (outcome == 0)
			CHECK(write(clipboard_calls.held_fd, "delayed", 7) == 7);
		if (outcome != 2)
			CHECK(close(clipboard_calls.held_fd) == 0);
		CHECK(st_thread_join(worker_thread, NULL) == ST_THREAD_SUCCESS);
		CHECK(read_command.done && read_command.result == (outcome == 2 ? IO_ERROR_TIMED_OUT : 0));
		if (outcome != 2)
			CHECK(strcmp(text, outcome == 0 ? "delayed" : "") == 0);
		else
			CHECK(close(clipboard_calls.held_fd) == 0);
		CHECK(state.command == NULL && !clipboard_calls.invalid);
		free(text);
		st_condition_destroy(&state.changed);
		st_mutex_destroy(&state.mutex);
		close_worker_state(&state, display_pair);
	}
	st_wayland_api = saved;
	return 0;
}

static int
test_clipboard_stalled_send(void)
{
	for (unsigned shutdown = 0; shutdown < 2; ++shutdown) {
		struct state state = {0};
		int          descriptors[2];
		state.clipboard = malloc(1024 * 1024 + 1);
		CHECK(state.clipboard != NULL);
		memset(state.clipboard, 'x', 1024 * 1024);
		state.clipboard[1024 * 1024] = 0;
		CHECK(pipe(descriptors) == 0);
		source_send(&state, NULL, "text/plain;charset=utf-8", descriptors[1]);
		CHECK(state.clipboard_sends != NULL);
		/* The receiver never consumes its pipe. Servicing must return, and
		 * the transfer owns a snapshot independent of clipboard replacement. */
		free(state.clipboard);
		state.clipboard = NULL;
		service_clipboard_sends(&state);
		CHECK(state.clipboard_sends != NULL);
		if (shutdown)
			objects_destroy(&state);
		else {
			state.clipboard_sends->started = now_ms() - 2000;
			service_clipboard_sends(&state);
		}
		CHECK(state.clipboard_sends == NULL);
		CHECK(fcntl(descriptors[1], F_GETFD) == -1 && errno == EBADF);
		CHECK(close(descriptors[0]) == 0);
	}
	{
		struct state state = {.clipboard = copy_text("x")};
		int          descriptors[17][2];
		CHECK(state.clipboard != NULL);
		for (size_t i = 0; i < 17; ++i) {
			CHECK(pipe(descriptors[i]) == 0);
			source_send(&state, NULL, "text/plain;charset=utf-8", descriptors[i][1]);
		}
		CHECK(fcntl(descriptors[16][1], F_GETFD) == -1 && errno == EBADF);
		objects_destroy(&state);
		for (size_t i = 0; i < 17; ++i) {
			CHECK(fcntl(descriptors[i][1], F_GETFD) == -1 && errno == EBADF);
			CHECK(close(descriptors[i][0]) == 0);
		}
	}
	return 0;
}

static int
test_worker_completion(void)
{
	const struct st_console_display_config display_config = {
	    .backend = ST_CONSOLE_BACKEND_HEADLESS,
	};
	const struct st_console_config console_config = {
	    .columns = 2,
	    .rows    = 2,
	    .wrap    = true,
	};
	struct st_console_event event;
	st_console_t           *console = NULL;
	struct command          command = {0};
	struct command          later   = {0};
	struct state            state   = {.command = &command};

	CHECK(st_console_create(&console, &display_config, &console_config) == 0);
	state.console_display = console->display;
	CHECK(st_mutex_init(&state.mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
	CHECK(st_condition_init(&state.changed) == ST_THREAD_SUCCESS);
	worker_finish(&state, IO_ERROR_IO);
	CHECK(state.failed);
	CHECK(state.close_posted);
	CHECK(state.command == NULL);
	CHECK(command.done && command.result == IO_ERROR_IO);
	worker_finish(&state, IO_ERROR_IO);
	CHECK(st_console_event_try(console, &event) == 0);
	CHECK(event.type == ST_CONSOLE_EVENT_CLOSE);
	CHECK(st_console_event_try(console, &event) == IO_ERROR_WOULD_BLOCK);
	CHECK(submit(&state, &later) == IO_ERROR_IO);
	st_condition_destroy(&state.changed);
	st_mutex_destroy(&state.mutex);
	st_console_destroy(console);

	memset(&state, 0, sizeof(state));
	state.stop = true;
	CHECK(st_mutex_init(&state.mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
	CHECK(st_condition_init(&state.changed) == ST_THREAD_SUCCESS);
	worker_finish(&state, 0);
	CHECK(!state.close_posted);
	st_condition_destroy(&state.changed);
	st_mutex_destroy(&state.mutex);
	return 0;
}

static int
test_native_pixel_geometry(void)
{
	/* A 640 pixel raster takes 320 surface units on a 2x desktop. */
	CHECK(surface_extent(640, 240) == 320 && pixel_extent(320, 240) == 640);
	CHECK(surface_extent(640, 150) == 512 && pixel_extent(512, 150) == 640);
	/* Pad an unrepresentable edge instead of stretching the raster to fit. */
	CHECK(surface_extent(641, 240) == 321 && pixel_extent(321, 240) == 642);
	CHECK(surface_extent(803, 150) == 642 && pixel_extent(642, 150) == 803);
	CHECK(pointer_pixel(wl_fixed_from_double(4.5), 240) == 9);
	CHECK(pointer_pixel(wl_fixed_from_double(-0.25), 240) == -1);
	return 0;
}

static int
test_native_pixel_frame(void)
{
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config config  = {.columns = 3, .rows = 3, .cell_width = 1, .cell_height = 1};
	st_console_t                  *console = NULL;
	struct st_wayland_api          saved;
	struct output                  output = {.object = (struct wl_output *)(uintptr_t)1, .scale = 2};
	struct state                   state  = {
	    .outputs         = &output,
	    .window_width    = 5,
	    .window_height   = 3,
	    .window_geometry = {3, 3, 0, 0, false},
	    .shm             = (struct wl_shm *)(uintptr_t)1,
	    .surface         = (struct wl_surface *)(uintptr_t)2,
	    .video_surface   = (struct wl_surface *)(uintptr_t)3,
	    .window_viewport = (struct wp_viewport *)(uintptr_t)4,
	};
	struct buffer *buffer = &state.buffers[0];

	CHECK(st_console_create(&console, &display, &config) == 0);
	CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
	CHECK(st_console_bitmap_presenter_create(&state.presenter, console) == 0);
	state.console_display = console->display;
	install_buffer_fakes(&saved, MARSHAL_OK);
	st_wayland_api.display_flush = fake_flush;
	flush_result                 = 0;
	output.state                 = &state;
	for (uint32_t y = 0; y < 3; ++y)
		for (uint32_t x = 0; x < 3; ++x)
			CHECK(
			    st_console_set_pixel(console, x, y, ST_CONSOLE_COLOR_RGB_VALUE(x + 1, y + 1, 7)) == 0);
	window_enter(&state, state.surface, output.object);
	CHECK(window_scale(&state) == 240);
	CHECK(draw(&state, console, true) == 0);
	/* A 5x3 window has a one-pixel left margin and needs a 6x4 backing at 2x. */
	CHECK(buffer->width == 6 && buffer->height == 4 && state.frame.destination.x == 1);
	for (uint32_t y = 0; y < 4; ++y) {
		for (uint32_t x = 0; x < 6; ++x) {
			uint32_t expected = y < 3 && x >= 1 && x <= 3 ? (x << 16) + ((y + 1) << 8) + 7 : 0;
			CHECK((buffer->pixels[y * 6 + x] & 0xffffff) == expected);
		}
	}
	buffer_release(buffer, NULL);
	CHECK(st_console_begin_update(console) == 0);
	CHECK(st_console_set_pixel(console, 2, 1, ST_CONSOLE_COLOR_RGB_VALUE(9, 8, 7)) == 0);
	CHECK(draw(&state, console, false) == 0);
	CHECK((buffer->pixels[9] & 0xffffff) == 0x090807 && buffer->pixels[10] == 0);
	CHECK(st_console_end_update(console) == 0);
	buffer_release(buffer, NULL);

	uint32_t        mode   = XDG_TOPLEVEL_STATE_FULLSCREEN;
	struct wl_array states = {.size = sizeof(mode), .data = &mode};
	top_configure(&state, NULL, 8, 4, &states);
	CHECK(state.window_width == 16 && state.window_height == 8);
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
	fractional_preferred(&state, NULL, 150);
	CHECK(window_scale(&state) == 150 && state.window_width == 10 && state.window_height == 5);
#endif
	top_configure(&state, NULL, 0, 0, &(struct wl_array) {0});
	CHECK(state.window_width == 5 && state.window_height == 3);
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
	CHECK(draw(&state, console, true) == 0);
	CHECK(buffer->width == 5 && buffer->height == 3 && (buffer->pixels[8] & 0xffffff) == 0x090807);
	buffer_release(buffer, NULL);
#endif
	window_leave(&state, state.surface, output.object);
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
	CHECK(window_scale(&state) == 150);
#else
	CHECK(window_scale(&state) == SCALE_ONE);
#endif
	for (size_t i = 0; i < 2; ++i)
		buffer_destroy(&state.buffers[i]);
	st_console_bitmap_presenter_destroy(state.presenter);
	st_console_destroy(console);
	st_wayland_api = saved;
	return 0;
}

static int
test_scaling_command(void)
{
	double       scaling = 17.0;
	struct state state   = {
	    .window_geometry = {640, 400, 4, 3, false},
	    .window_width    = 1280,
	    .window_height   = 960,
	};
	struct command command = {
	    .type                = CMD_GET_SCALING,
	    .data.scaling_result = &scaling,
	};

	CHECK(process(&state, &command) == 0);
	CHECK(scaling == 2.0);
	return 0;
}

static int
test_pointer_shapes(void)
{
	uint32_t cursors[ST_CONSOLE_POINTER_COUNT][16 * 16];

	for (size_t shape = ST_CONSOLE_POINTER_DEFAULT; shape < ST_CONSOLE_POINTER_COUNT; ++shape) {
		st_console_pointer_scaled_pixels(cursors[shape], 16, (enum st_console_pointer_shape)shape);
		bool visible = false;

		for (size_t pixel = 0; pixel < 16 * 16; ++pixel)
			visible = visible || cursors[shape][pixel] != 0;
		CHECK(visible);
		for (size_t previous = 0; previous < shape; previous++)
			CHECK(memcmp(cursors[shape], cursors[previous], sizeof(cursors[0])) != 0);
	}
	CHECK(memcmp(cursors[ST_CONSOLE_POINTER_DEFAULT], cursors[ST_CONSOLE_POINTER_TEXT], sizeof(cursors[0]))
	      != 0);
	CHECK(memcmp(cursors[ST_CONSOLE_POINTER_TEXT], cursors[ST_CONSOLE_POINTER_LINK], sizeof(cursors[0])) != 0);
	/* Circle and diagonal remain distinct from the raised, separated fingers. */
	CHECK(cursors[ST_CONSOLE_POINTER_PROHIBITED][7 * 16 + 7] == UINT32_C(0xff000000));
	CHECK(cursors[ST_CONSOLE_POINTER_PROHIBITED][2 * 16 + 7] == UINT32_C(0xff000000));
	CHECK(cursors[ST_CONSOLE_POINTER_PROHIBITED][5 * 16 + 9] != UINT32_C(0xff000000));
	CHECK(cursors[ST_CONSOLE_POINTER_STOP][3 * 16 + 5] == UINT32_C(0xff000000));
	CHECK(cursors[ST_CONSOLE_POINTER_STOP][3 * 16 + 6] != UINT32_C(0xff000000));
	return 0;
}

static unsigned int cursor_updates;
static int32_t      cursor_hot_x, cursor_hot_y;

static struct wl_proxy *
bitmap_cursor_marshal(struct wl_proxy *proxy, uint32_t opcode, const struct wl_interface *interface,
    uint32_t version, uint32_t flags, ...)
{
	if (proxy == (struct wl_proxy *)(uintptr_t)2 && opcode == WL_POINTER_SET_CURSOR) {
		va_list args;
		va_start(args, flags);
		(void)va_arg(args, uint32_t);
		(void)va_arg(args, struct wl_surface *);
		cursor_hot_x = va_arg(args, int32_t);
		cursor_hot_y = va_arg(args, int32_t);
		va_end(args);
		++cursor_updates;
	}
	return fake_marshal(proxy, opcode, interface, version, flags);
}

static int
test_bitmap_pointer_zoom(void)
{
	struct st_wayland_api saved;
	struct state          state = {
		     .pointer        = (struct wl_pointer *)(uintptr_t)2,
		     .pointer_serial = 3,
		     .cursor_surface = (struct wl_surface *)(uintptr_t)4,
		     .pointer_shape  = ST_CONSOLE_POINTER_LINK,
		     .frame = {.source_width = 640, .source_height = 400, .destination = {480, 0, 2880, 2160}},
        };
	install_buffer_fakes(&saved, MARSHAL_OK);
	st_wayland_api.proxy_marshal_flags = bitmap_cursor_marshal;
	CHECK(set_pointer(&state, true) == 0);
	struct buffer *cursor = &state.cursor_buffers[ST_CONSOLE_POINTER_LINK];
	CHECK(cursor->width == 72 && cursor->height == 72 && cursor_updates == 1);
	CHECK(cursor_hot_x == 27 && cursor_hot_y == 5);
	CHECK(cursor->pixels[5 * 72 + 27] == UINT32_C(0xff000000));
	state.frame.destination = (struct st_console_rect) {0, 0, 640, 480};
	CHECK(set_pointer(&state, true) == 0);
	CHECK(cursor->width == 16 && cursor->height == 16 && cursor_updates == 2);
	CHECK(cursor_hot_x == 6 && cursor_hot_y == 1);
	/* A 17-pixel cursor needs one transparent padding column and row at 2x. */
	state.scale = 240;
	uint32_t expected[17 * 17];
	st_console_pointer_scaled_pixels(expected, 17, ST_CONSOLE_POINTER_LINK);
	CHECK(create_cursor_buffer(&state, ST_CONSOLE_POINTER_LINK, 17) == 0);
	CHECK(cursor->width == 18 && cursor->height == 18);
	for (unsigned y = 0; y < 18; ++y)
		for (unsigned x = 0; x < 18; ++x)
			CHECK(cursor->pixels[y * 18 + x] == (y < 17 && x < 17 ? expected[y * 17 + x] : 0));
	buffer_destroy(cursor);
	st_wayland_api = saved;
	return 0;
}

#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
static struct wl_cursor_image theme_frame_a = {
    .width = 24, .height = 24, .hotspot_x = 4, .hotspot_y = 7, .delay = 40};
static struct wl_cursor_image theme_frame_b = {
    .width = 30, .height = 25, .hotspot_x = 6, .hotspot_y = 8, .delay = 80};
static struct wl_cursor_image *theme_frames[] = {&theme_frame_a, &theme_frame_b};
static struct wl_cursor theme_cursor = {.image_count = 2, .images = theme_frames};
static unsigned theme_lookups;
static bool fail_theme_buffer;

static struct wl_cursor *
test_get_cursor(struct wl_cursor_theme *theme, const char *name)
{
	(void)theme;
	++theme_lookups;
	return strcmp(name, "xterm") == 0 ? &theme_cursor : NULL;
}

static struct wl_buffer *
test_cursor_buffer(struct wl_cursor_image *image)
{
	(void)image;
	return fail_theme_buffer ? NULL : (struct wl_buffer *)(uintptr_t)9;
}

static int
test_theme_pointer(void)
{
	struct st_wayland_api saved;
	struct state state = {
	    .pointer           = (struct wl_pointer *)(uintptr_t)2,
	    .pointer_serial    = 11,
	    .cursor_surface    = (struct wl_surface *)(uintptr_t)4,
	    .pointer_shape     = ST_CONSOLE_POINTER_TEXT,
	    .cursor_theme      = (struct wl_cursor_theme *)(uintptr_t)8,
	    .tried_cursor_theme = true,
	    .frame = {.source_width = 640, .source_height = 400, .destination = {0, 0, 1280, 800}},
	};
	CHECK(cursor_theme_size(NULL) == 24 && cursor_theme_size("") == 24);
	CHECK(cursor_theme_size("0") == 24 && cursor_theme_size("-4") == 24);
	CHECK(cursor_theme_size("48px") == 24 && cursor_theme_size("9999999999999999999999") == 24);
	CHECK(cursor_theme_size("48") == 48);
	install_buffer_fakes(&saved, MARSHAL_OK);
	st_wayland_api.proxy_marshal_flags = bitmap_cursor_marshal;
	cursor_api.get_cursor = test_get_cursor;
	cursor_api.get_buffer = test_cursor_buffer;
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	state.shape_manager = (struct wp_cursor_shape_manager_v1 *)(uintptr_t)5;
	state.shape_device = (struct wp_cursor_shape_device_v1 *)(uintptr_t)6;
	CHECK(set_pointer(&state, true) == 0 && theme_lookups == 0 && !state.animated_cursor);
	state.shape_manager = NULL;
	state.shape_device = NULL;
#endif
	CHECK(set_pointer(&state, true) == 0 && state.bitmap_pointer_size == 0 && theme_lookups == 2);
	CHECK(cursor_hot_x == 4 && cursor_hot_y == 7 && state.animated_cursor == &theme_cursor);
	CHECK(cursor_animation_timeout(&state, state.cursor_next - 1) == 1 && state.cursor_frame == 0);
	CHECK(cursor_animation_timeout(&state, state.cursor_next) == 80 && state.cursor_frame == 1);
	CHECK(cursor_hot_x == 6 && cursor_hot_y == 8);
	state.scale = 240;
	CHECK(show_theme_frame(&state, &theme_cursor, 0, 0) && cursor_hot_x == 2 && cursor_hot_y == 4);
	CHECK(!theme_cursor_fits(&theme_cursor, state.scale));
	state.scale = SCALE_ONE;
	CHECK(set_pointer(&state, false) == 0 && cursor_animation_timeout(&state, 0) == -1);
	CHECK(set_pointer(&state, true) == 0 && state.animated_cursor);
	pointer_leave(&state, state.pointer, 12, NULL);
	CHECK(cursor_animation_timeout(&state, 0) == -1);
	state.pointer_serial = 13;
	fail_theme_buffer = true;
	CHECK(set_pointer(&state, true) == 0 && state.bitmap_pointer_size == 32 && !state.animated_cursor);
	fail_theme_buffer = false;
	state.pointer_shape = ST_CONSOLE_POINTER_LINK;
	CHECK(set_pointer(&state, true) == 0 && state.bitmap_pointer_size == 32);
	unsigned before = theme_lookups;
	state.pointer_shape = ST_CONSOLE_POINTER_STOP;
	CHECK(set_pointer(&state, true) == 0 && state.bitmap_pointer_size == 32 && theme_lookups == before);
	for (size_t i = 0; i < ST_CONSOLE_POINTER_COUNT; ++i)
		buffer_destroy(&state.cursor_buffers[i]);
	cursor_api.get_cursor = NULL;
	cursor_api.get_buffer = NULL;
	st_wayland_api = saved;
	return 0;
}
#endif

#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
static bool         fail_shape_device;
static unsigned int shape_requests;
static uint32_t     shape_serial, requested_shape;

static struct wl_proxy *
cursor_marshal(struct wl_proxy *proxy, uint32_t opcode, const struct wl_interface *interface, uint32_t version,
    uint32_t flags, ...)
{
	++marshal_count;
	if (interface == &wp_cursor_shape_manager_v1_interface)
		return version == 1 ? (struct wl_proxy *)(uintptr_t)2 : NULL;
	if (interface == &wp_cursor_shape_device_v1_interface)
		return fail_shape_device ? NULL : (struct wl_proxy *)(uintptr_t)3;
	if (proxy == (struct wl_proxy *)(uintptr_t)3 && opcode == WP_CURSOR_SHAPE_DEVICE_V1_SET_SHAPE) {
		va_list args;
		va_start(args, flags);
		shape_serial    = va_arg(args, uint32_t);
		requested_shape = va_arg(args, uint32_t);
		va_end(args);
		++shape_requests;
	}
	return NULL;
}

static int
test_system_pointer(void)
{
	struct st_wayland_api saved;
	struct state state = {
	    .pointer         = (struct wl_pointer *)(uintptr_t)1,
	    .cursor_surface  = (struct wl_surface *)(uintptr_t)4,
	    .pointer_visible = true,
	};
	struct wl_registry *registry = (struct wl_registry *)(uintptr_t)5;
	/* Pre-existing buffers let us observe the surface fallback without mapping memory. */
	state.cursor_buffers[ST_CONSOLE_POINTER_DEFAULT].width  = 16;
	state.cursor_buffers[ST_CONSOLE_POINTER_STOP].width     = 16;
	state.cursor_buffers[ST_CONSOLE_POINTER_DEFAULT].content.width = 16;
	state.cursor_buffers[ST_CONSOLE_POINTER_STOP].content.width    = 16;
	state.cursor_buffers[ST_CONSOLE_POINTER_DEFAULT].object = (struct wl_buffer *)(uintptr_t)6;
	state.cursor_buffers[ST_CONSOLE_POINTER_STOP].object    = (struct wl_buffer *)(uintptr_t)7;
	install_buffer_fakes(&saved, MARSHAL_OK);
	st_wayland_api.proxy_marshal_flags = cursor_marshal;
	st_wayland_api.proxy_destroy       = fake_destroy_pointer;

	CHECK(set_pointer(&state, true) == 0 && marshal_count == 0);
	state.pointer_serial = 47;
	CHECK(set_pointer(&state, true) == 0 && marshal_count == 4); /* attach, damage, commit, set_cursor */
	registry_global(&state, registry, 42, "wp_cursor_shape_manager_v1", 2);
	CHECK(shape_requests == 1 && shape_serial == 47
	    && requested_shape == WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
	static const struct {
		enum st_console_pointer_shape pointer;
		uint32_t                      expected;
	} cases[] = {
	    {ST_CONSOLE_POINTER_TEXT,       WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT},
	    {ST_CONSOLE_POINTER_LINK,       WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER},
	    {ST_CONSOLE_POINTER_WATCH,      WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_PROGRESS},
	    {ST_CONSOLE_POINTER_CROSSHAIR,  WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR},
	    {ST_CONSOLE_POINTER_WAIT,       WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT},
	    {ST_CONSOLE_POINTER_PROHIBITED, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED},
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		state.pointer_shape = cases[i].pointer;
		CHECK(set_pointer(&state, true) == 0 && shape_requests == i + 2);
		CHECK(requested_shape == cases[i].expected && shape_serial == 47);
	}
	unsigned int before = marshal_count;
	unsigned int shaped = shape_requests;
	CHECK(set_pointer(&state, false) == 0 && marshal_count == before + 1 && shape_requests == shaped);
	state.pointer_shape = ST_CONSOLE_POINTER_STOP;
	CHECK(set_pointer(&state, true) == 0 && marshal_count == before + 5 && shape_requests == shaped);
	drop_pointer(&state);
	CHECK(state.shape_device == NULL && state.pointer_serial == 0);
	state.pointer       = (struct wl_pointer *)(uintptr_t)8;
	state.pointer_shape = ST_CONSOLE_POINTER_DEFAULT;
	fail_shape_device   = true;
	before              = marshal_count;
	pointer_enter(&state, state.pointer, 53, state.surface, 0, 0);
	CHECK(state.shape_device == NULL && marshal_count == before + 5 && shape_requests == shaped);
	fail_shape_device = false;
	CHECK(set_pointer(&state, true) == 0 && shape_requests == shaped + 1 && shape_serial == 53);
	before = marshal_count;
	registry_remove(&state, registry, 42);
	CHECK(state.shape_device == NULL && state.shape_manager == NULL && marshal_count == before + 6);
	st_wayland_api = saved;
	return 0;
}
#endif

#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
static struct {
	unsigned int                                       binds, creates, listeners, modes, destroys;
	uint32_t                                           bind_version, mode;
	bool                                               fail_create, fail_listener, invalid;
	struct wl_proxy                                   *destroyed[3];
	const struct zxdg_toplevel_decoration_v1_listener *listener;
	void                                              *listener_data;
} decoration_calls;

static struct wl_proxy *
decoration_marshal(struct wl_proxy *proxy, uint32_t opcode, const struct wl_interface *interface, uint32_t version,
    uint32_t flags, ...)
{
	va_list          args;
	struct wl_proxy *result = NULL;

	va_start(args, flags);
	if (flags == WL_MARSHAL_FLAG_DESTROY) {
		if (decoration_calls.destroys < 3)
			decoration_calls.destroyed[decoration_calls.destroys++] = proxy;
		else
			decoration_calls.invalid = true;
		if (opcode != 0 || interface != NULL)
			decoration_calls.invalid = true;
	}
	else if (proxy == (struct wl_proxy *)(uintptr_t)1 && opcode == 0
	         && interface == &zxdg_decoration_manager_v1_interface) {
		++decoration_calls.binds;
		decoration_calls.bind_version = version;
		if (va_arg(args, uint32_t) != 42
		    || strcmp(va_arg(args, const char *), "zxdg_decoration_manager_v1") != 0
		    || va_arg(args, uint32_t) != 1 || va_arg(args, void *) != NULL)
			decoration_calls.invalid = true;
		result = (struct wl_proxy *)(uintptr_t)2;
	}
	else if (proxy == (struct wl_proxy *)(uintptr_t)2 && opcode == 1
	         && interface == &zxdg_toplevel_decoration_v1_interface) {
		++decoration_calls.creates;
		if (va_arg(args, void *) != NULL
		    || va_arg(args, struct xdg_toplevel *) != (struct xdg_toplevel *)(uintptr_t)3)
			decoration_calls.invalid = true;
		if (!decoration_calls.fail_create)
			result = (struct wl_proxy *)(uintptr_t)4;
	}
	else if (proxy == (struct wl_proxy *)(uintptr_t)4 && opcode == 1 && interface == NULL) {
		++decoration_calls.modes;
		decoration_calls.mode = va_arg(args, uint32_t);
	}
	else
		decoration_calls.invalid = true;
	va_end(args);
	return result;
}

static int
decoration_add_listener(struct wl_proxy *proxy, void (**listener)(void), void *data)
{
	++decoration_calls.listeners;
	if (proxy != (struct wl_proxy *)(uintptr_t)4)
		decoration_calls.invalid = true;
	decoration_calls.listener      = (const struct zxdg_toplevel_decoration_v1_listener *)listener;
	decoration_calls.listener_data = data;
	return decoration_calls.fail_listener ? -1 : 0;
}

static int
test_decoration_binding(void)
{
	struct st_wayland_api saved      = st_wayland_api;
	const uint32_t        versions[] = {1, 7};

	st_wayland_api.proxy_marshal_flags = decoration_marshal;
	st_wayland_api.proxy_get_version   = fake_get_version;
	for (size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
		struct state state = {0};

		memset(&decoration_calls, 0, sizeof(decoration_calls));
		registry_global(&state, (struct wl_registry *)(uintptr_t)1, 42, "zxdg_decoration_manager_v1",
		    versions[i]);
		CHECK(decoration_calls.binds == 1);
		CHECK(decoration_calls.bind_version == 1);
		CHECK(!decoration_calls.invalid);
		CHECK(state.decoration_manager == (struct zxdg_decoration_manager_v1 *)(uintptr_t)2);
	}
	st_wayland_api = saved;
	return 0;
}

static int
test_decoration_lifecycle(void)
{
	struct st_wayland_api saved = st_wayland_api;

	st_wayland_api.proxy_marshal_flags = decoration_marshal;
	st_wayland_api.proxy_get_version   = fake_get_version;
	st_wayland_api.proxy_add_listener  = decoration_add_listener;
	for (unsigned int failure = 0; failure < 3; ++failure) {
		struct state state = {
		    .decoration_manager = (struct zxdg_decoration_manager_v1 *)(uintptr_t)2,
		    .toplevel           = (struct xdg_toplevel *)(uintptr_t)3,
		};

		memset(&decoration_calls, 0, sizeof(decoration_calls));
		decoration_calls.fail_create   = failure == 1;
		decoration_calls.fail_listener = failure == 2;
		CHECK(setup_decoration(&state) == (failure == 0 ? 0 : IO_ERROR_IO));
		CHECK(decoration_calls.creates == 1);
		CHECK(decoration_calls.listeners == (failure == 1 ? 0U : 1U));
		CHECK(decoration_calls.modes == (failure == 0 ? 1U : 0U));
		if (failure == 0) {
			CHECK(decoration_calls.mode == 2); /* Protocol's server-side mode. */
			CHECK(decoration_calls.listener_data == &state);
			CHECK(decoration_calls.listener->configure != NULL);
			/* Both an accepted and a declined preference are valid. */
			decoration_calls.listener->configure(&state, state.decoration, 2);
			decoration_calls.listener->configure(&state, state.decoration, 1);
		}
		objects_destroy(&state);
		unsigned int offset = failure == 1 ? 0 : 1;

		CHECK(decoration_calls.destroys == offset + 2);
		if (offset != 0)
			CHECK(decoration_calls.destroyed[0] == (struct wl_proxy *)(uintptr_t)4);
		CHECK(decoration_calls.destroyed[offset] == (struct wl_proxy *)(uintptr_t)3);
		CHECK(decoration_calls.destroyed[offset + 1] == (struct wl_proxy *)(uintptr_t)2);
		CHECK(!decoration_calls.invalid);
	}
	{
		struct state state = {.toplevel = (struct xdg_toplevel *)(uintptr_t)3};

		memset(&decoration_calls, 0, sizeof(decoration_calls));
		CHECK(setup_decoration(&state) == 0);
		CHECK(decoration_calls.creates == 0);
		objects_destroy(&state);
		CHECK(decoration_calls.destroys == 1);
		CHECK(decoration_calls.destroyed[0] == (struct wl_proxy *)(uintptr_t)3);
		CHECK(!decoration_calls.invalid);
	}
	st_wayland_api = saved;
	return 0;
}
#endif

int
main(void)
{
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
	CHECK(test_decoration_binding() == 0);
	CHECK(test_decoration_lifecycle() == 0);
#endif
	CHECK(test_background_buffer() == 0);
	CHECK(test_mapping_cleanup() == 0);
	CHECK(test_mouse_presence() == 0);
	CHECK(test_busy_buffers_skip() == 0);
	CHECK(test_worker_failures() == 0);
	CHECK(test_worker_waits() == 0);
	CHECK(test_pointer_surface_coordinates() == 0);
	CHECK(test_clipboard_send() == 0);
	CHECK(test_clipboard_protocol() == 0);
	CHECK(test_clipboard_wait_commands() == 0);
	CHECK(test_clipboard_stalled_send() == 0);
	CHECK(test_worker_completion() == 0);
	CHECK(test_native_pixel_geometry() == 0);
	CHECK(test_native_pixel_frame() == 0);
	CHECK(test_scaling_command() == 0);
	CHECK(test_pointer_shapes() == 0);
	CHECK(test_bitmap_pointer_zoom() == 0);
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	CHECK(test_theme_pointer() == 0);
#endif
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	CHECK(test_system_pointer() == 0);
#endif
	return 0;
}
