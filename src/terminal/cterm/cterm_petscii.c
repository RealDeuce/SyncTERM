/****************************************************************************
 * @format.tab-size 4		(Plain Text/Source Code File Header)			*
 * @format.use-tabs true	(see http://www.synchro.net/ptsc_hdr.html)		*
 *																			*
 * Copyright (c) 2026 Stephen Hurd							*
 *																			*
 * SPDX-License-Identifier: BSD-2-Clause								*
 ****************************************************************************/

/*
 * cterm_petscii.c — Commodore VIC-20 / C64 / C128 PETSCII emulation (bitmap +
 * handler table).
 *
 * Plugs into cterm_dispatch_byte() in cterm.c via the same scheme used
 * by cterm_atascii.c: cterm_petscii_ctrl_bitmap marks which byte values
 * are control codes and cterm_petscii_handlers[byte] holds the handler
 * pointer.  Printable bytes (bitmap bit clear) go through the shared
 * print path which consults cterm_c64_get_attr() to apply the
 * reverse-video flag.
 *
 * The colour mapping differs between the 40-column (C64 / C128-40) and
 * 80-column (C128-80) modes: the same PETSCII colour byte produces a
 * different attribute nibble depending on the current video mode.  A
 * pair of lookup tables indexed by byte value keeps the handlers for
 * the 16 colour bytes short.
 *
 * The PETSCII byte ranges 0x00..0x1F and 0x80..0x9F contain "reserved"
 * / unhandled values alongside the actual controls.  Those byte values
 * have bitmap bit set but handler slot NULL so cterm_dispatch_byte
 * silently drops them (matches the legacy "drop" behaviour).
 */

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "cterm.h"
#include "cterm_internal.h"
#include "cterm_petscii.h"
#include "cterm_render.h"

/* ------------------------------------------------------------------------
 * Colour lookup tables — index by PETSCII colour byte, value is the
 * low nibble (foreground) written into cterm->attr after clearing the
 * existing FG.  Bytes not in the colour set have UNMAPPED (0xff).
 * ------------------------------------------------------------------------ */
#define U 0xff /* unmapped slot */

static const uint8_t petscii_colour_40[256] = {
    [5]   = 1,
    [28]  = 2,
    [30]  = 5,
    [31]  = 6,
    [129] = 8,
    [144] = 0,
    [149] = 9,
    [150] = 10,
    [151] = 11,
    [152] = 12,
    [153] = 13,
    [154] = 14,
    [155] = 15,
    [156] = 4,
    [158] = 7,
    [159] = 3,
    /* rest initialised to 0 by designated-initialiser semantics;
	 * the is_colour check uses the bitmap, so non-colour slots are
	 * never read. */
};

static const uint8_t petscii_colour_80[256] = {
    [5]   = 15,
    [28]  = 4,
    [30]  = 2,
    [31]  = 1,
    [129] = 5,
    [144] = 0,
    [149] = 6,
    [150] = 12,
    [151] = 3,
    [152] = 8,
    [153] = 10,
    [154] = 9,
    [155] = 7,
    [156] = 13,
    [158] = 14,
    [159] = 11,
};

#undef U

static void
petscii_colour(struct cterminal *cterm, unsigned char byte)
{
	uint8_t nibble;

	if (cterm->screen.mode == CTERM_MODE_C128_80)
		nibble = petscii_colour_80[byte];
	else
		nibble = petscii_colour_40[byte];
	cterm->attr &= 0xf0;
	cterm->attr |= (nibble & 0x0f);
	cterm_render_set_attribute(cterm, cterm->attr);
	cterm_render_attribute_colours(cterm, cterm->attr, &cterm->fg_color, &cterm->bg_color);
	CTERM_FREE_AND_CLEAR(cterm->fg_tc_str);
	CTERM_FREE_AND_CLEAR(cterm->bg_tc_str);
}

/* ------------------------------------------------------------------------
 * Per-byte control handlers.  Signature:
 *   static void fn(struct cterminal *cterm);
 * The byte value is implicit in which slot of cterm_petscii_handlers[]
 * holds the pointer.  Colour bytes dispatch through a single handler
 * per byte that re-discovers the byte via its slot number; keeping one
 * handler per byte is clearer than a trampoline.
 * ------------------------------------------------------------------------ */

static void
petscii_colour_05(struct cterminal *c)
{
	petscii_colour(c, 5);
}

static void
petscii_colour_28(struct cterminal *c)
{
	petscii_colour(c, 28);
}

static void
petscii_colour_30(struct cterminal *c)
{
	petscii_colour(c, 30);
}

static void
petscii_colour_31(struct cterminal *c)
{
	petscii_colour(c, 31);
}

static void
petscii_colour_129(struct cterminal *c)
{
	petscii_colour(c, 129);
}

static void
petscii_colour_144(struct cterminal *c)
{
	petscii_colour(c, 144);
}

static void
petscii_colour_149(struct cterminal *c)
{
	petscii_colour(c, 149);
}

static void
petscii_colour_150(struct cterminal *c)
{
	petscii_colour(c, 150);
}

