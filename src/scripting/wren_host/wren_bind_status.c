/* Connected-session Wren status surface and render callback. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_term.h"
#include "wren_host_internal.h"

static void
status_handle_get(WrenVM *vm, WrenHandle *handle)
{
	if (handle == NULL)
		wrenSetSlotNull(vm, 0);
	else
		wrenSetSlotHandle(vm, 0, handle);
}

static void
status_handle_set(WrenVM *vm, WrenHandle **destination)
{
	WrenHandle *next = NULL;

	if (wrenGetSlotType(vm, 1) != WREN_TYPE_NULL) {
		next = wrenGetSlotHandle(vm, 1);
		if (next == NULL) {
			st_wren_abort(vm, "Status: out of memory");
			return;
		}
	}
	if (*destination != NULL)
		wrenReleaseHandle(vm, *destination);
	*destination = next;
	if (next == NULL)
		wrenSetSlotNull(vm, 0);
	else
		wrenSetSlotHandle(vm, 0, next);
}

static void
fn_status_callable(WrenVM *vm)
{
	status_handle_get(vm, st_wren_context_from_vm(vm)->status_callable);
}

static void
fn_status_callable_set(WrenVM *vm)
{
	status_handle_set(vm, &st_wren_context_from_vm(vm)->status_callable);
}

static void
fn_status_details(WrenVM *vm)
{
	status_handle_get(vm, st_wren_context_from_vm(vm)->status_details);
}

static void
fn_status_details_set(WrenVM *vm)
{
	status_handle_set(vm, &st_wren_context_from_vm(vm)->status_details);
}

static void
fn_status_other_changed(WrenVM *vm)
{
	struct st_wren_host *host = st_wren_host_from_vm(vm);
	wrenSetSlotBool(vm, 0, host->config.other_changed && host->config.other_changed());
}

static void
fn_status_enabled(WrenVM *vm)
{
	struct st_wren_context *context = st_wren_context_from_vm(vm);
	/* The terminal can give the row to the remote between local repaints. */
	wrenSetSlotBool(vm, 0, context->status_enabled
	    && (context->session == NULL || st_term_session_status_visible(context->session)));
}

static void
fn_status_hover_uri(WrenVM *vm)
{
	char *uri = st_wren_hover_uri(st_wren_context_from_vm(vm));
	if (uri == NULL)
		wrenSetSlotNull(vm, 0);
	else
		wrenSetSlotString(vm, 0, uri);
	free(uri);
}

WrenForeignMethodFn
st_wren_status_bind_method(const char *class_name, bool is_static, const char *signature)
{
	if (!is_static || strcmp(class_name, "Status") != 0)
		return NULL;
	if (strcmp(signature, "otherSessionChanged") == 0)
		return fn_status_other_changed;
	if (strcmp(signature, "callable") == 0)
		return fn_status_callable;
	if (strcmp(signature, "callable=(_)") == 0)
		return fn_status_callable_set;
	if (strcmp(signature, "details") == 0)
		return fn_status_details;
	if (strcmp(signature, "details=(_)") == 0)
		return fn_status_details_set;
	if (strcmp(signature, "hoverUri") == 0)
		return fn_status_hover_uri;
	if (strcmp(signature, "enabled") == 0)
		return fn_status_enabled;
	return NULL;
}

static int
blank_status_cell(struct st_wren_context *context, bool rip3, struct st_console_cell *blank)
{
	uint16_t              font;
	uint8_t               columns;
	enum st_codepage      codepage;

	if (rip3) {
		if (!st_cterm_font_info(context->cterm, 0, &font, &codepage))
			return IO_ERROR_NOT_FOUND;
	}
	else if (!st_wren_font_identifier(context, 0, &font))
		return IO_ERROR_NOT_FOUND;
	*blank = (struct st_console_cell) {
	    .foreground = ST_CONSOLE_COLOR_RGB_VALUE(255, 255, 84),
	    .background = ST_CONSOLE_COLOR_RGB_VALUE(0, 0, 168),
	    .font       = font,
	    .glyph_font = font,
	};
	return st_console_font_lookup(context->console, font, ' ', &blank->glyph_font, &blank->glyph, &columns);
}

