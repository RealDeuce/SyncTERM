/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdint.h>
#include <stdlib.h>

#include "cterm_internal.h"
#include "cterm_proterm.h"
#include "cterm_render.h"
#include "st_time.h"

/* Cycle counts from the PSE overlay in ProTERM 3.1, PT3.CODE4 at $87C0.
 * Both counters change the same speaker latch. */
unsigned
cterm_proterm_tone(unsigned pitch, unsigned second, unsigned duration, unsigned index, cterm_proterm_edge_fn edge,
    void *context)
{
	unsigned first_reload  = pitch ? 2 * pitch : 256;
	unsigned second_reload = second ? 2 * second : 256;
	if (second == 1) {
		unsigned cycles = 39, count = first_reload;
		unsigned blocks = duration ? 2 * duration : 256;
		unsigned steps  = index ? index : 256;
		while (blocks) {
			while (steps) {
				if (--count == 0) {
					count = first_reload;
					cycles += 12;
					edge(context, cycles - 1);
				}
				else
					cycles += 5;
				cycles += --steps ? 9 : 8;
			}
			cycles += --blocks ? 5 : 4;
			steps = 256;
		}
		return cycles + 6;
	}
	unsigned cycles = 27, divider = 140, count2 = second_reload;
	for (;;) {
		unsigned count1 = first_reload;
		cycles += 11;
		edge(context, cycles - 1);
		for (;;) {
			if (--divider == 0) {
				divider = 256;
				cycles += 10;
				if (duration-- == 0)
					return cycles + 10;
				cycles += 2;
			}
			else
				cycles += 5;
			cycles += 13;
			if (--count1 == 0) {
				cycles += 3;
				break;
			}
			cycles += 15;
			if (--count2 == 0) {
				count2 = second_reload;
				cycles += 13;
				edge(context, cycles - 1);
				cycles += 4;
			}
			else
				cycles += 3;
		}
	}
}

enum {
	APPLE_CLOCK = 1021800
};

struct speaker {
	int16_t *pcm;
	size_t   frame;
	bool     high;
};

static void
speaker_until(struct speaker *s, unsigned cycles)
{
	size_t end = ((uint64_t)cycles * AUDIO_SAMPLE_RATE + APPLE_CLOCK - 1) / APPLE_CLOCK;
	while (s->pcm && s->frame < end) {
		s->pcm[2 * s->frame] = s->pcm[2 * s->frame + 1] = s->high ? INT16_MAX : -INT16_MAX;
		++s->frame;
	}
	s->frame = end;
}

static void
speaker_edge(void *context, unsigned cycles)
{
	struct speaker *s = context;
	speaker_until(s, cycles);
	s->high = !s->high;
}

static void
pace_sound(struct cterminal *cterm, unsigned milliseconds)
{
	uint64_t now;
	if (st_time_monotonic_ms(&now) == 0)
		cterm->proterm_sound_until = now + milliseconds;
}

uint32_t
cterm_proterm_wait_ms(struct cterminal *cterm)
{
	uint64_t now;
	if (!cterm || !cterm->proterm_sound_until)
		return 0;
	if (st_time_monotonic_ms(&now) == 0 && now < cterm->proterm_sound_until)
		return (uint32_t)(cterm->proterm_sound_until - now);
	cterm->proterm_sound_until = 0;
	return 0;
}

static unsigned
speaker_cycles(struct cterminal *cterm, struct speaker *s, bool bell)
{
	if (bell) {
		/* The resident bell services a periodic task between edges. Use its
		 * measured 281 toggles and duration with even spacing. */
		const unsigned duration = APPLE_CLOCK * 168 / 1000;
		for (unsigned i = 1; i <= 281; ++i)
			speaker_edge(s, duration * i / 282);
		return duration;
	}
	return cterm_proterm_tone(cterm->seq_param_int[0], cterm->seq_param_int[1], cterm->seq_param_int[2],
	    cterm->proterm_operand_index, speaker_edge, s);
}

static void
play_speaker(struct cterminal *cterm, bool bell)
{
	struct speaker speaker = {.high = cterm->proterm_speaker_high};
	unsigned       cycles  = speaker_cycles(cterm, &speaker, bell);
	speaker_until(&speaker, cycles);
	bool initial                = cterm->proterm_speaker_high;
	cterm->proterm_speaker_high = speaker.high;
	audio_stream_t *stream      = cterm->quiet ? NULL : cterm_fx_stream(cterm);
	if (stream && (speaker.pcm = malloc(speaker.frame * AUDIO_FRAME_SIZE)) != NULL) {
		speaker.frame = 0;
		speaker.high  = initial;
		speaker_cycles(cterm, &speaker, bell);
		speaker_until(&speaker, cycles);
		if (audio_stream_append_take(stream, speaker.pcm, speaker.frame, NULL) != 0)
			free(speaker.pcm);
	}
	pace_sound(cterm, (cycles * UINT64_C(1000) + APPLE_CLOCK - 1) / APPLE_CLOCK);
}

static void
sound(struct cterminal *cterm, int *speed)
{
	(void)speed;
	play_speaker(cterm, false);
}

/* Present a movie through the next audible command, then let the session
 * process local input until its deadline. Operand bytes can contain any opcode. */
