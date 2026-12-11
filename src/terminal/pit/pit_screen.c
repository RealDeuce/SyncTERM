/* The PIT! native four-page EGA graphics interpreter.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include "io_error.h"
#include "pit_screen.h"

static const struct pit_data empty = {NULL, 0};

static struct pit_data
slice(struct pit_data d, size_t offset, size_t size)
{
	return offset <= d.size && size <= d.size - offset ? (struct pit_data) {d.data + offset, size} : empty;
}

struct pit_data
pit_entry(struct pit_data lib, const char *name)
{
	if (lib.size < 10)
		return empty;
	unsigned count = pit_word(lib.data + 8);
	for (unsigned i = 0; i < count; ++i) {
		struct pit_data entry = slice(lib, 10 + i * 23, 23);
		if (!entry.size)
			break;
		if (!strncmp((const char *)entry.data, name, 13))
			return slice(lib, pit_dword(entry.data + 17), pit_dword(entry.data + 13));
	}
	return empty;
}

static void
pixel(struct pit_screen *s, unsigned p, int x, int y, unsigned c)
{
	if ((unsigned)x < PIT_WIDTH && (unsigned)y < PIT_HEIGHT && c < 16)
		s->pixels[p & 3][y][x] = (uint8_t)c;
}

static int
min(int a, int b)
{
	return a < b ? a : b;
}

static int
max(int a, int b)
{
	return a > b ? a : b;
}

static void
rectangle(struct pit_screen *s, unsigned p, int x, int y, int x2, int y2, unsigned c, bool fill)
{
	if (x2 < 0 || y2 < 0 || x >= PIT_WIDTH || y >= PIT_HEIGHT || c >= 16)
		return;
	int left = max(0, min(x, x2)), right = min(PIT_WIDTH - 1, max(x, x2));
	int top = max(0, min(y, y2)), bottom = min(PIT_HEIGHT - 1, max(y, y2));
	for (int row = top; row <= bottom; ++row) {
		uint8_t *dest = s->pixels[p & 3][row];
		if (fill || row == top || row == bottom)
			memset(dest + left, c, (size_t)(right - left + 1));
		else
			dest[left] = dest[right] = (uint8_t)c;
	}
}

static int
image_into(uint8_t *pixels, int columns, int rows, int x, int y, struct pit_data image, unsigned op)
{
	const uint8_t *d = image.data;
	if (image.size < 128 || d[0] != 10 || d[2] != 1 || d[3] != 1 || d[65] != 4)
		return IO_ERROR_INVALID_FORMAT;
	int      width  = (int)pit_word(d + 8) - (int)pit_word(d + 4) + 1;
	int      height = (int)pit_word(d + 10) - (int)pit_word(d + 6) + 1;
	unsigned stride = pit_word(d + 66);
	if (!stride || stride > 256 || width <= 0 || width > (int)stride * 8 || height <= 0 || height > 1024)
		return IO_ERROR_INVALID_FORMAT;
	size_t  pos = 128;
	uint8_t row[4 * 256];
	for (int iy = 0; iy < height; ++iy) {
		for (size_t n = 0; n < 4 * stride;) {
			if (pos >= image.size)
				return IO_ERROR_INVALID_FORMAT;
			unsigned v = d[pos++], count = 1;
			if (v >= 192) {
				count = v & 63;
				if (!count || pos >= image.size || count > 4 * stride - n)
					return IO_ERROR_INVALID_FORMAT;
				v = d[pos++];
			}
			memset(row + n, v, count);
			n += count;
		}
		if ((unsigned)(y + iy) >= (unsigned)rows)
			continue;
		for (int ix = max(0, -x); ix < min(width, columns - x); ++ix) {
			unsigned c = 0;
			for (unsigned plane = 0; plane < 4; ++plane)
				if (row[plane * stride + (unsigned)ix / 8] & (128u >> (ix & 7)))
					c |= 1u << plane;
			uint8_t *dst = pixels + ((y + iy) * columns + x + ix);
			switch (op & 3) {
				case 0:
					*dst = (uint8_t)c;
					break;
				case 1:
					*dst &= (uint8_t)c;
					break;
				case 2:
					*dst |= (uint8_t)c;
					break;
				case 3:
					*dst ^= (uint8_t)c;
					break;
			}
		}
	}
	return 0;
}

int
pit_image(struct pit_screen *s, unsigned p, int x, int y, struct pit_data image, unsigned op)
{
	return image_into((uint8_t *)s->pixels[p & 3], PIT_WIDTH, PIT_HEIGHT, x, y, image, op);
}

uint8_t
pit_pointer_colour(const struct pit_pointer *pointer, int x, int y, uint8_t background)
{
	return (background & pointer->mask[y][x]) ^ pointer->arrow[y][x];
}

int
pit_load_pointer(struct pit_pointer *pointer)
{
	int status = image_into((uint8_t *)pointer->mask, 16, 8, 0, 0, pit_entry(pit_PITPCX_NDF, "ARROW7M.PCC"), 0);
	if (status == 0)
		status = image_into((uint8_t *)pointer->arrow, 16, 8, 0, 0, pit_entry(pit_PITPCX_NDF, "ARROW7X.PCC"), 0);
	return status;
}

static bool
font_ready(struct pit_screen *s)
{
	if (s->font.size < 258)
		s->font = pit_entry(pit_PITFNT_NDF, "MENU9.FNT");
	return s->font.size >= 258 && 256u * s->font.data[1] <= s->font.size - 258;
}

static void
stamp(struct pit_screen *s, unsigned p, int x, int y, uint8_t ch, unsigned fg, unsigned bg)
{
	const uint8_t *f      = s->font.data;
	unsigned       height = f[1], width = f[2 + ch];
	for (unsigned row = 0; row < height; ++row) {
		unsigned bits = f[258 + ch * height + row];
		for (unsigned col = 0; col < width && col < 8; ++col)
			pixel(s, p, x + (int)col, y + (int)row, bits & (128u >> col) ? fg : bg);
	}
}

static void
text_run(struct pit_screen *s, unsigned p, int x, int y, const uint8_t *text, size_t n, unsigned fg, unsigned bg,
    int hotkey, unsigned highlight)
{
	if (!font_ready(s))
		return;
	const uint8_t *f = s->font.data;
	for (size_t i = 0; i < n && text[i]; ++i) {
		unsigned width  = f[2 + text[i]];
		bool     button = hotkey >= 0;
		bool     hit    = hotkey == text[i];
		if (s->text_mode == 1 && width) {
			int depth = button && !hit ? 2 : s->shadow_depth;
			for (int dx = depth; dx > 0; --dx)
				stamp(s, p, x + dx, y, text[i], s->shadow_fg, s->shadow_bg);
		}
		stamp(s, p, x, y, text[i], s->text_mode == 1 && hit ? highlight : fg,
		    s->text_mode == 1 && button ? 255 : bg);
		if (hit && width)
			hotkey = 256;
		x += (int)width + 1;
		if (width < ((f[0] + 0x60u) & 255)) {
			int      col   = x - (s->text_mode == 1 && !button);
			unsigned extra = s->text_mode == 1 ? s->shadow_bg : bg;
			rectangle(s, p, col, y, col, y + f[1] - 1, extra, true);
		}
	}
}

void
pit_text(struct pit_screen *s, unsigned p, int x, int y, const uint8_t *text, size_t n, unsigned fg, unsigned bg)
{
	text_run(s, p, x, y, text, n, fg, bg, -1, 0);
}

static int
text_width(struct pit_screen *s, const uint8_t *t, size_t n)
{
	int width = s->text_mode == 1 ? s->shadow_depth : 0;
	for (size_t i = 0; i < n; ++i)
		width += 1 + s->font.data[2 + t[i]];
	return width;
}

void
pit_aligned_text(struct pit_screen *s, unsigned page, int x, int y, int width, bool right, const uint8_t *text,
    size_t length, unsigned fg, unsigned bg)
{
	if (!font_ready(s))
		return;
	while (length && text_width(s, text, length) > width)
		--length;
	int pad = width - text_width(s, text, length);
	pit_text(s, page, x + (right ? pad : pad / 2), y, text, length, fg, bg);
}

static struct pit_data
menu_row(unsigned menu, unsigned index, bool option)
{
	struct pit_data slot = slice(pit_PIT_MNU, 2 + 6 * menu, 6);
	if (!slot.size || menu >= pit_word(pit_PIT_MNU.data) || index >= slot.data[option ? 5 : 4])
		return empty;
	size_t start = pit_dword(slot.data);
	return option ? slice(pit_PIT_MNU, start + 57u * slot.data[4] + 41u * index, 41)
	              : slice(pit_PIT_MNU, start + 57u * index, 57);
}

static int
coord(const uint8_t *a)
{
	unsigned value = pit_word(a);
	return value < 0x8000 ? (int)value : (int)value - 65536;
}

struct pit_choice {
	int left, right;
	unsigned key, style;
	const char *caption;
};

int
pit_mouse_key(const struct pit_screen *s, int x, int y)
{
	if (s->choices) {
		for (size_t i = 0; i < s->choice_count; ++i) {
			const struct pit_choice *c = &s->choices[i];
			if (x >= c->left && x <= c->right && y >= s->choice_top && y <= s->choice_top + 10)
				return (int)c->key;
		}
		return 0;
	}
	if (s->dismiss_on_click)
		return x >= 0 && x < PIT_WIDTH && y >= 0 && y < PIT_HEIGHT ? ' ' : 0;
	for (unsigned i = 0; i < s->button_count; ++i) {
		const uint8_t *a = s->buttons[i];
		if (x >= coord(a + 1) && x <= coord(a + 5) && y >= coord(a + 3) && y <= coord(a + 7))
			return a[9];
	}
	if (s->button_count && !s->menu_hits)
		return 0;
	for (unsigned i = 0;; ++i) {
		struct pit_data row = menu_row(s->menu, i, true);
		if (!row.size)
			return 0;
		const uint8_t *r = row.data;
		if (r[10] && x >= (int)pit_word(r + 2) && x <= (int)pit_word(r + 6) && y >= (int)pit_word(r + 4)
		    && y <= (int)pit_word(r + 8))
			return r[10];
	}
}

static unsigned
fill_color(unsigned style)
{
	return style < 15 ? style : 7;
}

static void
shape(struct pit_screen *s, unsigned op, unsigned p, int x, int y, int r, int b, unsigned t, unsigned style)
{
	unsigned fill  = fill_color(style);
	unsigned light = style == 16 ? 8 : (style > 0 && style < 8 ? style + 8 : 15);
	unsigned dark  = style == 16 ? 15 : (style == 8 ? 0 : 8);
	if (op == 0x14) {
		for (unsigned side = 0; side < 4; ++side) {
			bool vertical = side > 1;
			for (int k = 0; k < (int)(vertical ? 2 * t : t); ++k) {
				int x1 = vertical && side == 3 ? r - k : x + k;
				int x2 = vertical ? x1 : r - k;
				int y1 = vertical ? y + k / 2 : side == 1 ? b - k : y + k;
				int y2 = vertical ? b - k / 2 : y1;
				rectangle(s, p, x1, y1, x2, y2, side & 1 ? dark : light, true);
				pixel(s, p, x1, y1, 0);
				pixel(s, p, x2, y2, 0);
			}
		}
		int thick = (int)t;
		rectangle(s, p, x + 2 * thick, y + thick, r - 2 * thick, b - thick, fill, true);
	}
	else if (op == 0x15) {
		int thick = (int)t, e = thick + thick / 2;
		for (int i = r + 2; i <= r + e + 1; i += 2)
			rectangle(s, p, i, y + thick, i, b + thick, 0, true);
		for (int i = r; i >= x + e + 1; i -= 2)
			rectangle(s, p, i, b + 1, i, b + thick, 0, true);
	}
	else if (op == 0x16) {
		rectangle(s, p, x, y, x + 1, b, dark, true);
		rectangle(s, p, x, y, r, y, dark, true);
		rectangle(s, p, x + 2, y + 1, r, b, fill, true);
	}
	else {
		if (op == 0x1a)
			light = dark = 7;
		rectangle(s, p, x + 1, y, r - 1, y, light, true);
		rectangle(s, p, x, y, x, b, light, true);
		rectangle(s, p, x + 1, y + 1, x + 1, b - 1, light, true);
		rectangle(s, p, x + 1, b, r - 1, b, dark, true);
		rectangle(s, p, r, y, r, b, dark, true);
		rectangle(s, p, r - 1, y + 1, r - 1, b, dark, true);
		if (op == 0x18)
			rectangle(s, p, x + 2, y + 1, r - 2, b - 1, fill, true);
	}
}

bool
pit_find_outline(const struct pit_screen *s, unsigned key, bool any_key, struct pit_button_outline *out)
{
	const uint8_t *button = NULL;
	if (any_key)
		button = s->dismiss_button;
	else if (s->choices) {
		for (size_t i = 0; i < s->choice_count; ++i) {
			const struct pit_choice *c = &s->choices[i];
			if (c->key == key) {
				*out = (struct pit_button_outline){c->left, s->choice_top, c->right, s->choice_top + 10, c->style};
				return true;
			}
		}
	}
	else {
		for (unsigned i = 0; i < s->button_count; ++i)
			if (s->buttons[i][9] == key) {
				button = s->buttons[i];
				break;
			}
		if (!button && (s->menu_hits || !s->button_count)) {
			for (unsigned i = 0;; ++i) {
				struct pit_data row = menu_row(s->menu, i, true);
				if (!row.size)
					break;
				if (row.data[10] != key)
					continue;
				unsigned ordinal = pit_word(row.data);
				if (!ordinal)
					break;
				row = menu_row(s->menu, ordinal - 1, true);
				if (!row.size)
					break;
				const uint8_t *r = row.data;
				*out = (struct pit_button_outline){coord(r + 2), coord(r + 4), coord(r + 6),
				    coord(r + 8), pit_word(r + 39)};
				return true;
			}
		}
	}
	if (!button)
		return false;
	*out = (struct pit_button_outline){coord(button + 1), coord(button + 3), coord(button + 5),
	    coord(button + 7), button[14]};
	return true;
}

void
pit_draw_outline(struct pit_screen *s, const struct pit_button_outline *b, bool pressed)
{
	shape(s, pressed ? 0x1a : 0x19, s->visible, b->left, b->top, b->right, b->bottom, 0, b->style);
}

static void
button(struct pit_screen *s, unsigned p, int x, int y, int r, int b, unsigned key, unsigned hi, unsigned fg,
    unsigned style, const uint8_t *text, size_t length)
{
	uint8_t label[258];
	if (!font_ready(s))
		return;
	size_t n = 0;
	while (n < length && text[n] && n < 255)
		++n;
	if (key && !memchr(text, (int)key, n)) {
		label[0] = (uint8_t)key;
		label[1] = ' ';
		memcpy(label + 2, text, n);
		text = label;
		n += 2;
	}
	shape(s, 0x18, p, x, y, r, b, 0, style);
	int left = x + 2 + max(0, (r - x - 3 - text_width(s, text, n)) / 2);
	int top  = y + 1 + max(0, (b - y - 1 - s->font.data[1]) / 2);
	text_run(s, p, left, top, text, n, fg, fill_color(style), (int)key, hi);
	shape(s, 0x19, p, x, y, r, b, 0, style);
}

static void
draw_choices(struct pit_screen *s, int top, const struct pit_choice *choices, size_t count)
{
	s->choices = choices;
	s->choice_count = count;
	s->choice_top = top;
	for (size_t i = 0; i < count; ++i) {
		const struct pit_choice *c = &choices[i];
		button(s, 1, c->left, top, c->right, top + 10, c->key, 14, 15, c->style,
		    (const uint8_t *)c->caption, strlen(c->caption));
	}
}

void
pit_signup_menu_choices(struct pit_screen *s)
{
	static const struct pit_choice choices[] = {
	    {275, 378, 'E', 3, "ENHANCED"}, {386, 489, 'R', 2, "REGULAR"}, {497, 602, 'N', 4, "NONE"}
	};
	draw_choices(s, 61, choices, sizeof(choices) / sizeof(*choices));
}

void
pit_challenge_choices(struct pit_screen *s)
{
	static const struct pit_choice choices[] = {
	    {161, 312, 'Y', 2, "YES"}, {326, 477, 'N', 4, "NO"}
	};
	draw_choices(s, 123, choices, sizeof(choices) / sizeof(*choices));
}

void
pit_option_choices(struct pit_screen *s, bool menu_type)
{
	static const struct pit_choice boolean[] = {
	    {65, 314, 'Y', 2, "YES"}, {322, 572, 'N', 4, "NO"}
	};
	static const struct pit_choice ansi[] = {
	    {65, 229, 'E', 3, "ENHANCED ANSI"}, {236, 400, 'R', 2, "REGULAR ANSI"}, {407, 572, 'N', 4, "NONE"}
	};
	if (menu_type) {
		pit_fill(s, 1, 65, 154, 572, 164, 7);
		draw_choices(s, 154, ansi, sizeof(ansi) / sizeof(*ansi));
	}
	else
		draw_choices(s, 154, boolean, sizeof(boolean) / sizeof(*boolean));
}

void
pit_fill(struct pit_screen *s, unsigned page, int x, int y, int right, int bottom, unsigned colour)
{
	rectangle(s, page, x, y, right, bottom, colour, true);
}

void
pit_field(struct pit_screen *s, unsigned page, int x, int y, int right, int bottom, unsigned colour)
{
	shape(s, 0x16, page, x, y, right, bottom, 0, colour);
}

void
pit_panel(struct pit_screen *s, unsigned page, int x, int y, int right, int bottom, unsigned style)
{
	shape(s, 0x18, page, x, y, right, bottom, 0, style);
}

void
pit_caption(struct pit_screen *s, int x, int y, int right, int bottom, unsigned colour, unsigned style,
    const char *text)
{
	button(s, 1, x, y, right, bottom, 0, colour, colour, style, (const uint8_t *)text, strlen(text));
}

void
pit_magic_title(struct pit_screen *s, int x, int y, int right, const char *prefix, unsigned category,
    const char *suffix)
{
	char title[40];
	snprintf(title, sizeof(title), "%s%.*s%s", prefix, (int)sizeof(s->class_names->magic[category]),
	    (const char *)s->class_names->magic[category], suffix);
	/* PTERM uppercases ASCII letters while preserving the other CP437 bytes. */
	for (char *c = title; *c; ++c)
		if (*c >= 'a' && *c <= 'z')
			*c -= 'a' - 'A';
	pit_caption(s, x, y, right, y + 10, 14, 7, title);
}

