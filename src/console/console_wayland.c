/* Wayland bitmap console backend. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "console_config.h"
#include "console_gl.h"
#include "console_internal.h"
#if ST_CONSOLE_HAVE_WAYLAND_EGL
 #include <EGL/egl.h>
 #include <EGL/eglext.h>
 #include <wayland-egl-core.h>
#endif
#include "console_pointer_pixels.h"
#include "console_posix_url.h"
#include "console_wayland_loader.h"
#include "dynamic_library.h"
#include "io_error.h"
#include "st_time.h"
#include "viewporter-client.h"
#include "wayland-client.h"
#include "xdg-shell-client.h"
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
 #include "fractional-scale-v1-client.h"
#endif
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
 #include "cursor-shape-v1-client.h"
#endif
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
 #include "xdg-decoration-unstable-v1-client.h"
#endif
#if ST_CONSOLE_HAVE_WAYLAND_ICON
 #include "xdg-toplevel-icon-v1-client.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
 #include <wayland-cursor.h>
#endif
#include <xkbcommon/xkbcommon.h>

enum command_type {
	CMD_PRESENT,
	CMD_ACTIVATE,
	CMD_RESIZE,
	CMD_TITLE,
	CMD_POINTER,
	CMD_POINTER_SHAPE,
	CMD_FULLSCREEN,
	CMD_SET_CLIPBOARD,
	CMD_GET_CLIPBOARD,
	CMD_GET_SCALING,
	CMD_DESTROY
};

struct command {
	enum command_type type;

	union {
		st_console_t *console;

		struct {
			uint32_t width, height;
		} size;

		const char                   *text;
		char                        **text_result;
		double                       *scaling_result;
		bool                          enabled;
		enum st_console_pointer_shape pointer_shape;
	} data;

	int  result;
	bool done;
};

struct state;

struct output {
	struct state     *state;
	struct output    *next;
	struct wl_output *object;
	uint32_t          name;
	int32_t           scale;
	bool              entered;
};

/* wp_fractional_scale_v1 uses units of 1/120. */
enum {
	SCALE_ONE = 120
};

static uint32_t
pixel_extent(uint32_t logical, uint32_t scale)
{
	uint64_t pixels = ((uint64_t)logical * scale + SCALE_ONE / 2) / SCALE_ONE;
	return pixels > INT32_MAX ? INT32_MAX : (uint32_t)pixels;
}

static uint32_t
surface_extent(uint32_t pixels, uint32_t scale)
{
	if (!pixels)
		return 0;
	/* Smallest whole surface extent whose rounded backing buffer fits the pixels. */
	uint64_t logical = ((uint64_t)pixels * SCALE_ONE - SCALE_ONE / 2 + scale - 1) / scale;
	return logical > INT32_MAX ? INT32_MAX : (uint32_t)logical;
}

static int64_t
pointer_pixel(wl_fixed_t coordinate, uint32_t scale)
{
	int64_t   value = (int64_t)coordinate * scale;
	const int unit  = 256 * SCALE_ONE;
	return value >= 0 ? value / unit : -1 - (-(value + 1) / unit);
}

struct offer {
	struct wl_data_offer *object;
	bool                  utf8;
	bool                  text;
	struct offer         *next;
};

struct buffer {
	struct state          *state;
	struct wl_buffer      *object;
	uint32_t              *pixels;
	size_t                 size;
	uint32_t               width, height;
	struct st_console_rect pending, content;
	bool                   busy, valid, pending_valid;
};

typedef struct xkb_context      *(*st_xkb_context_new_fn)(enum xkb_context_flags);
typedef void                     (*st_xkb_context_unref_fn)(struct xkb_context *);
typedef struct xkb_keymap       *(*st_xkb_keymap_new_from_string_fn)(struct xkb_context *, const char *,
    enum xkb_keymap_format, enum xkb_keymap_compile_flags);
typedef void                     (*st_xkb_keymap_unref_fn)(struct xkb_keymap *);
typedef struct xkb_state        *(*st_xkb_state_new_fn)(struct xkb_keymap *);
typedef void                     (*st_xkb_state_unref_fn)(struct xkb_state *);
typedef enum xkb_state_component (*st_xkb_state_update_mask_fn)(struct xkb_state *, xkb_mod_mask_t, xkb_mod_mask_t,
    xkb_mod_mask_t, xkb_layout_index_t, xkb_layout_index_t, xkb_layout_index_t);
typedef xkb_keysym_t             (*st_xkb_state_key_get_one_sym_fn)(struct xkb_state *, xkb_keycode_t);
typedef uint32_t                 (*st_xkb_state_key_get_utf32_fn)(struct xkb_state *, xkb_keycode_t);
typedef int (*st_xkb_state_mod_name_is_active_fn)(struct xkb_state *, const char *, enum xkb_state_component);

struct xkb_api {
	struct xkb_context *(*context_new)(enum xkb_context_flags);
	void                (*context_unref)(struct xkb_context *);
	struct xkb_keymap  *(*keymap_new_from_string)(struct xkb_context *, const char *, enum xkb_keymap_format,
	    enum xkb_keymap_compile_flags);
	void                (*keymap_unref)(struct xkb_keymap *);
	struct xkb_state   *(*state_new)(struct xkb_keymap *);
	void                (*state_unref)(struct xkb_state *);
	enum xkb_state_component (*state_update_mask)(struct xkb_state *, xkb_mod_mask_t, xkb_mod_mask_t,
	    xkb_mod_mask_t, xkb_layout_index_t, xkb_layout_index_t, xkb_layout_index_t);
	xkb_keysym_t             (*state_key_get_one_sym)(struct xkb_state *, xkb_keycode_t);
	uint32_t                 (*state_key_get_utf32)(struct xkb_state *, xkb_keycode_t);
	int (*state_mod_name_is_active)(struct xkb_state *, const char *, enum xkb_state_component);
};

enum { MAX_CLIPBOARD_SENDS = 16, CLIPBOARD_SEND_TIMEOUT_MS = 2000 };

struct clipboard_send {
	int                    fd;
	char                  *text;
	size_t                 size, sent;
	uint32_t               started;
	struct clipboard_send *next;
};

struct state {
#if ST_CONSOLE_HAVE_WAYLAND_EGL
	EGLDisplay            egl;
	EGLContext            gl_context;
	EGLSurface            gl_surface;
	struct wl_egl_window *gl_window;
	uint32_t              gl_width, gl_height;
#endif
	/* Only the backend thread changes or dereferences this pointer. */
	st_console_t                     *console;
	st_console_display_t             *console_display;
	struct st_console_bitmap_geometry window_geometry;
	st_thread_t                       thread;
	st_mutex_t                        mutex;
	st_condition_t                    changed;
	struct command                   *command;
	/* Owned and serviced only by the backend thread; closed on teardown. */
	struct clipboard_send         *clipboard_sends;
	int                            wake[2];
	int                            start_status;
	bool                           started, stop, failed, configured, pointer_visible, close_posted;
	bool                           waiting_for_buffer;
	bool                           fullscreen, fullscreen_requested;
	struct wl_display             *display;
	struct wl_registry            *registry;
	struct wl_compositor          *compositor;
	struct wl_subcompositor       *subcompositor;
	struct wl_shm                 *shm;
	struct wl_seat                *seat;
	struct wl_data_device_manager *data_manager;
	struct wl_data_device         *data_device;
	struct offer                  *pending_offers;
	struct offer                  *selection_offer;
	struct wl_data_source         *selection_source;
	struct wl_keyboard            *keyboard;
	struct wl_pointer             *pointer;
	atomic_bool                    mouse_present;
	struct xdg_wm_base            *wm_base;
	struct wp_viewporter          *viewporter;
	struct wp_viewport            *window_viewport, *cursor_viewport;
	struct output                 *outputs;
	uint32_t                       scale, preferred_integer, preferred_fractional;
	/* Window and minimum sizes are in display pixels. Configure sizes and bounds are logical. */
	uint32_t minimum_width, minimum_height;
	uint32_t configured_width, configured_height;
	bool     constrained, scale_changed;
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
	struct wp_fractional_scale_manager_v1 *fractional_manager;
	struct wp_fractional_scale_v1         *fractional_surface;
#endif
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	struct wp_cursor_shape_manager_v1 *shape_manager;
	struct wp_cursor_shape_device_v1  *shape_device;
	uint32_t                           shape_manager_name;
#endif
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
	struct zxdg_decoration_manager_v1  *decoration_manager;
	struct zxdg_toplevel_decoration_v1 *decoration;
#endif
#if ST_CONSOLE_HAVE_WAYLAND_ICON
	struct xdg_toplevel_icon_manager_v1 *icon_manager;
#endif
	struct wl_surface                  *surface;
	struct wl_surface                  *video_surface;
	struct wl_surface                  *cursor_surface;
	struct wl_subsurface               *video_subsurface;
	struct xdg_surface                 *xdg_surface;
	struct xdg_toplevel                *toplevel;
	struct wp_viewport                 *viewport;
	struct buffer                       buffers[2], backgrounds[2];
	struct buffer                       cursor_buffers[ST_CONSOLE_POINTER_COUNT];
	uint32_t                            bitmap_pointer_size;
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	struct wl_cursor_theme *cursor_theme;
	bool                    tried_cursor_theme;
	struct wl_cursor       *animated_cursor;
	unsigned                cursor_frame;
	uint32_t                cursor_next;
#endif
	struct st_console_bitmap_presenter *presenter;
	struct st_console_bitmap_frame      frame;
	uint32_t                            window_width, window_height, buttons, pointer_serial;
	uint32_t                            windowed_width, windowed_height;
	uint32_t                            bounds_width, bounds_height;
	uint32_t                            background_width, background_height;
	uint32_t                            input_serial;
	enum st_console_pointer_shape       pointer_shape;
	uint32_t                            repeat_key, repeat_next;
	int32_t                             repeat_rate, repeat_delay;
	char                               *clipboard;
	wl_fixed_t                          pointer_x, pointer_y;
	bool                                pointer_on_video;
	dynamic_library_t                  *xkb_library;
	struct xkb_api                      xkb;
	struct xkb_context                 *xkb_context;
	struct xkb_keymap                  *xkb_keymap;
	struct xkb_state                   *xkb_state;
};

#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
static st_once_flag_t cursor_load_once = ST_ONCE_FLAG_INIT;
static struct {
	struct wl_cursor_theme *(*load)(const char *, int, struct wl_shm *);
	void                    (*destroy)(struct wl_cursor_theme *);
	struct wl_cursor       *(*get_cursor)(struct wl_cursor_theme *, const char *);
	struct wl_buffer       *(*get_buffer)(struct wl_cursor_image *);
	bool                    available;
} cursor_api;
#endif

static uint32_t
window_scale(const struct state *s)
{
	return s->scale ? s->scale : SCALE_ONE;
}

/* Preserve the compositor's exact allocation when several logical sizes
 * round to the same backing size (possible at scales below one). */
static void
window_surface_size(const struct state *s, uint32_t *width, uint32_t *height)
{
	uint32_t scale = window_scale(s);
	*width = s->constrained && s->configured_width ? s->configured_width : surface_extent(s->window_width, scale);
	*height = s->constrained && s->configured_height ? s->configured_height : surface_extent(s->window_height, scale);
}

static bool
uses_window_buffer(const struct state *s)
{
	return window_scale(s) != SCALE_ONE;
}

static void
map_buffer(struct wl_surface *surface, struct wp_viewport *viewport, uint32_t scale, uint32_t logical_width,
    uint32_t logical_height)
{
	if (viewport) {
		if (scale == SCALE_ONE)
			wp_viewport_set_destination(viewport, -1, -1);
		else
			wp_viewport_set_destination(viewport, (int32_t)logical_width, (int32_t)logical_height);
	}
	else if (wl_surface_get_version(surface) >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION)
		wl_surface_set_buffer_scale(surface, (int32_t)(scale / SCALE_ONE));
}

static atomic_uint shm_sequence;

static uint32_t
now_ms(void)
{
	uint64_t now = 0;
	(void)st_time_monotonic_ms(&now);
	return (uint32_t)now;
}

