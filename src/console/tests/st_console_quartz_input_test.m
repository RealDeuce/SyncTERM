/* Quartz input and painting tests without creating an application or a window. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */

#include "console_internal.h"

static struct st_console_event captured;
static unsigned                captured_count;
static bool                    capture_key(st_console_display_t *, const struct st_console_event *);

/* Compile the actual helper, redirecting its publisher. Rename the backend's
 * external entry points and Objective-C classes to coexist with st_console. */
#define st_console_display_post_key_event capture_key
#define st_console_quartz_init            test_quartz_init
#define st_console_quartz_pump            test_quartz_pump
#define st_console_quartz_run_application test_quartz_run_application
#define STConsoleQuartzView               STConsoleQuartzInputTestView
#define STConsoleQuartzDelegate           STConsoleQuartzInputTestDelegate
#define STConsoleQuartzCommandReceiver    STConsoleQuartzInputTestCommandReceiver
#include "../console_quartz.m"
#undef STConsoleQuartzCommandReceiver
#undef STConsoleQuartzDelegate
#undef STConsoleQuartzView
#undef st_console_quartz_run_application
#undef st_console_quartz_pump
#undef st_console_quartz_init
#undef st_console_display_post_key_event

#include <stdio.h>

#define CHECK(expression)                                                                \
	do {                                                                             \
		if (!(expression)) {                                                     \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                        \
		}                                                                        \
	} while (false)

static bool
capture_key(st_console_display_t *display, const struct st_console_event *event)
{
	(void)display;
	captured = *event;
	++captured_count;
	return true;
}

static int
test_background_paint(void)
{
	CGColorSpaceRef colour_space = CGColorSpaceCreateDeviceRGB();
	CHECK(colour_space != NULL);
	CGContextRef context = CGBitmapContextCreate(NULL, 8, 8, 8, 32, colour_space,
	    kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colour_space);
	CHECK(context != NULL);
	const uint8_t *pixels      = CGBitmapContextGetData(context);
	const CGRect   bounds      = CGRectMake(0, 0, 8, 8);
	const CGRect   damage      = CGRectMake(1, 1, 6, 6);
	const CGRect   destination = CGRectMake(2, 2, 4, 4);

	CGContextSetRGBFillColor(context, 1, 1, 1, 1);
	CGContextFillRect(context, bounds);
	paint_background(context, damage, destination);
	for (size_t y = 0; y < 8; ++y)
		for (size_t x = 0; x < 8; ++x) {
			bool margin = x >= 1 && x < 7 && y >= 1 && y < 7 && !(x >= 2 && x < 6 && y >= 2 && y < 6);
			CHECK(pixels[(y * 8 + x) * 4] == (margin ? 0 : 255));
		}
	CGContextRelease(context);
	return 0;
}

static int
test_bitmap_paint_completion(void)
{
	const struct st_console_display_config display = {.backend = ST_CONSOLE_BACKEND_HEADLESS};
	const struct st_console_config         config  = {
	    .columns      = 2,
	    .rows         = 2,
	    .cell_width   = 1,
	    .cell_height  = 1,
	};
	struct quartz_state state   = {0};
	st_console_t       *console = NULL;
	CHECK(st_console_create(&console, &display, &config) == 0);
	state.console_display = console->display;
	CHECK(st_console_bitmap_presenter_create(&state.presenter, console) == 0);
	state.view = [[STConsoleQuartzInputTestView alloc] initWithFrame:NSMakeRect(0, 0, 2, 2)];
	CHECK(state.view != nil);
	state.view->consoleState = &state;
	CHECK(render(&state, console, true) == 0 && state.console_display->frame_pending);

	CGColorSpaceRef space   = CGColorSpaceCreateDeviceRGB();
	CGContextRef    context = CGBitmapContextCreate(NULL, 2, 2, 8, 8, space,
	    kCGBitmapByteOrder32Big | kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	CHECK(context != NULL);
	[NSGraphicsContext saveGraphicsState];
	NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
	[state.view drawRect:state.view.bounds];
	[NSGraphicsContext restoreGraphicsState];
	CHECK(!state.console_display->frame_pending);
	CGContextRelease(context);
	[state.view release];
	free(state.pixels);
	st_console_bitmap_presenter_destroy(state.presenter);
	st_console_destroy(console);
	return 0;
}

static NSEvent *
key_event(NSEventType type, unsigned short key, NSEventModifierFlags modifiers, BOOL repeat)
{
	return [NSEvent keyEventWithType:type
				location:NSZeroPoint
			   modifierFlags:modifiers
			       timestamp:0
			    windowNumber:0
				 context:nil
			      characters:@""
	     charactersIgnoringModifiers:@""
			       isARepeat:repeat
				 keyCode:key];
}

int
main(void)
{
	@autoreleasepool {
		CHECK(test_background_paint() == 0);
		struct quartz_state cursor_state = {
		    .frame = {.source_width = 640, .source_height = 400, .destination = {0, 0, 960, 720}}
                };
		CHECK(update_busy_cursor(&cursor_state, ST_CONSOLE_POINTER_WAIT) == 0);
		CHECK(
		    cursor_state.wait_cursor.image.size.width == 24 && cursor_state.wait_cursor.hotSpot.x == 10.5);
		cursor_state.frame.destination = (struct st_console_rect) {0, 0, 1280, 960};
		CHECK(update_busy_cursor(&cursor_state, ST_CONSOLE_POINTER_WAIT) == 0);
		CHECK(cursor_state.wait_cursor.image.size.width == 32 && cursor_state.wait_cursor.hotSpot.x == 14);
		[cursor_state.wait_cursor release];
		CHECK(test_bitmap_paint_completion() == 0);
		struct quartz_state state = {0};
		/* Ticket 298: right Shift (keyCode 60) arrives as FlagsChanged.
		 * Querying isARepeat on this real NSEvent raises an AppKit exception. */
		NSEvent *event = key_event(NSEventTypeFlagsChanged, kVK_RightShift, NSEventModifierFlagShift, NO);
		CHECK(event != nil && event.type == NSEventTypeFlagsChanged);
		CHECK(post_physical(&state, event, true));
		CHECK(captured_count == 1 && captured.type == ST_CONSOLE_EVENT_PHYSICAL_KEY);
		CHECK(captured.data.physical_key.evdev == 54
		      && captured.data.physical_key.modifiers == ST_CONSOLE_MODIFIER_SHIFT
		      && captured.data.physical_key.pressed && !captured.data.physical_key.repeat);
		event = key_event(NSEventTypeFlagsChanged, kVK_RightShift, 0, NO);
		CHECK(event != nil && post_physical(&state, event, false));
		CHECK(captured_count == 2 && !captured.data.physical_key.pressed
		      && !captured.data.physical_key.repeat && captured.data.physical_key.modifiers == 0);
		for (unsigned repeat = 0; repeat < 2; ++repeat) {
			event = key_event(NSEventTypeKeyDown, kVK_ANSI_A, NSEventModifierFlagControl,
			    repeat ? YES : NO);
			CHECK(event != nil && post_physical(&state, event, true));
			CHECK(captured.data.physical_key.evdev == 30
			      && captured.data.physical_key.modifiers == ST_CONSOLE_MODIFIER_CONTROL
			      && captured.data.physical_key.pressed
			      && captured.data.physical_key.repeat == (repeat != 0));
		}
		event = key_event(NSEventTypeKeyUp, kVK_ANSI_A, 0, NO);
		CHECK(event != nil && post_physical(&state, event, false));
		CHECK(captured_count == 5 && !captured.data.physical_key.pressed
		      && !captured.data.physical_key.repeat);
	}
	return 0;
}
