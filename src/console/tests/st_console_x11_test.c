/* X11 backend integration and locale-independent key translation tests. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include "console_config.h"
#include "console_internal.h"
#include "console_x11_keys.h"
#include "io_error.h"
#include "st_console.h"
#if ST_CONSOLE_HAVE_XRANDR
 #include <X11/extensions/Xrandr.h>
#endif

#include <locale.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(expression)                                                                                \
	do {                                                                                             \
		if (!(expression)) {                                                                     \
			fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                                        \
		}                                                                                        \
	} while (0)

static const unsigned char icon_pixels[] = {
    255,
    0,
    0,
    255,
    0,
    255,
    0,
    128,
    0,
    0,
    0,
    0,
    0,
    0,
    255,
    64,
    255,
    255,
    255,
    0,
    0,
    0,
    0,
    0,
};

static const struct st_console_icon test_icon = {
    .pixels = icon_pixels,
    .stride = 12,
    .width  = 2,
    .height = 2,
};

static int
check_keys(void)
{
	CHECK(st_console_x11_modifiers(ShiftMask | ControlMask | Mod4Mask)
	      == (ST_CONSOLE_MODIFIER_SHIFT | ST_CONSOLE_MODIFIER_CONTROL | ST_CONSOLE_MODIFIER_GUI));
	CHECK(st_console_x11_key_from_keysym(XK_Left) == ST_CONSOLE_KEY_LEFT);
	CHECK(st_console_x11_key_from_keysym(XK_KP_Enter) == 13);
	CHECK(st_console_x11_key_from_keysym(XK_F12) == ST_CONSOLE_KEY_F12);
	CHECK(st_console_x11_evdev_from_keysym(XK_a) == 30);
	CHECK(st_console_x11_evdev_from_keysym(XK_A) == 30);
	CHECK(st_console_x11_evdev_from_keysym(XK_KP_Divide) == 98);
	CHECK(st_console_x11_evdev_from_keysym(XK_Home) == 102);
	CHECK(st_console_x11_evdev_from_keysym(XK_Left) == 105);
	CHECK(st_console_x11_evdev_from_keysym(XK_Right) == 106);
	CHECK(st_console_x11_evdev_from_keysym(XK_Up) == 103);
	CHECK(st_console_x11_evdev_from_keysym(XK_Down) == 108);
	CHECK(st_console_x11_evdev_from_keysym(XK_Prior) == 104);
	CHECK(st_console_x11_evdev_from_keysym(XK_Next) == 109);
	CHECK(st_console_x11_evdev_from_keysym(XK_End) == 107);
	CHECK(st_console_x11_evdev_from_keysym(XK_Insert) == 110);
	CHECK(st_console_x11_evdev_from_keysym(XK_Delete) == 111);
	const uint16_t keypad[] = {82, 79, 80, 81, 75, 76, 77, 71, 72, 73};
	for (size_t digit = 0; digit < sizeof(keypad) / sizeof(keypad[0]); ++digit)
		CHECK(st_console_x11_evdev_from_keysym(XK_KP_0 + digit) == keypad[digit]);
	CHECK(st_console_x11_evdev_from_keysym(XK_KP_Home) == 71);
	CHECK(st_console_x11_evdev_from_keysym(XK_KP_Left) == 75);
	CHECK(st_console_x11_evdev_from_keysym(XK_KP_Right) == 77);
	CHECK(st_console_x11_evdev_from_keyname("AD01") == 16);
	CHECK(st_console_x11_evdev_from_keyname("FK12") == 88);
	CHECK(st_console_x11_evdev_from_keyname("KPEN") == 96);
	CHECK(st_console_x11_evdev_from_keyname("NOPE") == 0);
	return 0;
}

static Window
find_named_window(Display *display, Window parent, const char *wanted)
{
	Window       root;
	Window       actual_parent;
	Window      *children    = NULL;
	unsigned int child_count = 0;
	Window       result      = None;
	char        *name        = NULL;

	if (XFetchName(display, parent, &name) != 0 && name != NULL) {
		if (strcmp(name, wanted) == 0)
			result = parent;
		(void)XFree(name);
	}
	if (result != None || XQueryTree(display, parent, &root, &actual_parent, &children, &child_count) == 0)
		return result;
	for (unsigned int i = 0; i < child_count && result == None; ++i)
		result = find_named_window(display, children[i], wanted);
	if (children != NULL)
		(void)XFree(children);
	return result;
}

static Window
wait_named_window(Display *display, Window parent, const char *wanted)
{
	Window window = None;

	for (unsigned int attempt = 0; attempt < 100 && window == None; ++attempt) {
		window = find_named_window(display, parent, wanted);
		if (window == None)
			(void)nanosleep(&(struct timespec) {0, 10000000}, NULL);
	}
	return window;
}

static int
check_window_geometry(const char *title, int width, int height, int minimum_width, int minimum_height,
    int aspect_width, int aspect_height)
{
	Display          *display = XOpenDisplay(NULL);
	Window            window;
	XWindowAttributes attributes;
	XSizeHints        hints;
	long              supplied = 0;

	CHECK(display != NULL);
	window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	for (unsigned int attempt = 0; attempt < 100; ++attempt) {
		CHECK(XGetWindowAttributes(display, window, &attributes) != 0);
		if (attributes.width == width && attributes.height == height)
			break;
		(void)nanosleep(&(struct timespec) {0, 10000000}, NULL);
	}
	CHECK(attributes.width == width && attributes.height == height);
	CHECK(XGetWMNormalHints(display, window, &hints, &supplied) != 0);
	CHECK((hints.flags & PMinSize) != 0);
	CHECK(hints.min_width == minimum_width && hints.min_height == minimum_height);
	CHECK((hints.flags & PAspect) != 0);
	CHECK(hints.min_aspect.x == aspect_width && hints.min_aspect.y == aspect_height);
	(void)XCloseDisplay(display);
	return 0;
}

static int
check_window_size(const char *title, int width, int height, int minimum_width, int minimum_height)
{
	return check_window_geometry(title, width, height, minimum_width, minimum_height, 4, 3);
}

static unsigned long
visual_component(unsigned int component, unsigned long mask)
{
	unsigned int  shift = 0;
	unsigned long maximum;

	if (mask == 0)
		return 0;
	while (((mask >> shift) & 1UL) == 0)
		++shift;
	maximum = mask >> shift;
	return (((unsigned long)component * maximum + 127UL) / 255UL << shift) & mask;
}

static unsigned long
visual_pixel(const Visual *visual, uint32_t colour)
{
	return visual_component((colour >> 16) & UINT32_C(0xff), visual->red_mask)
	       | visual_component((colour >> 8) & UINT32_C(0xff), visual->green_mask)
	       | visual_component(colour & UINT32_C(0xff), visual->blue_mask);
}

static int
wait_window_pixel(Display *display, Window window, int width, int height, int x, int y, unsigned long expected)
{
	XWindowAttributes attributes;
	unsigned long     actual = 0;

	for (unsigned int attempt = 0; attempt < 500; ++attempt) {
		XImage *image;

		CHECK(XGetWindowAttributes(display, window, &attributes) != 0);
		if (attributes.width == width && attributes.height == height) {
			image = XGetImage(display, window, x, y, 1, 1, AllPlanes, ZPixmap);
			CHECK(image != NULL);
			actual = XGetPixel(image, 0, 0);
			XDestroyImage(image);
			if (actual == expected)
				return 0;
		}
		(void)nanosleep(&(struct timespec) {0, 10000000}, NULL);
	}
	fprintf(stderr, "window pixel %d,%d is %#lx, expected %#lx\n", x, y, actual, expected);
	return 1;
}

static int
fill_pixels(st_console_t *console, uint32_t colour)
{
	struct st_pixel_buffer *pixels = NULL;
	struct st_pixel_blit    blit   = {
	    .scale_x = 1,
	    .scale_y = 1,
	};
	uint32_t width;
	uint32_t height;
	int      status;

	status = st_console_pixel_size(console, &width, &height);
	if (status == 0)
		status = st_pixel_buffer_create(&pixels, width, height, true);
	if (status == 0)
		status = st_pixel_buffer_fill(pixels, colour, colour);
	if (status == 0) {
		blit.width  = width;
		blit.height = height;
		status      = st_console_blit_pixels(console, pixels, NULL, &blit);
	}
	st_pixel_buffer_destroy(pixels);
	return status;
}

static int send_key_with_state(Display *, Window, KeySym, bool, unsigned int);

static int
check_fractional_aspect_snap(void)
{
	static const char                      title[]        = "st_console X11 C64 aspect snap";
	const struct st_console_display_config display_config = {
	    .backend         = ST_CONSOLE_BACKEND_X11,
	    .initial_scaling = 2.0,
	};
	/* A small raster with C64's aspect and rounding, fitting a private
	 * 1024x768 Xvfb even at 3x. Real C64 3x is covered by the math test. */
	const struct st_console_config config = {
	    .columns       = 10,
	    .rows          = 6,
	    .cell_width    = 8,
	    .cell_height   = 8,
	    .aspect_width  = 6,
	    .aspect_height = 5,
	};
	st_console_t *console = NULL;
	int           status  = st_console_create(&console, &display_config, &config);
	if (status == IO_ERROR_NOT_FOUND || status == IO_ERROR_NOT_SUPPORTED)
		return 77;
	CHECK(status == 0);
	CHECK(st_console_set_title(console, title) == 0);
	Display *display = XOpenDisplay(NULL);
	CHECK(display != NULL);
	Window window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	CHECK(check_window_geometry(title, 160, 133, 80, 67, 6, 5) == 0);
	CHECK(send_key_with_state(display, window, XK_Right, true, Mod1Mask) == 0);
	CHECK(send_key_with_state(display, window, XK_Right, false, Mod1Mask) == 0);
	(void)XFlush(display);
	CHECK(check_window_geometry(title, 240, 200, 80, 67, 6, 5) == 0);
	CHECK(send_key_with_state(display, window, XK_Left, true, Mod1Mask) == 0);
	CHECK(send_key_with_state(display, window, XK_Left, false, Mod1Mask) == 0);
	(void)XFlush(display);
	CHECK(check_window_geometry(title, 160, 133, 80, 67, 6, 5) == 0);
	(void)XCloseDisplay(display);
	st_console_destroy(console);
	return 0;
}