static void
petscii_colour_151(struct cterminal *c)
{
	petscii_colour(c, 151);
}

static void
petscii_colour_152(struct cterminal *c)
{
	petscii_colour(c, 152);
}

static void
petscii_colour_153(struct cterminal *c)
{
	petscii_colour(c, 153);
}

static void
petscii_colour_154(struct cterminal *c)
{
	petscii_colour(c, 154);
}

static void
petscii_colour_155(struct cterminal *c)
{
	petscii_colour(c, 155);
}

static void
petscii_colour_156(struct cterminal *c)
{
	petscii_colour(c, 156);
}

static void
petscii_colour_158(struct cterminal *c)
{
	petscii_colour(c, 158);
}

static void
petscii_colour_159(struct cterminal *c)
{
	petscii_colour(c, 159);
}

static void
petscii_bell(struct cterminal *cterm) /* 7 */
{
	if (!cterm->quiet) {
		cterm_render_beep(cterm);
	}
}

static void
petscii_cr(struct cterminal *cterm) /* 13 — "\r\n" + disable reverse */
{
	cterm_c64_set_reverse(cterm, false);
	cterm_adjust_currpos(cterm, INT_MIN, 0, 0);
	cterm_adjust_currpos(cterm, 0, 1, 1);
}

static void
petscii_lf(struct cterminal *cterm) /* 141 — "\r\n" without reverse change */
{
	cterm_adjust_currpos(cterm, INT_MIN, 0, 0);
	cterm_adjust_currpos(cterm, 0, 1, 1);
}

static void
petscii_down(struct cterminal *cterm) /* 17 — cursor down w/ scroll */
{
	cterm_adjust_currpos(cterm, 0, 1, 1);
}

static void
petscii_select_bank(struct cterminal *cterm, bool lower)
{
	int upper_font = (cterm->screen.mode == CTERM_MODE_C64_40 || cterm->screen.mode == CTERM_MODE_VIC20) ? 32 : 34;
	int font = lower ? upper_font + 1 : upper_font;
	cterm->screen.codepage = lower ? ST_CODEPAGE_PETSCII_LOWER : ST_CODEPAGE_PETSCII_UPPER;
	cterm_render_set_font_selector(cterm, font, false, 1);
}

static void
petscii_font_lower(struct cterminal *cterm) /* 14 */
{
	petscii_select_bank(cterm, true);
}

static void
petscii_font_upper(struct cterminal *cterm) /* 142 */
{
	petscii_select_bank(cterm, false);
}

static void
petscii_reverse_on(struct cterminal *cterm) /* 18 */
{
	cterm_c64_set_reverse(cterm, true);
}

static void
petscii_reverse_off(struct cterminal *cterm) /* 146 */
{
	cterm_c64_set_reverse(cterm, false);
}

static void
petscii_home(struct cterminal *cterm) /* 19 */
{
	cterm_adjust_currpos(cterm, INT_MIN, INT_MIN, 0);
}

static void
petscii_clear(struct cterminal *cterm) /* 147 — clear + home */
{
	cterm_clearscreen(cterm, cterm->attr);
	cterm_adjust_currpos(cterm, INT_MIN, INT_MIN, 0);
}

static void
petscii_delete(struct cterminal *cterm) /* 20 — wrapping backspace */
{
	int x, y, sx, sy, ex;

	CURR_XY(&x, &y);
	if (x == CURR_MINX) {
		if (y == CURR_MINY)
			return;
		x = CURR_MINX;
		cterm_render_set_position(cterm, x, y - 1);
	}
	else
		cterm_render_set_position(cterm, --x, y);
	if (x < CURR_MAXX) {
		sx = x;
		sy = y;
		cterm_coord_conv_xy(cterm, CTERM_COORD_CURR, CTERM_COORD_SCREEN, &sx, &sy);
		ex = CURR_MAXX;
		cterm_coord_conv_xy(cterm, CTERM_COORD_CURR, CTERM_COORD_SCREEN, &ex, NULL);
		cterm_render_move_cells(cterm, sx + 1, sy, ex, sy, sx, sy);
	}
	cterm_render_set_position(cterm, CURR_MAXX, y);
	cterm_clear_line(cterm);
	cterm_render_set_position(cterm, x, y);
}

static void
vic20_delete(struct cterminal *cterm)
{
	int x, y;

	CURR_XY(&x, &y);
	if (x != CURR_MINX)
		petscii_delete(cterm);
	else if (y > CURR_MINY) {
		cterm_render_set_position(cterm, CURR_MAXX, y - 1);
		cterm_clear_line(cterm);
	}
}

static void
petscii_left(struct cterminal *cterm) /* 157 — cursor left (wraps) */
{
	int x, y;

	CURR_XY(&x, &y);
	if (x == CURR_MINX) {
		if (y > CURR_MINY)
			cterm_render_set_position(cterm, CURR_MAXX, y - 1);
	}
	else
		cterm_render_set_position(cterm, x - 1, y);
}

