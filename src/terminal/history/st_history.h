/* Retained scrollback rows and native pixel captures. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_HISTORY_H_
#define ST_HISTORY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "st_console.h"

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

#endif