void
pit_put(struct pit_screen *s, unsigned page, int x, int y, const char *text, unsigned colour)
{
	pit_text(s, page, x, y, (const uint8_t *)text, strlen(text), colour, 255);
}

void
pit_copy_page(struct pit_screen *s, unsigned from, unsigned to)
{
	if (from != to)
		memcpy(s->pixels[to], s->pixels[from], sizeof(s->pixels[to]));
}

void
pit_center(struct pit_screen *s, unsigned page, int x, int y, int width, const char *text, unsigned colour)
{
	pit_aligned_text(s, page, x, y, width, false, (const uint8_t *)text, strlen(text), colour, 255);
}

void
pit_menu_text(struct pit_screen *s, unsigned menu, unsigned line, int x, int y, int width, unsigned colour)
{
	struct pit_data row = menu_row(menu, line, false);
	if (row.size) {
		size_t n = 0;
		while (n < 55 && row.data[n])
			++n;
		pit_aligned_text(s, 1, x, y, width, false, row.data, n, colour, 255);
	}
}

void
pit_option_caption(struct pit_screen *s, unsigned page, unsigned index, const uint8_t *text, size_t length)
{
	struct pit_data row = menu_row(s->menu, index, true);
	if (row.size) {
		const uint8_t *m = row.data;
		button(s, page, coord(m + 2), coord(m + 4), coord(m + 6), coord(m + 8), m[10], 14, 15,
		    pit_word(m + 39), text, length);
	}
}