static void
petscii_right(struct cterminal *cterm) /* 29 — cursor right (wraps + scroll) */
{
	int x, y;

	CURR_XY(&x, &y);
	if (x == CURR_MAXX) {
		if (y == CURR_MAXY) {
			cterm_cond_scrollup(cterm);
			cterm_render_set_position(cterm, CURR_MINX, y);
		}
		else
			cterm_render_set_position(cterm, CURR_MINX, y + 1);
	}
	else
		cterm_render_set_position(cterm, x + 1, y);
}

static void
petscii_up(struct cterminal *cterm) /* 145 — cursor up (no scroll) */
{
	cterm_adjust_currpos(cterm, 0, -1, 0);
}

static void
petscii_insert(struct cterminal *cterm) /* 148 — insert + erase under cursor */
{
	int x, y, sx, sy, ex;

	CURR_XY(&x, &y);
	if (x <= CURR_MAXX) {
		sx = x;
		sy = y;
		cterm_coord_conv_xy(cterm, CTERM_COORD_CURR, CTERM_COORD_SCREEN, &sx, &sy);
		ex = CURR_MAXX;
		cterm_coord_conv_xy(cterm, CTERM_COORD_CURR, CTERM_COORD_SCREEN, &ex, NULL);
		cterm_render_move_cells(cterm, sx, sy, ex - 1, sy, sx + 1, sy);
	}
	cterm_text_literal(cterm, ' ');
	cterm_render_set_position(cterm, x, y);
}

/* ------------------------------------------------------------------------
 * Control bitmap + handler table.
 *
 * "Control" for PETSCII includes every reserved/unhandled byte in the
 * 0x00..0x1F and 0x80..0x9F ranges so those bytes are dropped instead
 * of printed as garbage.  Reserved slots have a NULL handler pointer;
 * cterm_dispatch_byte treats that as a silent drop.
 * ------------------------------------------------------------------------ */

#define BIT(b) ((uint8_t)1 << ((b) & 7))
const uint8_t cterm_petscii_ctrl_bitmap[32] = {
    /* 0x00..0x1F — every byte is either a control or reserved/drop */
    0xff,
    0xff,
    0xff,
    0xff,
    /* 0x20..0x7F — all printable */
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    /* 0x80..0x9F — every byte is either a control or reserved/drop */
    0xff,
    0xff,
    0xff,
    0xff,
    /* 0xA0..0xFF — all printable */
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
    0,
};
#undef BIT

/* VIC KERNAL PRT, outside the BASIC editor's quote and insert modes.
 * Both returns enter NXT1 and clear reverse. COLTAB has eight entries. */
void (*const cterm_vic20_handlers[256])(struct cterminal *) = {
    [0x05] = petscii_colour_05,
    [0x0d] = petscii_cr,
    [0x0e] = petscii_font_lower,
    [0x11] = petscii_down,
    [0x12] = petscii_reverse_on,
    [0x13] = petscii_home,
    [0x14] = vic20_delete,
    [0x1c] = petscii_colour_28,
    [0x1d] = petscii_right,
    [0x1e] = petscii_colour_30,
    [0x1f] = petscii_colour_31,
    [0x8d] = petscii_cr,
    [0x8e] = petscii_font_upper,
    [0x90] = petscii_colour_144,
    [0x91] = petscii_up,
    [0x92] = petscii_reverse_off,
    [0x93] = petscii_clear,
    [0x94] = petscii_insert,
    [0x9c] = petscii_colour_156,
    [0x9d] = petscii_left,
    [0x9e] = petscii_colour_158,
    [0x9f] = petscii_colour_159,
};

void (*const cterm_petscii_handlers[256])(struct cterminal *) = {
    /* 0x00..0x1F */
    [5]  = petscii_colour_05,
    [7]  = petscii_bell,
    [13] = petscii_cr,
    [14] = petscii_font_lower,
    [17] = petscii_down,
    [18] = petscii_reverse_on,
    [19] = petscii_home,
    [20] = petscii_delete,
    [28] = petscii_colour_28,
    [29] = petscii_right,
    [30] = petscii_colour_30,
    [31] = petscii_colour_31,
    /* 0x80..0x9F */
    [129] = petscii_colour_129,
    [141] = petscii_lf,
    [142] = petscii_font_upper,
    [144] = petscii_colour_144,
    [145] = petscii_up,
    [146] = petscii_reverse_off,
    [147] = petscii_clear,
    [148] = petscii_insert,
    [149] = petscii_colour_149,
    [150] = petscii_colour_150,
    [151] = petscii_colour_151,
    [152] = petscii_colour_152,
    [153] = petscii_colour_153,
    [154] = petscii_colour_154,
    [155] = petscii_colour_155,
    [156] = petscii_colour_156,
    [157] = petscii_left,
    [158] = petscii_colour_158,
    [159] = petscii_colour_159,
};

void
cterm_c64_set_reverse(struct cterminal *cterm, bool on)
{
	if (on != cterm->c64reversemode)
		cterm->c64reversemode = on;
}

uint8_t
cterm_c64_get_attr(struct cterminal *cterm)
{
	if (cterm->c64reversemode)
		return (cterm->attr >> 4 | cterm->attr << 4);
	return cterm->attr;
}