#define XKB_LOAD(state, member, name) \
	(((state)->xkb.member = (st_xkb_##member##_fn)dynamic_library_symbol((state)->xkb_library, name)) != NULL)

static int
load_xkb(struct state *state)
{
#if ST_DEP_XKBCOMMON_LINKED
	state->xkb.context_new              = xkb_context_new;
	state->xkb.context_unref            = xkb_context_unref;
	state->xkb.keymap_new_from_string   = xkb_keymap_new_from_string;
	state->xkb.keymap_unref             = xkb_keymap_unref;
	state->xkb.state_new                = xkb_state_new;
	state->xkb.state_unref              = xkb_state_unref;
	state->xkb.state_update_mask        = xkb_state_update_mask;
	state->xkb.state_key_get_one_sym    = xkb_state_key_get_one_sym;
	state->xkb.state_key_get_utf32      = xkb_state_key_get_utf32;
	state->xkb.state_mod_name_is_active = xkb_state_mod_name_is_active;
#else
	static const char *const names[] = {"xkbcommon"};
	if (dynamic_library_open(&state->xkb_library, names, 1, 0, DYNAMIC_LIBRARY_LOCAL) != 0)
		return IO_ERROR_NOT_FOUND;
	if (!XKB_LOAD(state, context_new, "xkb_context_new")
	    || !XKB_LOAD(state, context_unref, "xkb_context_unref")
	    || !XKB_LOAD(state, keymap_new_from_string, "xkb_keymap_new_from_string")
	    || !XKB_LOAD(state, keymap_unref, "xkb_keymap_unref") || !XKB_LOAD(state, state_new, "xkb_state_new")
	    || !XKB_LOAD(state, state_unref, "xkb_state_unref")
	    || !XKB_LOAD(state, state_update_mask, "xkb_state_update_mask")
	    || !XKB_LOAD(state, state_key_get_one_sym, "xkb_state_key_get_one_sym")
	    || !XKB_LOAD(state, state_key_get_utf32, "xkb_state_key_get_utf32")
	    || !XKB_LOAD(state, state_mod_name_is_active, "xkb_state_mod_name_is_active")) {
		(void)dynamic_library_close(state->xkb_library);
		state->xkb_library = NULL;
		return IO_ERROR_NOT_SUPPORTED;
	}
#endif
	state->xkb_context = state->xkb.context_new(XKB_CONTEXT_NO_FLAGS);
	return state->xkb_context == NULL ? IO_ERROR_IO : 0;
}

static int
shm_file(size_t size)
{
	char name[64];
	int  fd = -1;
	for (unsigned int tries = 0; tries < 100 && fd < 0; ++tries) {
		unsigned int sequence = atomic_fetch_add(&shm_sequence, 1);
		(void)snprintf(name, sizeof(name), "/st-console-%lu-%u", (unsigned long)getpid(), sequence);
		fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
		if (fd >= 0)
			(void)shm_unlink(name);
		else if (errno != EEXIST)
			return -1;
	}
	if (fd < 0 || size > INT32_MAX || ftruncate(fd, (off_t)size) != 0) {
		if (fd >= 0)
			(void)close(fd);
		return -1;
	}
	return fd;
}

static bool
background_needs_resize(const struct state *state)
{
	return state->background_width != state->window_width || state->background_height != state->window_height;
}

static bool
frame_buffers_busy(const struct state *state)
{
	return (state->buffers[0].busy && state->buffers[1].busy)
	       || (!uses_window_buffer(state) && background_needs_resize(state) && state->backgrounds[0].busy
	           && state->backgrounds[1].busy);
}

static void
update_frame_capacity(struct state *state)
{
	bool pending = state->frame.scaling_mode != ST_CONSOLE_SCALING_OPENGL && frame_buffers_busy(state);

	if (!pending && state->waiting_for_buffer) {
		/* A forced presentation already consumed the damage. Retry the retained image. */
		state->waiting_for_buffer = false;
		st_console_display_request_repaint(state->console_display);
	}
	st_console_display_set_frame_pending(state->console_display, pending);
}

static void
buffer_release(void *data, struct wl_buffer *object)
{
	struct buffer *buffer = data;
	(void)object;
	buffer->busy = false;
	update_frame_capacity(buffer->state);
}
static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
};

static void
buffer_destroy(struct buffer *buffer)
{
	struct state *state = buffer->state;
	if (buffer->object != NULL)
		wl_buffer_destroy(buffer->object);
	if (buffer->pixels != NULL)
		(void)munmap(buffer->pixels, buffer->size);
	*buffer = (struct buffer) {.state = state};
}

static int
buffer_create(struct state *state, struct buffer *buffer, uint32_t width, uint32_t height, uint32_t format)
{
	struct wl_shm_pool *pool;
	size_t              stride, size;
	int                 fd;
	if (width == 0 || height == 0 || width > INT32_MAX / 4 || (size_t)width * 4 > SIZE_MAX / height)
		return IO_ERROR_OUT_OF_RANGE;
	stride = (size_t)width * 4;
	size   = stride * height;
	fd     = shm_file(size);
	if (fd < 0)
		return IO_ERROR_IO;
	buffer->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (buffer->pixels == MAP_FAILED) {
		buffer->pixels = NULL;
		(void)close(fd);
		return IO_ERROR_IO;
	}
	buffer->state  = state;
	buffer->size   = size;
	buffer->width  = width;
	buffer->height = height;
	pool           = wl_shm_create_pool(state->shm, fd, (int32_t)size);
	(void)close(fd);
	if (pool == NULL) {
		buffer_destroy(buffer);
		return IO_ERROR_IO;
	}
	buffer->object =
	    wl_shm_pool_create_buffer(pool, 0, (int32_t)width, (int32_t)height, (int32_t)stride, format);
	wl_shm_pool_destroy(pool);
	if (buffer->object == NULL) {
		buffer_destroy(buffer);
		return IO_ERROR_IO;
	}
	if (wl_buffer_add_listener(buffer->object, &buffer_listener, buffer) != 0) {
		buffer_destroy(buffer);
		return IO_ERROR_IO;
	}
	return 0;
}

static int
get_buffer_from(struct state *state, struct buffer *buffers, uint32_t width, uint32_t height, uint32_t format,
    struct buffer **result)
{
	*result = NULL;
	for (size_t i = 0; i < 2; ++i) {
		struct buffer *buffer = &buffers[i];
		if (!buffer->busy) {
			if (buffer->width != width || buffer->height != height) {
				int status;

				buffer_destroy(buffer);
				status = buffer_create(state, buffer, width, height, format);
				if (status != 0)
					return status;
			}
			*result = buffer;
			return 0;
		}
	}
	return IO_ERROR_WOULD_BLOCK;
}

static int
get_buffer(struct state *state, uint32_t width, uint32_t height, struct buffer **result)
{
	return get_buffer_from(state, state->buffers, width, height, WL_SHM_FORMAT_XRGB8888, result);
}

static void
set_toplevel_icon(struct state *state)
{
#if ST_CONSOLE_HAVE_WAYLAND_ICON
	const struct st_console_icon *source = state->console_display->config.icon;
	struct xdg_toplevel_icon_v1  *icon;
	struct buffer                 buffer = {.state = state};

	if (source == NULL || source->width != source->height || state->icon_manager == NULL)
		return;
	if (buffer_create(state, &buffer, source->width, source->height, WL_SHM_FORMAT_ARGB8888) != 0)
		return;
	for (uint32_t y = 0; y < source->height; ++y) {
		const unsigned char *row = &source->pixels[(size_t)y * source->stride];

		for (uint32_t x = 0; x < source->width; ++x) {
			const unsigned char *pixel = &row[(size_t)x * 4];
			uint32_t             alpha = pixel[3];
			uint32_t             red   = ((uint32_t)pixel[0] * alpha + 127) / 255;
			uint32_t             green = ((uint32_t)pixel[1] * alpha + 127) / 255;
			uint32_t             blue  = ((uint32_t)pixel[2] * alpha + 127) / 255;

			buffer.pixels[(size_t)y * source->width + x] =
			    (alpha << 24) | (red << 16) | (green << 8) | blue;
		}
	}
	icon = xdg_toplevel_icon_manager_v1_create_icon(state->icon_manager);
	if (icon != NULL) {
		xdg_toplevel_icon_v1_add_buffer(icon, buffer.object, 1);
		xdg_toplevel_icon_manager_v1_set_icon(state->icon_manager, state->toplevel, icon);
		xdg_toplevel_icon_v1_destroy(icon);
	}
	buffer_destroy(&buffer);
#else
	(void)state;
#endif
}

static int
update_buffers(void *context, const struct st_rgb_buffer *pixels, const struct st_console_rect *rectangle,
    const void *image_identity, uint64_t generation)
{
	struct state *state = context;
	(void)image_identity;
	(void)generation;
	for (size_t i = 0; i < 2; ++i) {
		struct buffer *buffer = &state->buffers[i];
		if (!buffer->valid || buffer->content.width != pixels->width
		    || buffer->content.height != pixels->height)
			continue;
		st_console_rect_accumulate(&buffer->pending, &buffer->pending_valid, rectangle);
	}
	if (!uses_window_buffer(state))
		wl_surface_damage_buffer(state->video_surface, (int32_t)rectangle->x, (int32_t)rectangle->y,
		    (int32_t)rectangle->width, (int32_t)rectangle->height);
	return 0;
}

#if ST_CONSOLE_HAVE_WAYLAND_EGL
#define ST_API_NAME egl_api
#define ST_API_PREFIX egl
#define ST_API_LINKED ST_DEP_EGL_LINKED
#define ST_API_NAMES "EGL"
#define ST_API_MAJOR 1
#define ST_API_CALL EGLAPIENTRY
#define ST_API_FUNCTIONS(X) \
	X(EGLBoolean, BindAPI, (EGLenum)) \
	X(EGLBoolean, ChooseConfig, (EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *)) \
	X(EGLContext, CreateContext, (EGLDisplay, EGLConfig, EGLContext, const EGLint *)) \
	X(EGLSurface, CreatePlatformWindowSurface, (EGLDisplay, EGLConfig, void *, const EGLAttrib *)) \
	X(EGLBoolean, DestroyContext, (EGLDisplay, EGLContext)) \
	X(EGLBoolean, DestroySurface, (EGLDisplay, EGLSurface)) \
	X(EGLDisplay, GetPlatformDisplay, (EGLenum, void *, const EGLAttrib *)) \
	X(__eglMustCastToProperFunctionPointerType, GetProcAddress, (const char *)) \
	X(EGLBoolean, Initialize, (EGLDisplay, EGLint *, EGLint *)) \
	X(EGLBoolean, MakeCurrent, (EGLDisplay, EGLSurface, EGLSurface, EGLContext)) \
	X(EGLBoolean, SwapBuffers, (EGLDisplay, EGLSurface)) \
	X(EGLBoolean, SwapInterval, (EGLDisplay, EGLint)) \
	X(EGLBoolean, Terminate, (EGLDisplay))
#include "dynamic_library_api.inc"

#define ST_API_NAME egl_window
#define ST_API_PREFIX wl_egl_window_
#define ST_API_LINKED ST_DEP_WAYLAND_EGL_LINKED
#define ST_API_NAMES "wayland-egl"
#define ST_API_MAJOR 1
#define ST_API_FUNCTIONS(X) \
	X(struct wl_egl_window *, create, (struct wl_surface *, int, int)) \
	X(void, destroy, (struct wl_egl_window *)) \
	X(void, resize, (struct wl_egl_window *, int, int, int, int))
#include "dynamic_library_api.inc"

static int
wayland_gl_current(void *window, uint32_t width, uint32_t height)
{
	struct state *s      = window;
	bool          create = !s->gl_context;
	if (!egl_api_available())
		return IO_ERROR_NOT_SUPPORTED;
	if (!egl_window_available())
		return IO_ERROR_NOT_SUPPORTED;
	uint32_t logical_w, logical_h;
	window_surface_size(s, &logical_w, &logical_h);
	width = pixel_extent(logical_w, window_scale(s));
	height = pixel_extent(logical_h, window_scale(s));
	if (create) {
		s->egl = egl_api.GetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, s->display, NULL);
		if (!s->egl || !egl_api.Initialize(s->egl, NULL, NULL) || !egl_api.BindAPI(EGL_OPENGL_API))
			return IO_ERROR_NOT_SUPPORTED;
		const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
		    EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
		EGLConfig    config;
		EGLint       count;
		if (!egl_api.ChooseConfig(s->egl, attrs, &config, 1, &count) || !count)
			return IO_ERROR_NOT_SUPPORTED;
		const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_NONE};
		s->gl_context          = egl_api.CreateContext(s->egl, config, EGL_NO_CONTEXT, version);
		s->gl_window           = egl_window.create(s->surface, (int)width, (int)height);
		if (!s->gl_context || !s->gl_window)
			return IO_ERROR_NOT_SUPPORTED;
		s->gl_surface = egl_api.CreatePlatformWindowSurface(s->egl, config, s->gl_window, NULL);
		if (!s->gl_surface)
			return IO_ERROR_NOT_SUPPORTED;
		wl_surface_attach(s->video_surface, NULL, 0, 0);
		wl_surface_commit(s->video_surface);
	}
	if (s->gl_width != width || s->gl_height != height) {
		egl_window.resize(s->gl_window, (int)width, (int)height, 0, 0);
		s->gl_width  = width;
		s->gl_height = height;
	}
	if (!egl_api.MakeCurrent(s->egl, s->gl_surface, s->gl_surface, s->gl_context))
		return IO_ERROR_IO;
	st_console_bitmap_gl_drawable_size(s->presenter, width, height);
	/* The presentation worker supplies the clock even when the compositor
	 * stops sending frame callbacks for an obscured window. */
	if (create)
		(void)egl_api.SwapInterval(s->egl, 0);
	return 0;
}

static const void *
wayland_gl_symbol(const char *name)
{
	__eglMustCastToProperFunctionPointerType fn = egl_api.GetProcAddress(name);
	const void                              *symbol;
	_Static_assert(sizeof(fn) == sizeof(symbol), "EGL procedure size");
	memcpy(&symbol, &fn, sizeof(symbol));
	return symbol;
}

static int
wayland_gl_swap(void *window)
{
	struct state *s = window;
	uint32_t logical_w, logical_h;
	window_surface_size(s, &logical_w, &logical_h);
	map_buffer(s->surface, s->window_viewport, window_scale(s), logical_w, logical_h);
	return egl_api.SwapBuffers(s->egl, s->gl_surface) ? 0 : IO_ERROR_IO;
}