static int
check_preserved_window(void)
{
	static const char title[] = "st_console X11 preserved window";
	for (unsigned scaling = 0; scaling < 2; ++scaling)
		for (unsigned size = 0; size < 2; ++size) {
			const uint32_t width = size == 0 ? 320 : 960, height = size == 0 ? 240 : 720;
			const struct st_console_display_config display_config = {.backend = ST_CONSOLE_BACKEND_X11,
			    .initial_scaling = size == 0 ? 1 : 3,
			    .scaling_mode = scaling == 0 ? ST_CONSOLE_SCALING_INTERNAL : ST_CONSOLE_SCALING_EXTERNAL};
			struct st_console_config               config         = {.columns = 40,
			    .rows                                                 = 25,
			    .cell_width                                           = 8,
			    .cell_height                                          = 8,
			    .aspect_width                                         = 4,
			    .aspect_height                                        = 3,
			    .preserve_window_size                                 = true};
			st_console_t                          *console        = NULL;
			CHECK(st_console_create(&console, &display_config, &config) == 0);
			CHECK(st_console_set_title(console, title) == 0);
			Display *display = XOpenDisplay(NULL);
			CHECK(display != NULL);
			Window window = wait_named_window(display, DefaultRootWindow(display), title);
			CHECK(window != None);
			for (unsigned cycle = 0; cycle < 4; ++cycle) {
				config.columns = cycle % 2 == 0 ? 80 : 40;
				CHECK(st_console_reconfigure(console, &config) == 0);
				CHECK(check_window_geometry(title, (int)width, (int)height, 1, 1, 4, 3) == 0);
				CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
				CHECK(fill_pixels(console, ST_PIXEL_COLOR_RGB_VALUE(0x30, 0x90, 0xe0)) == 0);
				CHECK(st_console_present(console) == 0);
				XWindowAttributes attributes;
				CHECK(XGetWindowAttributes(display, window, &attributes) != 0);
				unsigned long pixel =
				    visual_pixel(attributes.visual, ST_PIXEL_COLOR_RGB_VALUE(0x30, 0x90, 0xe0));
				CHECK(wait_window_pixel(display, window, (int)width, (int)height, 1,
					  (int)height / 2, pixel)
				      == 0);
				CHECK(wait_window_pixel(display, window, (int)width, (int)height, (int)width - 2,
					  (int)height / 2, pixel)
				      == 0);
			}
			(void)XCloseDisplay(display);
			st_console_destroy(console);
		}
	return 0;
}

static int
check_mode_changes(void)
{
	static const char title[] = "st_console X11 mode changes";
	/* Ordinary PC, Prestel, aspect-only LCD, and C64 mode changes. */
	const struct st_console_config modes[] = {
	    {.columns = 80,          .rows = 25, .cell_width = 8, .cell_height = 16, .aspect_width = 4, .aspect_height = 3},
	    {.columns          = 40,
	     .rows          = 25,
	     .cell_width    = 12,
	     .cell_height   = 20,
	     .aspect_width  = 3077,
	     .aspect_height = 2400                                                                                        },
	    {.columns = 80,          .rows = 25, .cell_width = 8, .cell_height = 16, .aspect_width = 8, .aspect_height = 5},
	    {.columns = 40,          .rows = 25, .cell_width = 8, .cell_height = 8,  .aspect_width = 6, .aspect_height = 5},
	};
	const unsigned int sequence[] = {1, 0, 2, 0, 3, 0};
	const double       scales[]   = {1.0, 1.25};
	/* Closest squared diagonal, with integer/fractional preference retained;
	 * do not preserve the native-pixel multiplier across different modes. */
	const uint32_t expected[][6][2] = {
	    {{641, 500}, {640, 480}, {640, 400}, {640, 480}, {640, 533}, {640, 480}},
	    {{788, 615}, {800, 600}, {848, 530}, {800, 600}, {768, 640}, {800, 600}},
	};
	const uint32_t colour = ST_PIXEL_COLOR_RGB_VALUE(0x40, 0x90, 0xe0);

	for (size_t scale = 0; scale < sizeof(scales) / sizeof(scales[0]); ++scale) {
		const struct st_console_display_config display_config = {
		    .backend         = ST_CONSOLE_BACKEND_X11,
		    .initial_scaling = scales[scale],
		};
		st_console_t *console = NULL;
		int           status  = st_console_create(&console, &display_config, &modes[0]);

		if (status == IO_ERROR_NOT_FOUND || status == IO_ERROR_NOT_SUPPORTED)
			return 77;
		CHECK(status == 0);
		CHECK(st_console_set_title(console, title) == 0);
		Display *display = XOpenDisplay(NULL);
		CHECK(display != NULL);
		Window window = wait_named_window(display, DefaultRootWindow(display), title);
		CHECK(window != None);
		for (unsigned int cycle = 0; cycle < 3; ++cycle) {
			for (size_t step = 0; step < sizeof(sequence) / sizeof(sequence[0]); ++step) {
				const struct st_console_config *mode = &modes[sequence[step]];
				uint32_t                        width, height;
				XWindowAttributes               attributes;
				XSizeHints                      hints;
				long                            supplied = 0;

				width  = expected[scale][step][0];
				height = expected[scale][step][1];
				CHECK(st_console_reconfigure(console, mode) == 0);
				CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
				CHECK(fill_pixels(console, colour) == 0);
				CHECK(st_console_present(console) == 0);
				CHECK(XGetWindowAttributes(display, window, &attributes) != 0);
				if (attributes.width != (int)width || attributes.height != (int)height)
					fprintf(stderr, "scale %g cycle %u step %zu: expected %ux%u, got %dx%d\n",
					    scales[scale], cycle, step, width, height, attributes.width,
					    attributes.height);
				CHECK(attributes.width == (int)width && attributes.height == (int)height);
				CHECK(XGetWMNormalHints(display, window, &hints, &supplied) != 0);
				CHECK((hints.flags & PAspect) != 0);
				CHECK(hints.min_aspect.x == (int)mode->aspect_width
				      && hints.min_aspect.y == (int)mode->aspect_height);
				unsigned long pixel = visual_pixel(attributes.visual, colour);
				/* One-pixel aspect rounding is not a letterbox. Check just
				 * inside every edge against the actual displayed pixels. */
				CHECK(wait_window_pixel(display, window, (int)width, (int)height, 1,
					  (int)height / 2, pixel)
				      == 0);
				CHECK(wait_window_pixel(display, window, (int)width, (int)height, (int)width - 2,
					  (int)height / 2, pixel)
				      == 0);
				CHECK(wait_window_pixel(display, window, (int)width, (int)height, (int)width / 2,
					  1, pixel)
				      == 0);
				CHECK(wait_window_pixel(display, window, (int)width, (int)height, (int)width / 2,
					  (int)height - 2, pixel)
				      == 0);
			}
		}
		(void)XCloseDisplay(display);
		st_console_destroy(console);
	}
	CHECK(check_preserved_window() == 0);
	return check_fractional_aspect_snap();
}

static int
check_gl_scaler(st_console_t *console, Display *display, Window window, Visual *visual,
    enum st_pixel_scaling_policy policy)
{
	struct st_pixel_buffer    *input  = NULL;
	struct st_rgb_buffer      *rgb    = NULL;
	st_pixel_scaler_t         *scaler = NULL;
	const struct st_pixel_blit blit   = {.width = 64, .height = 64, .scale_x = 1, .scale_y = 1};
	CHECK(st_pixel_buffer_create(&input, 64, 64, true) == 0);
	CHECK(st_rgb_buffer_create(&rgb, 64, 64) == 0);
	CHECK(st_pixel_scaler_create(&scaler) == 0);
	for (uint32_t i = 0; i < 64 * 64; ++i) {
		uint32_t colour   = (i * UINT32_C(0x315739)) & UINT32_C(0xffffff);
		if ((i / 64) >= 16)
			colour = ((i % 64 + i / 64) % 7 < 3) ? UINT32_C(0x4273ef) : UINT32_C(0xe7b249);
		rgb->pixels[i]    = colour;
		input->primary[i] = input->alternate[i] = colour | ST_PIXEL_COLOR_RGB_TAG;
	}
	CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
	CHECK(st_console_blit_pixels(console, input, NULL, &blit) == 0);
	CHECK(st_console_present(console) == 0);
	const unsigned sizes[][2] = {
	    {117, 117},
            {128, 128},
            {193, 193},
            {256, 256},
            {321, 321},
            {391, 391},
            {448, 448},
            {55,  55 },
	    {263, 133},
            {129, 301}
        };
	for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); ++i) {
		unsigned                    w = sizes[i][0], h = sizes[i][1];
		const struct st_rgb_buffer *expected;
		CHECK(st_pixel_scaler_scale(scaler, &expected, rgb, w, h, policy) == 0);
		if (w != h)
			CHECK(st_console_set_aspect_ratio(console, w, h) == 0);
		XResizeWindow(display, window, w, h);
		XSync(display, False);
		/* X can report the new geometry before GL repaints. The right
		 * edge of the gradient moves on every resize, whereas (5,7)
		 * has the same colour at both 391 and 448 pixels. */
		CHECK(wait_window_pixel(display, window, (int)w, (int)h, (int)w - 1, 0,
			  visual_pixel(visual, expected->pixels[w - 1]))
		      == 0);
		XImage *image = XGetImage(display, window, 0, 0, w, h, AllPlanes, ZPixmap);
		CHECK(image != NULL);
		for (unsigned y = 0; y < h; ++y) {
			for (unsigned x = 0; x < w; ++x) {
				unsigned long want = visual_pixel(visual, expected->pixels[y * w + x]);
				if (XGetPixel(image, (int)x, (int)y) != want) {
					fprintf(stderr, "%ux%u mismatch at %u,%u: got %#lx, expected %#lx\n", w, h,
					    x, y, XGetPixel(image, (int)x, (int)y), want);
					XDestroyImage(image);
					return 1;
				}
			}
		}
		XDestroyImage(image);
	}
	st_pixel_scaler_destroy(scaler);
	st_pixel_buffer_destroy(input);
	st_rgb_buffer_destroy(rgb);
	return 0;
}

static void
check_parameter(void *context, const struct st_console_gl_parameter *param)
{
	int *count = context;
	if (!strcmp(param->name, "GAIN") && !strcmp(param->description, "Channel gain") && param->initial == 1
	    && param->minimum == 0 && param->maximum == 1 && param->step == 0.25f && param->value == 0.25f)
		++*count;
}

static const struct st_console_gl_style plain = {0};
static const struct st_console_gl_style automatic = {.bezel = true};

