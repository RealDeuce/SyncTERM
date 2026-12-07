/* Retained scrollback rows and detached connection history. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_SESSION_HISTORY_H_
#define ST_SESSION_HISTORY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "st_console.h"
#include "st_screen_mode.h"

typedef struct st_session_history st_session_history_t;

/* Rows retain their capture geometry, semantic cells and optional native bitmap. */
struct st_history_geometry {
	uint32_t columns, cell_width, cell_height;
};

struct st_history_row {
	struct st_history_geometry geometry;
	struct st_console_text_row_layout layout;
	struct st_console_cell    *cells;
	struct st_pixel_buffer    *pixels;
	bool                       graphics;
};

void st_history_row_clear(struct st_history_row *);
void st_history_rows_free(struct st_history_row *, size_t);
int  st_history_row_clone(struct st_history_row *, const struct st_history_row *);

/* Capture a row only when its cells contain pixel graphics. Pixel colours
 * are frozen as RGB in both captured planes.
 * A text-only row returns NULL. All outputs are unchanged on failure. */
int  st_history_capture_pixels(struct st_pixel_buffer **result, st_console_t *console,
    const struct st_console_cell *cells, uint32_t columns, const struct st_console_rect *pixels);
/* Capture native scanlines for a scroll that cuts through a cell row. */
int  st_history_capture_strip(struct st_pixel_buffer **result, st_console_t *, const struct st_console_rect *);
void st_history_free_pixels(struct st_pixel_buffer **pixels, size_t lines);
/* Regrid a row by nearest-neighbour sampling within its original columns;
 * added columns are black. Source is borrowed; result is owned. */
int st_history_resize_pixels(struct st_pixel_buffer **result, const struct st_pixel_buffer *source,
    uint32_t source_columns, uint32_t columns, uint32_t cell_width, uint32_t cell_height);

int    st_session_history_create(st_session_history_t **result, size_t line_capacity);
void   st_session_history_destroy(st_session_history_t *history);
int    st_session_history_set_capacity(st_session_history_t *history, size_t line_capacity);
size_t st_session_history_capacity(st_session_history_t *history);

/* Copies the newest cells when count exceeds capacity. On success, takes
 * the optional owned pixels array and its per-line buffers (including any
 * discarded prefix). On failure all inputs remain owned by the caller. */
int  st_session_history_publish(st_session_history_t *history, const struct st_console_cell *cells, uint32_t width,
    size_t lines, enum st_screen_mode mode, bool has_status, struct st_pixel_buffer **pixels);
/* On success takes ownership of the row array and its contents. */
int  st_session_history_publish_rows(st_session_history_t *, struct st_history_row *, size_t,
     struct st_history_geometry display, enum st_screen_mode, bool has_status);
int  st_session_history_row(st_session_history_t *, size_t, struct st_history_geometry *, struct st_history_row *);
int  st_session_history_mark(st_session_history_t *, int (*mark)(void *, uint16_t), void *);
/* Both histories are exclusively owned by the application during handoff. */
int  st_session_history_move(st_session_history_t *destination, st_console_t *target_console,
    st_session_history_t *source, st_console_t *source_console);
void st_session_history_clear(st_session_history_t *history);

/* The caller owns *cells and frees it with free(). */
int st_session_history_copy(st_session_history_t *history, struct st_console_cell **cells, uint32_t *width,
    size_t *lines, enum st_screen_mode *mode, bool *has_status);
int st_session_history_info(st_session_history_t *history, uint32_t *width, size_t *lines,
    enum st_screen_mode *mode, bool *has_status);
/* Clones only the requested row's optional pixels. Output unchanged on error. */
int st_session_history_copy_pixels(st_session_history_t *history, size_t row, struct st_pixel_buffer **result);

#endif
