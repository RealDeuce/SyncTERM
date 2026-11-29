/* DOS text and history belong to one synchronous guest run. */
#ifndef ST_DOS_TEXT_H_
#define ST_DOS_TEXT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <libdosbox/libdosbox.h>

#include "array_list.h"
#include "st_console.h"

struct dos_text {
	st_console_display_t    *display;
	st_console_t            *guest, *viewer;
	libdosbox_text_cell     *live;
	uint16_t                 columns, rows, codepage;
	array_list_t             history;
	size_t                   limit, oldest, top;
	uint32_t                 view_columns, view_rows;
	uint32_t                 pixel_width, pixel_height;
	struct dos_display_cell *page;
	size_t                   anchor, end;
	bool                     visible, selecting, rectangular, transient;
	uint16_t                 font;
	int                      error;
};

void dos_screen_changed(void *, uint16_t, uint16_t, uint16_t, const libdosbox_text_cell *);
void dos_line_scrolled(void *, uint16_t, uint16_t, const libdosbox_text_cell *);
int  dos_text_open(struct dos_text *, bool transient);
int  dos_text_cancel_selection(struct dos_text *);
int  dos_text_close(struct dos_text *);
int  dos_text_key(struct dos_text *, unsigned key);
int  dos_text_mouse(struct dos_text *, unsigned x, unsigned y, bool left, bool rectangular);
void dos_text_dispose(struct dos_text *);
#endif