/* Exercise the native 640x400 input with a 4:3 picture on a wider display. */
static int
check_retro(char *const presets[])
{
	const struct st_console_display_config backend = {
	    .backend = ST_CONSOLE_BACKEND_X11,
	    .scaling_mode = ST_CONSOLE_SCALING_OPENGL,
	};
	struct st_console_config config = {
	    .columns              = 80,
	    .rows                 = 25,
	    .cell_width           = 8,
	    .cell_height          = 16,
	    .aspect_width         = 4,
	    .aspect_height        = 3,
	    .preserve_window_size = true,
	};
	st_console_t *console;
	Display      *display = XOpenDisplay(NULL);
	if (!display)
		return 77;
	int status = st_console_create(&console, &backend, &config);
	if (status == IO_ERROR_NOT_FOUND || status == IO_ERROR_NOT_SUPPORTED) {
		XCloseDisplay(display);
		return 77;
	}
	CHECK(!status);
	const uint32_t white = ST_PIXEL_COLOR_RGB_VALUE(255, 255, 255);
	CHECK(st_console_set_title(console, "SyncTERM retro scalers") == 0);
	CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
	CHECK(fill_pixels(console, white) == 0);
	CHECK(st_console_present(console) == 0);
	Window window = wait_named_window(display, DefaultRootWindow(display), "SyncTERM retro scalers");
	CHECK(window != None);
	XWindowAttributes attr;
	CHECK(XGetWindowAttributes(display, window, &attr));
	CHECK(XResizeWindow(display, window, 960, 600));
	CHECK(wait_window_pixel(display, window, 960, 600, 879, 300, visual_pixel(attr.visual, white)) == 0);
	status = st_console_display_set_gl_preset(console->display, "Nearest", NULL, automatic, true);
	if (status == IO_ERROR_NOT_SUPPORTED)
		goto done;
	CHECK(!status);
	/* The fitted 800x600 rectangle leaves an 84% opening, slightly above centre. */
	XImage *image = XGetImage(display, window, 0, 0, 960, 600, AllPlanes, ZPixmap);
	CHECK(image != NULL);
	unsigned long on = visual_pixel(attr.visual, white);
	CHECK(XGetPixel(image, 144, 36) == on && XGetPixel(image, 815, 539) == on);
	CHECK(XGetPixel(image, 143, 36) != on && XGetPixel(image, 816, 539) != on);
	/* The side margins show shaded wood. Check for warm tones and
	 * contrast across the boards without pinning the grain to a GPU. */
	double darkest = 1.0, brightest = 0.0;
	for (int x = 2; x < 100; ++x) {
		unsigned long pixel = XGetPixel(image, x, 300);
		double red  = (double)(pixel & attr.visual->red_mask) / (double)attr.visual->red_mask;
		double blue = (double)(pixel & attr.visual->blue_mask) / (double)attr.visual->blue_mask;
		if (red < darkest)
			darkest = red;
		if (red > brightest)
			brightest = red;
		CHECK(red >= blue);
	}
	CHECK(brightest - darkest > 0.125);
	unsigned long vga = XGetPixel(image, 120, 300);
	XDestroyImage(image);
	/* The two ProTERM modes share a centred 70% opening, with the
	 * diagonal green power light below the right side of the glass. */
	config.monitor = ST_MONITOR_APPLE;
	CHECK(st_console_reconfigure(console, &config) == 0);
	CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
	CHECK(fill_pixels(console, white) == 0);
	CHECK(st_console_present(console) == 0);
	CHECK(st_console_display_set_gl_preset(console->display, "Nearest", NULL, automatic, true) == 0);
	image = XGetImage(display, window, 0, 0, 960, 600, AllPlanes, ZPixmap);
	CHECK(image && XGetPixel(image, 200, 90) == on && XGetPixel(image, 759, 509) == on);
	CHECK(XGetPixel(image, 199, 90) != on && XGetPixel(image, 760, 509) != on);
	/* Across the upper-left diagonal, the corner transitions from the
	 * background to the pale shell between two and six pixels in. */
	CHECK((XGetPixel(image, 98, 12) & attr.visual->red_mask) < visual_component(145, attr.visual->red_mask));
	CHECK((XGetPixel(image, 102, 16) & attr.visual->red_mask) > visual_component(155, attr.visual->red_mask));
	unsigned long light = XGetPixel(image, 736, 562);
	CHECK((light & attr.visual->green_mask) > visual_component(170, attr.visual->green_mask));
	CHECK((light & attr.visual->red_mask) < visual_component(125, attr.visual->red_mask));
	XDestroyImage(image);
	config.monitor = ST_MONITOR_1702;
	CHECK(st_console_reconfigure(console, &config) == 0);
	CHECK(st_console_set_cursor(console, false, ST_CONSOLE_CURSOR_BLOCK) == 0);
	CHECK(fill_pixels(console, white) == 0);
	CHECK(st_console_present(console) == 0);
	CHECK(st_console_display_set_gl_preset(console->display, "Nearest", NULL, automatic, true) == 0);
	image = XGetImage(display, window, 0, 0, 960, 600, AllPlanes, ZPixmap);
	CHECK(image && XGetPixel(image, 120, 300) != vga && XGetPixel(image, 480, 300) == on);
	/* A 1702 has a dark inner surround and a light two-tier base.
	 * Its 62% opening starts at (232, 78) and ends above the badge. */
	CHECK(XGetPixel(image, 232, 78) == on && XGetPixel(image, 727, 449) == on);
	CHECK(XGetPixel(image, 231, 78) != on && XGetPixel(image, 728, 449) != on);
	CHECK((XGetPixel(image, 186, 300) & attr.visual->red_mask) < visual_component(80, attr.visual->red_mask));
	CHECK((XGetPixel(image, 310, 563) & attr.visual->red_mask) > visual_component(100, attr.visual->red_mask));
	XDestroyImage(image);
	/* The left edge of this black patch is 20 source pixels to the
	 * right of centre. The centre of the screen stays white. */
	const struct st_pixel_blit patch = {
	    .width = 60, .height = 80, .destination_x = 340, .destination_y = 160, .scale_x = 1, .scale_y = 1};
	struct st_pixel_buffer *black = NULL;
	CHECK(st_pixel_buffer_create(&black, patch.width, patch.height, true) == 0);
	CHECK(st_pixel_buffer_fill(black, 0, 0) == 0);
	CHECK(st_console_blit_pixels(console, black, NULL, &patch) == 0);
	st_pixel_buffer_destroy(black);
	CHECK(st_console_present(console) == 0);
	for (int i = 0; i < 5; ++i) {
		struct st_console_gl_style style = {.bezel = true};
		if (i == 2)
			style.monitor = ST_MONITOR_LCD;
		if (i == 3)
			style.monitor = ST_MONITOR_MDA;
		if (i == 4)
			style.monitor = ST_MONITOR_AMBER;
		/* Isolate the optical halo from temporal noise and beam spread. */
		const char *settings = i >= 3 ? "BEAM=0 GRAIN=0 ROLL=0 DECAY=0" : NULL;
		status = st_console_display_set_gl_preset(console->display, presets[i], settings, style, true);
		if (status == IO_ERROR_NOT_SUPPORTED && i == 0)
			goto done;
		CHECK(!status);
		image = XGetImage(display, window, 0, 0, 960, 600, AllPlanes, ZPixmap);
		CHECK(image != NULL);
		/* The 5151 has a 480x360 opening, offset left for its controls.
		 * The unbranded amber terminal has a centred 624x468 opening. */
		int           centre = i == 3 ? 432 : 480;
		unsigned long sample = XGetPixel(image, centre, 300);
		CHECK(sample != BlackPixel(display, DefaultScreen(display)));
		if (i == 2) {
			/* 8:5 LCD extends past the left edge of the 4:3 CRT. */
			CHECK((XGetPixel(image, 100, 300) & attr.visual->red_mask)
			      > (visual_pixel(attr.visual, 0x880000) & attr.visual->red_mask));
		}
		if (i < 3) {
			bool varied = false;
			for (int x = 481; x < 497; ++x)
				varied |= XGetPixel(image, x, 300) != sample;
			CHECK(varied);
		}
		else {
			unsigned long red   = sample & attr.visual->red_mask;
			unsigned long green = sample & attr.visual->green_mask;
			CHECK((red == attr.visual->red_mask) == (i == 4));
			CHECK((green == attr.visual->green_mask) == (i == 3));
			/* Sample beyond ordinary linear interpolation. The patch
			 * starts at 432+20*0.75 or 480+20*0.975 respectively. */
			int           x    = i == 3 ? 447 : 500;
			unsigned long mask = i == 3 ? attr.visual->green_mask : attr.visual->red_mask;
			unsigned long edge = XGetPixel(image, x, 300) & mask;
			unsigned long dark = XGetPixel(image, x + 20, 300) & mask;
			CHECK(edge > dark + visual_component(12, mask));
			CHECK(dark < visual_component(32, mask));
			/* Tuning the glow must preserve the selected phosphor. */
			XDestroyImage(image);
			CHECK(st_console_display_set_gl_preset(console->display, presets[i],
			          "BEAM=0 GRAIN=0 ROLL=0 DECAY=0 GLOW=0", style, true) == 0);
			image = XGetImage(display, window, 0, 0, 960, 600, AllPlanes, ZPixmap);
			CHECK(image != NULL);
			CHECK((XGetPixel(image, centre, 300) & mask) == mask);
			CHECK((XGetPixel(image, x, 300) & mask) < visual_component(16, mask));
		}
		XDestroyImage(image);
	}
	struct st_console_gl_style lcd = {.monitor = ST_MONITOR_LCD};
	CHECK(st_console_display_set_gl_preset(console->display, "Nearest", NULL, lcd, true) == 0);
	CHECK(wait_window_pixel(display, window, 960, 600, 5, 300, on) == 0);
	CHECK(st_console_display_set_gl_preset(console->display, "/missing/shader.slangp", NULL, automatic, true)
	      != 0);
	CHECK(wait_window_pixel(display, window, 960, 600, 5, 300, on) == 0);
	CHECK(st_console_display_set_gl_preset(console->display, "Nearest", NULL, plain, true) == 0);
	CHECK(wait_window_pixel(display, window, 960, 600, 5, 300, BlackPixel(display, DefaultScreen(display)))
	      == 0);
done:
	st_console_destroy(console);
	XCloseDisplay(display);
	return status == IO_ERROR_NOT_SUPPORTED ? 77 : 0;
}

