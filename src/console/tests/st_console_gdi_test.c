/* Windows GDI backend integration tests. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "console_gdi_paint.h"
#include "io_error.h"
#include "st_console.h"

#define CHECK(expression)                                                                                \
	do {                                                                                             \
		if (!(expression)) {                                                                     \
			fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                                        \
		}                                                                                        \
	} while (0)

static int
check_background_paint(void)
{
	static const struct {
		RECT damage;
		RECT destination;
	} cases[] = {
	    {{0, 0, 8, 8}, {2, 2, 6, 7}}, /* Margins after a layout change. */
	    {{2, 3, 5, 5}, {2, 2, 6, 7}}, /* Damage inside the frame. */
	    {{4, 5, 8, 8}, {2, 2, 6, 7}}, /* Damage straddling the frame edge. */
	    {{0, 1, 2, 5}, {2, 2, 6, 7}}, /* Damage wholly in a margin. */
	    {{1, 2, 7, 6}, {0, 0, 0, 0}}, /* Startup without a frame. */
	};

	const RECT bounds = {0, 0, 8, 8};
	HDC        device = CreateCompatibleDC(NULL);
	HBITMAP    bitmap = CreateBitmap(8, 8, 1, 1, NULL);
	HGDIOBJ    previous;

	CHECK(device != NULL && bitmap != NULL);
	previous = SelectObject(device, bitmap);
	CHECK(previous != NULL);
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		CHECK(FillRect(device, &bounds, (HBRUSH)GetStockObject(WHITE_BRUSH)));
		st_console_gdi_paint_background(device, &cases[i].damage, &cases[i].destination);
		for (int y = 0; y < bounds.bottom; ++y) {
			for (int x = 0; x < bounds.right; ++x) {
				POINT point = {x, y};
				bool  black =
				    PtInRect(&cases[i].damage, point) && !PtInRect(&cases[i].destination, point);
				CHECK(GetPixel(device, x, y) == (black ? RGB(0, 0, 0) : RGB(255, 255, 255)));
			}
		}
	}
	CHECK(SelectObject(device, previous) == bitmap);
	CHECK(DeleteObject(bitmap));
	CHECK(DeleteDC(device));
	return 0;
}

static int
check_client_size(const wchar_t *title, LONG width, LONG height)
{
	HWND window = FindWindowW(NULL, title);
	RECT rectangle;

	CHECK(window != NULL);
	CHECK(GetClientRect(window, &rectangle));
	if (rectangle.right != width || rectangle.bottom != height)
		fprintf(stderr, "client size: %ldx%ld, expected %ldx%ld\n", (long)rectangle.right,
		    (long)rectangle.bottom, (long)width, (long)height);
	CHECK(rectangle.right == width && rectangle.bottom == height);
	return 0;
}

static int
check_drag_sizing(HWND window)
{
	/* Outer rectangle deltas for a window starting with an 800x600 client.
	 * The minimum client is 640x480 and the configured aspect is 4:3. */
	static const struct {
		WPARAM edge;
		RECT   drag;
		RECT   expected;
	} cases[] = {
	    {WMSZ_BOTTOMRIGHT, {0, 0, 80, 0},    {0, 0, 80, 60}},
	    {WMSZ_BOTTOMRIGHT, {0, 0, 0, 60},    {0, 0, 80, 60}},
	    {WMSZ_BOTTOMRIGHT, {0, 0, -40, -30}, {0, 0, -40, -30}},
	    {WMSZ_BOTTOMRIGHT, {0, 0, -200, 0},  {0, 0, -160, -120}},
	    {WMSZ_TOPLEFT,     {-80, 0, 0, 0},   {-80, -60, 0, 0}},
	    {WMSZ_RIGHT,       {0, 0, 80, 0},    {0, 0, 80, 60}},
	    {WMSZ_BOTTOM,      {0, 0, 0, 60},    {0, 0, 80, 60}},
	};
	RECT original;

	CHECK(window != NULL && GetWindowRect(window, &original));
	SendMessageW(window, WM_ENTERSIZEMOVE, 0, 0);
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		RECT proposed = {original.left + cases[i].drag.left, original.top + cases[i].drag.top,
		    original.right + cases[i].drag.right, original.bottom + cases[i].drag.bottom};
		RECT expected = {original.left + cases[i].expected.left, original.top + cases[i].expected.top,
		    original.right + cases[i].expected.right, original.bottom + cases[i].expected.bottom};

		CHECK(SendMessageW(window, WM_SIZING, cases[i].edge, (LPARAM)&proposed) == TRUE);
		CHECK(EqualRect(&proposed, &expected));
	}
	SendMessageW(window, WM_EXITSIZEMOVE, 0, 0);
	return 0;
}

static int
post_key(HWND window, UINT virtual_key, bool pressed)
{
	LPARAM detail = (LPARAM)(MapVirtualKeyW(virtual_key, MAPVK_VK_TO_VSC) << 16);

	if (!pressed)
		detail |= (LPARAM)3 << 30;
	return PostMessageW(window, pressed ? WM_KEYDOWN : WM_KEYUP, virtual_key, detail) ? 0 : 1;
}

static WNDPROC input_proc;
static LONG    menu_commands;

static LRESULT CALLBACK
observe_menu_commands(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	/* Stop the menu request before Windows can beep or enter a modal menu loop. */
	if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_KEYMENU) {
		InterlockedIncrement(&menu_commands);
		return 0;
	}
	return CallWindowProcW(input_proc, window, message, wparam, lparam);
}