void
pit_menu_option(struct pit_screen *s, unsigned page, unsigned index, unsigned highlight, unsigned fg)
{
	struct pit_data row = menu_row(s->menu, index, true);
	if (row.size) {
		const uint8_t *m = row.data;
		const uint8_t *caption = m + 12;
		size_t length = 25;
		if (s->class_names) {
			if (s->menu == 36 && index < 12) {
				caption = s->class_names->arena[index];
				length = sizeof(s->class_names->arena[index]);
			}
			else if ((s->menu == 28 && index < 5) || ((s->menu == 30 || s->menu == 33) && index < 6)) {
				caption = s->class_names->magic[index];
				length = sizeof(s->class_names->magic[index]);
			}
		}
		button(s, page, coord(m + 2), coord(m + 4), coord(m + 6), coord(m + 8), m[10], highlight,
		    fg, pit_word(m + 39), caption, length);
	}
}

void
pit_recovery_dialog(struct pit_screen *s, const char *title, const char *taunt, bool resurrect)
{
	button(s, 1, 16, 8, 623, 18, 0, 14, 14, 7, (const uint8_t *)title, strlen(title));
	if (*taunt)
		pit_aligned_text(s, 1, 19, 22, 603, false, (const uint8_t *)taunt, strlen(taunt), 4, 255);
	const char *chant = "The priests of the Temple begin chanting...";
	const char *result = resurrect ? "YOU HAVE BEEN RESTORED TO LIFE!" : "YOU HAVE BEEN HEALED!";
	pit_aligned_text(s, 1, 19, 36, 603, false, (const uint8_t *)chant, strlen(chant), 11, 255);
	pit_aligned_text(s, 1, 19, 46, 603, false, (const uint8_t *)result, strlen(result), 15, 255);
	s->dismiss_on_click = true;
}