static int
check_resize_pixels(enum st_console_scaling_mode mode, const char *preset, bool check_effect, bool animated,
    bool fallback)
{
	const char                            *title          = "st_console X11 resize pixels";
	const struct st_console_display_config display_config = {
	    .backend = ST_CONSOLE_BACKEND_X11,
	    .scaling_mode = mode,
	    .scaling_policy = fallback ? ST_PIXEL_SCALING_POINTY : ST_PIXEL_SCALING_BLOCKY,
	};
	const struct st_console_config config = {
	    .columns              = check_effect ? 80 : 8,
	    .rows                 = check_effect ? 25 : 4,
	    .cell_width           = 8,
	    .cell_height          = 16,
	    .wrap                 = true,
	    .preserve_window_size = mode == ST_CONSOLE_SCALING_OPENGL,
	    .blink_mode           = ST_CONSOLE_BLINK_ATARI,
	};
	const uint32_t             first_colour  = ST_PIXEL_COLOR_RGB_VALUE(0x20, 0x80, 0xe0);
	const uint32_t             second_colour = ST_PIXEL_COLOR_RGB_VALUE(0xe0, 0x40, 0x20);
	const uint32_t             region_colour = ST_PIXEL_COLOR_RGB_VALUE(0x30, 0xd0, 0x60);
	struct st_pixel_buffer    *region        = NULL;
	const struct st_pixel_blit region_blit   = {
	    .width         = 8,
	    .height        = 8,
	    .destination_x = 16,
	    .destination_y = 16,
	    .scale_x       = 1,
	    .scale_y       = 1,
	};
	st_console_t     *console = NULL;
	Display          *display = XOpenDisplay(NULL);
	XWindowAttributes attributes;
	Window            window;
	int               opcode;
	int               event;
	int               error;
	unsigned long     first_pixel;
	unsigned long     second_pixel;
	unsigned long     region_pixel;

	if (display == NULL)
		return 77;
	if (mode == ST_CONSOLE_SCALING_EXTERNAL
	    && XQueryExtension(display, "RENDER", &opcode, &event, &error) == 0) {
		(void)XCloseDisplay(display);
		return 77;
	}
	{
		int status = st_console_create(&console, &display_config, &config);

		if (status == IO_ERROR_NOT_FOUND || status == IO_ERROR_NOT_SUPPORTED) {
			(void)XCloseDisplay(display);
			return 77;
		}
		CHECK(status == 0);
	}
	if (fallback)
		CHECK(st_console_display_set_gl_preset(console->display, preset, NULL, plain, false) == 0);
	else if (mode == ST_CONSOLE_SCALING_OPENGL) {
		int status = st_console_display_set_gl_preset(console->display, NULL, NULL, plain, true);
		if (status == IO_ERROR_NOT_SUPPORTED) {
			st_console_destroy(console);
			XCloseDisplay(display);
			return 77;
		}
		CHECK(status == 0);
		if (preset) {
			status = st_console_display_set_gl_preset(console->display, preset, NULL, plain, true);
			if (status == IO_ERROR_NOT_SUPPORTED && strcmp(preset, "Pointy") != 0) {
				st_console_destroy(console);
				XCloseDisplay(display);
				return 77;
			}
			CHECK(status == 0);
		}
	}
	CHECK(st_console_set_title(console, title) == 0);
	CHECK(fill_pixels(console, first_colour) == 0);
	CHECK(st_console_present(console) == 0);
	window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	CHECK(XGetWindowAttributes(display, window, &attributes) != 0);
	first_pixel  = visual_pixel(attributes.visual, first_colour);
	second_pixel = visual_pixel(attributes.visual, second_colour);
	region_pixel = visual_pixel(attributes.visual, region_colour);

	if (animated) {
		/* With Atari blink disabled, the shader clock alone drives these frames. */
		CHECK(wait_window_pixel(display, window, 64, 64, 32, 32, first_pixel) == 0);
		CHECK(wait_window_pixel(display, window, 64, 64, 32, 32, visual_pixel(attributes.visual, 0xe08020))
		      == 0);
		st_console_destroy(console);
		XCloseDisplay(display);
		return 0;
	}
	/* A CRT mask applied to a flat field must produce spatial variation. */
	if (check_effect) {
		XImage *image = XGetImage(display, window, attributes.width / 2, attributes.height / 2, 64, 64,
		    AllPlanes, ZPixmap);
		CHECK(image != NULL);
		unsigned long first  = XGetPixel(image, 0, 0);
		bool          varied = false;
		for (int y = 0; y < image->height; ++y)
			for (int x = 0; x < image->width; ++x)
				if (XGetPixel(image, x, y) != first)
					varied = true;
		XDestroyImage(image);
		CHECK(varied);
		st_console_destroy(console);
		XCloseDisplay(display);
		return 0;
	}

	CHECK(wait_window_pixel(display, window, 64, 64, 32, 32, first_pixel) == 0);
	/* The first scaled repaint must initialize its new XRender source. */
	CHECK(XResizeWindow(display, window, 128, 128) != 0);
	(void)XSync(display, False);
	CHECK(wait_window_pixel(display, window, 128, 128, 64, 64, first_pixel) == 0);

	CHECK(XResizeWindow(display, window, 64, 64) != 0);
	(void)XSync(display, False);
	CHECK(wait_window_pixel(display, window, 64, 64, 32, 32, first_pixel) == 0);
	CHECK(fill_pixels(console, second_colour) == 0);
	CHECK(st_console_present(console) == 0);
	CHECK(wait_window_pixel(display, window, 64, 64, 32, 32, second_pixel) == 0);
	/* A retained XRender source must not preserve the old direct image. */
	CHECK(XResizeWindow(display, window, 128, 128) != 0);
	(void)XSync(display, False);
	CHECK(wait_window_pixel(display, window, 128, 128, 64, 64, second_pixel) == 0);

	CHECK(st_pixel_buffer_create(&region, 8, 8, true) == 0);
	CHECK(st_pixel_buffer_fill(region, region_colour, region_colour) == 0);
	CHECK(st_console_blit_pixels(console, region, NULL, &region_blit) == 0);
	CHECK(st_console_present(console) == 0);
	/* Steady scaled output must continue to apply regional damage. */
	CHECK(wait_window_pixel(display, window, 128, 128, 40, 40, region_pixel) == 0);
	CHECK(wait_window_pixel(display, window, 128, 128, 100, 100, second_pixel) == 0);
	/* A taller output exposes black bars over part of the previous frame. */
	CHECK(XResizeWindow(display, window, 128, 192) != 0);
	(void)XSync(display, False);
	CHECK(wait_window_pixel(display, window, 128, 192, 64, 96, second_pixel) == 0);
	CHECK(wait_window_pixel(display, window, 128, 192, 64, 15, BlackPixel(display, DefaultScreen(display)))
	      == 0);
	CHECK(wait_window_pixel(display, window, 128, 192, 64, 180, BlackPixel(display, DefaultScreen(display)))
	      == 0);

	/* Drag the window while the next terminal frame is incomplete. With
	 * animation disabled, the resize itself must repaint the retained image. */
	CHECK(st_console_begin_update(console) == 0);
	CHECK(fill_pixels(console, first_colour) == 0);
	for (unsigned int size = 128; size < 256; size += 7)
		CHECK(XResizeWindow(display, window, size, size) != 0);
	CHECK(XResizeWindow(display, window, 256, 192) != 0);
	(void)XSync(display, False);
	CHECK(wait_window_pixel(display, window, 256, 192, 200, 100, second_pixel) == 0);
	CHECK(wait_window_pixel(display, window, 256, 192, 5, 100, BlackPixel(display, DefaultScreen(display)))
	      == 0);
	CHECK(st_console_end_update(console) == 0);
	CHECK(wait_window_pixel(display, window, 256, 192, 200, 100, first_pixel) == 0);

	if (mode == ST_CONSOLE_SCALING_OPENGL) {
		if (fallback || !preset || !strcmp(preset, "Pointy"))
			CHECK(check_gl_scaler(console, display, window, attributes.visual,
				  preset && !fallback ? ST_PIXEL_SCALING_POINTY : ST_PIXEL_SCALING_BLOCKY)
			      == 0);
		else {
			int count = 0;
			CHECK(st_console_gl_parameters(preset, "GAIN=0.25", check_parameter, &count) == 0
			      && count == 1);
			CHECK(st_console_display_set_gl_preset(console->display, preset, "GAIN=0", plain, true)
			      == 0);
			CHECK(wait_window_pixel(display, window, 256, 192, 200, 100,
				  BlackPixel(display, DefaultScreen(display)))
			      == 0);
			CHECK(st_console_display_set_gl_preset(console->display, "/missing/shader.slangp", NULL,
				  plain, true)
			      != 0);
			CHECK(fill_pixels(console, second_colour) == 0);
			CHECK(st_console_present(console) == 0);
			CHECK(wait_window_pixel(display, window, 256, 192, 200, 100,
				  BlackPixel(display, DefaultScreen(display)))
			      == 0);
			CHECK(st_console_display_set_gl_preset(console->display, preset, NULL, plain, true) == 0);
			CHECK(wait_window_pixel(display, window, 256, 192, 200, 100, second_pixel) == 0);
			/* Recreating a chain must apply overrides, ignoring obsolete IDs and values. */
			CHECK(
			    st_console_display_set_gl_preset(console->display, "Nearest", NULL, plain, true) == 0);
			CHECK(
			    st_console_display_set_gl_preset(console->display, preset, "OLD=1 GAIN=0", plain, true)
			    == 0);
			CHECK(wait_window_pixel(display, window, 256, 192, 200, 100,
				  BlackPixel(display, DefaultScreen(display)))
			      == 0);
			CHECK(st_console_display_set_gl_preset(console->display, preset, "GAIN=4", plain, true)
			      == 0);
			CHECK(wait_window_pixel(display, window, 256, 192, 200, 100, second_pixel) == 0);
		}
	}
	st_pixel_buffer_destroy(region);
	st_console_destroy(console);
	(void)XCloseDisplay(display);
	return 0;
}

static int
root_supports_atom(Display *display, Atom wanted)
{
	Atom           supported     = XInternAtom(display, "_NET_SUPPORTED", False);
	Atom           actual_type   = None;
	int            actual_format = 0;
	unsigned long  count         = 0;
	unsigned long  remaining     = 0;
	unsigned char *data          = NULL;
	int            result        = 0;

	if (XGetWindowProperty(display, DefaultRootWindow(display), supported, 0, 1024, False, XA_ATOM,
		&actual_type, &actual_format, &count, &remaining, &data)
	        == Success
	    && actual_type == XA_ATOM && actual_format == 32 && data != NULL) {
		for (unsigned long i = 0; i < count; ++i) {
			if ((Atom)((unsigned long *)data)[i] == wanted) {
				result = 1;
				break;
			}
		}
	}
	if (data != NULL)
		(void)XFree(data);
	return result;
}