static void
wayland_gl_close(void *window)
{
	struct state *s = window;
	if (s->egl) {
		egl_api.MakeCurrent(s->egl, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (s->gl_surface)
			egl_api.DestroySurface(s->egl, s->gl_surface);
		if (s->gl_context)
			egl_api.DestroyContext(s->egl, s->gl_context);
		egl_api.Terminate(s->egl);
	}
	if (s->gl_window)
		egl_window.destroy(s->gl_window);
	s->gl_window  = NULL;
	s->gl_surface = EGL_NO_SURFACE;
	s->gl_context = EGL_NO_CONTEXT;
	s->egl        = EGL_NO_DISPLAY;
	s->gl_width = s->gl_height = s->background_width = s->background_height = 0;
}
#endif

static int set_pointer(struct state *s, bool visible);

/* The compositor may allocate less space than the minimum terminal size. */
static void
copy_frame_pixels(struct buffer *buffer, const struct st_rgb_buffer *image, const struct st_console_rect *content,
    struct st_console_rect *damage)
{
	uint64_t x = (uint64_t)content->x + damage->x;
	uint64_t y = (uint64_t)content->y + damage->y;
	if (x >= buffer->width || y >= buffer->height) {
		damage->width = damage->height = 0;
		return;
	}
	if (damage->width > buffer->width - x)
		damage->width = buffer->width - x;
	if (damage->height > buffer->height - y)
		damage->height = buffer->height - y;
	uint32_t       *dst = buffer->pixels + (size_t)y * buffer->width + x;
	const uint32_t *src = image->pixels + (size_t)damage->y * image->width + damage->x;
	if (damage->width == buffer->width && damage->width == image->width)
		memcpy(dst, src, (size_t)damage->width * damage->height * sizeof(*dst));
	else {
		for (uint32_t row = 0; row < damage->height; ++row)
			memcpy(dst + (size_t)row * buffer->width, src + (size_t)row * image->width,
			    damage->width * sizeof(*dst));
	}
}

static int
draw(struct state *state, const st_console_t *console, bool forced)
{
	struct buffer *buffer;
	struct buffer *background = NULL;
	bool           background_changed;
	bool           full;
	int            status = st_console_bitmap_presenter_frame(state->presenter, console, state->window_width,
	    state->window_height, now_ms(), update_buffers, state, &state->frame);
	if (status != 0)
		return status;
	if (state->bitmap_pointer_size && state->bitmap_pointer_size != st_console_pointer_size(&state->frame))
		(void)set_pointer(state, state->pointer_visible);
	if (state->frame.scaling_mode == ST_CONSOLE_SCALING_OPENGL) {
		state->scale_changed      = false;
		state->waiting_for_buffer = false;
		st_console_display_set_frame_pending(state->console_display, false);
		return 0;
	}
	bool window_buffer = uses_window_buffer(state);
	if (!state->frame.changed && !forced && !state->scale_changed && !state->waiting_for_buffer)
		return 0;
	if (frame_buffers_busy(state)) {
		state->waiting_for_buffer = true;
		st_console_display_set_frame_pending(state->console_display, true);
		return 0;
	}
	uint32_t scale = window_scale(state);
	uint32_t logical_w, logical_h;
	window_surface_size(state, &logical_w, &logical_h);
	const struct st_rgb_buffer *image   = state->frame.pixels;
	struct st_console_rect      content = {0, 0, image->width, image->height};
	uint32_t                    width = image->width, height = image->height;
	if (window_buffer) {
		/* Subsurfaces can only be placed on whole logical coordinates. Keep the
		 * margins in the pixel buffer so odd offsets don't move or stretch video. */
		width     = pixel_extent(logical_w, scale);
		height    = pixel_extent(logical_h, scale);
		content.x = state->frame.destination.x;
		content.y = state->frame.destination.y;
	}
	status = get_buffer(state, width, height, &buffer);
	if (status != 0)
		return status;
	background_changed = !window_buffer && background_needs_resize(state);
	if (background_changed) {
		status = get_buffer_from(state, state->backgrounds, state->window_width, state->window_height,
		    WL_SHM_FORMAT_XRGB8888, &background);
		if (status != 0)
			return status;
	}
	state->waiting_for_buffer = false;
	full                      = !buffer->valid || !st_console_rects_equal(&buffer->content, &content);
	struct wl_surface *target = window_buffer ? state->surface : state->video_surface;
	if (full && window_buffer
	    && (content.x || content.y || content.width != width || content.height != height))
		memset(buffer->pixels, 0, buffer->size);
	if (full || buffer->pending_valid) {
		struct st_console_rect r =
		    full ? (struct st_console_rect) {0, 0, image->width, image->height} : buffer->pending;
		copy_frame_pixels(buffer, image, &content, &r);
		if (window_buffer && r.width && r.height)
			wl_surface_damage_buffer(target, content.x + r.x, content.y + r.y, r.width, r.height);
		buffer->pending_valid = false;
	}
	buffer->valid   = true;
	buffer->content = content;
	if (window_buffer) {
		if (state->scale_changed) {
			wl_surface_attach(state->video_surface, NULL, 0, 0);
			wl_surface_commit(state->video_surface);
		}
		map_buffer(target, state->window_viewport, scale, logical_w, logical_h);
		state->background_width = state->background_height = 0;
	}
	else {
		if (background_changed || state->scale_changed)
			map_buffer(state->surface, state->window_viewport, SCALE_ONE, logical_w, logical_h);
		if (state->viewport != NULL) {
			if (state->frame.scaling_mode == ST_CONSOLE_SCALING_EXTERNAL)
				wp_viewport_set_destination(state->viewport,
				    (int32_t)state->frame.destination.width,
				    (int32_t)state->frame.destination.height);
			else
				wp_viewport_set_destination(state->viewport, -1, -1);
		}
		wl_subsurface_set_position(state->video_subsurface, (int32_t)state->frame.destination.x,
		    (int32_t)state->frame.destination.y);
	}
	wl_surface_attach(target, buffer->object, 0, 0);
	if (full || forced || state->scale_changed)
		wl_surface_damage_buffer(target, 0, 0, INT32_MAX, INT32_MAX);
	if (!window_buffer)
		wl_surface_commit(target);
	buffer->busy = true;
	if (background_changed) {
		/* These buffers remain black from the fresh shm_file allocation. */
		wl_surface_attach(state->surface, background->object, 0, 0);
		wl_surface_damage_buffer(state->surface, 0, 0, INT32_MAX, INT32_MAX);
		background->busy         = true;
		state->background_width  = state->window_width;
		state->background_height = state->window_height;
	}
	wl_surface_commit(state->surface);
	state->scale_changed = false;
	update_frame_capacity(state);
	return wl_display_flush(state->display) < 0 && errno != EAGAIN ? IO_ERROR_IO : 0;
}

static uint16_t
key_from_sym(xkb_keysym_t sym)
{
	if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12)
		return (uint16_t)(ST_CONSOLE_KEY_F1 + sym - XKB_KEY_F1);
	switch (sym) {
		case XKB_KEY_BackSpace:
			return 8;
		case XKB_KEY_Tab:
		case XKB_KEY_ISO_Left_Tab:
			return 9;
		case XKB_KEY_Return:
		case XKB_KEY_KP_Enter:
			return 13;
		case XKB_KEY_Escape:
			return 27;
		case XKB_KEY_Home:
		case XKB_KEY_KP_Home:
			return ST_CONSOLE_KEY_HOME;
		case XKB_KEY_Left:
		case XKB_KEY_KP_Left:
			return ST_CONSOLE_KEY_LEFT;
		case XKB_KEY_Up:
		case XKB_KEY_KP_Up:
			return ST_CONSOLE_KEY_UP;
		case XKB_KEY_Right:
		case XKB_KEY_KP_Right:
			return ST_CONSOLE_KEY_RIGHT;
		case XKB_KEY_Down:
		case XKB_KEY_KP_Down:
			return ST_CONSOLE_KEY_DOWN;
		case XKB_KEY_Page_Up:
		case XKB_KEY_KP_Page_Up:
			return ST_CONSOLE_KEY_PAGE_UP;
		case XKB_KEY_Page_Down:
		case XKB_KEY_KP_Page_Down:
			return ST_CONSOLE_KEY_PAGE_DOWN;
		case XKB_KEY_End:
		case XKB_KEY_KP_End:
			return ST_CONSOLE_KEY_END;
		case XKB_KEY_Insert:
		case XKB_KEY_KP_Insert:
			return ST_CONSOLE_KEY_INSERT;
		case XKB_KEY_Delete:
		case XKB_KEY_KP_Delete:
			return ST_CONSOLE_KEY_DELETE;
		default:
			return 0;
	}
}

static uint32_t
modifiers(struct state *state)
{
	uint32_t result = 0;
#define ACTIVE(name, bit)                                                                                      \
	do {                                                                                                   \
		if (state->xkb.state_mod_name_is_active(state->xkb_state, name, XKB_STATE_MODS_EFFECTIVE) > 0) \
			result |= bit;                                                                         \
	} while (0)
	ACTIVE(XKB_MOD_NAME_SHIFT, ST_CONSOLE_MODIFIER_SHIFT);
	ACTIVE(XKB_MOD_NAME_CTRL, ST_CONSOLE_MODIFIER_CONTROL);
	ACTIVE(XKB_MOD_NAME_ALT, ST_CONSOLE_MODIFIER_ALT);
	ACTIVE(XKB_MOD_NAME_LOGO, ST_CONSOLE_MODIFIER_GUI);
	ACTIVE(XKB_MOD_NAME_CAPS, ST_CONSOLE_MODIFIER_CAPS_LOCK);
	ACTIVE(XKB_MOD_NAME_NUM, ST_CONSOLE_MODIFIER_NUM_LOCK);
#undef ACTIVE
	return result;
}

static void
keyboard_keymap(void *data, struct wl_keyboard *keyboard, uint32_t format, int32_t fd, uint32_t size)
{
	struct state *state = data;
	char         *map;
	(void)keyboard;
	if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || size == 0) {
		(void)close(fd);
		return;
	}
	map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	(void)close(fd);
	if (map == MAP_FAILED)
		return;
	if (state->xkb_state != NULL)
		state->xkb.state_unref(state->xkb_state);
	if (state->xkb_keymap != NULL)
		state->xkb.keymap_unref(state->xkb_keymap);
	state->xkb_keymap = state->xkb.keymap_new_from_string(state->xkb_context, map, XKB_KEYMAP_FORMAT_TEXT_V1,
	    XKB_KEYMAP_COMPILE_NO_FLAGS);
	(void)munmap(map, size);
	state->xkb_state = state->xkb_keymap == NULL ? NULL : state->xkb.state_new(state->xkb_keymap);
}

static void
keyboard_enter(void *data, struct wl_keyboard *keyboard, uint32_t serial, struct wl_surface *surface,
    struct wl_array *keys)
{
	struct state                 *state = data;
	const struct st_console_event event = {
	    .type               = ST_CONSOLE_EVENT_FOCUS,
	    .data.focus.focused = true,
	};
	(void)keyboard;
	(void)surface;
	(void)keys;
	state->input_serial = serial;
	(void)st_console_display_post_event(state->console_display, &event);
}

static void
keyboard_leave(void *data, struct wl_keyboard *keyboard, uint32_t serial, struct wl_surface *surface)
{
	struct state                 *state = data;
	const struct st_console_event event = {
	    .type               = ST_CONSOLE_EVENT_FOCUS,
	    .data.focus.focused = false,
	};
	(void)keyboard;
	(void)serial;
	(void)surface;
	state->repeat_key = 0;
	(void)st_console_display_post_event(state->console_display, &event);
}

static void
emit_key(struct state *state, uint32_t key, bool pressed, bool repeat)
{
	struct st_console_event event = {
	    .type              = ST_CONSOLE_EVENT_PHYSICAL_KEY,
	    .data.physical_key = {.evdev = (uint16_t)key, .pressed = pressed, .repeat = repeat},
	};
	xkb_keycode_t code = key + 8;
	xkb_keysym_t  sym;
	uint16_t      translated;
	uint32_t      text, mods;
	bool          control_key = false;
	if (key > UINT16_MAX)
		return;
	mods                              = state->xkb_state == NULL ? 0 : modifiers(state);
	event.data.physical_key.modifiers = mods;
	if (st_console_display_post_key_event(state->console_display, &event))
		return;
	if (!pressed || state->xkb_state == NULL)
		return;
	sym = state->xkb.state_key_get_one_sym(state->xkb_state, code);
	if ((mods & ST_CONSOLE_MODIFIER_ALT) != 0 && !repeat
	    && (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter)) {
		if (state->console_display->config.kiosk)
			return;
		if (state->fullscreen || state->fullscreen_requested) {
			state->fullscreen_requested = false;
			xdg_toplevel_unset_fullscreen(state->toplevel);
		}
		else {
			state->windowed_width       = state->window_width;
			state->windowed_height      = state->window_height;
			state->fullscreen_requested = true;
			xdg_toplevel_set_fullscreen(state->toplevel, NULL);
		}
		wl_surface_commit(state->surface);
		return;
	}
	if ((mods & ST_CONSOLE_MODIFIER_ALT) != 0 && !state->fullscreen && !state->fullscreen_requested
	    && !state->constrained
	    && (sym == XKB_KEY_Left || sym == XKB_KEY_KP_Left || sym == XKB_KEY_Right
	        || sym == XKB_KEY_KP_Right)) {
		uint32_t width;
		uint32_t height;
		bool     larger = sym == XKB_KEY_Right || sym == XKB_KEY_KP_Right;

		if (st_console_snap_geometry_size(&state->window_geometry, state->window_width,
			state->window_height, larger, pixel_extent(state->bounds_width, window_scale(state)),
			pixel_extent(state->bounds_height, window_scale(state)), &width, &height)
		        == 0
		    && (width != state->window_width || height != state->window_height)) {
			state->window_width    = width;
			state->window_height   = height;
			state->windowed_width  = width;
			state->windowed_height = height;
			update_frame_capacity(state);
			st_console_display_request_repaint(state->console_display);
		}
		return;
	}
	translated = key_from_sym(sym);
	if (translated == 0 && (mods & ST_CONSOLE_MODIFIER_CONTROL) != 0 && (mods & ST_CONSOLE_MODIFIER_ALT) == 0)
		control_key = st_console_control_key((uint32_t)sym, &translated);
	if (translated != 0 || control_key) {
		event = (struct st_console_event) {
		    .type     = ST_CONSOLE_EVENT_KEY_CODE,
		    .data.key = {.code = translated, .modifiers = mods}
                };
		(void)st_console_display_post_event(state->console_display, &event);
	}
	if (translated == 0 && !control_key
	    && (mods & (ST_CONSOLE_MODIFIER_CONTROL | ST_CONSOLE_MODIFIER_ALT)) == 0) {
		text = state->xkb.state_key_get_utf32(state->xkb_state, code);
		if (text != 0) {
			event = (struct st_console_event) {
			    .type      = ST_CONSOLE_EVENT_TEXT,
			    .data.text = {.codepoint = text, .modifiers = mods}
                        };
			(void)st_console_display_post_event(state->console_display, &event);
		}
	}
}