static void
offer_label(struct pit_screen *s, int x, int y, int right, const char *text)
{
	button(s, 0, x, y, right, y + 10, 0, 14, 14, 7, (const uint8_t *)text, strlen(text));
}

static void
offer_field(struct pit_screen *s, bool owned, int row, const char *label, const char *value)
{
	int x = owned ? 330 : 39;
	int y = 73 + row * 11;
	offer_label(s, x, y, x + 109, label);
	x += 114;
	shape(s, 0x16, 0, x, y, x + 154, y + 10, 0, 0);
	pit_text(s, 0, x + 3, y + 1, (const uint8_t *)value, strlen(value), 15, 255);
}

static void
offer_column(struct pit_screen *s, enum pit_offer_type type, bool owned, const uint8_t *item)
{
	char value[48];
	if (item)
		snprintf(value, sizeof(value), "%.18s", (const char *)item);
	offer_field(s, owned, 0, owned ? "YOU OWN" : "YOU FOUND", item ? value : "NO");
	if (type == PIT_OFFER_MAGIC) {
		offer_field(s, owned, 1, "SPECIAL EFFECT", owned ? "None" : "Unknown");
		offer_field(s, owned, 2, "ITEM VALUE", owned ? "None" : "Unknown");
		return;
	}
	int  row = 1;
	bool special;
	if (type == PIT_OFFER_ARMOR) {
		snprintf(value, sizeof(value), "%d%%", (int)(int16_t)pit_word(item + 0x17));
		offer_field(s, owned, row++, "ARMOR DEFENSE", value);
		special = item[0x12] || pit_word(item + 0x19);
	}
	else {
		/* The ranged descriptor has three projectile bytes after the name. */
		const uint8_t *weapon = item + (type == PIT_OFFER_RANGED ? 3 : 0);
		unsigned       bonus  = pit_word(weapon + 0x21);
		int            lo     = (int16_t)(pit_word(weapon + 0x13) + bonus);
		int            hi     = (int16_t)(pit_word(weapon + 0x15) + bonus);
		snprintf(value, sizeof(value), "%d to %d Health", lo, hi);
		offer_field(s, owned, row++, "WEAPON DAMAGE", value);
		if (type == PIT_OFFER_RANGED) {
			snprintf(value, sizeof(value), "%u Square(s)", (unsigned)item[0x13]);
			offer_field(s, owned, row++, "WEAPON RANGE", value);
		}
		special = weapon[0x12] || pit_word(weapon + 0x23);
	}
	offer_field(s, owned, row, "SPECIAL EFFECTS", special ? "YES" : "NO");
}