static int
check_window_metadata(const char *title)
{
	static const unsigned long expected[] = {
	    2,
	    2,
	    0xffff0000,
	    0x8000ff00,
	    0x400000ff,
	    0x00ffffff,
	};
	Display       *display = XOpenDisplay(NULL);
	Atom           icon_atom;
	Atom           icon_name_atom;
	Atom           pid_atom;
	Atom           type_atom;
	Atom           normal_atom;
	Atom           actual_type   = None;
	int            actual_format = 0;
	unsigned long  count         = 0;
	unsigned long  remaining     = 0;
	unsigned char *data          = NULL;
	Window         window;
	XClassHint     class_hint = {0};
	XWMHints      *wm_hints;
	char          *icon_name = NULL;

	CHECK(display != NULL);
	window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	CHECK(XGetClassHint(display, window, &class_hint) != 0);
	CHECK(class_hint.res_name != NULL && strcmp(class_hint.res_name, "syncterm") == 0);
	CHECK(class_hint.res_class != NULL && strcmp(class_hint.res_class, "SyncTERM") == 0);
	(void)XFree(class_hint.res_name);
	(void)XFree(class_hint.res_class);
	CHECK(XGetIconName(display, window, &icon_name) != 0);
	CHECK(icon_name != NULL && strcmp(icon_name, "SyncTERM") == 0);
	(void)XFree(icon_name);
	wm_hints = XGetWMHints(display, window);
	CHECK(wm_hints != NULL);
	CHECK((wm_hints->flags & (InputHint | StateHint | IconPixmapHint | IconMaskHint))
	      == (InputHint | StateHint | IconPixmapHint | IconMaskHint));
	CHECK(wm_hints->input != 0 && wm_hints->initial_state == NormalState);
	CHECK(wm_hints->icon_pixmap != None && wm_hints->icon_mask != None);
	(void)XFree(wm_hints);
	icon_atom = XInternAtom(display, "_NET_WM_ICON", False);
	if (root_supports_atom(display, icon_atom)) {
		CHECK(XGetWindowProperty(display, window, icon_atom, 0, sizeof(expected) / sizeof(expected[0]),
			  False, XA_CARDINAL, &actual_type, &actual_format, &count, &remaining, &data)
		      == Success);
		CHECK(actual_type == XA_CARDINAL && actual_format == 32);
		CHECK(count == sizeof(expected) / sizeof(expected[0]));
		CHECK(remaining == 0 && data != NULL);
		for (size_t i = 0; i < count; ++i)
			CHECK((((unsigned long *)data)[i] & UINT32_MAX) == expected[i]);
		(void)XFree(data);
		data = NULL;
	}
	pid_atom = XInternAtom(display, "_NET_WM_PID", False);
	if (root_supports_atom(display, pid_atom)) {
		CHECK(XGetWindowProperty(display, window, pid_atom, 0, 1, False, XA_CARDINAL, &actual_type,
			  &actual_format, &count, &remaining, &data)
		      == Success);
		CHECK(actual_type == XA_CARDINAL && actual_format == 32 && count == 1 && data != NULL);
		CHECK(((unsigned long *)data)[0] == (unsigned long)getpid());
		(void)XFree(data);
		data = NULL;
	}
	type_atom   = XInternAtom(display, "_NET_WM_WINDOW_TYPE", False);
	normal_atom = XInternAtom(display, "_NET_WM_WINDOW_TYPE_NORMAL", False);
	if (root_supports_atom(display, type_atom) && root_supports_atom(display, normal_atom)) {
		CHECK(XGetWindowProperty(display, window, type_atom, 0, 1, False, XA_ATOM, &actual_type,
			  &actual_format, &count, &remaining, &data)
		      == Success);
		CHECK(actual_type == XA_ATOM && actual_format == 32 && count == 1 && data != NULL);
		CHECK((Atom)((unsigned long *)data)[0] == normal_atom);
		(void)XFree(data);
		data = NULL;
	}
	icon_name_atom = XInternAtom(display, "_NET_WM_ICON_NAME", False);
	if (root_supports_atom(display, icon_name_atom)) {
		CHECK(XGetWindowProperty(display, window, icon_name_atom, 0, 32, False, AnyPropertyType,
			  &actual_type, &actual_format, &count, &remaining, &data)
		      == Success);
		CHECK(actual_format == 8 && count == strlen("SyncTERM") && data != NULL);
		CHECK(memcmp(data, "SyncTERM", count) == 0);
		(void)XFree(data);
	}
	(void)XCloseDisplay(display);
	return 0;
}

static int
check_selection_owner(const char *title, Atom selection)
{
	Display *display = XOpenDisplay(NULL);
	Window   window;

	CHECK(display != NULL);
	window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	CHECK(XGetSelectionOwner(display, selection) == window);
	(void)XCloseDisplay(display);
	return 0;
}

static int
check_sommelier_selection(void)
{
	static const char                      title[]        = "st_console X11 Sommelier selection test";
	const struct st_console_display_config display_config = {
	    .backend = ST_CONSOLE_BACKEND_X11,
	};
	const struct st_console_config config = {
	    .columns     = 8,
	    .rows        = 4,
	    .cell_width  = 8,
	    .cell_height = 16,
	    .wrap        = true,
	};
	Display       *display = XOpenDisplay(NULL);
	Window         root;
	Window         manager;
	Window         window;
	Atom           check;
	Atom           supported;
	Atom           wm_name;
	Atom           utf8;
	Atom           clipboard;
	Atom           actual_type   = None;
	int            actual_format = 0;
	unsigned long  count         = 0;
	unsigned long  remaining     = 0;
	unsigned char *data          = NULL;
	st_console_t  *console       = NULL;

	CHECK(display != NULL);
	root  = DefaultRootWindow(display);
	check = XInternAtom(display, "_NET_SUPPORTING_WM_CHECK", False);
	CHECK(XGetWindowProperty(display, root, check, 0, 1, False, XA_WINDOW, &actual_type, &actual_format,
		  &count, &remaining, &data)
	      == Success);
	if (actual_type == XA_WINDOW && actual_format == 32 && count == 1) {
		if (data != NULL)
			(void)XFree(data);
		(void)XCloseDisplay(display);
		return 0;
	}
	if (data != NULL)
		(void)XFree(data);
	manager = XCreateSimpleWindow(display, root, 0, 0, 1, 1, 0, 0, 0);
	CHECK(manager != None);
	supported = XInternAtom(display, "_NET_SUPPORTED", False);
	wm_name   = XInternAtom(display, "_NET_WM_NAME", False);
	utf8      = XInternAtom(display, "UTF8_STRING", False);
	clipboard = XInternAtom(display, "CLIPBOARD", False);
	CHECK(XChangeProperty(display, root, check, XA_WINDOW, 32, PropModeReplace,
		  (const unsigned char *)&manager, 1)
	      != 0);
	CHECK(XChangeProperty(display, manager, check, XA_WINDOW, 32, PropModeReplace,
		  (const unsigned char *)&manager, 1)
	      != 0);
	CHECK(XChangeProperty(display, manager, wm_name, utf8, 8, PropModeReplace,
		  (const unsigned char *)"Sommelier", 9)
	      != 0);
	CHECK(XChangeProperty(display, root, supported, XA_ATOM, 32, PropModeReplace,
		  (const unsigned char *)&wm_name, 1)
	      != 0);
	(void)XSync(display, False);
	CHECK(st_console_create(&console, &display_config, &config) == 0);
	CHECK(st_console_set_title(console, title) == 0);
	CHECK(st_console_set_clipboard_text(console, "Sommelier") == 0);
	CHECK(check_selection_owner(title, clipboard) == 0);
	window = wait_named_window(display, root, title);
	CHECK(window != None);
	CHECK(XGetSelectionOwner(display, XA_PRIMARY) != window);
	st_console_destroy(console);
	(void)XDeleteProperty(display, root, check);
	(void)XDeleteProperty(display, root, supported);
	(void)XDestroyWindow(display, manager);
	(void)XSync(display, False);
	(void)XCloseDisplay(display);
	return 0;
}

static int
window_position(Display *display, Window window, int *x, int *y)
{
	Window child;

	return XTranslateCoordinates(display, window, DefaultRootWindow(display), 0, 0, x, y, &child) == 0;
}

static int
check_current_monitor_centering(Display *display, Window window)
{
#if ST_CONSOLE_HAVE_XRANDR
	int             count    = 0;
	XRRMonitorInfo *monitors = XRRGetMonitors(display, DefaultRootWindow(display), True, &count);
	int             target   = -1;

	for (int i = 1; monitors != NULL && i < count; ++i) {
		if (monitors[i].x != monitors[0].x || monitors[i].y != monitors[0].y) {
			target = i;
			break;
		}
	}
	if (target >= 0) {
		int  x;
		int  y;
		long center_x;
		long center_y;
		long monitor_center_x;
		long monitor_center_y;

		CHECK(XMoveWindow(display, window, monitors[target].x + 20, monitors[target].y + 20) != 0);
		(void)XSync(display, False);
		(void)nanosleep(&(struct timespec) {0, 50000000}, NULL);
		CHECK(send_key_with_state(display, window, XK_Home, true, Mod1Mask) == 0);
		CHECK(send_key_with_state(display, window, XK_Home, false, Mod1Mask) == 0);
		(void)XSync(display, False);
		(void)nanosleep(&(struct timespec) {0, 50000000}, NULL);
		CHECK(window_position(display, window, &x, &y) == 0);
		center_x         = x + 85 / 2;
		center_y         = y + 64 / 2;
		monitor_center_x = monitors[target].x + monitors[target].width / 2;
		monitor_center_y = monitors[target].y + monitors[target].height / 2;
		CHECK(labs(center_x - monitor_center_x) < monitors[target].width / 4);
		CHECK(labs(center_y - monitor_center_y) < monitors[target].height / 4);
	}
	if (monitors != NULL)
		XRRFreeMonitors(monitors);
#else
	(void)display;
	(void)window;
#endif
	return 0;
}

static int
send_key_with_state(Display *display, Window window, KeySym keysym, bool pressed, unsigned int state)
{
	XEvent event = {0};

	event.xkey.type        = pressed ? KeyPress : KeyRelease;
	event.xkey.display     = display;
	event.xkey.window      = window;
	event.xkey.root        = DefaultRootWindow(display);
	event.xkey.time        = CurrentTime;
	event.xkey.same_screen = True;
	event.xkey.state       = state;
	event.xkey.keycode     = XKeysymToKeycode(display, keysym);
	if (event.xkey.keycode == 0)
		return 1;
	return XSendEvent(display, window, False, pressed ? KeyPressMask : KeyReleaseMask, &event) == 0;
}

static int
send_key(Display *display, Window window, KeySym keysym, bool pressed)
{
	return send_key_with_state(display, window, keysym, pressed, 0);
}

static int
send_mouse_button(Display *display, Window window, int x, int y, bool pressed, unsigned int state)
{
	XEvent event = {0};

	event.xbutton.type        = pressed ? ButtonPress : ButtonRelease;
	event.xbutton.display     = display;
	event.xbutton.window      = window;
	event.xbutton.root        = DefaultRootWindow(display);
	event.xbutton.time        = CurrentTime;
	event.xbutton.same_screen = True;
	event.xbutton.x           = x;
	event.xbutton.y           = y;
	event.xbutton.button      = Button1;
	event.xbutton.state       = state;
	return XSendEvent(display, window, False, pressed ? ButtonPressMask : ButtonReleaseMask, &event) == 0;
}

static int
check_mouse_coordinates(st_console_t *console, const char *title)
{
	struct st_console_event event;
	struct timespec         deadline;
	Display                *display = XOpenDisplay(NULL);
	Window                  window;
	unsigned int            mouse_events       = 0;
	unsigned int            shifted_press      = 0;
	unsigned int            controlled_release = 0;
	bool                    marker             = false;

	CHECK(display != NULL);
	window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	/* The preceding input fixture queues synthetic resize bursts. Fence its
	 * final frame before using that frame's destination to map pointer input. */
	CHECK(st_console_present(console) == 0);
	CHECK(st_console_events_clear(console) == 0);
	CHECK(send_mouse_button(display, window, 40, 24, true, ShiftMask) == 0);
	CHECK(send_mouse_button(display, window, 40, 24, false, Button1Mask | ControlMask) == 0);
	CHECK(send_key(display, window, XK_F1, true) == 0);
	CHECK(send_key(display, window, XK_F1, false) == 0);
	(void)XFlush(display);
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	++deadline.tv_sec;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		if (event.type == ST_CONSOLE_EVENT_MOUSE) {
			CHECK(event.data.mouse.x == 3);
			CHECK(event.data.mouse.y == 1);
			CHECK(event.data.mouse.pixel_x == 30);
			CHECK(event.data.mouse.pixel_y == 24);
			if (event.data.mouse.buttons != 0
			    && event.data.mouse.modifiers == ST_CONSOLE_MODIFIER_SHIFT)
				++shifted_press;
			if (event.data.mouse.buttons == 0
			    && event.data.mouse.modifiers == ST_CONSOLE_MODIFIER_CONTROL)
				++controlled_release;
			++mouse_events;
		}
		else if (event.type == ST_CONSOLE_EVENT_KEY_CODE && event.data.key.code == ST_CONSOLE_KEY_F1)
			marker = true;
	}
	CHECK(marker);
	CHECK(mouse_events == 2);
	CHECK(shifted_press == 1);
	CHECK(controlled_release == 1);
	CHECK(st_console_events_clear(console) == 0);
	(void)XCloseDisplay(display);
	return 0;
}