static void
keyboard_key(void *data, struct wl_keyboard *keyboard, uint32_t serial, uint32_t time, uint32_t key,
    uint32_t pressed)
{
	struct state *state = data;

	(void)keyboard;
	(void)time;
	state->input_serial = serial;
	emit_key(state, key, pressed != 0, false);
	if (pressed != 0 && state->repeat_rate > 0) {
		state->repeat_key  = key + 1;
		state->repeat_next = now_ms() + (uint32_t)state->repeat_delay;
	}
	else if (state->repeat_key == key + 1)
		state->repeat_key = 0;
}

static void
keyboard_modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial, uint32_t depressed, uint32_t latched,
    uint32_t locked, uint32_t group)
{
	struct state *state = data;
	(void)keyboard;
	(void)serial;
	if (state->xkb_state != NULL)
		(void)state->xkb.state_update_mask(state->xkb_state, depressed, latched, locked, 0, 0, group);
}

static void
keyboard_repeat(void *d, struct wl_keyboard *k, int32_t r, int32_t delay)
{
	struct state *s = d;
	(void)k;
	s->repeat_rate  = r;
	s->repeat_delay = delay < 0 ? 0 : delay;
	s->repeat_key   = 0;
}
static const struct wl_keyboard_listener keyboard_listener = {
    .keymap      = keyboard_keymap,
    .enter       = keyboard_enter,
    .leave       = keyboard_leave,
    .key         = keyboard_key,
    .modifiers   = keyboard_modifiers,
    .repeat_info = keyboard_repeat,
};


static void
pointer_enter(void *data, struct wl_pointer *pointer, uint32_t serial, struct wl_surface *surface, wl_fixed_t x,
    wl_fixed_t y)
{
	struct state *state = data;
	(void)pointer;
	state->pointer_on_video = surface == state->video_surface;
	state->pointer_x        = x;
	state->pointer_y        = y;
	state->pointer_serial   = serial;
	state->input_serial     = serial;
	(void)set_pointer(state, state->pointer_visible);
}

static void
pointer_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *w)
{
	struct state *state     = d;
	state->bitmap_pointer_size = 0;
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	state->animated_cursor = NULL;
#endif
	state->pointer_serial   = 0;
	state->pointer_on_video = false;
	(void)p;
	(void)s;
	(void)w;
}

/* The presenter maps parent-window coordinates. Wayland reports coordinates
 * local to the entered surface, including the positioned video subsurface. */
static void
pointer_position(struct state *state, struct st_console_event *event)
{
	int64_t x = pointer_pixel(state->pointer_x, window_scale(state));
	int64_t y = pointer_pixel(state->pointer_y, window_scale(state));
	if (state->pointer_on_video) {
		x += state->frame.destination.x;
		y += state->frame.destination.y;
	}
	st_console_bitmap_mouse_position(&state->frame, x, y, event);
}

static void
pointer_motion(void *data, struct wl_pointer *pointer, uint32_t time, wl_fixed_t x, wl_fixed_t y)
{
	struct state           *state = data;
	struct st_console_event event = {
	    .type       = ST_CONSOLE_EVENT_MOUSE,
	    .data.mouse = {.action = ST_CONSOLE_MOUSE_MOVE,
			   .buttons           = state->buttons,
			   .modifiers         = state->xkb_state == NULL ? 0 : modifiers(state)}
        };
	(void)pointer;
	(void)time;
	state->pointer_x = x;
	state->pointer_y = y;
	if (state->frame.destination.width == 0)
		return;
	pointer_position(state, &event);
	(void)st_console_display_post_event(state->console_display, &event);
}

static void
pointer_button(void *data, struct wl_pointer *pointer, uint32_t serial, uint32_t time, uint32_t button,
    uint32_t pressed)
{
	struct state           *state = data;
	uint32_t                mask  = button == 0x110   ? ST_CONSOLE_MOUSE_BUTTON_LEFT
	                                : button == 0x111 ? ST_CONSOLE_MOUSE_BUTTON_RIGHT
	                                : button == 0x112 ? ST_CONSOLE_MOUSE_BUTTON_MIDDLE
	                                : button == 0x113 ? ST_CONSOLE_MOUSE_BUTTON_X1
	                                : button == 0x114 ? ST_CONSOLE_MOUSE_BUTTON_X2
	                                                  : 0;
	struct st_console_event event = {.type = ST_CONSOLE_EVENT_MOUSE,
	    .data.mouse.action                 = ST_CONSOLE_MOUSE_BUTTON};
	(void)pointer;
	(void)time;
	state->input_serial = serial;
	if (mask == 0)
		return;
	if (pressed && mask == ST_CONSOLE_MOUSE_BUTTON_LEFT && state->xkb_state != NULL
	    && (modifiers(state) & ST_CONSOLE_MODIFIER_ALT) != 0) {
		xdg_toplevel_move(state->toplevel, state->seat, serial);
		return;
	}
	if (pressed)
		state->buttons |= mask;
	else
		state->buttons &= ~mask;
	event.data.mouse.buttons   = state->buttons;
	event.data.mouse.modifiers = state->xkb_state == NULL ? 0 : modifiers(state);
	pointer_position(state, &event);
	(void)st_console_display_post_event(state->console_display, &event);
}

static void
pointer_axis(void *data, struct wl_pointer *pointer, uint32_t time, uint32_t axis, wl_fixed_t value)
{
	struct state           *state = data;
	struct st_console_event event = {
	    .type       = ST_CONSOLE_EVENT_MOUSE,
	    .data.mouse = {.action = ST_CONSOLE_MOUSE_WHEEL,
			   .buttons           = state->buttons,
			   .modifiers         = state->xkb_state == NULL ? 0 : modifiers(state)}
        };
	int32_t direction = wl_fixed_to_int(value);
	int32_t amount;
	(void)pointer;
	(void)time;
	if (direction == 0)
		return;
	amount = direction > 0 ? -1 : 1;
	if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
		event.data.mouse.wheel_y = amount;
	else
		event.data.mouse.wheel_x = amount;
	pointer_position(state, &event);
	(void)st_console_display_post_event(state->console_display, &event);
}

static void
pointer_frame(void *d, struct wl_pointer *p)
{
	(void)d;
	(void)p;
}

static void
pointer_axis_source(void *d, struct wl_pointer *p, uint32_t s)
{
	(void)d;
	(void)p;
	(void)s;
}

static void
pointer_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a)
{
	(void)d;
	(void)p;
	(void)t;
	(void)a;
}

static void
pointer_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v)
{
	(void)d;
	(void)p;
	(void)a;
	(void)v;
}
static const struct wl_pointer_listener pointer_listener = {
    .enter         = pointer_enter,
    .leave         = pointer_leave,
    .motion        = pointer_motion,
    .button        = pointer_button,
    .axis          = pointer_axis,
    .frame         = pointer_frame,
    .axis_source   = pointer_axis_source,
    .axis_stop     = pointer_axis_stop,
    .axis_discrete = pointer_axis_discrete,
};

static void
offer_mime(void *data, struct wl_data_offer *offer, const char *mime)
{
	struct offer *value = data;

	if (offer != value->object)
		return;
	if (strcmp(mime, "text/plain;charset=utf-8") == 0)
		value->utf8 = true;
	else if (strcmp(mime, "text/plain") == 0)
		value->text = true;
}

static void
offer_actions(void *d, struct wl_data_offer *o, uint32_t a)
{
	(void)d;
	(void)o;
	(void)a;
}

static void
offer_action(void *d, struct wl_data_offer *o, uint32_t a)
{
	(void)d;
	(void)o;
	(void)a;
}
static const struct wl_data_offer_listener offer_listener = {
    .offer          = offer_mime,
    .source_actions = offer_actions,
    .action         = offer_action,
};

static void
source_target(void *d, struct wl_data_source *s, const char *m)
{
	(void)d;
	(void)s;
	(void)m;
}

static char *copy_text(const char *text);

static void
close_clipboard_send(struct clipboard_send *send)
{
	(void)close(send->fd);
	free(send->text);
	free(send);
}