int
st_wren_status_render(WrenVM *vm, bool enabled)
{
	struct st_wren_context       *context = st_wren_context_from_vm(vm);
	struct st_console_cell        blank;
	struct st_console_rect        row;
	const struct st_console_cell *cells;
	struct st_console_config      screen;
	struct st_cterm_state         state;
	int                           status;

	context->status_enabled = enabled;
	if (!enabled)
		return 0;
	status = st_console_get_config(context->console, &screen);
	if (status != 0 || screen.columns == 0 || screen.rows == 0)
		return status == 0 ? IO_ERROR_OUT_OF_RANGE : status;
	bool terminal = context->cterm && st_cterm_state(context->cterm, &state) == 0;
	bool proterm_row = terminal && state.emulation == ST_CTERM_PROTERM
	    && screen.columns == 80 && screen.cell_width == 7 && screen.cell_height == 8;
	if (proterm_row) {
		uint32_t caps;
		status = st_console_capabilities(context->console, &caps);
		if (status != 0)
			return status;
		proterm_row = (caps & ST_CONSOLE_CAP_PIXELS) != 0;
	}
	uint32_t width = proterm_row ? 70 : screen.columns;
	status = blank_status_cell(context, terminal && state.graphics_mode == ST_CTERM_GRAPHICS_RIP_3, &blank);
	if (status != 0)
		return status;
	if (context->status_surface == NULL || context->status_surface_width != width) {
		struct st_console_cell *owned = calloc(width, sizeof(*owned));

		if (owned == NULL)
			return IO_ERROR_OUT_OF_MEMORY;
		st_wren_push_surface_take(vm, owned, width, 1);
		if (wrenGetSlotType(vm, 0) != WREN_TYPE_FOREIGN)
			return IO_ERROR_OUT_OF_MEMORY;
		WrenHandle *surface = wrenGetSlotHandle(vm, 0);

		if (surface == NULL)
			return IO_ERROR_OUT_OF_MEMORY;
		if (context->status_surface != NULL)
			wrenReleaseHandle(vm, context->status_surface);
		context->status_surface       = surface;
		context->status_surface_width = width;
	}
	wrenEnsureSlots(vm, 2);
	wrenSetSlotHandle(vm, 1, context->status_surface);
	if (!st_wren_surface_reset(vm, 1, &blank, width, 1))
		return IO_ERROR_INVALID_FORMAT;
	if (context->status_callable != NULL) {
		if (context->status_call == NULL) {
			context->status_call = wrenMakeCallHandle(vm, "call(_)");
			if (context->status_call == NULL)
				return IO_ERROR_OUT_OF_MEMORY;
		}
		wrenSetSlotHandle(vm, 0, context->status_callable);
		if (wrenCall(vm, context->status_call) != WREN_RESULT_SUCCESS) {
			wrenSetSlotHandle(vm, 1, context->status_surface);
			(void)st_wren_surface_reset(vm, 1, &blank, width, 1);
		}
	}
	wrenSetSlotHandle(vm, 1, context->status_surface);
	cells = st_wren_surface_cells(vm, 1, width, 1);
	if (cells == NULL)
		return IO_ERROR_INVALID_FORMAT;
	if (st_term_session_has_status_overlay(context->session))
		return st_console_write_status_row(context->console, cells, width);
	/* Seventy CP437 cells occupy the same scanlines as eighty Apple cells.
	 * Draw only the reserved row so the session grid and cursor stay native. */
	if (proterm_row) {
		struct st_pixel_buffer *pixels;
		status = st_console_render_text_row(context->console, cells, width, 8, 8,
		    &(struct st_console_text_row_layout){0}, &pixels);
		if (status != 0)
			return status;
		status = st_console_restore_pixel_region(context->console, pixels, 0, (screen.rows - 1) * 8);
		st_pixel_buffer_destroy(pixels);
		return status;
	}
	row = (struct st_console_rect) {0, screen.rows - 1, width, 1};
	return st_console_write_cells(context->console, &row, cells, width);
}

void
st_wren_status_dispose(WrenVM *vm)
{
	struct st_wren_context *context   = st_wren_context_from_vm(vm);
	WrenHandle            **handles[] = {
	    &context->status_callable,
	    &context->status_details,
	    &context->status_surface,
	    &context->status_call,
	};

	for (size_t i = 0; i < sizeof(handles) / sizeof(handles[0]); ++i) {
		if (*handles[i] != NULL) {
			wrenReleaseHandle(vm, *handles[i]);
			*handles[i] = NULL;
		}
	}
}