void
pit_offer_details(struct pit_screen *s, enum pit_offer_type type, const uint8_t *found, const uint8_t *owned)
{
	static const char *const titles[] = {"TRADE HAND WEAPON", "TRADE RANGE WEAPON", "TRADE ARMOR",
	    "TRADE MAGIC/TECH"};
	offer_label(s, type == PIT_OFFER_MELEE ? 31 : 152, 55, type == PIT_OFFER_MELEE ? 606 : 485, titles[type]);
	offer_column(s, type, false, found);
	offer_column(s, type, true, owned);
}

void
pit_catalog_arrows(struct pit_screen *s, int left, int upper, int lower)
{
	/* These two shaded arrows are drawn by PTERM over the GLF scroll buttons. */
	static const char arrow[][11] = {
		"    +#    ",
		"   +**#   ",
		"  +****#  ",
		" +******# ",
		"+********#",
		"###****   ",
		"  +****#  ",
		"  +****#  ",
		"  ######  ",
	};
	for (int y = 0; y < 9; ++y) {
		for (int x = 0; x < 10; ++x) {
			char c = arrow[y][x];
			if (c == ' ')
				continue;
			unsigned color = c == '+' ? 6 : c == '*' ? 14 : 8;
			pixel(s, 1, left + x, upper + y, color);
			pixel(s, 1, left + x, lower - y, color);
		}
	}
	rectangle(s, 1, left + 7, lower - 5, left + 9, lower - 5, 8, true);
}

