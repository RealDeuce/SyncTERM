#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_builtin_fonts.h"
#include "st_codepage.h"
#include "st_dos_text.h"
#include "st_unicode_fonts.h"
#include "st_utf8.h"

struct dos_line {
	uint16_t            columns, codepage;
	libdosbox_text_cell cells[];
};

struct dos_display_cell {
	uint32_t               scalar;
	struct st_console_cell cell;
};

void
dos_screen_changed(void *context, uint16_t columns, uint16_t rows, uint16_t cp, const libdosbox_text_cell *cells)
{
	struct dos_text *t = context;
	if (!cells || !columns || !rows) {
		free(t->live);
		t->live    = NULL;
		t->columns = t->rows = 0;
		return;
	}
	size_t count = (size_t)columns * rows;
	if (count > SIZE_MAX / sizeof(*cells)) {
		t->error = IO_ERROR_OUT_OF_RANGE;
		return;
	}
	if (columns != t->columns || rows != t->rows) {
		libdosbox_text_cell *live = realloc(t->live, count * sizeof(*cells));
		if (!live) {
			t->error = IO_ERROR_OUT_OF_MEMORY;
			return;
		}
		t->live = live;
	}
	memcpy(t->live, cells, count * sizeof(*cells));
	t->columns  = columns;
	t->rows     = rows;
	t->codepage = cp;
}

void
dos_line_scrolled(void *context, uint16_t cols, uint16_t cp, const libdosbox_text_cell *cells)
{
	struct dos_text *t = context;
	if (!t->limit || t->error)
		return;
	struct dos_line *line = malloc(sizeof(*line) + cols * sizeof(*cells));
	if (!line) {
		t->error = IO_ERROR_OUT_OF_MEMORY;
		return;
	}
	line->columns  = cols;
	line->codepage = cp;
	memcpy(line->cells, cells, cols * sizeof(*cells));
	if (array_list_count(t->history) == t->limit) {
		free(t->history[t->oldest]);
		t->history[t->oldest] = line;
		t->oldest             = (t->oldest + 1) % t->limit;
		if (t->top)
			--t->top;
	}
	else if (!array_list_append(&t->history, line)) {
		free(line);
		t->error = IO_ERROR_OUT_OF_MEMORY;
	}
}

static uint32_t
decode(uint16_t cp, uint8_t byte)
{
	if (!byte)
		return ' ';
	if (byte < 128)
		return st_codepage_to_unicode(ST_CODEPAGE_CP437, byte, byte < 32 || byte == 127);
	switch (cp) {
		case 0:
		case 437:
			return st_codepage_to_unicode(ST_CODEPAGE_CP437, byte, false);
		case 850:
			return st_codepage_to_unicode(ST_CODEPAGE_CP850, byte, false);
		case 865:
			return st_codepage_to_unicode(ST_CODEPAGE_CP865, byte, false);
		case 1131:
			return st_codepage_to_unicode(ST_CODEPAGE_CP1131, byte, false);
		case 1251:
			return st_codepage_to_unicode(ST_CODEPAGE_CP1251, byte, false);
		default:
			return 0xfffd;
	}
}

/* Inclusive endpoints from the drag become a half-open span on each row. */
static bool
selection_span(const struct dos_text *t, unsigned y, unsigned *left, unsigned *right)
{
	size_t   first = t->anchor < t->end ? t->anchor : t->end;
	size_t   last  = t->anchor < t->end ? t->end : t->anchor;
	unsigned width = t->view_columns;
	if (y < first / width || y > last / width)
		return false;
	unsigned a = (unsigned)(first % width), b = (unsigned)(last % width);
	if (t->rectangular) {
		*left  = a < b ? a : b;
		*right = (a < b ? b : a) + 1;
	}
	else {
		*left  = y == first / width ? a : 0;
		*right = y == last / width ? b + 1 : width;
	}
	return true;
}

static int
paint_page(struct dos_text *t)
{
	struct st_console_cell *row = malloc(t->view_columns * sizeof(*row));
	if (!row)
		return IO_ERROR_OUT_OF_MEMORY;
	int status = st_console_begin_update(t->viewer);
	if (!status) {
		for (unsigned y = 0; y < t->view_rows && !status; ++y) {
			unsigned left = 0, right = 0;
			if (t->selecting)
				selection_span(t, y, &left, &right);
			for (unsigned x = 0; x < t->view_columns; ++x) {
				size_t pos = (size_t)y * t->view_columns + x;
				row[x]     = t->page[pos].cell;
				if (x >= left && x < right) {
					row[x].background = 1;
					row[x].foreground = 15;
				}
			}
			struct st_console_rect dest = {0, y, t->view_columns, 1};
			status = st_console_write_cells(t->viewer, &dest, row, t->view_columns);
		}
		int end = st_console_end_update(t->viewer);
		if (!status)
			status = end;
	}
	free(row);
	return status ? status : st_console_present(t->viewer);
}

static size_t
last_top(const struct dos_text *t)
{
	size_t lines = array_list_count(t->history) + t->rows;
	return lines > t->view_rows ? lines - t->view_rows : 0;
}