static int
check_escape_event(st_console_t *console)
{
	static const char       title[] = "st_console X11 input test";
	struct st_console_event event;
	struct timespec         deadline;
	Display                *display;
	Window                  window;
	unsigned int            escape_keys  = 0;
	unsigned int            escape_text  = 0;
	unsigned int            control_keys = 0;
	unsigned int            control_text = 0;
	unsigned int            alt_b        = 0;
	bool                    marker       = false;

	CHECK(st_console_set_title(console, title) == 0);
	CHECK(st_console_set_pixel(console, 0, 0, ST_CONSOLE_COLOR_RGB_VALUE(1, 2, 3)) == 0);
	CHECK(st_console_present(console) == 0);
	display = XOpenDisplay(NULL);
	CHECK(display != NULL);
	window = wait_named_window(display, DefaultRootWindow(display), title);
	CHECK(window != None);
	CHECK(check_window_size(title, 85, 64, 85, 64) == 0);
	CHECK(st_console_events_clear(console) == 0);
	CHECK(send_key(display, window, XK_Escape, true) == 0);
	CHECK(send_key(display, window, XK_Escape, false) == 0);
	CHECK(send_key(display, window, XK_F1, true) == 0);
	CHECK(send_key(display, window, XK_F1, false) == 0);
	(void)XFlush(display);
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	++deadline.tv_sec;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		if (event.type == ST_CONSOLE_EVENT_KEY_CODE) {
			if (event.data.key.code == 27)
				++escape_keys;
			else if (event.data.key.code == ST_CONSOLE_KEY_F1)
				marker = true;
		}
		else if (event.type == ST_CONSOLE_EVENT_TEXT && event.data.text.codepoint == 0x1b)
			++escape_text;
	}
	CHECK(marker);
	CHECK(escape_keys == 1);
	CHECK(escape_text == 0);
	CHECK(st_console_events_clear(console) == 0);
	CHECK(send_key_with_state(display, window, XK_c, true, ControlMask) == 0);
	CHECK(send_key_with_state(display, window, XK_c, false, ControlMask) == 0);
	CHECK(send_key(display, window, XK_F1, true) == 0);
	CHECK(send_key(display, window, XK_F1, false) == 0);
	(void)XFlush(display);
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	++deadline.tv_sec;
	marker = false;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		if (event.type == ST_CONSOLE_EVENT_KEY_CODE) {
			if (event.data.key.code == 3 && event.data.key.modifiers == ST_CONSOLE_MODIFIER_CONTROL)
				++control_keys;
			else if (event.data.key.code == ST_CONSOLE_KEY_F1)
				marker = true;
		}
		else if (event.type == ST_CONSOLE_EVENT_TEXT && event.data.text.codepoint == 3)
			++control_text;
	}
	CHECK(marker);
	CHECK(control_keys == 1);
	CHECK(control_text == 0);

	static const struct {
		KeySym   symbol;
		uint16_t code;
		uint16_t evdev;
	} shortcuts[] = {
	    {XK_f,     6,  33},
	    {XK_s,     19, 31},
	    {XK_d,     4,  32},
	    {XK_g,     7,  34},
	    {XK_grave, 0,  41},
	};

	for (size_t i = 0; i < sizeof(shortcuts) / sizeof(shortcuts[0]); ++i) {
		unsigned int keys = 0, text = 0, physical = 0;
		CHECK(st_console_events_clear(console) == 0);
		CHECK(send_key_with_state(display, window, shortcuts[i].symbol, true, ControlMask) == 0);
		CHECK(send_key_with_state(display, window, shortcuts[i].symbol, false, ControlMask) == 0);
		CHECK(send_key(display, window, XK_F1, true) == 0);
		CHECK(send_key(display, window, XK_F1, false) == 0);
		(void)XFlush(display);
		CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
		++deadline.tv_sec;
		marker = false;
		while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
			if (event.type == ST_CONSOLE_EVENT_KEY_CODE) {
				if (event.data.key.code == ST_CONSOLE_KEY_F1)
					marker = true;
				else {
					CHECK(event.data.key.code == shortcuts[i].code);
					CHECK(event.data.key.modifiers == ST_CONSOLE_MODIFIER_CONTROL);
					++keys;
				}
			}
			else if (event.type == ST_CONSOLE_EVENT_TEXT) {
				++text;
			}
			else if (event.type == ST_CONSOLE_EVENT_PHYSICAL_KEY
			         && event.data.physical_key.evdev == shortcuts[i].evdev
			         && event.data.physical_key.pressed) {
				CHECK(event.data.physical_key.modifiers == ST_CONSOLE_MODIFIER_CONTROL);
				++physical;
			}
		}
		CHECK(marker && physical == 1 && text == 0);
		CHECK(keys == (shortcuts[i].code == 0 ? 0U : 1U));
	}
	CHECK(st_console_events_clear(console) == 0);
	CHECK(send_key_with_state(display, window, XK_b, true, Mod1Mask) == 0);
	CHECK(send_key_with_state(display, window, XK_b, false, Mod1Mask) == 0);
	CHECK(send_key(display, window, XK_F1, true) == 0);
	CHECK(send_key(display, window, XK_F1, false) == 0);
	(void)XFlush(display);
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	++deadline.tv_sec;
	marker = false;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		if (event.type == ST_CONSOLE_EVENT_PHYSICAL_KEY && event.data.physical_key.evdev == 48
		    && event.data.physical_key.pressed
		    && (event.data.physical_key.modifiers & ST_CONSOLE_MODIFIER_ALT) != 0)
			++alt_b;
		else if (event.type == ST_CONSOLE_EVENT_KEY_CODE && event.data.key.code == ST_CONSOLE_KEY_F1)
			marker = true;
	}
	CHECK(marker);
	CHECK(alt_b == 1);
	const char *numeric_entries[] = {"130", "0233", "179"};
	for (size_t i = 0; i < 3; ++i) {
		CHECK(st_console_events_clear(console) == 0);
		CHECK(send_key_with_state(display, window, XK_Alt_L, true, Mod2Mask) == 0);
		for (const char *p = numeric_entries[i]; *p != '\0'; ++p) {
			KeySym digit = XK_KP_0 + *p - '0';
			CHECK(send_key_with_state(display, window, digit, true, Mod1Mask | Mod2Mask) == 0);
			CHECK(send_key_with_state(display, window, digit, false, Mod1Mask | Mod2Mask) == 0);
		}
		CHECK(send_key_with_state(display, window, XK_Alt_L, false, Mod2Mask) == 0);
		CHECK(send_key(display, window, XK_F1, true) == 0);
		CHECK(send_key(display, window, XK_F1, false) == 0);
		(void)XFlush(display);
		CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
		deadline.tv_sec += 2;
		marker                = false;
		unsigned int composed = 0;
		while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
			if (event.type == ST_CONSOLE_EVENT_PHYSICAL_KEY)
				continue;
			if (event.type == ST_CONSOLE_EVENT_KEY_CODE && event.data.key.code == ST_CONSOLE_KEY_F1) {
				marker = true;
				continue;
			}
			CHECK(composed++ == 0);
			if (i == 1) {
				CHECK(event.type == ST_CONSOLE_EVENT_TEXT && event.data.text.codepoint == 233);
			}
			else {
				CHECK(event.type == ST_CONSOLE_EVENT_CODEPAGE_BYTE
				      && event.data.codepage_byte == (i == 0 ? 130 : 179));
			}
		}
		CHECK(marker && composed == 1);
	}
	for (unsigned int variant = 0; variant < 4; ++variant) {
		unsigned int locks = (variant & 1U) != 0 ? Mod2Mask : 0;
		unsigned int mods  = Mod1Mask | locks;
		KeySym       alt   = variant < 2 ? XK_Alt_L : XK_Alt_R;
		/* Backend shortcuts must not wait on a caller's logical-state lock. */
		CHECK(st_rwlock_write_lock(&console->state_lock) == ST_THREAD_SUCCESS);
		CHECK(send_key_with_state(display, window, alt, true, locks) == 0);
		CHECK(send_key_with_state(display, window, XK_Right, true, mods) == 0);
		CHECK(send_key_with_state(display, window, XK_Right, false, mods) == 0);
		CHECK(send_key_with_state(display, window, alt, false, locks) == 0);
		(void)XFlush(display);
		(void)nanosleep(&(struct timespec) {0, 50000000}, NULL);
		CHECK(check_window_size(title, 171, 128, 85, 64) == 0);
		CHECK(send_key_with_state(display, window, alt, true, locks) == 0);
		CHECK(send_key_with_state(display, window, XK_Left, true, mods) == 0);
		CHECK(send_key_with_state(display, window, XK_Left, false, mods) == 0);
		CHECK(send_key_with_state(display, window, alt, false, locks) == 0);
		(void)XFlush(display);
		(void)nanosleep(&(struct timespec) {0, 50000000}, NULL);
		CHECK(check_window_size(title, 85, 64, 85, 64) == 0);
		CHECK(st_rwlock_unlock(&console->state_lock) == ST_THREAD_SUCCESS);
		CHECK(XMoveWindow(display, window, 0, 0) != 0);
		(void)XSync(display, False);
		CHECK(send_key_with_state(display, window, alt, true, locks) == 0);
		CHECK(send_key_with_state(display, window, XK_Home, true, mods) == 0);
		CHECK(send_key_with_state(display, window, XK_Home, false, mods) == 0);
		CHECK(send_key_with_state(display, window, alt, false, locks) == 0);
		(void)XSync(display, False);
		{
			int x;
			int y;

			/* XSync on the sending connection does not wait for the input
			 * worker to handle the shortcut on its own X connection. */
			for (unsigned attempt = 0; attempt < 100; ++attempt) {
				CHECK(window_position(display, window, &x, &y) == 0);
				if (x > 0 && y > 0)
					break;
				(void)nanosleep(&(struct timespec) {0, 10000000}, NULL);
			}
			CHECK(x > 0 && y > 0);
		}
	}
	CHECK(check_current_monitor_centering(display, window) == 0);
	/* Window shortcuts must not leak composed digits or translated keys. */
	CHECK(send_key(display, window, XK_F1, true) == 0);
	CHECK(send_key(display, window, XK_F1, false) == 0);
	(void)XFlush(display);
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	deadline.tv_sec += 2;
	marker = false;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		CHECK(event.type != ST_CONSOLE_EVENT_TEXT && event.type != ST_CONSOLE_EVENT_CODEPAGE_BYTE);
		if (event.type == ST_CONSOLE_EVENT_KEY_CODE) {
			CHECK(event.data.key.code == ST_CONSOLE_KEY_F1);
			marker = true;
		}
	}
	CHECK(marker);
	CHECK(st_console_events_clear(console) == 0);
	for (unsigned int i = 0; i < 200; ++i) {
		XEvent configure = {0};

		configure.xconfigure.type    = ConfigureNotify;
		configure.xconfigure.display = display;
		configure.xconfigure.event   = window;
		configure.xconfigure.window  = window;
		configure.xconfigure.width   = 1200 + (int)(i & 31U);
		configure.xconfigure.height  = 900 + (int)(i & 31U);
		CHECK(XSendEvent(display, window, False, StructureNotifyMask, &configure) != 0);
	}
	{
		XEvent configure = {0};

		configure.xconfigure.type    = ConfigureNotify;
		configure.xconfigure.display = display;
		configure.xconfigure.event   = window;
		configure.xconfigure.window  = window;
		configure.xconfigure.width   = 85;
		configure.xconfigure.height  = 64;
		CHECK(XSendEvent(display, window, False, StructureNotifyMask, &configure) != 0);
	}
	CHECK(send_key(display, window, XK_F1, true) == 0);
	CHECK(send_key(display, window, XK_F1, false) == 0);
	(void)XFlush(display);
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	deadline.tv_sec += 2;
	marker = false;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		if (event.type == ST_CONSOLE_EVENT_KEY_CODE && event.data.key.code == ST_CONSOLE_KEY_F1)
			marker = true;
	}
	CHECK(marker);
	CHECK(st_console_events_clear(console) == 0);
	(void)XCloseDisplay(display);
	return 0;
}