static int
check_system_characters(st_console_t *console, HWND window)
{
	const LPARAM            alt = MAKELPARAM(1, KF_ALTDOWN);
	struct st_console_event event;
	unsigned int            text = 0;
	LONG                    shortcut_menus;
	LONG                    space_menus;

	CHECK(window != NULL);
	CHECK(st_console_events_clear(console) == 0);
	input_proc = (WNDPROC)GetWindowLongPtrW(window, GWLP_WNDPROC);
	CHECK(input_proc != NULL);
	CHECK(SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)observe_menu_commands) != 0);
	SendMessageW(window, WM_SYSCHAR, 'z', alt);
	shortcut_menus = InterlockedExchange(&menu_commands, 0);
	SendMessageW(window, WM_SYSCHAR, ' ', alt);
	space_menus = InterlockedExchange(&menu_commands, 0);
	CHECK(SetWindowLongPtrW(window, GWLP_WNDPROC, (LONG_PTR)input_proc) != 0);
	CHECK(shortcut_menus == 0);
	CHECK(space_menus == 1);

	SendMessageW(window, WM_CHAR, 'z', 1);
	while (st_console_event_try(console, &event) == 0) {
		if (event.type == ST_CONSOLE_EVENT_TEXT) {
			CHECK(event.data.text.codepoint == 'z');
			++text;
		}
	}
	CHECK(text == 1);
	return 0;
}

static int
check_escape_event(st_console_t *console)
{
	static const wchar_t    title[] = L"st_console GDI input test";
	struct st_console_event event;
	struct timespec         deadline;
	HWND                    window;
	unsigned int            escape_keys = 0;
	unsigned int            escape_text = 0;
	bool                    marker      = false;

	CHECK(st_console_set_title(console, "st_console GDI input test") == 0);
	window = FindWindowW(NULL, title);
	CHECK(window != NULL);
	CHECK(st_console_events_clear(console) == 0);
	CHECK(post_key(window, VK_ESCAPE, true) == 0);
	CHECK(post_key(window, VK_ESCAPE, false) == 0);
	CHECK(post_key(window, VK_F1, true) == 0);
	CHECK(post_key(window, VK_F1, false) == 0);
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
	return 0;
}

int
main(void)
{
	const struct st_console_display_config config_display = {
	    .backend = ST_CONSOLE_BACKEND_GDI,
	};
	const struct st_console_config config = {
	    .columns       = 80,
	    .rows          = 25,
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
	st_console_display_t            *first_display  = NULL;
	uint32_t                         width;
	uint32_t                         height;
	double                           scaling;
	int                              status;

	CHECK(check_background_paint() == 0);
	status = st_console_display_create(&first_display, &config_display);
	if (status == 0)
		status = st_console_create_on_display(&first, first_display, &config);

	if (status == IO_ERROR_NOT_FOUND || status == IO_ERROR_NOT_SUPPORTED)
		return 77;
	CHECK(status == 0);
	CHECK(st_console_display_get_scaling(first_display, &scaling) == 0);
	CHECK(scaling == 1.0);
	scaled_display.initial_scaling = 1.25;
	CHECK(st_console_create(&second, &scaled_display, &scaled) == 0);
	CHECK(st_console_set_title(first, "st_console GDI one") == 0);
	CHECK(st_console_set_title(second, "st_console GDI two") == 0);
	CHECK(check_client_size(L"st_console GDI one", 640, 480) == 0);
	CHECK(check_client_size(L"st_console GDI two", 800, 600) == 0);
	CHECK(check_system_characters(first, FindWindowW(NULL, L"st_console GDI one")) == 0);
	CHECK(check_drag_sizing(FindWindowW(NULL, L"st_console GDI two")) == 0);
	CHECK(st_console_set_pointer_visible(first, false) == 0);
	CHECK(st_console_set_pointer_visible(first, true) == 0);
	CHECK(st_console_set_pointer_shape(first, ST_CONSOLE_POINTER_TEXT) == 0);
	CHECK(st_console_set_pointer_shape(first, ST_CONSOLE_POINTER_LINK) == 0);
	for (unsigned shape = ST_CONSOLE_POINTER_WATCH; shape < ST_CONSOLE_POINTER_COUNT; shape++)
		CHECK(st_console_set_pointer_shape(first, (enum st_console_pointer_shape)shape) == 0);
	CHECK(st_console_set_pointer_shape(first, ST_CONSOLE_POINTER_DEFAULT) == 0);
	CHECK(st_console_set_pixel(first, 4, 5, ST_CONSOLE_COLOR_RGB_VALUE(0x12, 0x34, 0x56)) == 0);
	CHECK(st_console_present(first) == 0);
	CHECK(st_console_present(second) == 0);
	CHECK(check_escape_event(first) == 0);
	CHECK(st_console_resize(first, 90, 25) == 0);
	CHECK(st_console_pixel_size(first, &width, &height) == 0);
	CHECK(width == 720 && height == 400);
	CHECK(check_client_size(L"st_console GDI input test", 720, 540) == 0);
	CHECK(st_console_set_fullscreen(first, true) == 0);
	CHECK(st_console_set_fullscreen(first, false) == 0);
	CHECK(check_client_size(L"st_console GDI input test", 720, 540) == 0);
	st_console_destroy(second);
	st_console_destroy(first);
	st_console_display_destroy(first_display);
	return 0;
}