static int
load_page(struct dos_text *t)
{
	size_t history = array_list_count(t->history);
	for (unsigned y = 0; y < t->view_rows; ++y) {
		size_t                     n    = t->top + y;
		const libdosbox_text_cell *row  = NULL;
		uint16_t                   cols = 0, cp = 0;
		if (n < history) {
			const struct dos_line *line = t->history[(t->oldest + n) % history];
			row                         = line->cells;
			cols                        = line->columns;
			cp                          = line->codepage;
		}
		else if (n - history < t->rows) {
			row  = t->live + (n - history) * t->columns;
			cols = t->columns;
			cp   = t->codepage;
		}
		for (unsigned x = 0; x < t->view_columns; ++x) {
			struct dos_display_cell *d = &t->page[(size_t)y * t->view_columns + x];
			libdosbox_text_cell      c = x < cols ? row[x] : (libdosbox_text_cell) {' ', 7};
			d->cell.font               = t->font;
			d->scalar                  = decode(cp, c.character);
			if (t->transient)
				continue;
			d->cell.foreground = c.attribute & 15;
			d->cell.background = (c.attribute >> 4) & 7;
			d->cell.flags      = c.attribute & 128 ? ST_CONSOLE_CELL_BLINK : 0;
			uint8_t width;
			int     status = st_console_font_lookup(t->viewer, t->font, d->scalar, &d->cell.glyph_font,
			    &d->cell.glyph, &width);
			if (status == IO_ERROR_NOT_FOUND)
				status = st_console_font_lookup_fallback(t->viewer, t->font, 1,
				    &d->cell.glyph_font, &d->cell.glyph);
			if (status)
				return status;
		}
	}
	if (!t->transient)
		return paint_page(t);

	/* Keep the exact guest artwork (including its ninth column, palette and
	 * programmable glyphs). The guest can keep repainting its own console. */
	struct st_pixel_buffer *image  = NULL;
	struct st_console_rect  area   = {0, 0, t->pixel_width, t->pixel_height};
	int                     status = st_console_get_pixels(&image, t->guest, &area, false);
	if (!status)
		status = st_console_restore_pixel_region(t->viewer, image, 0, 0);
	st_pixel_buffer_destroy(image);
	return status;
}

int
dos_text_open(struct dos_text *t, bool transient)
{
	size_t history = array_list_count(t->history);
	if (t->visible || (!t->rows && (!history || transient)))
		return 0;
	struct st_console_config config;
	int                      status = st_console_get_config(t->guest, &config);
	if (!status)
		status = st_console_get_aspect_ratio(t->guest, &config.aspect_width, &config.aspect_height);
	if (status)
		return status;
	t->view_rows    = t->rows ? t->rows : 25;
	t->view_columns = t->columns ? t->columns : 80;
	if (!transient) {
		for (size_t i = 0; i < history; ++i) {
			struct dos_line *line = t->history[i];
			if (line->columns > t->view_columns)
				t->view_columns = line->columns;
		}
	}
	size_t count = (size_t)t->view_columns * t->view_rows;
	t->page      = calloc(count, sizeof(*t->page));
	if (!t->page)
		return IO_ERROR_OUT_OF_MEMORY;
	t->transient    = transient;
	t->top          = last_top(t);
	config.columns  = t->view_columns;
	config.rows     = t->view_rows + !transient;
	t->pixel_width  = config.pixel_width;
	t->pixel_height = config.pixel_height;
	/* VGA text normally uses either 8 or 9 dots per character clock. */
	config.cell_width  = t->columns && config.pixel_width == 9u * t->columns ? 9 : 8;
	config.cell_height = 16;
	config.video_flags =
	    config.cell_width == 9 ? ST_CONSOLE_VIDEO_EXPAND | ST_CONSOLE_VIDEO_LINE_GRAPHICS_EXPAND : 0;
	if (transient) {
		config.cell_width  = config.pixel_width / t->columns;
		config.cell_height = config.pixel_height / t->rows;
		if (!config.cell_width || !config.cell_height)
			return IO_ERROR_OUT_OF_RANGE;
	}
	else
		config.pixel_width = config.pixel_height = 0;
	config.preserve_window_size = true;
	if (t->viewer)
		status = st_console_reconfigure(t->viewer, &config);
	else {
		struct st_console_font font;
		if (!st_builtin_font_get(0, 8, 16, &font))
			return IO_ERROR_NOT_SUPPORTED;
		status = st_console_create_on_display(&t->viewer, t->display, &config);
		if (!status)
			status = st_console_register_static_font(t->viewer, &font, &t->font);
		uint16_t fallback;
		if (!status)
			status = st_console_register_static_font(t->viewer, &st_unscii_16_font, &fallback);
		if (!status)
			status = st_console_set_fallback_font(t->viewer, fallback);
	}
	if (!status)
		status = st_console_set_cursor(t->viewer, false, ST_CONSOLE_CURSOR_BLOCK);
	if (!status && !transient) {
		static const char label[] = "DOS Scrollback   PgUp/PgDn   Esc to return";
		status                    = st_console_set_position(t->viewer, 0, t->view_rows);
		if (!status)
			status = st_console_write_utf8(t->viewer, label,
			    sizeof(label) - 1 < config.columns ? sizeof(label) - 1 : config.columns - 1);
	}
	if (!status)
		status = load_page(t);
	if (!status)
		status = st_console_display_activate(t->display, t->viewer);
	t->visible = !status;
	return status;
}