struct clipboard_reader {
	st_console_t *console;
	atomic_bool   done;
	char         *text;
	int           status;
};

static int
clipboard_read(void *context)
{
	struct clipboard_reader *reader = context;
	reader->status                  = st_console_get_clipboard_text(reader->console, &reader->text);
	atomic_store(&reader->done, true);
	return 0;
}

static int
check_clipboard_wait_presentation(st_console_t *console)
{
	Display *display = XOpenDisplay(NULL);
	CHECK(display != NULL);
	Window owner = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
	XSetSelectionOwner(display, XA_PRIMARY, owner, CurrentTime);
	XSync(display, False);
	for (unsigned outcome = 0; outcome < 3; ++outcome) {
		struct clipboard_reader reader = {.console = console};
		st_thread_t             thread;
		XEvent                  request;
		bool                    received = false;
		atomic_init(&reader.done, false);
		CHECK(st_thread_create(&thread, clipboard_read, &reader) == ST_THREAD_SUCCESS);
		for (unsigned attempt = 0; attempt < 200 && !received; ++attempt) {
			while (XPending(display) != 0 && !received) {
				XNextEvent(display, &request);
				received = request.type == SelectionRequest;
			}
			if (!received) {
				struct pollfd fd = {.fd = ConnectionNumber(display), .events = POLLIN};
				(void)poll(&fd, 1, 10);
			}
		}
		CHECK(received && !atomic_load(&reader.done));
		/* The foreign owner deliberately withholds its response. A complete
		 * presentation must still finish before the clipboard read returns. */
		CHECK(st_console_set_pixel(console, 0, 0, ST_PIXEL_COLOR_RGB_VALUE(1, 2, 3 + outcome)) == 0);
		CHECK(st_console_present(console) == 0);
		CHECK(!atomic_load(&reader.done));
		if (outcome != 2) {
			XEvent reply = {
			    .xselection = {
					   .type      = SelectionNotify,
					   .display   = display,
					   .requestor = request.xselectionrequest.requestor,
					   .selection = request.xselectionrequest.selection,
					   .target    = request.xselectionrequest.target,
					   .time      = request.xselectionrequest.time,
					   .property  = outcome == 0 ? request.xselectionrequest.property : None,
					   }
                        };
			if (outcome == 0)
				XChangeProperty(display, reply.xselection.requestor, reply.xselection.property,
				    reply.xselection.target, 8, PropModeReplace, (const unsigned char *)"delayed",
				    7);
			XSendEvent(display, reply.xselection.requestor, False, 0, &reply);
			XFlush(display);
		}
		CHECK(st_thread_join(thread, NULL) == ST_THREAD_SUCCESS);
		CHECK(reader.status
		      == (outcome == 0   ? 0
		          : outcome == 1 ? IO_ERROR_NOT_SUPPORTED
		                         : IO_ERROR_TIMED_OUT));
		if (outcome == 0)
			CHECK(strcmp(reader.text, "delayed") == 0);
		st_console_free_text(reader.text);
	}
	XDestroyWindow(display, owner);
	XCloseDisplay(display);
	return 0;
}

static bool
wait_for_frame_pending(st_console_display_t *display, bool expected)
{
	for (unsigned i = 0; i < 200; ++i) {
		(void)st_mutex_lock(&display->presentation_mutex);
		bool ready = display->frame_pending == expected && !display->presentation_requested
		             && display->presentation_active == NULL;
		(void)st_mutex_unlock(&display->presentation_mutex);
		if (ready)
			return true;
		(void)nanosleep(&(struct timespec) {0, 10000000}, NULL);
	}
	return false;
}

/* The test runner supplies a private Xvfb because the grab pauses all other clients. */
static int
check_stalled_server(void)
{
	const struct st_console_display_config display_config = {.backend = ST_CONSOLE_BACKEND_X11};
	const struct st_console_config         config         = {
	    .columns      = 8,
	    .rows         = 4,
	    .cell_width   = 8,
	    .cell_height  = 16,
	    .blink_mode   = ST_CONSOLE_BLINK_ATARI,
	};
	st_console_t *console = NULL;
	CHECK(st_console_create(&console, &display_config, &config) == 0);
	CHECK(st_console_set_title(console, "st_console X11 frame completion") == 0);
	Display *observer = XOpenDisplay(NULL);
	CHECK(observer != NULL);
	Window window =
	    wait_named_window(observer, DefaultRootWindow(observer), "st_console X11 frame completion");
	XWindowAttributes attributes;
	CHECK(window != None && XGetWindowAttributes(observer, window, &attributes));
	CHECK(st_console_set_pixel(console, 8, 8, ST_CONSOLE_COLOR_RGB_VALUE(0, 0, 255)) == 0);
	CHECK(wait_window_pixel(observer, window, attributes.width, attributes.height, 8, 8,
		  visual_pixel(attributes.visual, 255))
	      == 0);

	CHECK(wait_for_frame_pending(console->display, false));
	XGrabServer(observer);
	XSync(observer, False);
	CHECK(st_console_set_pixel(console, 8, 8, ST_CONSOLE_COLOR_RGB_VALUE(255, 0, 0)) == 0);
	CHECK(wait_for_frame_pending(console->display, true));
	for (unsigned i = 1; i <= 5; ++i) {
		CHECK(st_console_set_pixel(console, 8, 8, ST_CONSOLE_COLOR_RGB_VALUE(0, i, 0)) == 0);
		(void)nanosleep(&(struct timespec) {0, 20000000}, NULL);
		CHECK(st_rwlock_read_lock(st_console_state_lock(console)) == ST_THREAD_SUCCESS);
		bool dirty = console->changed;
		(void)st_rwlock_unlock(st_console_state_lock(console));
		CHECK(dirty);
	}
	XUngrabServer(observer);
	XSync(observer, False);
	CHECK(wait_window_pixel(observer, window, attributes.width, attributes.height, 8, 8,
		  visual_pixel(attributes.visual, 5U << 8))
	      == 0);
	XCloseDisplay(observer);
	st_console_destroy(console);
	return 0;
}