void
pit_catalog_controls(struct pit_screen *s, const char *title)
{
	pit_catalog_arrows(s, 233, 33, 94);
	button(s, 1, 92, 10, 546, 20, 0, 7, 14, 7, (const uint8_t *)title, strlen(title));
}

void
pit_catalog_row(struct pit_screen *s, unsigned row, bool selected, const struct pit_shop_item *item,
    const char *currency)
{
	int      top = 29 + 10 * (int)row;
	unsigned fg  = item->haggled ? 11 : 14;
	unsigned bg  = selected ? 4 : 0;
	rectangle(s, 1, 256, top, 538, top + 10, bg, true);
	char amount[32];
	snprintf(amount, sizeof(amount), "%8u %-3.12s", (unsigned)item->price, currency);
	unsigned mode = s->text_mode;
	s->text_mode  = 0;
	pit_text(s, 1, 259, top + 1, (const uint8_t *)item->name, 20, fg, bg);
	pit_text(s, 1, 428, top + 1, (const uint8_t *)amount, strlen(amount), fg, bg);
	s->text_mode = mode;
}

int
pit_scene(struct pit_screen *s, struct pit_data lib, unsigned scene)
{
	s->choices          = NULL;
	s->dismiss_on_click = false;
	s->button_count     = 0;
	s->dismiss_button   = NULL;
	s->menu_hits        = false;
	return pit_scene_layer(s, lib, scene);
}