static void
service_clipboard_sends(struct state *state)
{
	struct clipboard_send **link = &state->clipboard_sends;
	sigset_t                blocked;

	if (*link == NULL)
		return;
	if (sigemptyset(&blocked) != 0 || sigaddset(&blocked, SIGPIPE) != 0
	    || pthread_sigmask(SIG_BLOCK, &blocked, NULL) != 0)
		while (*link != NULL) {
			struct clipboard_send *send = *link;
			*link                       = send->next;
			close_clipboard_send(send);
		}
	while (*link != NULL) {
		struct clipboard_send *send     = *link;
		bool                   finished = (uint32_t)(now_ms() - send->started) >= CLIPBOARD_SEND_TIMEOUT_MS;
		if (!finished) {
			/* Bound each write so the worker can service other events. */
			size_t count = send->size - send->sent;
			if (count > 65536)
				count = 65536;
			ssize_t n = write(send->fd, send->text + send->sent, count);
			if (n > 0) {
				send->sent += (size_t)n;
				send->started = now_ms();
			}
			else if (n < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
				finished = true;
			finished = finished || send->sent == send->size;
		}
		if (finished) {
			*link = send->next;
			close_clipboard_send(send);
		}
		else
			link = &send->next;
	}
}

static void
source_send(void *data, struct wl_data_source *source, const char *mime, int32_t fd)
{
	struct state *state = data;
	size_t        count = 0;
	(void)source;
	(void)mime;
	for (struct clipboard_send *send = state->clipboard_sends; send != NULL; send = send->next)
		++count;
	int flags = fcntl(fd, F_GETFL);
	if (count >= MAX_CLIPBOARD_SENDS || state->clipboard == NULL || flags < 0
	    || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
		(void)close(fd);
		return;
	}
	struct clipboard_send *send = calloc(1, sizeof(*send));
	char                  *text = copy_text(state->clipboard);
	if (send == NULL || text == NULL) {
		free(send);
		free(text);
		(void)close(fd);
		return;
	}
	*send                  = (struct clipboard_send) {.fd = fd,
	    .text                            = text,
	    .size                            = strlen(text),
	    .started                         = now_ms(),
	    .next                            = state->clipboard_sends};
	state->clipboard_sends = send;
}

static void
source_cancelled(void *data, struct wl_data_source *source)
{
	struct state *state = data;
	if (state->selection_source == source)
		state->selection_source = NULL;
	wl_data_source_destroy(source);
}

static void
source_drop(void *d, struct wl_data_source *s)
{
	(void)d;
	(void)s;
}

static void
source_finished(void *d, struct wl_data_source *s)
{
	(void)d;
	(void)s;
}

static void
source_action(void *d, struct wl_data_source *s, uint32_t a)
{
	(void)d;
	(void)s;
	(void)a;
}
static const struct wl_data_source_listener source_listener = {
    .target             = source_target,
    .send               = source_send,
    .cancelled          = source_cancelled,
    .dnd_drop_performed = source_drop,
    .dnd_finished       = source_finished,
    .action             = source_action,
};

static void
device_offer(void *data, struct wl_data_device *device, struct wl_data_offer *offer)
{
	struct state *state = data;
	struct offer *value = calloc(1, sizeof(*value));

	(void)device;
	if (value == NULL) {
		wl_data_offer_destroy(offer);
		return;
	}
	value->object         = offer;
	value->next           = state->pending_offers;
	state->pending_offers = value;
	(void)wl_data_offer_add_listener(offer, &offer_listener, value);
}

static void
device_enter(void *d, struct wl_data_device *v, uint32_t s, struct wl_surface *w, wl_fixed_t x, wl_fixed_t y,
    struct wl_data_offer *o)
{
	struct state *state = d;
	(void)v;
	(void)s;
	(void)w;
	(void)x;
	(void)y;
	struct offer **link = &state->pending_offers;
	while (*link != NULL && (*link)->object != o)
		link = &(*link)->next;
	if (*link != NULL) {
		struct offer *value = *link;

		*link = value->next;
		wl_data_offer_destroy(value->object);
		free(value);
	}
}

static void
device_leave(void *d, struct wl_data_device *v)
{
	(void)d;
	(void)v;
}

static void
device_motion(void *d, struct wl_data_device *v, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	(void)d;
	(void)v;
	(void)t;
	(void)x;
	(void)y;
}

static void
device_drop(void *d, struct wl_data_device *v)
{
	(void)d;
	(void)v;
}

static void
device_selection(void *data, struct wl_data_device *device, struct wl_data_offer *offer)
{
	struct state *state = data;
	(void)device;
	struct offer **link = &state->pending_offers;

	if (state->selection_offer != NULL && state->selection_offer->object == offer)
		return;
	if (state->selection_offer != NULL && state->selection_offer->object != offer) {
		wl_data_offer_destroy(state->selection_offer->object);
		free(state->selection_offer);
	}
	state->selection_offer = NULL;
	while (*link != NULL && (*link)->object != offer)
		link = &(*link)->next;
	if (*link != NULL) {
		state->selection_offer       = *link;
		*link                        = (*link)->next;
		state->selection_offer->next = NULL;
	}
}
static const struct wl_data_device_listener device_listener = {
    .data_offer = device_offer,
    .enter      = device_enter,
    .leave      = device_leave,
    .motion     = device_motion,
    .drop       = device_drop,
    .selection  = device_selection,
};

static char *
copy_text(const char *text)
{
	size_t length = strlen(text);
	char  *copy   = malloc(length + 1);

	if (copy != NULL)
		memcpy(copy, text, length + 1);
	return copy;
}

static int
set_clipboard(struct state *state, const char *text)
{
	struct wl_data_source *source;
	char                  *copy;
	if (!state->data_device || !state->data_manager || state->input_serial == 0)
		return IO_ERROR_NOT_SUPPORTED;
	copy = copy_text(text);
	if (!copy)
		return IO_ERROR_OUT_OF_MEMORY;
	source = wl_data_device_manager_create_data_source(state->data_manager);
	if (!source) {
		free(copy);
		return IO_ERROR_IO;
	}
	(void)wl_data_source_add_listener(source, &source_listener, state);
	wl_data_source_offer(source, "text/plain;charset=utf-8");
	wl_data_source_offer(source, "text/plain");
	free(state->clipboard);
	state->clipboard = copy;
	if (state->selection_source)
		wl_data_source_destroy(state->selection_source);
	state->selection_source = source;
	wl_data_device_set_selection(state->data_device, source, state->input_serial);
	return 0;
}

static void pending(struct state *s);

static int
get_clipboard(struct state *state, char **result)
{
	int           pipes[2];
	struct pollfd fds[3];
	char         *text = NULL;
	size_t        used = 0, capacity = 0;
	const char   *mime  = state->selection_offer != NULL && state->selection_offer->utf8
	                          ? "text/plain;charset=utf-8"
	                      : state->selection_offer != NULL && state->selection_offer->text ? "text/plain"
	                                                                                       : NULL;
	uint32_t      start = now_ms();
	if (state->selection_source && state->clipboard) {
		*result = copy_text(state->clipboard);
		return *result ? 0 : IO_ERROR_OUT_OF_MEMORY;
	}
	if (!state->selection_offer || !mime)
		return IO_ERROR_NOT_FOUND;
	if (pipe(pipes) != 0)
		return IO_ERROR_IO;
	wl_data_offer_receive(state->selection_offer->object, mime, pipes[1]);
	(void)close(pipes[1]);
	(void)wl_display_flush(state->display);
	fds[0] = (struct pollfd) {.fd = pipes[0], .events = POLLIN};
	fds[1] = (struct pollfd) {.fd = wl_display_get_fd(state->display), .events = POLLIN};
	fds[2] = (struct pollfd) {.fd = state->wake[0], .events = POLLIN};
	for (;;) {
		service_clipboard_sends(state);
		if (used == capacity) {
			size_t next = capacity ? capacity * 2 : 4096;
			char  *p;
			if (next < capacity || next == SIZE_MAX) {
				free(text);
				(void)close(pipes[0]);
				return IO_ERROR_OUT_OF_MEMORY;
			}
			p = realloc(text, next);
			if (!p) {
				free(text);
				(void)close(pipes[0]);
				return IO_ERROR_OUT_OF_MEMORY;
			}
			text     = p;
			capacity = next;
		}
		int ready = poll(fds, 3, 25);
		if (ready < 0) {
			if (errno == EINTR)
				continue;
			free(text);
			(void)close(pipes[0]);
			return IO_ERROR_IO;
		}
		if (fds[1].revents & POLLIN)
			(void)wl_display_dispatch(state->display);
		if (fds[2].revents & POLLIN)
			pending(state);
		if (fds[0].revents & (POLLIN | POLLHUP)) {
			ssize_t n = read(pipes[0], text + used, capacity - used);
			if (n > 0)
				used += (size_t)n;
			else if (n == 0)
				break;
			else if (errno != EINTR) {
				free(text);
				(void)close(pipes[0]);
				return IO_ERROR_IO;
			}
		}
		if (now_ms() - start > 2000) {
			free(text);
			(void)close(pipes[0]);
			return IO_ERROR_TIMED_OUT;
		}
	}
	(void)close(pipes[0]);
	if (used == capacity) {
		char *p = realloc(text, capacity + 1);
		if (!p) {
			free(text);
			return IO_ERROR_OUT_OF_MEMORY;
		}
		text = p;
	}
	text[used] = '\0';
	*result    = text;
	return 0;
}

#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
static void
drop_shape_device(struct state *s)
{
	if (s->shape_device) {
		wp_cursor_shape_device_v1_destroy(s->shape_device);
		s->shape_device = NULL;
	}
}
#endif

static void
drop_pointer(struct state *state)
{
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	drop_shape_device(state);
#endif
	if (wl_pointer_get_version(state->pointer) >= WL_POINTER_RELEASE_SINCE_VERSION)
		wl_pointer_release(state->pointer);
	else
		wl_pointer_destroy(state->pointer);
	state->pointer          = NULL;
	state->bitmap_pointer_size = 0;
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	state->animated_cursor = NULL;
#endif
	state->pointer_serial   = 0;
	state->pointer_on_video = false;
}

static void
seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps)
{
	struct state *state = data;
	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0 && state->keyboard == NULL) {
		state->keyboard = wl_seat_get_keyboard(seat);
		(void)wl_keyboard_add_listener(state->keyboard, &keyboard_listener, state);
	}
	if ((caps & WL_SEAT_CAPABILITY_POINTER) != 0 && state->pointer == NULL) {
		state->pointer = wl_seat_get_pointer(seat);
		if (state->pointer != NULL
		    && wl_pointer_add_listener(state->pointer, &pointer_listener, state) != 0)
			drop_pointer(state);
	}
	if ((caps & WL_SEAT_CAPABILITY_POINTER) == 0 && state->pointer != NULL)
		drop_pointer(state);
	atomic_store_explicit(&state->mouse_present, state->pointer != NULL, memory_order_relaxed);
}

static void
seat_name(void *d, struct wl_seat *s, const char *n)
{
	(void)d;
	(void)s;
	(void)n;
}
static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities,
    .name         = seat_name,
};

static void
wm_ping(void *d, struct xdg_wm_base *w, uint32_t s)
{
	(void)d;
	xdg_wm_base_pong(w, s);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

static void
set_minimum_size(struct state *s, uint32_t width, uint32_t height)
{
	s->minimum_width  = width;
	s->minimum_height = height;
	xdg_toplevel_set_min_size(s->toplevel, surface_extent(width, window_scale(s)),
	    surface_extent(height, window_scale(s)));
}

static void
update_scale(struct state *s)
{
	uint32_t scale = s->preferred_fractional;
	if (!scale)
		scale = s->preferred_integer;
	if (!scale) {
		scale = SCALE_ONE;
		for (struct output *o = s->outputs; o; o = o->next) {
			if (o->entered && (uint32_t)o->scale * SCALE_ONE > scale)
				scale = (uint32_t)o->scale * SCALE_ONE;
		}
	}
	if (scale == window_scale(s))
		return;
	s->scale         = scale;
	s->scale_changed = true;
	for (size_t i = 0; i < 2; ++i)
		s->buffers[i].valid = false;
	/* A tiled/fullscreen window fills the logical allocation. A floating
	 * window keeps its chosen backing-pixel size when moved between outputs. */
	if (s->constrained) {
		if (s->configured_width)
			s->window_width = pixel_extent(s->configured_width, scale);
		if (s->configured_height)
			s->window_height = pixel_extent(s->configured_height, scale);
	}
	if (s->minimum_width)
		set_minimum_size(s, s->minimum_width, s->minimum_height);
	st_console_bitmap_presenter_set_external_scaling_available(s->presenter,
	    scale == SCALE_ONE && s->viewport);
	update_frame_capacity(s);
	st_console_display_request_repaint(s->console_display);
	if (s->pointer_visible && s->pointer_serial)
		(void)set_pointer(s, true);
}

static void
surface_output(struct state *s, struct wl_output *object, bool entered)
{
	for (struct output *o = s->outputs; o; o = o->next) {
		if (o->object == object) {
			o->entered = entered;
			update_scale(s);
			break;
		}
	}
}

static void
window_enter(void *data, struct wl_surface *surface, struct wl_output *output)
{
	(void)surface;
	surface_output(data, output, true);
}

static void
window_leave(void *data, struct wl_surface *surface, struct wl_output *output)
{
	(void)surface;
	surface_output(data, output, false);
}

#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
static void
window_preferred_scale(void *data, struct wl_surface *surface, int32_t factor)
{
	struct state *s = data;
	(void)surface;
	if (factor > 0 && factor <= INT32_MAX / SCALE_ONE) {
		s->preferred_integer = (uint32_t)factor * SCALE_ONE;
		update_scale(s);
	}
}

static void
window_preferred_transform(void *data, struct wl_surface *surface, uint32_t transform)
{
	(void)data;
	(void)surface;
	(void)transform;
}
#endif

static const struct wl_surface_listener window_listener = {
    .enter = window_enter,
    .leave = window_leave,
#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
    .preferred_buffer_scale     = window_preferred_scale,
    .preferred_buffer_transform = window_preferred_transform,
#endif
};

#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
static void
fractional_preferred(void *data, struct wp_fractional_scale_v1 *object, uint32_t scale)
{
	struct state *s = data;
	(void)object;
	if (scale) {
		s->preferred_fractional = scale;
		update_scale(s);
	}
}

static const struct wp_fractional_scale_v1_listener fractional_listener = {
    .preferred_scale = fractional_preferred};
#endif

static void
output_geometry(void *data, struct wl_output *output, int32_t x, int32_t y, int32_t w, int32_t h, int32_t subpixel,
    const char *make, const char *model, int32_t transform)
{
	(void)data;
	(void)output;
	(void)x;
	(void)y;
	(void)w;
	(void)h;
	(void)subpixel;
	(void)make;
	(void)model;
	(void)transform;
}

static void
output_mode(void *data, struct wl_output *output, uint32_t flags, int32_t w, int32_t h, int32_t refresh)
{
	(void)data;
	(void)output;
	(void)flags;
	(void)w;
	(void)h;
	(void)refresh;
}

static void
output_scale(void *data, struct wl_output *object, int32_t scale)
{
	struct output *o = data;
	(void)object;
	if (scale > 0 && scale <= INT32_MAX / SCALE_ONE)
		o->scale = scale;
}

static void
output_done(void *data, struct wl_output *object)
{
	struct output *o = data;
	(void)object;
	if (o->entered)
		update_scale(o->state);
}

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode     = output_mode,
    .scale    = output_scale,
    .done     = output_done,
};

static void
bind_output(struct state *s, struct wl_registry *registry, uint32_t name, uint32_t version)
{
	struct output *o = calloc(1, sizeof(*o));
	if (!o)
		return;
	o->object = wl_registry_bind(registry, name, &wl_output_interface, version < 2 ? version : 2);
	if (!o->object || wl_output_add_listener(o->object, &output_listener, o) != 0) {
		if (o->object)
			wl_output_destroy(o->object);
		free(o);
		return;
	}
	o->name    = name;
	o->state   = s;
	o->scale   = 1;
	o->next    = s->outputs;
	s->outputs = o;
}

static void
drop_output(struct output **link)
{
	struct output *o = *link;
	*link            = o->next;
	wl_output_destroy(o->object);
	free(o);
}

static void
surface_configure(void *data, struct xdg_surface *surface, uint32_t serial)
{
	((struct state *)data)->configured = true;
	xdg_surface_ack_configure(surface, serial);
}
static const struct xdg_surface_listener surface_listener = {
    .configure = surface_configure,
};