static int
check_kiosk(const struct st_console_config *config)
{
	const struct st_console_display_config options = {.backend = ST_CONSOLE_BACKEND_X11, .kiosk = true};
	st_console_t *console = NULL;
	Display *observer = XOpenDisplay(NULL);
	CHECK(observer != NULL);
	Window root = DefaultRootWindow(observer);
	Atom active = XInternAtom(observer, "_NET_ACTIVE_WINDOW", False);
	Atom fullscreen = XInternAtom(observer, "_NET_WM_STATE_FULLSCREEN", False);
	Atom state = XInternAtom(observer, "_NET_WM_STATE", False);
	Atom check = XInternAtom(observer, "_NET_SUPPORTING_WM_CHECK", False);
	Atom supported = XInternAtom(observer, "_NET_SUPPORTED", False);
	Atom features[] = {active, fullscreen, state};
	Window manager = XCreateSimpleWindow(observer, root, 0, 0, 1, 1, 0, 0, 0);
	XChangeProperty(observer, root, check, XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&manager, 1);
	XChangeProperty(observer, manager, check, XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&manager, 1);
	XChangeProperty(observer, root, supported, XA_ATOM, 32, PropModeReplace, (const unsigned char *)features, 3);
	XSync(observer, False);
	CHECK(st_console_create(&console, &options, config) == 0);
	CHECK(st_console_set_title(console, "st_console X11 kiosk") == 0);
	Window window = wait_named_window(observer, root, "st_console X11 kiosk");
	CHECK(window != None);
	XSelectInput(observer, root, SubstructureNotifyMask);
	XSetInputFocus(observer, window, RevertToParent, CurrentTime);
	XSync(observer, False);
	XSetInputFocus(observer, root, RevertToParent, CurrentTime);
	XSync(observer, False);
	CHECK(st_console_set_fullscreen(console, true) == 0);
	CHECK(st_console_set_fullscreen(console, false) == 0);

	bool requested_focus = false, requested_fullscreen = false;
	for (unsigned i = 0; i < 200 && (!requested_focus || !requested_fullscreen); ++i) {
		XEvent request;
		while (XCheckTypedEvent(observer, ClientMessage, &request)) {
			if (request.xclient.window != window)
				continue;
			if (request.xclient.message_type == active)
				requested_focus = true;
			if (request.xclient.message_type == state && (Atom)request.xclient.data.l[1] == fullscreen) {
				CHECK(request.xclient.data.l[0] == 1);
				requested_fullscreen = true;
			}
		}
		if (!requested_focus || !requested_fullscreen)
			(void)nanosleep(&(struct timespec) {0, 10000000}, NULL);
	}
	CHECK(requested_focus && requested_fullscreen);
	XEvent close = {0};
	close.xclient.type         = ClientMessage;
	close.xclient.display      = observer;
	close.xclient.window       = window;
	close.xclient.message_type = XInternAtom(observer, "WM_PROTOCOLS", False);
	close.xclient.format       = 32;
	close.xclient.data.l[0]    = (long)XInternAtom(observer, "WM_DELETE_WINDOW", False);
	CHECK(XSendEvent(observer, window, False, NoEventMask, &close) != 0);
	CHECK(send_key_with_state(observer, window, XK_F4, true, Mod1Mask) == 0);
	CHECK(send_key_with_state(observer, window, XK_F4, false, Mod1Mask) == 0);
	CHECK(send_key(observer, window, XK_a, true) == 0);
	XFlush(observer);
	struct timespec deadline;
	CHECK(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
	deadline.tv_sec += 2;
	struct st_console_event event;
	bool marker = false;
	while (!marker && st_console_event_timedwait(console, &event, &deadline) == 0) {
		CHECK(event.type != ST_CONSOLE_EVENT_CLOSE);
		if (event.type == ST_CONSOLE_EVENT_PHYSICAL_KEY)
			CHECK(event.data.physical_key.evdev != 62);
		if (event.type == ST_CONSOLE_EVENT_KEY_CODE)
			CHECK(event.data.key.code != ST_CONSOLE_KEY_F4);
		marker = event.type == ST_CONSOLE_EVENT_TEXT && event.data.text.codepoint == 'a';
	}
	CHECK(marker);
	XCloseDisplay(observer);
	st_console_destroy(console);
	return 0;
}

int
main(int argc, char **argv)
{
	const struct st_console_display_config config_display = {
	    .backend = ST_CONSOLE_BACKEND_X11,
	    .icon    = &test_icon,
	};
	const struct st_console_config config = {
	    .columns       = 8,
	    .rows          = 4,
	    .cell_width    = 8,
	    .cell_height   = 16,
	    .wrap          = true,
	    .aspect_width  = 4,
	    .aspect_height = 3,
	};
	struct st_console_display_config scaled_display = config_display;
	struct st_console_config         scaled         = config;
	st_console_t                    *first          = NULL;
	st_console_t                    *second         = NULL;
	char                            *clipboard      = NULL;
	uint32_t                         width;
	uint32_t                         height;
	double                           scaling;
	int                              status;

	(void)setlocale(LC_CTYPE, "");
	CHECK(check_keys() == 0);
	if (argc == 2 && strcmp(argv[1], "--kiosk") == 0)
		return check_kiosk(&config);
	if (argc == 2 && strcmp(argv[1], "--stalled-server") == 0)
		return check_stalled_server();
	if (argc == 2 && strcmp(argv[1], "--mode-changes") == 0)
		return check_mode_changes();
	if (argc == 2 && strcmp(argv[1], "--xrender-pixels") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_EXTERNAL, NULL, false, false, false);
	if (argc == 3 && strcmp(argv[1], "--gl-preset") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_OPENGL, argv[2], false, false, false);
	if (argc == 3 && strcmp(argv[1], "--gl-animate") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_OPENGL, argv[2], false, true, false);
	if (argc == 7 && strcmp(argv[1], "--gl-retro") == 0)
		return check_retro(&argv[2]);
	if (argc == 3 && strcmp(argv[1], "--gl-crt") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_OPENGL, argv[2], true, false, false);
	if (argc == 2 && strcmp(argv[1], "--gl-fallback") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_OPENGL, "/missing/shader.slangp", false, false, true);
	if (argc == 2 && strcmp(argv[1], "--gl-pixels") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_OPENGL, NULL, false, false, false);
	if (argc == 2 && strcmp(argv[1], "--resize-pixels") == 0)
		return check_resize_pixels(ST_CONSOLE_SCALING_INTERNAL, NULL, false, false, false);
	status = st_console_create(&first, &config_display, &config);
	if (status == IO_ERROR_NOT_FOUND || status == IO_ERROR_NOT_SUPPORTED)
		return 77;
	CHECK(status == 0);
	scaled_display.initial_scaling = 2.0;
	CHECK(st_console_create(&second, &scaled_display, &scaled) == 0);
	CHECK(st_console_display_get_scaling(second->display, &scaling) == 0);
	CHECK(scaling == 2.0);
	CHECK(st_console_set_title(first, "st_console X11 test one") == 0);
	CHECK(st_console_set_title(second, "st_console X11 test two") == 0);
	CHECK(check_window_metadata("st_console X11 test one") == 0);
	CHECK(check_window_size("st_console X11 test two", 171, 128, 85, 64) == 0);
	CHECK(st_console_set_pointer_visible(first, false) == 0);
	CHECK(st_console_set_pointer_visible(first, true) == 0);
	CHECK(st_console_set_pointer_shape(first, ST_CONSOLE_POINTER_TEXT) == 0);
	CHECK(st_console_set_pointer_shape(first, ST_CONSOLE_POINTER_LINK) == 0);
	for (unsigned shape = ST_CONSOLE_POINTER_WATCH; shape < ST_CONSOLE_POINTER_COUNT; shape++)
		CHECK(st_console_set_pointer_shape(first, (enum st_console_pointer_shape)shape) == 0);
	CHECK(st_console_set_pointer_shape(first, ST_CONSOLE_POINTER_DEFAULT) == 0);
	CHECK(st_console_set_pixel(first, 4, 5, ST_CONSOLE_COLOR_RGB_VALUE(0x10, 0x20, 0x30)) == 0);
	CHECK(st_console_present(first) == 0);
	CHECK(check_escape_event(first) == 0);
	CHECK(check_mouse_coordinates(first, "st_console X11 input test") == 0);
	CHECK(st_console_resize(first, 10, 5) == 0);
	CHECK(st_console_pixel_size(first, &width, &height) == 0);
	CHECK(width == 80 && height == 80);
	CHECK(check_window_size("st_console X11 input test", 107, 80, 107, 80) == 0);
	CHECK(st_console_set_aspect_ratio(first, 1, 1) == 0);
	CHECK(st_console_set_aspect_ratio(first, 4, 3) == 0);
	CHECK(check_window_size("st_console X11 input test", 107, 80, 107, 80) == 0);
	CHECK(st_console_resize(second, 10, 5) == 0);
	CHECK(check_window_size("st_console X11 test two", 213, 160, 107, 80) == 0);

	CHECK(st_console_set_clipboard_text(first, "first: \xc2\xa3") == 0);
	CHECK(check_selection_owner("st_console X11 input test", XA_PRIMARY) == 0);
	CHECK(st_console_get_clipboard_text(first, &clipboard) == 0);
	CHECK(strcmp(clipboard, "first: \xc2\xa3") == 0);
	st_console_free_text(clipboard);
	clipboard = NULL;
	CHECK(st_console_set_clipboard_text(second, "second: \xf0\x9f\x99\x82") == 0);
	CHECK(check_selection_owner("st_console X11 test two", XA_PRIMARY) == 0);
	CHECK(st_console_get_clipboard_text(first, &clipboard) == 0);
	CHECK(strcmp(clipboard, "second: \xf0\x9f\x99\x82") == 0);
	st_console_free_text(clipboard);
	CHECK(check_clipboard_wait_presentation(first) == 0);

	st_console_destroy(second);
	st_console_destroy(first);
	{
		const struct st_console_display_config display_config = {
		    .backend = ST_CONSOLE_BACKEND_X11,
		};
		st_console_display_t    *display = NULL;
		st_console_t            *active  = NULL;
		struct st_console_config smaller = config;

		scaled                         = config;
		scaled_display.initial_scaling = 2.0;
		smaller.columns /= 2;
		smaller.rows /= 2;

		CHECK(st_console_display_create(&display, &display_config) == 0);
		CHECK(st_console_create_on_display(&first, display, &config) == 0);
		{
			struct st_console_config invalid   = config;
			st_console_t            *unchanged = first;

			/* Valid retained geometry, but not representable in XSizeHints. */
			invalid.aspect_width  = UINT32_MAX;
			invalid.aspect_height = UINT32_MAX;
			CHECK(
			    st_console_create_on_display(&unchanged, display, &invalid) == IO_ERROR_OUT_OF_RANGE);
			CHECK(unchanged == first);
			CHECK(st_console_display_active(display, &active) == 0);
			CHECK(active == first);
		}
		{
			struct st_console_display_config external = display_config;
			st_console_t            *separate = NULL;
			st_console_t            *attached = NULL;
			int                      separate_status;

			external.scaling_mode = ST_CONSOLE_SCALING_EXTERNAL;
			separate_status       = st_console_create(&separate, &external, &config);
			CHECK(separate_status == 0);
			CHECK(st_console_display_set_scaler(display, external.scaling_mode, external.scaling_policy) == 0);
			CHECK(st_console_create_on_display(&attached, display, &config) == separate_status);
			CHECK(st_console_display_activate(display, attached) == 0);
			CHECK(st_console_display_activate(display, first) == 0);
			st_console_destroy(attached);
			st_console_destroy(separate);
		}
		for (unsigned int i = 0; i < 4; ++i) {
			CHECK(st_console_create_on_display(&second, display, &config) == 0);
			CHECK(st_console_display_activate(display, second) == 0);
			CHECK(check_escape_event(second) == 0);
			st_console_destroy(second);
			CHECK(st_console_display_active(display, &active) == 0);
			CHECK(active == first);
			CHECK(st_console_present(first) == 0);
		}
		st_console_destroy(first);
		st_console_display_destroy(display);
		CHECK(st_console_display_create(&display, &scaled_display) == 0);
		CHECK(st_console_create_on_display(&first, display, &scaled) == 0);
		CHECK(st_console_set_title(first, "st_console X11 large") == 0);
		CHECK(st_console_create_on_display(&second, display, &smaller) == 0);
		CHECK(st_console_set_title(second, "st_console X11 small") == 0);
		for (unsigned int i = 0; i < 4; ++i) {
			CHECK(st_console_display_activate(display, second) == 0);
			/* Switching to a smaller raster keeps the window, not the
			 * native-pixel multiplier (4x small equals 2x large). */
			CHECK(check_window_size("st_console X11 small", 171, 128, 43, 32) == 0);
			CHECK(st_console_display_activate(display, first) == 0);
			CHECK(check_window_size("st_console X11 large", 171, 128, 85, 64) == 0);
		}
		/* No host-size query or delay between these switches. */
		for (unsigned int i = 0; i < 20; ++i) {
			CHECK(st_console_display_activate(display, second) == 0);
			CHECK(st_console_display_activate(display, first) == 0);
		}
		CHECK(check_window_size("st_console X11 large", 171, 128, 85, 64) == 0);
		Display *observer = XOpenDisplay(NULL);
		CHECK(observer != NULL);
		Window window = wait_named_window(observer, DefaultRootWindow(observer), "st_console X11 large");
		CHECK(window != None);
		XResizeWindow(observer, window, 299, 211);
		XSync(observer, False);
		CHECK(check_window_size("st_console X11 large", 299, 211, 85, 64) == 0);
		CHECK(st_console_display_select(display, second) == 0);
		XResizeWindow(observer, window, 377, 284);
		XSync(observer, False);
		CHECK(check_window_size("st_console X11 small", 377, 284, 43, 32) == 0);
		CHECK(st_console_display_select(display, first) == 0);
		CHECK(check_window_size("st_console X11 large", 299, 211, 85, 64) == 0);
		CHECK(st_console_display_select(display, second) == 0);
		CHECK(check_window_size("st_console X11 small", 377, 284, 43, 32) == 0);
		XCloseDisplay(observer);
		st_console_destroy(second);
		st_console_destroy(first);
		st_console_display_destroy(display);
	}
	CHECK(check_sommelier_selection() == 0);
	return 0;
}