int
pit_scene_layer(struct pit_screen *s, struct pit_data lib, unsigned scene)
{
	static const unsigned lengths[] = {6, 10, 10, 10, 10, 2, 1, 1, 2, 14, 14, 8, 2, 1, 1, 3, 2, 9, 11, 11, 12,
	    12, 10, 15, 10, 10, 10, 1, 1, 9, 11, 15, 8};
	struct pit_data       slot      = slice(lib, 2 + 6 * scene, 12);
	if (!slot.size || scene + 1 >= pit_word(lib.data))
		return IO_ERROR_OUT_OF_RANGE;
	size_t at = pit_dword(slot.data + 2), end = pit_dword(slot.data + 8);
	if (end > lib.size || at > end)
		return IO_ERROR_INVALID_FORMAT;
	while (at < end) {
		unsigned op = lib.data[at++];
		if (op >= sizeof(lengths) / sizeof(*lengths) || lengths[op] > end - at)
			return IO_ERROR_INVALID_FORMAT;
		const uint8_t *a = lib.data + at;
		at += lengths[op];
		unsigned n = 0;
		switch (op) {
			case 0x0b:
			case 0x11:
				n = pit_word(a + 5);
				break;
			case 0x0c:
				n = pit_word(a);
				break;
			case 0x12:
			case 0x13:
				n = pit_word(a + 7);
				break;
			case 0x17:
				n = pit_word(a + 11);
				break;
		}
		if (n > end - at || (n && lib.data[at + n - 1]))
			return IO_ERROR_INVALID_FORMAT;
		const uint8_t *t = lib.data + at;
		at += n;
		unsigned p = a[0] & 3;
		int      x = lengths[op] >= 3 ? coord(a + 1) : 0;
		int      y = lengths[op] >= 5 ? coord(a + 3) : 0;
		int      r = lengths[op] >= 7 ? coord(a + 5) : 0;
		int      b = lengths[op] >= 9 ? coord(a + 7) : 0;
		if (op == 0)
			pixel(s, p, x, y, a[5] & 15);
		else if (op <= 4)
			rectangle(s, p, x, y, op == 2 ? x : r, op == 1 ? y : b, a[9] & 15, op != 3);
		else if (op == 5)
			memset(s->pixels[p], a[1] & 15, sizeof(s->pixels[p]));
		else if (op == 6)
			s->drawing = p;
		else if (op == 7) {
			s->visible = p;
			if (s->display) {
				int status = s->display(s->display_context, s);
				if (status)
					return status;
			}
		}
		else if (op == 8 && p != (a[1] & 3))
			memcpy(s->pixels[a[1] & 3], s->pixels[p], sizeof(s->pixels[p]));
		else if (op == 0x0b && n) {
			int status = pit_image(s, p, x, y, pit_entry(pit_PITPCX_NDF, (const char *)t), a[7]);
			if (status)
				return status;
		}
		else if (op == 0x0c && n)
			s->font = pit_entry(pit_PITFNT_NDF, (const char *)t);
		else if (op == 0x0d)
			s->text_mode = a[0];
		else if (op == 0x0f) {
			s->shadow_fg    = a[0];
			s->shadow_bg    = a[1];
			s->shadow_depth = a[2] < 128 ? a[2] : (int)a[2] - 256;
		}
		else if ((op >= 0x11 && op <= 0x13) || op == 0x1d || op == 0x1e) {
			bool aligned = op == 0x12 || op == 0x13 || op == 0x1e;
			if (op >= 0x1d) {
				struct pit_data row = menu_row(s->menu, pit_word(a + (aligned ? 7 : 5)), false);
				if (!row.size)
					continue;
				t = row.data;
				n = 55;
			}
			size_t used = 0;
			while (used < n && t[used])
				++used;
			if (aligned)
				pit_aligned_text(s, p, x, y, pit_word(a + 5), op == 0x13, t, used, a[9], a[10]);
			else
				pit_text(s, p, x, y, t, used, a[7], a[8]);
		}
		else if (op == 0x14 || op == 0x15)
			shape(s, op, p, x, y, r, b, pit_word(a + 9), a[11]);
		else if (op == 0x16 || (op >= 0x18 && op <= 0x1a))
			shape(s, op, p, x, y, r, b, 0, a[9]);
		else if (op == 0x17) {
			if (n == sizeof("PRESS ANY KEY") && !memcmp(t, "PRESS ANY KEY", n))
				s->dismiss_button = a;
			if (a[9]) {
				if (s->button_count == sizeof(s->buttons) / sizeof(s->buttons[0]))
					return IO_ERROR_INVALID_FORMAT;
				s->buttons[s->button_count++] = a;
			}
			button(s, p, x, y, r, b, a[9], a[10], a[13], a[14], t, n);
		}
		else if (op == 0x1b)
			s->pointer_hidden = !a[0];
		else if (op == 0x1c) {
			s->menu      = a[0];
			s->menu_hits = true;
		}
		else if (op == 0x1f && pit_word(a + 11)) {
			s->menu_hits = true;
			pit_menu_option(s, p, a[9], a[10], a[13]);
		}
		else if (op == 0x20) {
			char name[16];
			snprintf(name, sizeof(name), "FACE%02u.PCC", pit_word(a + 5));
			struct pit_data portrait = pit_entry(pit_PITFAC_NDF, name);
			if (portrait.size) {
				int status = pit_image(s, p, x, y, portrait, 0);
				if (status)
					return status;
			}
		}
	}
	return 0;
}