static void
top_configure(void *data, struct xdg_toplevel *top, int32_t w, int32_t h, struct wl_array *states)
{
	struct state *s = data;
	uint32_t     *value;
	bool          fullscreen = false;
	bool          maximized  = false;
	bool          tiled      = false;

	(void)top;
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
	bool suspended = false;
#endif
	wl_array_for_each(value, states)
	{
		switch (*value) {
			case XDG_TOPLEVEL_STATE_FULLSCREEN:
				fullscreen = true;
				break;
			case XDG_TOPLEVEL_STATE_MAXIMIZED:
				maximized = true;
				break;
#ifdef XDG_TOPLEVEL_STATE_TILED_LEFT_SINCE_VERSION
			case XDG_TOPLEVEL_STATE_TILED_LEFT:
			case XDG_TOPLEVEL_STATE_TILED_RIGHT:
			case XDG_TOPLEVEL_STATE_TILED_TOP:
			case XDG_TOPLEVEL_STATE_TILED_BOTTOM:
				tiled = true;
				break;
#endif
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
			case XDG_TOPLEVEL_STATE_SUSPENDED:
				suspended = true;
				break;
#endif
		}
	}
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
	st_console_display_set_window_hidden(s->console_display, suspended);
#endif
	if (!s->constrained) {
		s->windowed_width  = s->window_width;
		s->windowed_height = s->window_height;
	}
	if (!fullscreen && s->fullscreen && st_console_display_kiosk(s->console_display)) {
		s->fullscreen_requested = true;
		xdg_toplevel_set_fullscreen(top, NULL);
	}
	s->configured_width  = w > 0 ? (uint32_t)w : 0;
	s->configured_height = h > 0 ? (uint32_t)h : 0;
	s->constrained       = fullscreen || maximized || tiled;
	s->fullscreen        = fullscreen;
	if (w > 0)
		s->window_width = pixel_extent(w, window_scale(s));
	else if (!s->constrained)
		s->window_width = s->windowed_width;
	if (h > 0)
		s->window_height = pixel_extent(h, window_scale(s));
	else if (!s->constrained)
		s->window_height = s->windowed_height;
	if (!s->constrained) {
		s->windowed_width  = s->window_width;
		s->windowed_height = s->window_height;
	}
	update_frame_capacity(s);
	st_console_display_request_repaint(s->console_display);
}

static void
post_close(struct state *s)
{
	const struct st_console_event e = {.type = ST_CONSOLE_EVENT_CLOSE};

	if (s->close_posted)
		return;
	s->close_posted = true;
	(void)st_console_display_post_event(s->console_display, &e);
}

static void
top_close(void *data, struct xdg_toplevel *top)
{
	struct state *s = data;
	(void)top;
	if (!st_console_display_kiosk(s->console_display))
		post_close(s);
}

static void
top_bounds(void *d, struct xdg_toplevel *t, int32_t w, int32_t h)
{
	struct state *s = d;

	(void)t;
	s->bounds_width  = w > 0 ? (uint32_t)w : 0;
	s->bounds_height = h > 0 ? (uint32_t)h : 0;
}

static void
top_caps(void *d, struct xdg_toplevel *t, struct wl_array *a)
{
	(void)d;
	(void)t;
	(void)a;
}
static const struct xdg_toplevel_listener top_listener = {.configure = top_configure,
    .close                                                           = top_close,
    .configure_bounds                                                = top_bounds,
    .wm_capabilities                                                 = top_caps};

#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
static void
decoration_configure(void *data, struct zxdg_toplevel_decoration_v1 *decoration, uint32_t mode)
{
	/* The bitmap has no client-side frame in either negotiated mode. */
	(void)data;
	(void)decoration;
	(void)mode;
}

static const struct zxdg_toplevel_decoration_v1_listener decoration_listener = {
    .configure = decoration_configure,
};

static int
setup_decoration(struct state *s)
{
	if (s->decoration_manager == NULL)
		return 0;
	s->decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(s->decoration_manager, s->toplevel);
	if (s->decoration == NULL
	    || zxdg_toplevel_decoration_v1_add_listener(s->decoration, &decoration_listener, s) != 0)
		return IO_ERROR_IO;
	zxdg_toplevel_decoration_v1_set_mode(s->decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	return 0;
}
#endif

static void
registry_global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
	struct state *s = data;
#define BIND(member, iface, maximum) \
	s->member = wl_registry_bind(registry, name, &iface##_interface, version < (maximum) ? version : (maximum))
	if (strcmp(interface, wl_compositor_interface.name) == 0) {
#ifdef WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION
		BIND(compositor, wl_compositor, 6);
#else
		BIND(compositor, wl_compositor, 4);
#endif
	}
	else if (strcmp(interface, wl_output_interface.name) == 0)
		bind_output(s, registry, name, version);
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
	else if (strcmp(interface, wp_fractional_scale_manager_v1_interface.name) == 0 && !s->fractional_manager)
		BIND(fractional_manager, wp_fractional_scale_manager_v1, 1);
#endif
	else if (strcmp(interface, wl_subcompositor_interface.name) == 0)
		BIND(subcompositor, wl_subcompositor, 1);
	else if (strcmp(interface, wl_shm_interface.name) == 0)
		BIND(shm, wl_shm, 1);
	else if (strcmp(interface, wl_seat_interface.name) == 0)
		BIND(seat, wl_seat, 7);
	else if (strcmp(interface, wl_data_device_manager_interface.name) == 0)
		BIND(data_manager, wl_data_device_manager, 3);
	else if (strcmp(interface, xdg_wm_base_interface.name) == 0)
		BIND(wm_base, xdg_wm_base, 6);
	else if (strcmp(interface, wp_viewporter_interface.name) == 0)
		BIND(viewporter, wp_viewporter, 1);
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	else if (strcmp(interface, wp_cursor_shape_manager_v1_interface.name) == 0 && !s->shape_manager) {
		BIND(shape_manager, wp_cursor_shape_manager_v1, 1);
		s->shape_manager_name = name;
		if (s->shape_manager && s->pointer_visible)
			(void)set_pointer(s, true);
	}
#endif
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
	else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0)
		BIND(decoration_manager, zxdg_decoration_manager_v1, 1);
#endif
#if ST_CONSOLE_HAVE_WAYLAND_ICON
	else if (strcmp(interface, xdg_toplevel_icon_manager_v1_interface.name) == 0)
		BIND(icon_manager, xdg_toplevel_icon_manager_v1, 1);
#endif
#undef BIND
}

static void
registry_remove(void *data, struct wl_registry *registry, uint32_t name)
{
	struct state *s = data;
	(void)registry;
	for (struct output **link = &s->outputs; *link; link = &(*link)->next) {
		if ((*link)->name == name) {
			drop_output(link);
			update_scale(s);
			return;
		}
	}
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	if (s->shape_manager && name == s->shape_manager_name) {
		drop_shape_device(s);
		wp_cursor_shape_manager_v1_destroy(s->shape_manager);
		s->shape_manager = NULL;
		if (s->pointer_visible)
			(void)set_pointer(s, true);
	}
#else
	(void)data;
	(void)name;
#endif
}
static const struct wl_registry_listener registry_listener = {.global = registry_global,
    .global_remove                                                    = registry_remove};

static void
objects_destroy(struct state *s)
{
	while (s->clipboard_sends != NULL) {
		struct clipboard_send *send = s->clipboard_sends;
		s->clipboard_sends          = send->next;
		close_clipboard_send(send);
	}
	if (s->xkb_state)
		s->xkb.state_unref(s->xkb_state);
	if (s->xkb_keymap)
		s->xkb.keymap_unref(s->xkb_keymap);
	if (s->xkb_context)
		s->xkb.context_unref(s->xkb_context);
	for (size_t i = 0; i < 2; ++i)
		buffer_destroy(&s->buffers[i]);
	for (size_t i = 0; i < 2; ++i)
		buffer_destroy(&s->backgrounds[i]);
	for (size_t i = 0; i < sizeof(s->cursor_buffers) / sizeof(s->cursor_buffers[0]); ++i)
		buffer_destroy(&s->cursor_buffers[i]);
	if (s->pointer)
		drop_pointer(s);
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	if (s->shape_manager)
		wp_cursor_shape_manager_v1_destroy(s->shape_manager);
#endif
	if (s->keyboard)
		wl_keyboard_destroy(s->keyboard);
	while (s->pending_offers != NULL) {
		struct offer *offer = s->pending_offers;

		s->pending_offers = offer->next;
		wl_data_offer_destroy(offer->object);
		free(offer);
	}
	if (s->selection_offer) {
		wl_data_offer_destroy(s->selection_offer->object);
		free(s->selection_offer);
	}
	if (s->selection_source)
		wl_data_source_destroy(s->selection_source);
	if (s->data_device)
		wl_data_device_destroy(s->data_device);
	st_console_bitmap_gl_close(s->presenter);
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
	if (s->fractional_surface)
		wp_fractional_scale_v1_destroy(s->fractional_surface);
	if (s->fractional_manager)
		wp_fractional_scale_manager_v1_destroy(s->fractional_manager);
#endif
	while (s->outputs)
		drop_output(&s->outputs);
	if (s->cursor_viewport)
		wp_viewport_destroy(s->cursor_viewport);
	if (s->window_viewport)
		wp_viewport_destroy(s->window_viewport);
	if (s->cursor_surface)
		wl_surface_destroy(s->cursor_surface);
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	if (s->cursor_theme)
		cursor_api.destroy(s->cursor_theme);
#endif
	if (s->viewport)
		wp_viewport_destroy(s->viewport);
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
	/* The decoration must be destroyed before its xdg_toplevel. */
	if (s->decoration)
		zxdg_toplevel_decoration_v1_destroy(s->decoration);
#endif
	if (s->toplevel)
		xdg_toplevel_destroy(s->toplevel);
	if (s->xdg_surface)
		xdg_surface_destroy(s->xdg_surface);
	if (s->video_subsurface)
		wl_subsurface_destroy(s->video_subsurface);
	if (s->video_surface)
		wl_surface_destroy(s->video_surface);
	if (s->surface)
		wl_surface_destroy(s->surface);
	if (s->seat)
		wl_seat_destroy(s->seat);
	if (s->data_manager)
		wl_data_device_manager_destroy(s->data_manager);
	if (s->viewporter)
		wp_viewporter_destroy(s->viewporter);
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
	if (s->decoration_manager)
		zxdg_decoration_manager_v1_destroy(s->decoration_manager);
#endif
#if ST_CONSOLE_HAVE_WAYLAND_ICON
	if (s->icon_manager)
		xdg_toplevel_icon_manager_v1_destroy(s->icon_manager);
#endif
	if (s->wm_base)
		xdg_wm_base_destroy(s->wm_base);
	if (s->shm)
		wl_shm_destroy(s->shm);
	if (s->compositor)
		wl_compositor_destroy(s->compositor);
	if (s->subcompositor)
		wl_subcompositor_destroy(s->subcompositor);
	if (s->registry)
		wl_registry_destroy(s->registry);
	if (s->display)
		wl_display_disconnect(s->display);
	free(s->clipboard);
}