size_t
cterm_proterm_receive_span(const struct cterminal *cterm, const uint8_t *bytes, size_t size)
{
	size_t i = 0;
	if (cterm->accumulator == cterm_accumulate_trailing) {
		i = cterm->seq_trailing_remain;
		if (i >= size)
			return size;
		if (cterm->seq_trailing_handler == sound)
			return i;
	}
	while (i < size) {
		unsigned ch = bytes[i++] & 127;
		if (ch == 7)
			return i;
		if (ch == 20)
			return size - i < 3 ? size : i + 3;
		if (ch == 18 || ch == 30) {
			if (size - i < 2)
				return size;
			i += 2;
		}
	}
	return size;
}

static void
move_horizontal(struct cterminal *cterm, int step)
{
	int x = cterm_render_position_x(cterm);
	if (step > 0 && x == cterm->width)
		cterm_adjust_currpos(cterm, 1 - x, 1, true);
	else if (step < 0 && x == 1)
		cterm_adjust_currpos(cterm, cterm->width - 1, -1, true);
	else
		cterm_adjust_currpos(cterm, step, 0, false);
}

static void
draw(struct cterminal *cterm, uint8_t ch)
{
	struct st_console_cell cell;
	int                    x, y;
	SCR_XY(&x, &y);
	if (cterm_render_make_current_cell(cterm, &cell, ch, 0) == 0) {
		/* The ROM importer preserves the native slots with bit 7 flipped.
		 * Normal text keeps its Unicode identity even when displayed inverse. */
		cell.glyph      = ch;
		cell.glyph_font = cell.font;
		if (cterm->proterm_mode == 1)
			cell.flags |= ST_CONSOLE_CELL_REVERSE;
		else if (cterm->proterm_mode == 2 && ch >= '@' && ch <= '_')
			cell.glyph |= 0x80;
		cterm_render_write_cells(cterm, x, y, x, y, &cell);
	}
	move_horizontal(cterm, 1);
}

static void
repeat(struct cterminal *cterm, int *speed)
{
	(void)speed;
	unsigned ch = cterm->seq_param_int[0], count = cterm->seq_param_int[1];
	if (count == 0)
		count = 256;
	while (count--)
		draw(cterm, ch < 32 || ch == 127 ? ' ' : ch);
}

static void
position(struct cterminal *cterm, int *speed)
{
	(void)speed;
	int x = (uint8_t)(cterm->seq_param_int[0] - 32) + 1;
	int y = (uint8_t)(cterm->seq_param_int[1] - 32) + 1;
	cterm_render_set_position(cterm, x > cterm->width ? cterm->width : x,
	    y > cterm->height ? cterm->height : y);
}

void
cterm_dispatch_proterm(struct cterminal *cterm, unsigned char ch, int *speed)
{
	(void)speed;
	int x = cterm_render_position_x(cterm), y = cterm_render_position_y(cterm);
	int sx, sy, left = cterm->x, right = left + cterm->width - 1, bottom = cterm->y + cterm->height - 1;
	SCR_XY(&sx, &sy);
	switch (ch) {
		case 1:
		case 13:
			cterm_render_set_position(cterm, 1, y);
			break;
		case 2:
			cterm_render_set_position(cterm, cterm->width, y);
			break;
		case 4:
			if (sx < right)
				cterm_render_move_cells(cterm, sx + 1, sy, right, sy, sx, sy);
			cterm_render_fill_blank(cterm, right, sy, right, sy, cterm->bg_color);
			break;
		case 5:
			cterm_respond(cterm, "\x1d", 1);
			break;
		case 6:
			if (sx < right)
				cterm_render_move_cells(cterm, sx, sy, right - 1, sy, sx + 1, sy);
			cterm_render_fill_blank(cterm, sx, sy, sx, sy, cterm->bg_color);
			break;
		case 7:
			play_speaker(cterm, true);
			break;
		case 8:
			move_horizontal(cterm, -1);
			if (cterm->proterm_destructive_backspace) {
				SCR_XY(&sx, &sy);
				cterm_render_fill_blank(cterm, sx, sy, sx, sy, cterm->bg_color);
			}
			break;
		case 9:
			x = (x - 1) / 8 * 8 + 9;
			if (x <= cterm->width)
				cterm_render_set_position(cterm, x, y);
			break;
		case 10:
		case 11:
			cterm_adjust_currpos(cterm, 0, ch == 10 ? 1 : -1, true);
			break;
		case 12:
		case 24:
			if (ch == 12)
				cterm_clearscreen(cterm, (char)cterm->attr);
			cterm_render_set_position(cterm, 1,
			    cterm->status_display_type && cterm->height > 1 ? 2 : 1);
			break;
		case 14:
		case 15:
		case 16:
			cterm->proterm_mode = ch - 14;
			break;
		case 18:
		case 20:
		case 30:
			cterm->seq_param_count      = 0;
			cterm->seq_trailing_remain  = ch == 20 ? 3 : 2;
			cterm->seq_trailing_handler = ch == 18 ? repeat : ch == 20 ? sound : position;
			cterm->accumulator          = cterm_accumulate_trailing;
			break;
		case 21:
			move_horizontal(cterm, 1);
			break;
		case 22:
			if (sy < bottom)
				cterm_render_move_cells(cterm, left, sy, right, bottom - 1, left, sy + 1);
			cterm_render_fill_blank(cterm, left, sy, right, sy, cterm->bg_color);
			break;
		case 23:
		case 25:
			cterm_render_fill_blank(cterm, sx, sy, right, sy, cterm->bg_color);
			if (ch == 23 && sy < bottom)
				cterm_render_fill_blank(cterm, left, sy + 1, right, bottom, cterm->bg_color);
			break;
		case 26:
			cterm_dellines(cterm, 1);
			break;
		default:
			if (ch >= 32 && ch < 127)
				draw(cterm, ch);
			break;
	}
}