struct pit_data
pit_entry_index(struct pit_data lib, unsigned index)
{
	if (lib.size < 10 || index >= pit_word(lib.data + 8))
		return empty;
	struct pit_data entry = slice(lib, 10 + 23 * index, 23);
	if (!entry.size)
		return empty;
	return slice(lib, pit_dword(entry.data + 17), pit_dword(entry.data + 13));
}

void
pit_sprite(struct pit_screen *s, int x, int y, struct pit_data lib, unsigned index, unsigned cell)
{
	struct pit_data sprite = pit_entry_index(lib, index);
	if (cell >= sprite.size / 248)
		return;
	const uint8_t *frame = sprite.data + 248 * cell;
	if (pit_word(frame) != 20 || pit_word(frame + 2) != 10)
		return;
	for (int dy = 0; dy < 10; ++dy)
		for (int dx = 0; dx < 20; ++dx) {
			if ((unsigned)(x + dx) >= PIT_WIDTH || (unsigned)(y + dy) >= PIT_HEIGHT)
				continue;
			uint8_t *out = &s->pixels[1][y + dy][x + dx];
			for (unsigned plane = 0; plane < 4; ++plane) {
				size_t   off = 4 + 30 * plane + 3 * dy + dx / 8;
				unsigned bit = 128u >> (dx % 8);
				if (!(frame[off] & bit))
					*out &= (uint8_t)~(1u << plane);
				if (frame[off + 120] & bit)
					*out |= 1u << plane;
			}
		}
}