int
dos_text_cancel_selection(struct dos_text *t)
{
	t->selecting = false;
	return paint_page(t);
}

int
dos_text_close(struct dos_text *t)
{
	int status = st_console_display_activate(t->display, t->guest);
	t->visible = false;
	free(t->page);
	t->page      = NULL;
	t->selecting = t->transient = false;
	return status;
}

int
dos_text_key(struct dos_text *t, unsigned key)
{
	if (key == 27)
		return dos_text_close(t);
	if (t->transient)
		return 0;
	size_t bottom = last_top(t);
	if (t->top > bottom)
		t->top = bottom;
	switch (key) {
		case ST_CONSOLE_KEY_HOME:
			t->top = 0;
			break;
		case ST_CONSOLE_KEY_END:
			t->top = bottom;
			break;
		case ST_CONSOLE_KEY_UP:
			if (t->top)
				--t->top;
			break;
		case ST_CONSOLE_KEY_DOWN:
			if (t->top < bottom)
				++t->top;
			break;
		case ST_CONSOLE_KEY_PAGE_UP:
			t->top -= t->top < t->view_rows ? t->top : t->view_rows;
			break;
		case ST_CONSOLE_KEY_PAGE_DOWN:
			t->top += bottom - t->top < t->view_rows ? bottom - t->top : t->view_rows;
			break;
		default:
			return 0;
	}
	t->selecting = false;
	return load_page(t);
}

static int
copy_page(struct dos_text *t)
{
	size_t capacity = ((size_t)t->view_columns * 4 + 1) * t->view_rows + 1;
	char  *text     = malloc(capacity);
	if (!text)
		return IO_ERROR_OUT_OF_MEMORY;
	size_t len   = 0;
	bool   first = true;
	for (unsigned y = 0; y < t->view_rows; ++y) {
		unsigned left, right;
		if (!selection_span(t, y, &left, &right))
			continue;
		if (!first)
			text[len++] = '\n';
		first       = false;
		size_t trim = len;
		for (unsigned x = left; x < right; ++x) {
			uint32_t ch = t->page[(size_t)y * t->view_columns + x].scalar;
			len += (size_t)st_utf8_encode_one(text + len, 4, ch);
			if (ch != ' ')
				trim = len;
		}
		len = trim;
	}
	text[len] = 0;
	/* A busy or unavailable host clipboard must not terminate the DOS program. */
	(void)st_console_set_clipboard_text(t->viewer, text);
	free(text);
	return 0;
}

/* Inverting the old and new spans changes only the overlay. Cell edges
 * come from the captured pixel dimensions, independent of host scaling. */
static int
invert_selection(const struct dos_text *t)
{
	for (unsigned y = 0; y < t->view_rows; ++y) {
		unsigned left, right;
		if (!selection_span(t, y, &left, &right))
			continue;
		unsigned               x0     = left * t->pixel_width / t->view_columns;
		unsigned               x1     = right * t->pixel_width / t->view_columns;
		unsigned               y0     = y * t->pixel_height / t->view_rows;
		unsigned               y1     = (y + 1) * t->pixel_height / t->view_rows;
		struct st_console_rect area   = {x0, y0, x1 - x0, y1 - y0};
		int                    status = st_console_invert_pixels(t->viewer, &area);
		if (status)
			return status;
	}
	return 0;
}

int
dos_text_mouse(struct dos_text *t, unsigned x, unsigned y, bool left, bool rectangular)
{
	if (!left && !t->selecting)
		return 0;
	if (x >= t->view_columns)
		x = t->view_columns - 1;
	if (y >= t->view_rows)
		y = t->view_rows - 1;
	size_t end = (size_t)y * t->view_columns + x;
	if (!left) {
		t->end       = end;
		t->selecting = false;
		int status   = copy_page(t);
		if (status)
			return status;
		return t->transient ? dos_text_close(t) : paint_page(t);
	}
	if (t->selecting && t->end == end)
		return 0;
	bool redraw = t->selecting;
	if (!redraw) {
		t->anchor      = end;
		t->rectangular = rectangular;
		t->selecting   = true;
	}
	if (t->transient) {
		int status = st_console_begin_update(t->viewer);
		if (status)
			return status;
		if (redraw)
			status = invert_selection(t);
		t->end = end;
		if (!status)
			status = invert_selection(t);
		int finished = st_console_end_update(t->viewer);
		return status ? status : finished;
	}
	t->end = end;
	return paint_page(t);
}

void
dos_text_dispose(struct dos_text *t)
{
	st_console_destroy(t->viewer);
	free(t->page);
	free(t->live);
	for (size_t i = 0; i < array_list_count(t->history); ++i)
		free(t->history[i]);
	array_list_free(&t->history);
}