static int
objects_create(struct state *s)
{
	s->display = wl_display_connect(NULL);
	if (!s->display)
		return IO_ERROR_NOT_FOUND;
	s->registry = wl_display_get_registry(s->display);
	if (!s->registry)
		return IO_ERROR_IO;
	(void)wl_registry_add_listener(s->registry, &registry_listener, s);
	if (wl_display_roundtrip(s->display) < 0 || !s->compositor || !s->subcompositor || !s->shm || !s->wm_base)
		return IO_ERROR_NOT_SUPPORTED;
	if (load_xkb(s) != 0)
		return IO_ERROR_NOT_SUPPORTED;
	(void)xdg_wm_base_add_listener(s->wm_base, &wm_listener, s);
	if (s->seat)
		(void)wl_seat_add_listener(s->seat, &seat_listener, s);
	if (s->seat && s->data_manager) {
		s->data_device = wl_data_device_manager_get_data_device(s->data_manager, s->seat);
		if (s->data_device)
			(void)wl_data_device_add_listener(s->data_device, &device_listener, s);
	}
	s->surface        = wl_compositor_create_surface(s->compositor);
	s->video_surface  = wl_compositor_create_surface(s->compositor);
	s->cursor_surface = wl_compositor_create_surface(s->compositor);
	if (!s->surface || !s->video_surface || !s->cursor_surface)
		return IO_ERROR_IO;
	s->video_subsurface = wl_subcompositor_get_subsurface(s->subcompositor, s->video_surface, s->surface);
	if (!s->video_subsurface)
		return IO_ERROR_IO;
	s->xdg_surface = xdg_wm_base_get_xdg_surface(s->wm_base, s->surface);
	if (!s->xdg_surface)
		return IO_ERROR_IO;
	s->toplevel = xdg_surface_get_toplevel(s->xdg_surface);
	if (!s->toplevel)
		return IO_ERROR_IO;
	(void)xdg_surface_add_listener(s->xdg_surface, &surface_listener, s);
	(void)xdg_toplevel_add_listener(s->toplevel, &top_listener, s);
#if ST_CONSOLE_HAVE_WAYLAND_DECORATION
	/* Negotiate before the first surface commit or buffer attachment. */
	int status = setup_decoration(s);

	if (status != 0)
		return status;
#endif
	xdg_toplevel_set_title(s->toplevel, "SyncTERM");
	xdg_toplevel_set_app_id(s->toplevel, "syncterm");
	set_toplevel_icon(s);
	if (wl_surface_add_listener(s->surface, &window_listener, s) != 0)
		return IO_ERROR_IO;
	if (s->viewporter) {
		s->viewport = wp_viewporter_get_viewport(s->viewporter, s->video_surface);
		s->window_viewport = wp_viewporter_get_viewport(s->viewporter, s->surface);
		s->cursor_viewport = wp_viewporter_get_viewport(s->viewporter, s->cursor_surface);
		if (!s->viewport || !s->window_viewport || !s->cursor_viewport)
			return IO_ERROR_IO;
#if ST_CONSOLE_HAVE_WAYLAND_FRACTIONAL_SCALE
		if (s->fractional_manager) {
			s->fractional_surface =
			    wp_fractional_scale_manager_v1_get_fractional_scale(s->fractional_manager, s->surface);
			if (!s->fractional_surface
			    || wp_fractional_scale_v1_add_listener(s->fractional_surface, &fractional_listener, s)
			           != 0)
				return IO_ERROR_IO;
		}
#endif
	}
	st_console_bitmap_presenter_set_external_scaling_available(s->presenter, s->viewport != NULL);
	uint32_t minimum_width;
	uint32_t minimum_height;

	s->window_width    = s->console->display->initial_window_width;
	s->window_height   = s->console->display->initial_window_height;
	s->windowed_width  = s->window_width;
	s->windowed_height = s->window_height;
	if (st_console_aspect_correct_size(s->console->pixels->width, s->console->pixels->height,
		s->console->aspect_width, s->console->aspect_height, &minimum_width, &minimum_height)
	        != 0
	    || s->window_width > INT32_MAX || s->window_height > INT32_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	wl_surface_commit(s->surface);
	while (!s->configured)
		if (wl_display_dispatch(s->display) < 0)
			return IO_ERROR_IO;
	set_minimum_size(s, minimum_width, minimum_height);
#if ST_CONSOLE_HAVE_WAYLAND_EGL
	st_console_bitmap_gl_host(s->presenter,
	    (struct st_gl_host) {s, wayland_gl_current, wayland_gl_symbol, wayland_gl_swap, wayland_gl_close});
#endif
	return draw(s, s->console, true);
}

static int
create_cursor_buffer(struct state *s, enum st_console_pointer_shape shape, uint32_t size)
{
	struct buffer *buffer = &s->cursor_buffers[shape];
	uint32_t       scale  = window_scale(s);
	uint32_t       extent = pixel_extent(surface_extent(size, scale), scale);

	if (buffer->object != NULL && buffer->width == extent && buffer->content.width == size)
		return 0;
	/* Committed shm storage stays with the compositor until it releases it.
	 * Replacing a size gets a fresh shm file; never rewrite the old pixels. */
	buffer_destroy(buffer);
	if (buffer_create(s, buffer, extent, extent, WL_SHM_FORMAT_ARGB8888) != 0)
		return IO_ERROR_IO;
	st_console_pointer_scaled_pixels(buffer->pixels, size, shape);
	if (extent > size) {
		for (uint32_t y = size; y-- > 0;) {
			uint32_t *row = buffer->pixels + (size_t)y * extent;
			memmove(row, buffer->pixels + (size_t)y * size, size * sizeof(*row));
			memset(row + size, 0, (extent - size) * sizeof(*row));
		}
	}
	buffer->content.width = size;
	return 0;
}

static int32_t
surface_hotspot(uint32_t pixel, uint32_t scale)
{
	return ((uint64_t)pixel * SCALE_ONE + scale / 2) / scale;
}

static void
show_cursor_buffer(struct state *s, struct wl_buffer *buffer, int32_t width, int32_t height, int32_t x, int32_t y)
{
	wl_surface_attach(s->cursor_surface, buffer, 0, 0);
	wl_surface_damage_buffer(s->cursor_surface, 0, 0, width, height);
	wl_surface_commit(s->cursor_surface);
	wl_pointer_set_cursor(s->pointer, s->pointer_serial, s->cursor_surface, x, y);
}

#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
static int
cursor_theme_size(const char *value)
{
	if (value && value[0] >= '0' && value[0] <= '9') {
		char *end;
		errno = 0;
		long size = strtol(value, &end, 10);
		/* The library creates a size * size * 4 byte wl_shm pool. */
		if (*end == '\0' && errno == 0 && size > 0 && size <= INT_MAX / 4 / size)
			return (int)size;
	}
	return 24;
}

static void
load_cursor_library(void)
{
	static const char *const names[] = {"wayland-cursor"};
#define CURSOR_IMPORT(member, name) {name, &cursor_api.member, sizeof(cursor_api.member)}
	const struct dynamic_library_import imports[] = {
	    CURSOR_IMPORT(load, "wl_cursor_theme_load"),
	    CURSOR_IMPORT(destroy, "wl_cursor_theme_destroy"),
	    CURSOR_IMPORT(get_cursor, "wl_cursor_theme_get_cursor"),
	    CURSOR_IMPORT(get_buffer, "wl_cursor_image_get_buffer"),
	};
#undef CURSOR_IMPORT
	cursor_api.available = dynamic_library_bind(names, 1, 0, imports, sizeof(imports) / sizeof(imports[0]));
}

/* libwayland-cursor owns these buffers. Only our built-in bitmaps can be padded. */
static bool
theme_cursor_fits(const struct wl_cursor *cursor, uint32_t scale)
{
	for (unsigned i = 0; i < cursor->image_count; ++i) {
		const struct wl_cursor_image *image = cursor->images[i];
		if (pixel_extent(surface_extent(image->width, scale), scale) != image->width
		    || pixel_extent(surface_extent(image->height, scale), scale) != image->height)
			return false;
	}
	return cursor->image_count != 0;
}

static bool
show_theme_frame(struct state *s, struct wl_cursor *cursor, unsigned frame, uint32_t now)
{
	struct wl_cursor_image *image = cursor->images[frame];
	struct wl_buffer *buffer = cursor_api.get_buffer(image);
	if (!buffer)
		return false;
	uint32_t scale = window_scale(s);
	uint32_t width = surface_extent(image->width, scale), height = surface_extent(image->height, scale);
	map_buffer(s->cursor_surface, s->cursor_viewport, scale, width, height);
	show_cursor_buffer(s, buffer, image->width, image->height, surface_hotspot(image->hotspot_x, scale),
	    surface_hotspot(image->hotspot_y, scale));
	if (cursor->image_count > 1) {
		s->animated_cursor = cursor;
		s->cursor_frame = frame;
		uint32_t delay = image->delay ? image->delay : 1;
		s->cursor_next = now + (delay > INT32_MAX ? INT32_MAX : delay);
	}
	return true;
}

static bool
set_theme_pointer(struct state *s)
{
	static const char *const names[ST_CONSOLE_POINTER_COUNT][3] = {
	    [ST_CONSOLE_POINTER_DEFAULT]    = {"default", "left_ptr"},
	    [ST_CONSOLE_POINTER_TEXT]       = {"text", "xterm"},
	    [ST_CONSOLE_POINTER_LINK]       = {"pointer", "hand2", "hand1"},
	    [ST_CONSOLE_POINTER_WATCH]      = {"progress", "left_ptr_watch"},
	    [ST_CONSOLE_POINTER_CROSSHAIR]  = {"crosshair", "cross"},
	    [ST_CONSOLE_POINTER_WAIT]       = {"wait", "watch"},
	    [ST_CONSOLE_POINTER_PROHIBITED] = {"not-allowed", "crossed_circle"},
	};
	const char *const *aliases = names[s->pointer_shape];
	if (!aliases[0]) /* RIP raised palm */
		return false;
	if (!s->tried_cursor_theme && s->shm) {
		s->tried_cursor_theme = true;
		st_call_once(&cursor_load_once, load_cursor_library);
		if (cursor_api.available) {
			const char *name = getenv("XCURSOR_THEME");
			int size = cursor_theme_size(getenv("XCURSOR_SIZE"));
			s->cursor_theme = cursor_api.load(name && *name ? name : NULL, size, s->shm);
		}
	}
	if (!s->cursor_theme)
		return false;
	for (size_t i = 0; i < sizeof(names[0]) / sizeof(names[0][0]) && aliases[i]; ++i) {
		struct wl_cursor *cursor = cursor_api.get_cursor(s->cursor_theme, aliases[i]);
		if (cursor && theme_cursor_fits(cursor, window_scale(s)) && show_theme_frame(s, cursor, 0, now_ms()))
			return true;
	}
	return false;
}

static int
cursor_animation_timeout(struct state *s, uint32_t now)
{
	struct wl_cursor *cursor = s->animated_cursor;
	if (!cursor)
		return -1;
	int32_t remaining = (int32_t)(s->cursor_next - now);
	if (remaining > 0)
		return remaining;
	unsigned next = (s->cursor_frame + 1) % cursor->image_count;
	if (!show_theme_frame(s, cursor, next, now)) {
		s->animated_cursor = NULL;
		return -1;
	}
	return (int32_t)(s->cursor_next - now);
}
#endif

static int
set_pointer(struct state *s, bool visible)
{
	static const int32_t hotspot_x[] = {0, 7, 6, 7, 7, 7, 7, 7};
	static const int32_t hotspot_y[] = {0, 7, 1, 7, 7, 7, 7, 7};
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	static const uint32_t shapes[ST_CONSOLE_POINTER_COUNT] = {
	    [ST_CONSOLE_POINTER_DEFAULT]    = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT,
	    [ST_CONSOLE_POINTER_TEXT]       = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT,
	    [ST_CONSOLE_POINTER_LINK]       = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
	    [ST_CONSOLE_POINTER_WATCH]      = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_PROGRESS,
	    [ST_CONSOLE_POINTER_CROSSHAIR]  = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR,
	    [ST_CONSOLE_POINTER_STOP]       = 0, /* Raised palm has no standard shape. */
	    [ST_CONSOLE_POINTER_WAIT]       = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT,
	    [ST_CONSOLE_POINTER_PROHIBITED] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED,
	};
#endif
	struct buffer *buffer;

	/* A cursor request only applies while the pointer is over our surface. */
	s->pointer_visible = visible;
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	s->animated_cursor = NULL;
#endif
	if (!s->pointer || s->pointer_serial == 0)
		return 0;
	if (!visible) {
		s->bitmap_pointer_size = 0;
		wl_pointer_set_cursor(s->pointer, s->pointer_serial, NULL, 0, 0);
		return 0;
	}
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_SHAPE
	if (s->shape_manager && shapes[s->pointer_shape]) {
		if (!s->shape_device)
			s->shape_device = wp_cursor_shape_manager_v1_get_pointer(s->shape_manager, s->pointer);
		if (s->shape_device) {
			s->bitmap_pointer_size = 0;
			wp_cursor_shape_device_v1_set_shape(s->shape_device, s->pointer_serial,
			    shapes[s->pointer_shape]);
			return 0;
		}
	}
#endif
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
	if (set_theme_pointer(s)) {
		s->bitmap_pointer_size = 0;
		return 0;
	}
#endif
	uint32_t size = st_console_pointer_size(&s->frame);
	if (create_cursor_buffer(s, s->pointer_shape, size) != 0)
		return IO_ERROR_IO;
	buffer = &s->cursor_buffers[s->pointer_shape];
	uint32_t scale   = window_scale(s);
	uint32_t logical = surface_extent(size, scale);
	map_buffer(s->cursor_surface, s->cursor_viewport, scale, logical, logical);
	uint32_t x = st_console_pointer_hotspot(hotspot_x[s->pointer_shape], size);
	uint32_t y = st_console_pointer_hotspot(hotspot_y[s->pointer_shape], size);
	show_cursor_buffer(s, buffer->object, buffer->width, buffer->height, surface_hotspot(x, scale),
	    surface_hotspot(y, scale));
	s->bitmap_pointer_size = size;
	return 0;
}

static int
process(struct state *s, struct command *c)
{
	switch (c->type) {
		case CMD_ACTIVATE:
			s->console = c->data.console;
			return 0;
		case CMD_PRESENT:
			return draw(s, NULL, false);
		case CMD_RESIZE:
		{
			struct st_console_bitmap_geometry next = {c->data.size.width, c->data.size.height,
			    s->console->aspect_width, s->console->aspect_height, s->console->preserve_window_size};
			uint32_t                          width;
			uint32_t                          height;
			uint32_t                          minimum_width;
			uint32_t                          minimum_height;
			uint32_t                          current_width =
			    s->constrained || s->fullscreen_requested ? s->windowed_width : s->window_width;
			uint32_t current_height =
			    s->constrained || s->fullscreen_requested ? s->windowed_height : s->window_height;

			if (st_console_window_size(s->console, &s->window_geometry, &next, current_width,
				current_height, pixel_extent(s->bounds_width, window_scale(s)),
				pixel_extent(s->bounds_height, window_scale(s)), &width, &height, &minimum_width,
				&minimum_height)
			        != 0
			    || width > INT32_MAX || height > INT32_MAX)
				return IO_ERROR_OUT_OF_RANGE;
			s->windowed_width  = width;
			s->windowed_height = height;
			s->window_geometry = next;
			if (!s->constrained && !s->fullscreen_requested) {
				s->window_width  = width;
				s->window_height = height;
				update_frame_capacity(s);
			}
			set_minimum_size(s, minimum_width, minimum_height);
			wl_surface_commit(s->surface);
			return 0;
		}
		case CMD_TITLE:
			xdg_toplevel_set_title(s->toplevel, c->data.text);
			wl_surface_commit(s->surface);
			return 0;
		case CMD_POINTER:
			return set_pointer(s, c->data.enabled);
		case CMD_POINTER_SHAPE:
			s->pointer_shape = c->data.pointer_shape;
			return set_pointer(s, s->pointer_visible);
		case CMD_FULLSCREEN:
			if (c->data.enabled) {
				if (!s->fullscreen && !s->fullscreen_requested) {
					s->windowed_width  = s->window_width;
					s->windowed_height = s->window_height;
				}
				s->fullscreen_requested = true;
				xdg_toplevel_set_fullscreen(s->toplevel, NULL);
			}
			else {
				s->fullscreen_requested = false;
				xdg_toplevel_unset_fullscreen(s->toplevel);
			}
			wl_surface_commit(s->surface);
			return 0;
		case CMD_GET_SCALING:
			return st_console_bitmap_geometry_scaling(&s->window_geometry, s->window_width,
			    s->window_height, c->data.scaling_result);
		case CMD_SET_CLIPBOARD:
			return set_clipboard(s, c->data.text);
		case CMD_GET_CLIPBOARD:
			return get_clipboard(s, c->data.text_result);
		case CMD_DESTROY:
			s->stop = true;
			return 0;
	}
	return IO_ERROR_INVALID_ARGUMENT;
}

static void
pending(struct state *s)
{
	char            b;
	struct command *c;
	int             result;
	while (read(s->wake[0], &b, 1) < 0 && errno == EINTR)
		;
	(void)st_mutex_lock(&s->mutex);
	c = s->command;
	if (c != NULL && c->type == CMD_GET_CLIPBOARD) {
		/* Leave the slot available to the presentation worker while the
		 * foreign clipboard owner writes its pipe. The caller owns c. */
		s->command = NULL;
		(void)st_condition_broadcast(&s->changed);
	}
	(void)st_mutex_unlock(&s->mutex);
	if (!c)
		return;
	result = process(s, c);
	(void)st_mutex_lock(&s->mutex);
	c->result = result;
	c->done   = true;
	if (s->command == c)
		s->command = NULL;
	(void)st_condition_broadcast(&s->changed);
	(void)st_mutex_unlock(&s->mutex);
}

static bool
terminal_poll_event(short events)
{
	return (events & (POLLHUP | POLLERR | POLLNVAL)) != 0;
}

static int
key_repeat_timeout(struct state *s)
{
	if (s->repeat_key == 0 || s->repeat_rate <= 0)
		return -1;

	uint32_t now = now_ms();
	int32_t delay = (int32_t)(s->repeat_next - now);
	if (delay > 0)
		return delay;

	emit_key(s, s->repeat_key - 1, true, true);
	uint32_t interval = 1000U / (uint32_t)s->repeat_rate;
	if (interval == 0)
		interval = 1;
	/* Resume at the next repeat deadline, even after a delayed wakeup. */
	uint32_t remaining = interval - (now - s->repeat_next) % interval;
	s->repeat_next = now + remaining;
	return (int)remaining;
}

static int
wait_for_events(struct wl_display *display, struct pollfd *fds, nfds_t count, int timeout)
{
	/* EGL can read the socket for its own queue. Prepare the read so events
	 * queued for us between dispatch_pending and poll also wake the worker. */
	if (wl_display_prepare_read(display) < 0)
		return errno == EAGAIN ? 0 : -1;
	int ready = poll(fds, count, timeout);
	if (ready < 0 && errno == EINTR)
		ready = 0;
	if (ready > 0 && (fds[0].revents & POLLIN) != 0) {
		if (wl_display_read_events(display) < 0)
			return -1;
	}
	else
		wl_display_cancel_read(display);
	return ready;
}

static int
worker_loop(struct state *s)
{
	struct pollfd fds[2 + MAX_CLIPBOARD_SENDS];

	fds[0] = (struct pollfd) {.fd = wl_display_get_fd(s->display), .events = POLLIN};
	fds[1] = (struct pollfd) {.fd = s->wake[0], .events = POLLIN};
	while (!s->stop) {
		nfds_t count = 2;

		if (wl_display_dispatch_pending(s->display) < 0)
			return IO_ERROR_IO;
		service_clipboard_sends(s);
		int timeout = key_repeat_timeout(s);
#if ST_CONSOLE_HAVE_WAYLAND_CURSOR_THEME
		int cursor_timeout = cursor_animation_timeout(s, now_ms());
		if (cursor_timeout >= 0 && (timeout < 0 || cursor_timeout < timeout))
			timeout = cursor_timeout;
#endif
		for (struct clipboard_send *send = s->clipboard_sends; send != NULL; send = send->next) {
			uint32_t elapsed = now_ms() - send->started;
			int remaining = elapsed >= CLIPBOARD_SEND_TIMEOUT_MS
			                ? 0 : CLIPBOARD_SEND_TIMEOUT_MS - (int)elapsed;
			if (timeout < 0 || remaining < timeout)
				timeout = remaining;
			fds[count++] = (struct pollfd) {.fd = send->fd, .events = POLLOUT};
		}
		fds[0].events = POLLIN;
		if (wl_display_flush(s->display) < 0) {
			if (errno != EAGAIN)
				return IO_ERROR_IO;
			fds[0].events |= POLLOUT;
		}
		int ready = wait_for_events(s->display, fds, count, timeout);
		if (ready < 0)
			return IO_ERROR_IO;
		if (ready == 0)
			continue;
		if ((fds[1].revents & POLLIN) != 0)
			pending(s);
		if (s->stop)
			return 0;
		if (terminal_poll_event(fds[1].revents))
			return IO_ERROR_IO;
		if (terminal_poll_event(fds[0].revents))
			return IO_ERROR_IO;
	}
	return 0;
}

static void
worker_finish(struct state *s, int status)
{
	if (status != 0 && !s->stop)
		post_close(s);
	(void)st_mutex_lock(&s->mutex);
	s->failed = true;
	if (s->command) {
		s->command->result = IO_ERROR_IO;
		s->command->done   = true;
		s->command         = NULL;
	}
	(void)st_condition_broadcast(&s->changed);
	(void)st_mutex_unlock(&s->mutex);
}

static int
worker(void *argument)
{
	struct state *s      = argument;
	int           status = objects_create(s);

	(void)st_mutex_lock(&s->mutex);
	s->start_status = status;
	s->started      = true;
	(void)st_condition_broadcast(&s->changed);
	(void)st_mutex_unlock(&s->mutex);
	if (status) {
		objects_destroy(s);
		return 1;
	}
	status = worker_loop(s);
	worker_finish(s, status);
	st_console_display_set_frame_pending(s->console_display, false);
	objects_destroy(s);
	return status == 0 ? 0 : 1;
}

static int
submit(struct state *s, struct command *c)
{
	char    b = 0;
	ssize_t n;
	int     status = st_mutex_lock(&s->mutex);
	if (status != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	while (s->command && !s->failed)
		(void)st_condition_wait(&s->changed, &s->mutex);
	if (s->failed) {
		(void)st_mutex_unlock(&s->mutex);
		return IO_ERROR_IO;
	}
	s->command = c;
	do
		n = write(s->wake[1], &b, 1);
	while (n < 0 && errno == EINTR);
	if (n != 1) {
		s->command = NULL;
		(void)st_mutex_unlock(&s->mutex);
		return IO_ERROR_IO;
	}
	while (!c->done)
		(void)st_condition_wait(&s->changed, &s->mutex);
	status = c->result;
	(void)st_mutex_unlock(&s->mutex);
	return status;
}

static int
activate(st_console_t *console)
{
	return submit(console->display->backend_state, &(struct command) {
							   .type         = CMD_ACTIVATE,
							   .data.console = console,
						       });
}

static int
wayland_show_frame(st_console_display_t *display)
{
	return submit(display->backend_state, &(struct command) {.type = CMD_PRESENT});
}

static int
resize(st_console_t *c, uint32_t cols, uint32_t rows)
{
	uint32_t width;
	uint32_t height;

	if (cols > (UINT32_MAX - c->pixel_extra_width) / c->cell_width
	    || rows > (UINT32_MAX - c->pixel_extra_height) / c->cell_height)
		return IO_ERROR_OUT_OF_RANGE;
	width  = cols * c->cell_width + c->pixel_extra_width;
	height = rows * c->cell_height + c->pixel_extra_height;
	if (width > INT32_MAX || height > INT32_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	return submit(c->display->backend_state, &(struct command) {
						     .type      = CMD_RESIZE,
						     .data.size = {width, height}
        });
}

static int
title(st_console_display_t *display, const char *t)
{
	return submit(display->backend_state, &(struct command) {.type = CMD_TITLE, .data.text = t});
}

static int
pointer(st_console_display_t *display, bool v)
{
	return submit(display->backend_state, &(struct command) {.type = CMD_POINTER, .data.enabled = v});
}

static int
pointer_shape(st_console_display_t *display, enum st_console_pointer_shape shape)
{
	return submit(display->backend_state,
	    &(struct command) {.type = CMD_POINTER_SHAPE, .data.pointer_shape = shape});
}

static int
fullscreen(st_console_display_t *display, bool v)
{
	return submit(display->backend_state, &(struct command) {.type = CMD_FULLSCREEN, .data.enabled = v});
}

static int
scaling(st_console_display_t *display, double *r)
{
	return submit(display->backend_state,
	    &(struct command) {.type = CMD_GET_SCALING, .data.scaling_result = r});
}

static int
clipboard_set(st_console_display_t *display, const char *t)
{
	return submit(display->backend_state, &(struct command) {.type = CMD_SET_CLIPBOARD, .data.text = t});
}

static int
clipboard_get(st_console_display_t *display, char **r)
{
	return submit(display->backend_state,
	    &(struct command) {.type = CMD_GET_CLIPBOARD, .data.text_result = r});
}

static void
destroy(st_console_display_t *display)
{
	struct state *s = display->backend_state;
	(void)submit(s, &(struct command) {.type = CMD_DESTROY});
	(void)st_thread_join(s->thread, NULL);
	st_console_bitmap_presenter_destroy(s->presenter);
	(void)close(s->wake[0]);
	(void)close(s->wake[1]);
	st_condition_destroy(&s->changed);
	st_mutex_destroy(&s->mutex);
	free(s);
	display->backend_state = NULL;
}

static int
attach(st_console_t *console)
{
	return st_console_bitmap_validate_geometry(console, INT32_MAX);
}

static bool
mouse_present(const st_console_display_t *display)
{
	const struct state *state = display->backend_state;
	return atomic_load_explicit(&state->mouse_present, memory_order_relaxed);
}

static const struct st_console_backend_ops ops = {
#if ST_CONSOLE_HAVE_POSIX_URL
    .open_url = st_console_posix_open_url,
#endif
    .attach              = attach,
    .presents_pixels     = true,
    .deferred_present    = true,
    .animated_present    = true,
    .prepare_frame       = st_console_bitmap_prepare_window,
    .show_frame          = wayland_show_frame,
    .resize              = resize,
    .set_title           = title,
    .set_clipboard_text  = clipboard_set,
    .get_clipboard_text  = clipboard_get,
    .mouse_present       = mouse_present,
    .set_pointer_visible = pointer,
    .set_pointer_shape   = pointer_shape,
    .set_fullscreen      = fullscreen,
    .get_scaling         = scaling,
    .activate            = activate,
    .destroy             = destroy};

int
st_console_wayland_init(st_console_t *c)
{
	struct state *s;
	int           status;
	status = st_console_bitmap_validate_geometry(c, INT32_MAX);
	if (status != 0)
		return status;
	status = st_wayland_loader_init();
	if (status)
		return status;
	s = calloc(1, sizeof(*s));
	if (!s)
		return IO_ERROR_OUT_OF_MEMORY;
	atomic_init(&s->mouse_present, false);
	s->console         = c;
	s->window_geometry = (struct st_console_bitmap_geometry) {c->pixels->width, c->pixels->height,
	    c->aspect_width, c->aspect_height, c->preserve_window_size};
	s->wake[0] = s->wake[1] = -1;
	s->console_display      = c->display;
	s->pointer_visible      = true;
	s->pointer_shape        = ST_CONSOLE_POINTER_DEFAULT;
	for (size_t i = 0; i < 2; ++i) {
		s->buffers[i].state     = s;
		s->backgrounds[i].state = s;
	}
	for (size_t i = 0; i < sizeof(s->cursor_buffers) / sizeof(s->cursor_buffers[0]); ++i)
		s->cursor_buffers[i].state = s;
	if (st_mutex_init(&s->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS)
		status = IO_ERROR_IO;
	else if (st_condition_init(&s->changed) != ST_THREAD_SUCCESS) {
		st_mutex_destroy(&s->mutex);
		status = IO_ERROR_IO;
	}
	else if (pipe(s->wake) != 0) {
		st_condition_destroy(&s->changed);
		st_mutex_destroy(&s->mutex);
		status = IO_ERROR_IO;
	}
	else
		status = st_console_bitmap_presenter_create(&s->presenter, c);
	if (!status && st_thread_create(&s->thread, worker, s) != ST_THREAD_SUCCESS)
		status = IO_ERROR_IO;
	if (!status) {
		(void)st_mutex_lock(&s->mutex);
		while (!s->started)
			(void)st_condition_wait(&s->changed, &s->mutex);
		status = s->start_status;
		(void)st_mutex_unlock(&s->mutex);
		if (status)
			(void)st_thread_join(s->thread, NULL);
	}
	if (status) {
		st_console_bitmap_presenter_destroy(s->presenter);
		if (s->wake[0] >= 0) {
			(void)close(s->wake[0]);
			(void)close(s->wake[1]);
			st_condition_destroy(&s->changed);
			st_mutex_destroy(&s->mutex);
		}
		free(s);
		return status;
	}
	c->display->backend_state    = s;
	c->display->window_presenter = s->presenter;
	c->display->backend_ops      = &ops;
	return 0;
}
