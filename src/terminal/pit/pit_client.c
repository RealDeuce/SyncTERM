/* Native graphics terminal for The PIT!
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "pit_game.h"
#include "st_time.h"

bool
pit_invitation(struct pit_invitation *detector, uint8_t byte)
{
	static const uint8_t prompt[] =
	    "Please activate your \033[0;1;36;44mGRAPHICS TERMINAL\033[0;1;37;44m now if you wish to use it."
	    "\033[0;37;44m      \xdb\033[3;1H\xdb       \033[0;1;37;44mOtherwise press the \033[0;1;33;44m<Space Bar>"
	    "\033[0;1;37;44m key to continue.\033[0;37;44m                       \xdb\033[4;1H\xdb"
	    "\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc"
	    "\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc"
	    "\xdb\033[1;1H\033[1;1H";
	static const uint8_t full_block[]  = {0xe2, 0x96, 0x88};
	static const uint8_t lower_block[] = {0xe2, 0x96, 0x84};
	uint8_t              expected     = prompt[detector->matched];
	const uint8_t       *block        = expected == 0xdb ? full_block : expected == 0xdc ? lower_block : NULL;

	/* Match the same border glyphs when the ANSI connection uses UTF-8. */
	if (block != NULL && byte == block[detector->block_byte]) {
		if (++detector->block_byte < sizeof(full_block))
			return false;
		byte = expected;
	}
	else if (detector->block_byte != 0)
		detector->matched = 0;
	detector->block_byte = 0;

	detector->matched = byte == prompt[detector->matched] ? detector->matched + 1 : byte == prompt[0];
	if (detector->matched != sizeof(prompt) - 1)
		return false;
	detector->matched = 0;
	return true;
}

void
pit_leave(struct game *g, int status)
{
	g->result = status;
	longjmp(g->exit, 1);
}

void
pit_check(struct game *g, int status)
{
	if (status)
		pit_leave(g, status);
}

int
pit_milliseconds(struct game *g, uint64_t *now)
{
	return g->host->milliseconds ? g->host->milliseconds(g->host->wire.context, now)
	                             : st_time_monotonic_ms(now);
}

static void
footer(struct game *g, const char *state)
{
	struct pit_screen *s = &g->screen;
	uint64_t           now;
	bool               changed = strcmp(g->link_status, state) != 0;
	pit_check(g, pit_milliseconds(g, &now));
	uint64_t elapsed = g->clock_started ? (now - g->clock_start) / 1000 : 0;
	if (elapsed) {
		g->seconds = elapsed >= g->seconds ? 0 : g->seconds - (uint32_t)elapsed;
		g->clock_start += elapsed * 1000;
	}
	int  minutes_left  = (int)(g->seconds / 60);
	bool clock_changed = g->clock_started && minutes_left != g->displayed_minutes;
	if (!changed && !clock_changed)
		return;
	struct pit_data font = s->font;
	unsigned        mode = s->text_mode, fg = s->shadow_fg, bg = s->shadow_bg;
	int             depth = s->shadow_depth;
	s->font               = pit_entry(pit_PITFNT_NDF, "MENU9.FNT");
	s->text_mode          = 1;
	s->shadow_fg          = 8;
	s->shadow_bg          = 255;
	s->shadow_depth       = 2;
	char minutes[32];
	snprintf(minutes, sizeof(minutes), "%3u Mins", (unsigned)(g->seconds / 60));
	for (int p = 1; p >= 0; --p) {
		if (changed) {
			pit_fill(s, p, 512, 188, 635, 197, 4);
			pit_aligned_text(s, p, 512, 188, 124, false, (const uint8_t *)state, strlen(state), 11,
			    255);
		}
		if (clock_changed) {
			pit_fill(s, p, 449, 188, 505, 197, 4);
			pit_put(s, p, 449, 188, minutes, 15);
		}
	}
	s->font         = font;
	s->text_mode    = mode;
	s->shadow_fg    = fg;
	s->shadow_bg    = bg;
	s->shadow_depth = depth;
	if (clock_changed)
		g->displayed_minutes = minutes_left;
	snprintf(g->link_status, sizeof(g->link_status), "%s", state);
	pit_check(g, g->host->draw(g->host->wire.context, s));
}

static void
retry_footer(void *ctx, unsigned attempt)
{
	char status[32];
	snprintf(status, sizeof(status), "TERM Retry: %u", attempt);
	footer(ctx, status);
}

const uint8_t *
pit_read(struct game *g, size_t size)
{
	footer(g, "Receiving Data...");
	pit_check(g, pit_receive(&g->host->wire, size, &g->record));
	return g->record.bytes;
}

unsigned
pit_number(struct game *g, size_t size)
{
	const uint8_t *p = pit_read(g, size);
	return size == 1 ? p[0] : size == 2 ? pit_word(p) : pit_dword(p);
}

void
pit_string(struct game *g, char *out, size_t cap)
{
	const uint8_t *p   = pit_read(g, 0);
	const uint8_t *end = memchr(p, 0, g->record.size);
	if (!end)
		pit_leave(g, IO_ERROR_PROTOCOL);
	size_t len = (size_t)(end - p);
	if (len >= cap)
		len = cap - 1;
	memcpy(out, p, len);
	out[len] = 0;
}

void
pit_draw_scene(struct game *g, unsigned id)
{
	pit_check(g, pit_scene(&g->screen, pit_PIT_GLF, id));
}

static void
show(struct game *g)
{
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

void
pit_present_page(struct game *g, unsigned page, unsigned milliseconds)
{
	g->screen.visible = page;
	if (milliseconds && g->host->frame)
		pit_check(g, g->host->frame(g->host->wire.context, &g->screen, milliseconds));
	else
		show(g);
}

void
pit_present_dialog(struct game *g)
{
	struct pit_screen *s = &g->screen;
	pit_present_page(g, 1, 0);
	pit_copy_page(s, 1, 0);
	pit_present_page(g, 0, 0);
}

void
pit_restore_dialog(struct game *g, unsigned saved_page)
{
	pit_copy_page(&g->screen, saved_page, 1);
	pit_present_dialog(g);
	/* The caller resumes composing on its working page. */
	g->screen.visible = 1;
}

void
pit_closing_status(struct game *g, const char *title)
{
	static const char *const states[] = {"YOU WERE KILLED IN COMBAT", "YOU ARE EXITING NORMALLY",
	    "BATTLE TO BE RESUMED...", "ERROR: YOU ARE IN COMBAT", "ERROR: YOU ARE ONLINE"};
	if (!title) {
		unsigned state = g->player[0x4a];
		title = state < sizeof(states) / sizeof(*states) ? states[state] : "";
	}
	struct pit_screen *s = &g->screen;
	if (s->visible != 1)
		pit_copy_page(s, s->visible, 1);
	pit_draw_scene(g, 66);
	pit_caption(s, 188, 61, 451, 73, 14, 3, title);
	char minutes[32];
	snprintf(minutes, sizeof(minutes), "%-3u", (unsigned)(g->seconds / 60));
	pit_put(s, 1, 274, 80, minutes, 14);
	pit_present_dialog(g);
	for (int step = 1; step < 32; ++step) {
		/* PTERM truncates 6.46 pixels per step into the 200-pixel gauge. */
		pit_fill(s, 0, 220, 122, 220 + 646 * step / 100, 128, 4);
		pit_present_page(g, 0, 50);
	}
	/* The one-second fallback is selected by the VOC driver configuration,
	 * independently of the player's effects preference. */
	if (!g->host->sound || (g->host->sound_configured && !g->host->sound_configured(g->host->wire.context))) {
		pit_present_page(g, 0, 1000);
		return;
	}
	pit_sound(g, 63, true); /* EXIT01.VOC */
	pit_sound(g, 64, true); /* EXIT02.VOC */
}

void
pit_sound(struct game *g, unsigned index, bool wait)
{
	if (g->player[0xd2] && g->host->sound)
		g->host->sound(g->host->wire.context, index, wait);
}

static void
raw(struct game *g, uint8_t byte)
{
	pit_check(g, g->host->wire.write(g->host->wire.context, &byte, 1));
}

static void sysop_dialog(struct game *, unsigned);

/* The door has announced a key or event with ENQ. */
static int
announced_key(struct game *g, int waiting_for)
{
	unsigned key = pit_number(g, 1);
	if (key != 6) {
		unsigned help = g->pending_help;
		g->pending_help = 0;
		if (help && key == 15) {
			sysop_dialog(g, help);
			return -1;
		}
		return (int)key;
	}
	unsigned event = pit_number(g, 1);
	switch (event) {
		case 5:
		case 6:
		case 7:
		case 12:
			pit_closing_status(g, event == 5   ? "PLAYER HUNGUP..."
					      : event == 6 ? "YOU RAN OUT OF TIME..."
							   : "THE GAME TIMED OUT...");
			if (g->closing_battle)
				pit_arena_closing(g);
			pit_leave(g, 0);
			break;
		case 8:
		case 9:
			/* These are operator notices. The announced 0f key opens
			 * the modal only if the door actually brackets its input. */
			if (!g->saved_dialog && !g->suspended && waiting_for != PIT_CHALLENGE
			    && waiting_for != PIT_CHALLENGE_STATUS)
				g->pending_help = event;
			break;
		case 13:
			if (waiting_for == PIT_CHALLENGE || waiting_for == PIT_CHALLENGE_STATUS)
				break;
			if (g->sysop_chat) {
				g->sysop_chat = false;
				break;
			}
			if (!g->saved_dialog)
				sysop_dialog(g, event);
			break;
		case 10:
			g->seconds = g->seconds > 42900 ? 43200 : g->seconds + 300;
			break;
		case 11:
			g->seconds = g->seconds < 300 ? 0 : g->seconds - 300;
			break;
		case 19:
			if (waiting_for == PIT_CHALLENGE_STATUS)
				return PIT_CHALLENGE_STATUS + (int)pit_number(g, 1);
			break;
		case 20:
		{
			if (waiting_for != PIT_CHALLENGE)
				break;
			unsigned challenge = pit_number(g, 1);
			pit_message_event(g, pit_number(g, 1));
			return challenge == 'C' ? PIT_CHALLENGE : -1;
		}
		case 15:
			if (waiting_for == PIT_CHALLENGE_STATUS || g->sysop_chat)
				break;
			if (waiting_for == PIT_DUEL_READY)
				return PIT_DUEL_READY;
			g->suspended = !g->suspended;
			return g->suspended ? -1 : 254;
	}
	return -1;
}

static int
remote_frame(struct game *g, int waiting_for)
{
	pit_check(g, pit_receive_record(&g->host->wire, 1, &g->record, true));
	if (waiting_for == PIT_FIRE_TURN)
		return PIT_FIRE_TURN;
	/* Only the legacy chat history skip starts without an announcement. */
	if (g->record.bytes[0] == 'S')
		pit_message_event(g, 'S');
	else if (g->host->wire.packet)
		pit_leave(g, IO_ERROR_PROTOCOL);
	return -1;
}

static int
remote_key(struct game *g, bool raw_keys, int waiting_for)
{
	const struct pit_wire *wire = &g->host->wire;
	if (pit_pending(wire) == PIT_TYPED) {
		if (waiting_for != PIT_CHALLENGE && waiting_for != PIT_FIRE_TURN)
			pit_leave(g, IO_ERROR_PROTOCOL);
		return remote_frame(g, waiting_for);
	}
	uint8_t byte;
	pit_check(g, pit_read_raw(wire, &byte));
	if (byte == 5)
		return announced_key(g, waiting_for);
	if (!wire->packet && byte == 24 && (waiting_for == PIT_CHALLENGE || waiting_for == PIT_FIRE_TURN))
		return remote_frame(g, waiting_for);
	/* PTERM's key poll at 0x65b7 admits ordinary serial bytes only in
	 * raw mode. ANSI music also passes through a framed wait this way. */
	if (raw_keys)
		g->pending_help = 0;
	return raw_keys ? (int)byte : -1;
}

static bool
text_key(const struct game *g, int key)
{
	if (key >= ' ' && key <= '~')
		return true;
	return g->wire_version == PIT_WIRE_421
	    && ((key >= 0x80 && key <= 0x9a) || (key >= 0xa0 && key <= 0xa5) || key == 0xe1);
}

/* Queued input can predate negotiation or a change of prompt. Filter at
 * consumption, before sending either a raw byte or a framed key. */
static int
next_key(struct game *g, bool mouse, uint64_t deadline, int *retry)
{
	for (;;) {
		const struct pit_wire *wire = &g->host->wire;
		if (pit_pending(wire) != PIT_EMPTY)
			return PIT_REMOTE;
		/* Deliver all crossed events before retrying a framed key. A
		 * fallback key or a turn change ends the wait and drops the retry. */
		if (*retry && !g->suspended) {
			int key = *retry;
			*retry = 0;
			return key;
		}
		int key = g->host->next(wire->context, &g->screen, mouse, deadline);
		if (key == PIT_REMOTE && wire->packet) {
			pit_check(g, pit_read_packet(wire));
			continue;
		}
		if (key < 127 || key > 255)
			return key;
		if ((g->sysop_chat || g->screen.editing == PIT_EDIT_TEXT) && text_key(g, key))
			return key;
	}
}

/* PTERM's timed theft gauge polls once before painting each step. The door
 * may already have sent the result word when no stop key was pressed. */
bool
pit_poll_stop(struct game *g, uint64_t now, unsigned *hold, bool *mouse)
{
	const struct pit_wire *wire = &g->host->wire;
	int retry = 0;
	do {
		int key = next_key(g, g->mouse, now, &retry);
		if (key == IO_ERROR_TIMED_OUT)
			return false;
		if (key < 0)
			pit_leave(g, key);
		if (key == PIT_REMOTE) {
			bool result;
			pit_check(g, pit_record_follows(wire, &result));
			if (result)
				return true;
			if (remote_key(g, false, 0) <= 0)
				continue;
		}
		else {
			int status = pit_key(wire, (uint8_t)key, PIT_KEY_EVENTS);
			if (status == PIT_PACKET_READY) {
				retry = key;
				continue;
			}
			if (status != PIT_KEY_INTERRUPTED) {
				pit_check(g, status);
				*mouse = (key & PIT_MOUSE_KEY) != 0;
				*hold = *mouse ? 0 : 100;
				return true;
			}
			if (announced_key(g, 0) <= 0)
				return false;
		}
		*hold = 50;
		return true;
	} while (retry && !g->suspended);
	return false;
}

void
pit_flash_option(struct game *g, const struct pit_button_outline *outline, unsigned milliseconds, bool mouse)
{
	struct pit_screen *s = &g->screen;
	bool hidden = s->pointer_hidden;
	s->pointer_hidden = true;
	pit_draw_outline(s, outline, true);
	pit_present_page(g, s->visible, milliseconds);
	if (mouse && g->host->wait_release)
		pit_check(g, g->host->wait_release(g->host->wire.context));
	pit_draw_outline(s, outline, false);
	s->pointer_hidden = hidden;
	show(g);
}

static int
read_input(struct game *g, const char *allowed, bool framed, int event)
{
	int retry = 0;
	for (;;) {
		footer(g, g->suspended ? "- WAIT STATE -" : "- IDLE STATE -");
		show(g);
		uint64_t deadline = g->seconds ? g->clock_start + 1000 * (1 + g->seconds % 60) : UINT64_MAX;
		int key = next_key(g, g->mouse, deadline, &retry);
		if (key == IO_ERROR_TIMED_OUT)
			continue;
		if (key == IO_ERROR_NOT_CONNECTED)
			pit_closing_status(g, "PLAYER HUNGUP...");
		if (key < 0)
			pit_leave(g, key);
		bool remote = key == PIT_REMOTE;
		bool mouse_key = !remote && (key & PIT_MOUSE_KEY) != 0;
		if (remote)
			key = remote_key(g, !framed && !g->editor_framed, event);
		else {
			g->pending_help = 0;
			key &= ~PIT_MOUSE_KEY;
			if (key <= 0 || key > 255 || g->suspended)
				continue;
			footer(g, "Sending Data...");
			if (mouse_key || framed || (g->screen.editing && g->editor_framed)) {
				int status = pit_key(&g->host->wire, (uint8_t)key,
				    event == PIT_FIRE_TURN ? PIT_KEY_EVENTS_OR_TURN : PIT_KEY_EVENTS);
				if (status == PIT_PACKET_READY) {
					retry = key | (mouse_key ? PIT_MOUSE_KEY : 0);
					continue;
				}
				if (status == PIT_KEY_INTERRUPTED) {
					remote = true;
					mouse_key = false;
					key = announced_key(g, event);
				}
				else if (status == PIT_TURN_STARTED)
					key = remote_frame(g, event);
				else
					pit_check(g, status);
			}
			else
				raw(g, (uint8_t)key);
		}
		if (event && (key == event || (event == PIT_CHALLENGE_STATUS && key >= event)))
			return key;
		if (key <= 0 || key > 255 || g->suspended)
			continue;
		int lower = key >= 'A' && key <= 'Z' ? key - 'A' + 'a' : key;
		if (allowed && !strchr(allowed, lower))
			continue;
		struct pit_screen *s = &g->screen;
		struct pit_button_outline outline;
		unsigned hotkey = lower >= 'a' && lower <= 'z' ? (unsigned)(lower - 'a' + 'A') : (unsigned)lower;
		if (framed && !event && !s->editing && (allowed || s->dismiss_button)
		    && pit_find_outline(s, hotkey, !allowed, &outline)) {
			pit_flash_option(g, &outline, mouse_key ? 0 : remote ? 50 : 100, mouse_key);
		}
		return framed ? lower : key;
	}
}

int
pit_input(struct game *g, const char *allowed, bool framed)
{
	return read_input(g, allowed, framed, 0);
}

int
pit_event_input(struct game *g, const char *allowed, int event)
{
	return read_input(g, allowed, true, event);
}

/* The door temporarily switches its keyboard handling while a sysop dialog
 * owns the screen. Preserve the caller's editor contents and selection. */
static void
sysop_dialog(struct game *g, unsigned event)
{
	g->saved_dialog = malloc(sizeof(g->screen));
	if (!g->saved_dialog)
		pit_leave(g, IO_ERROR_OUT_OF_MEMORY);
	memcpy(g->saved_dialog, &g->screen, sizeof(g->screen));
	pit_copy_page(&g->screen, g->screen.visible, 0);
	pit_copy_page(&g->screen, 0, 3);
	pit_present_page(g, 3, 0);
	pit_draw_scene(g, event == 13 ? 29 : event == 8 ? 28 : 27);
	if (event == 9) {
		/* The DOS terminal reported its conventional-memory heap here. */
		pit_put(&g->screen, 0, 335, 84, "N/A", 14);
		pit_put(&g->screen, 0, 335, 97, "N/A", 14);
	}
	pit_present_page(g, 0, 0);
	bool help_open = true;
	int retry = 0;
	int  column[2] = {0, 0}, row[2] = {0, 0};
	int  stride = 1 + ((g->screen.font.data[0] + 0x60u) & 255);
	if (event == 13)
		g->screen.text_mode = 0;
	g->sysop_chat = event == 13;
	while (event == 13 ? g->sysop_chat : help_open) {
		int key = next_key(g, false, UINT64_MAX, &retry);
		if (key < 0)
			pit_leave(g, key);
		bool remote = key == PIT_REMOTE;
		if (remote)
			key = remote_key(g, g->sysop_chat || (g->screen.editing && !g->editor_framed), 0);
		if (key < 0 || key > 255)
			continue;
		if (event != 13) {
			if (remote && key == 15)
				help_open = false;
			else if (remote && key == '\r' && g->screen.editing)
				g->editor_framed = true;
			else if (!remote) {
				if (g->screen.editing && !g->editor_framed)
					raw(g, (uint8_t)key);
				else {
					int status = pit_key(&g->host->wire, (uint8_t)key, PIT_KEY_PLAIN);
					if (status == PIT_PACKET_READY)
						retry = key;
					else
						pit_check(g, status);
				}
			}
			continue;
		}
		if (!remote)
			raw(g, (uint8_t)key);
		int pane = remote ? 0 : 1;
		int top = pane ? 97 : 21;
		if (key == '\b' && column[pane]) {
			--column[pane];
			int x = 5 + column[pane] * stride, y = top + row[pane] * 11;
			pit_fill(&g->screen, 0, x, y, x + stride - 1, y + 8, 0);
		}
		else if (text_key(g, key)) {
			uint8_t glyph = (uint8_t)key;
			pit_text(&g->screen, 0, 5 + column[pane] * stride, top + row[pane] * 11,
			    &glyph, 1, pane ? 11 : 14, 0);
			++column[pane];
		}
		if (key == '\r' || column[pane] == 70) {
			column[pane] = 0;
			if (++row[pane] == 6) {
				/* PTERM retains the last two lines when the pane fills. */
				for (int y = top; y < top + 22; ++y)
					memcpy(&g->screen.pixels[0][y][3], &g->screen.pixels[0][y + 44][3], 634);
				pit_fill(&g->screen, 0, 3, top + 22, 636, top + 64, 0);
				row[pane] = 2;
			}
		}
		show(g);
	}
	if (event == 13 && g->screen.editing)
		g->editor_framed = true;
	pit_present_page(g, 3, 0);
	pit_copy_page(&g->screen, 3, 0);
	pit_present_page(g, 0, 0);
	memcpy(&g->screen, g->saved_dialog, sizeof(g->screen));
	free(g->saved_dialog);
	g->saved_dialog = NULL;
	show(g);
}

static void
edit_field(struct game *g, int x, int y, char *value, size_t cap, bool numeric,
    unsigned colour, unsigned background, bool hide_pointer)
{
	struct pit_screen *s = &g->screen;
	bool hidden = s->pointer_hidden;
	if (hide_pointer)
		s->pointer_hidden = true;
	size_t n = strlen(value);
	s->editing = numeric ? PIT_EDIT_NUMBER : PIT_EDIT_TEXT;
	g->editor_framed = false;
	for (;;) {
		int stride = 1 + ((s->font.data[0] + 0x60u) & 255);
		int height = s->font.data[1];
		pit_fill(s, s->visible, x, y, x + (int)cap * stride - 1, y + height - 1, background);
		unsigned mode = s->text_mode;
		s->text_mode = 0;
		for (size_t i = 0; i <= n; ++i) {
			uint8_t ch = i == n ? '_' : (uint8_t)value[i];
			pit_text(s, s->visible, x + (int)i * stride, y, &ch, 1, colour, background);
		}
		s->text_mode = mode;
		int key = pit_input(g, numeric ? "0123456789\b\r" : NULL, false);
		if (key == '\r')
			break;
		if (key == '\b' && n)
			value[--n] = 0;
		else if (text_key(g, key) && n + 1 < cap) {
			value[n++] = (char)key;
			value[n] = 0;
		}
	}
	s->pointer_hidden = hidden;
	s->editing = PIT_EDIT_NONE;
	g->editor_framed = false;
}

void
pit_edit_number(struct game *g, int x, int y, char *value, size_t cap, unsigned background, bool hide_pointer)
{
	edit_field(g, x, y, value, cap, true, 14, background, hide_pointer);
}

void
pit_edit_text(struct game *g, int x, int y, char *value, size_t cap, unsigned colour, unsigned background,
    bool hide_pointer)
{
	edit_field(g, x, y, value, cap, false, colour, background, hide_pointer);
}

static void
read_equipment(struct game *g, size_t first)
{
	static const size_t sizes[] = {43, 48, 32};
	for (size_t i = first; i < 3; ++i)
		memcpy(g->equipment[i], pit_read(g, sizes[i]), sizes[i]);
}

void
pit_equipment(struct game *g)
{
	read_equipment(g, 0);
}

void
pit_immortal_promotion(struct game *g)
{
	g->closing_battle = NULL;
	g->in_arena = false;
	const uint8_t *record = pit_read(g, 0);
	if (g->record.size == 2) {
		unsigned count = pit_word(record);
		if (count > 10)
			pit_leave(g, IO_ERROR_PROTOCOL);
		for (unsigned i = 0; i < count; ++i)
			pit_read(g, 48);
		pit_equipment(g);
	}
	else if (g->record.size == 43) {
		memcpy(g->equipment[0], record, 43);
		read_equipment(g, 1);
	}
	else
		pit_leave(g, IO_ERROR_PROTOCOL);

	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 0, 1);
	for (unsigned scene = 91; scene <= 92; ++scene) {
		pit_draw_scene(g, scene);
		if (scene == 91) {
			/* Scene 91 saves PITWIN1 on page 2 before drawing PITWIN2 on page 1. */
			s->pointer_hidden = true;
			pit_present_page(g, 2, 2000);
		}
		/* DOS clears staged typeahead before both full-screen dismissals. */
		if (g->host->flush_keys)
			pit_check(g, g->host->flush_keys(g->host->wire.context));
		s->pointer_hidden = false;
		s->dismiss_on_click = true;
		pit_present_dialog(g);
		pit_input(g, NULL, true);
	}
	g->player[0x4a] = 1;
	pit_closing_status(g, NULL);
	pit_leave(g, 0);
}

static void
player(struct game *g)
{
	memcpy(g->player, pit_read(g, 293), 293);
	g->cash  = pit_dword(g->player + 0x73);
	g->bank  = pit_dword(g->player + 0x77);
	g->mouse = g->player[0xd5] != 0;
}

static void
registration_field(struct game *g, int top, char *value, size_t cap)
{
	struct pit_screen *s = &g->screen;
	pit_present_dialog(g);
	pit_field(s, 0, 275, top, 602, top + 10, 9);
	pit_edit_text(g, 277, top + 1, value, cap, 14, 9, true);
	s->visible = 1;
	pit_fill(s, 1, 275, top, 602, top + 10, 7);
	pit_put(s, 1, 275, top + 1, value, 14);
}

static bool
alias_rejected(struct game *g)
{
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 0, 3);
	s->visible = 3;
	show(g);
	pit_check(g, pit_scene_layer(s, pit_PIT_GLF, 10));
	s->visible = 0;
	show(g);
	/* PTERM suspends keyboard input and services events until 0f resumes it. */
	g->suspended = true;
	pit_input(g, "\xfe", true);
	bool duplicate = pit_number(g, 2) != 0;
	pit_present_page(g, 3, 0);
	pit_copy_page(s, 3, 0);
	pit_present_page(g, 0, 0);
	return duplicate;
}

static void
new_player(struct game *g)
{
	struct pit_screen *s = &g->screen;
	pit_equipment(g);
	pit_fill(s, 1, 0, 0, PIT_WIDTH - 1, 187, 0);
	pit_draw_scene(g, 8);
	if (g->wire_version == PIT_WIRE_421) {
		/* Scene 8 includes the original protocol version in its caption. */
		pit_caption(s, 217, 74, 422, 86, 14, 4, "THE PIT v4.21: COLOR SETTINGS");
	}
	pit_present_dialog(g);
	pit_input(g, "yn", true);
	pit_fill(s, 1, 0, 0, PIT_WIDTH - 1, 187, 0);
	pit_fill(s, 0, 0, 0, PIT_WIDTH - 1, 187, 0);
	if (g->host->music)
		pit_check(g, g->host->music(g->host->wire.context, pit_01_ans.data, pit_01_ans.size));
	/* PTERM track 1 plays seven eighth notes before it asks about music.
	 * Each tone takes five BIOS ticks, followed by one tick of silence. */
	pit_present_page(g, 0, (7 * 6 * PIT_BIOS_TICK_US + 500) / 1000);
	pit_draw_scene(g, 9);
	pit_present_dialog(g);
	int music = pit_input(g, "yn", true);
	pit_fill(s, 1, 275, 42, 602, 52, 7);
	pit_put(s, 1, 276, 42, music == 'y' ? "YES, BBS Music Active" : "NO, BBS Music Inactive", 15);
	pit_signup_menu_choices(s);
	pit_present_dialog(g);
	int menu = pit_input(g, "ern", true);
	s->choice_count = 0; /* The raw signup fields have no mouse bindings. */
	pit_fill(s, 1, 275, 61, 602, 71, 7);
	const char *caption = menu == 'e' ? "ENHANCED ANSI MENUS"
	                      : menu == 'r' ? "REGULAR ANSI MENUS"
	                                    : "EXPERT MODE/NO MENUS";
	pit_put(s, 1, 275, 62, caption, 15);
	char alias[36];
	do {
		/* The new player's BBS name first arrives in the accepted profile. */
		alias[0] = 0;
		registration_field(g, 75, alias, sizeof(alias));
	} while (alias_rejected(g));
	char phrase[36] = "";
	registration_field(g, 89, phrase, sizeof(phrase));
	phrase[0] = 0;
	registration_field(g, 103, phrase, sizeof(phrase));
	pit_copy_page(s, 1, 3);
	pit_draw_scene(g, 11);
	s->dismiss_on_click = true;
	pit_present_dialog(g);
	/* Page 0 shows the notice. Keep its bevel off the backing page's footer. */
	pit_copy_page(s, 3, 1);
	pit_input(g, NULL, true);
	player(g);
}

void
pit_update_allowances(struct game *g)
{
	unsigned level = pit_word(g->player + 0x4b);
	g->player[0x51] = level < 10 ? 1 : level < 50 ? 2 : level < 200 ? 3 : 4;
	g->player[0x52] = level < 50 ? 2 : g->player[0x51];
}

static void
reset_character(struct game *g)
{
	/* PTERM 4.17 uses the same reset at 0x7745 for Suicide and the demo level cap. */
	g->player[0x4a] = 1;
	pit_set_word(g->player + 0x4b, 1);
	pit_set_word(g->player + 0x4d, 10);
	pit_set_word(g->player + 0x4f, 10);
	pit_update_allowances(g);
	memset(g->player + 0x53, 0, 0x7e - 0x53); /* Equipment, inventory, balances and ailments. */
	g->cash = g->starting_cash;
	g->bank = 0;
	pit_set_dword(g->player + 0x73, g->cash);
	memset(g->player + 0xd7, 0, 5); /* Pending assassins and hangup. */
	pit_set_word(g->player + 0xdf, 0);
	g->player[0x105] = 0;
	g->player[0x106] = 50;
	pit_set_word(g->player + 0x123, 0);
	pit_equipment(g);
}

static void
boxed_notice(struct game *g, const char *text)
{
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 1, 2);
	pit_draw_scene(g, 104);
	pit_caption(s, 196, 83, 441, 93, 15, 7, text);
	s->dismiss_on_click = true;
	pit_present_dialog(g);
	pit_input(g, NULL, true);
	pit_restore_dialog(g, 2);
}

static void
village_notice(struct game *g, const char *text)
{
	pit_village_screen(g, 30);
	boxed_notice(g, text);
}

static void
login(struct game *g, const char **exit_notice)
{
	g->multiline = pit_number(g, 2) != 0;
	memcpy(g->header, pit_read(g, 27), 27);
	pit_string(g, g->currency, sizeof(g->currency));
	pit_string(g, g->abbreviation, sizeof(g->abbreviation));
	memcpy(g->class_names.arena, pit_read(g, sizeof(g->class_names.arena)), sizeof(g->class_names.arena));
	g->starting_cash = pit_number(g, 4);
	memcpy(g->options, pit_read(g, 4), 4);
	memcpy(g->class_names.magic, pit_read(g, sizeof(g->class_names.magic)), sizeof(g->class_names.magic));
	g->screen.class_names = &g->class_names;
	memcpy(g->item_map, pit_read(g, 24), 24);
	if ((int16_t)pit_number(g, 2) > 0 && (int16_t)pit_word(g->header + 10) > 0) {
		player(g);
		if (!pit_number(g, 2)) {
			pit_draw_scene(g, 89);
			pit_present_dialog(g);
			pit_input(g, NULL, true);
			if (exit_notice)
				*exit_notice = "\033[0m\033[2J\033[H[ERROR]: CORRUPTION - Player's BBS Game Data File Is Corrupt!\r\n";
			pit_leave(g, 0);
		}
		pit_equipment(g);
		unsigned year       = pit_number(g, 2);
		g->player[0xcd]     = (uint8_t)year;
		g->player[0xce]     = (uint8_t)(year >> 8);
		const uint8_t *date = pit_read(g, 5);
		g->player[0xcc]     = date[0];
		g->player[0xcb]     = date[1];
		g->player[0xc6]     = date[2];
		g->player[0x105]    = date[3];
		g->player[0x106]    = date[4];
		pit_number(g, 2);
		g->cash = pit_number(g, 4);
	}
	else
		new_player(g);
	g->seconds = pit_number(g, 4);
	if (!g->seconds) {
		/* PTERM switches to a fresh mode 3 page before printing at home. */
		if (exit_notice)
			*exit_notice = "\033[0m\033[2J\033[H<[ YOU HAVE NO TIME LEFT IN THE PIT! ]>\r\n";
		pit_leave(g, 0);
	}
	pit_check(g, pit_milliseconds(g, &g->clock_start));
	/* PTERM compares successive whole seconds on the running system clock. */
	g->clock_start -= g->clock_start % 1000;
	g->clock_started = true;
	if (g->multiline && pit_number(g, 1) == 3) {
		pit_copy_page(&g->screen, g->screen.visible, 1);
		boxed_notice(g, "YOUR SIMULATION IS BEING ATTACKED");
		pit_leave(g, 0);
	}
	char reg[120], serial[80], date[80];
	pit_string(g, reg, sizeof(reg));
	pit_string(g, serial, sizeof(serial));
	pit_string(g, date, sizeof(date));
	g->door_version = pit_number(g, 2);
	struct pit_screen *s = &g->screen;
	pit_fill(s, 1, 0, 0, PIT_WIDTH - 1, 184, 0);
	pit_draw_scene(g, 13);
	char title[48];
	snprintf(title, sizeof(title), "THE PIT v%u.%02u (Registered)", g->door_version / 100, g->door_version % 100);
	pit_put(s, 1, 73, 55, title, 14);
	s->font = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	s->shadow_fg = 12;
	pit_put(s, 1, 223, 94, reg, 12);
	pit_put(s, 1, 223, 105, serial, 12);
	pit_put(s, 1, 223, 116, date, 12);
	pit_present_dialog(g);
	int fast = pit_input(g, "yn", true);
	pit_sound(g, 65, true); /* WELCOME.VOC, after either Fast Login answer. */
	s->visible = 1;
	if (fast == 'n') {
		pit_draw_scene(g, 15);
		pit_present_dialog(g);
		if (pit_input(g, "yn", true) == 'y') {
			unsigned count = pit_number(g, 2);
			pit_draw_scene(g, count ? 16 : 17);
			for (unsigned i = 0; i < count; ++i) {
				const uint8_t *entry = pit_read(g, 48);
				if (i < 10) {
					int y = 38 + 12 * (int)i;
					char value[32];
					uint32_t wins = pit_dword(entry + 40), losses = pit_dword(entry + 44);
					uint64_t fights = (uint64_t)wins + losses;
					pit_text(s, 1, 65, y, entry, 27, 11, 255);
					snprintf(value, sizeof(value), "%ld", (long)(int32_t)pit_dword(entry + 36));
					pit_put(s, 1, 387, y, value, 11);
					snprintf(value, sizeof(value), "%6.2f%%", fights ? 100.0 * wins / fights : 0.0);
					pit_put(s, 1, 556, y, value, 11);
				}
			}
			pit_present_dialog(g);
			pit_input(g, NULL, true);
		}
		s->visible = 1;
		pit_draw_scene(g, 18);
		pit_present_dialog(g);
		pit_input(g, NULL, true);
	}
	if (pit_number(g, 1) && pit_word(g->player + 0x4b) >= 8) {
		pit_draw_scene(g, 19);
		pit_present_dialog(g);
		pit_input(g, NULL, true);
		reset_character(g);
	}
	pit_update_allowances(g);
	g->player[0x4a] = (uint8_t)pit_number(g, 1);
	if (g->player[0x4a] == 2) {
		if (pit_number(g, 1)) {
			village_notice(g, "YOU HAVE A BATTLE TO CONTINUE");
			pit_arena(g, PIT_ARENA_RESUME);
		}
		g->player[0x4a] = 1;
		return;
	}
	if (pit_number(g, 1))
		pit_immortal_promotion(g);
	if (!pit_number(g, 1)) {
		unsigned loss = pit_number(g, 2), health = pit_number(g, 2);
		memset(g->screen.pixels[1], 0, 188 * PIT_WIDTH);
		pit_draw_scene(g, 90);
		char note[32];
		snprintf(note, sizeof(note), "%d", (int16_t)loss);
		pit_put(&g->screen, 1, 232, 103, note, 15);
		snprintf(note, sizeof(note), "%d", (int16_t)health);
		pit_put(&g->screen, 1, 232, 114, note, 15);
		pit_text(&g->screen, 1, 232, 125, g->equipment[0], 18, 15, 255);
		pit_text(&g->screen, 1, 232, 136, g->equipment[1], 18, 15, 255);
		g->screen.dismiss_on_click = true;
		pit_present_dialog(g);
		pit_input(g, NULL, true);
		g->screen.visible = 1;
		pit_set_word(g->player + 0x4b, pit_word(g->player + 0x4b) - (int16_t)loss);
		unsigned new_hp = pit_word(g->player + 0x4d) - (int16_t)health;
		pit_set_word(g->player + 0x4d, new_hp);
		pit_set_word(g->player + 0x4f, new_hp);
		g->player[0x53] = g->player[0x54] = 0;
		pit_equipment(g);
	}
	if (!g->player[0x4a]
	    || (g->player[0x4a] != 2 && pit_word(g->player + 0x4f) < pit_word(g->player + 0x4d) / 8)) {
		bool resurrect = g->player[0x4a] == 0;
		char title[100], taunt[120] = "";
		snprintf(title, sizeof(title), "%s", resurrect ? "YOU WERE KILLED IN COMBAT..."
		                                               : "YOU ARE NEAR DEATH AND BLEEDING...");
		if (resurrect && pit_word(g->player + 0xdf)) {
			char killer[60];
			pit_string(g, killer, sizeof(killer));
			snprintf(title, sizeof(title), "YOU WERE KILLED IN COMBAT BY: %s", killer);
			snprintf(taunt, sizeof(taunt), "%s says,\"%.36s\"", killer, (const char *)g->player + 0xe1);
			pit_set_word(g->player + 0xdf, 0);
		}
		memcpy(g->player + 0x4d, pit_read(g, 2), 2);
		memcpy(g->player + 0x4f, pit_read(g, 2), 2);
		g->player[0x4a] = 1;
		/* The stock dialog clears the game area on both pages, above the clock. */
		memset(g->screen.pixels[0], 0, 188 * PIT_WIDTH);
		memset(g->screen.pixels[1], 0, 188 * PIT_WIDTH);
		pit_draw_scene(g, 26);
		pit_recovery_dialog(&g->screen, title, taunt, resurrect);
		pit_present_dialog(g);
		pit_sound(g, 54, false);
		pit_input(g, NULL, true);
	}
}

static void
restore_instruction_page(struct game *g, unsigned page)
{
	pit_present_page(g, page, 0);
	pit_copy_page(&g->screen, page, 1);
	pit_copy_page(&g->screen, page, 0);
	pit_present_page(g, 0, 0);
}

static void
instructions(struct game *g)
{
	static const unsigned starts[] = {2, 8, 16, 23, 27, 30, 31, 32, 41, 43, 44, 45, 46, 47, 48, 49};
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 1, 2);
	pit_check(g, pit_scene(s, pit_INSTRUCT_GLF, 0));
	pit_present_dialog(g);
	for (;;) {
		int key = pit_input(g, "abcdefghijklmnoq", true);
		if (key == 'q')
			break;
		unsigned first = starts[key - 'a'], last = starts[key - 'a' + 1] - 1, page = first;
		pit_copy_page(s, 1, 3);
		pit_check(g, pit_scene(s, pit_INSTRUCT_GLF, 1));
		for (;;) {
			pit_check(g, pit_scene_layer(s, pit_INSTRUCT_GLF, page));
			pit_present_page(g, 1, 0);
			pit_copy_page(s, 1, 0);
			if (page == first)
				pit_fill(s, 0, 235, 153, 404, 163, 7);
			if (page == last)
				pit_fill(s, 0, 58, 153, 227, 163, 7);
			pit_present_page(g, 0, 0);
			const char *allowed = first == last ? "c" : page == first ? "nc" : page == last ? "pc" : "npc";
			key = pit_input(g, allowed, true);
			if (key == 'c')
				break;
			if (key == 'n')
				++page;
			else
				--page;
		}
		/* Reinstall the index hitboxes before returning to its saved image. */
		pit_check(g, pit_scene(s, pit_INSTRUCT_GLF, 0));
		restore_instruction_page(g, 3);
	}
	restore_instruction_page(g, 2);
}

/* PTERM thickens a status glyph with a one-pixel shadow in the ink colour. */
static void
status_text(struct pit_screen *s, int x, int y, unsigned color, const char *text)
{
	s->shadow_fg = color;
	pit_text(s, 1, x, y, (const uint8_t *)text, strlen(text), color, 255);
}

static void
status_number(struct pit_screen *s, int x, int y, unsigned color, int digits, uint32_t value)
{
	char text[16];
	snprintf(text, sizeof(text), "%*u", digits, (unsigned)value);
	status_text(s, x, y, color, text);
}

void
pit_bank(struct game *g, bool deposit)
{
	uint32_t *source = deposit ? &g->cash : &g->bank;
	uint32_t *dest   = deposit ? &g->bank : &g->cash;
	uint32_t  limit  = *dest >= 99999999 ? 0 : 99999999 - *dest;
	if (limit > *source)
		limit = *source;
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 1, 3);
	pit_draw_scene(g, 38);
	pit_caption(s, 215, 94, 423, 104, 14, 7,
	    deposit ? "DEPOSIT MONEY INTO BANK" : "WITHDRAW MONEY FROM BANK");
	char text[16];
	snprintf(text, sizeof(text), "%-8u", (unsigned)limit);
	pit_put(s, 1, 265, 112, text, 14);
	pit_present_dialog(g);
	for (;;) {
		int      key    = pit_input(g, "asc", true);
		uint32_t amount = limit;
		if (key == 'c') {
			pit_restore_dialog(g, 3);
			return;
		}
		if (key == 's') {
			char value[9] = "";
			pit_fill(s, 0, 334, 113, 414, 121, 9);
			pit_edit_number(g, 334, 113, value, sizeof(value), 9, true);
			pit_field(s, 0, 332, 112, 415, 121, 0);
			unsigned long requested = strtoul(value, NULL, 10);
			if (!requested || requested > limit)
				continue;
			amount = (uint32_t)requested;
		}
		*source -= amount;
		*dest += amount;
		break;
	}
	pit_copy_page(s, 3, 1);
	struct pit_data font = s->font;
	unsigned mode = s->text_mode, fg = s->shadow_fg;
	s->font = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	s->text_mode = 1;
	pit_field(s, 1, 438, 174, 497, 183, 0);
	pit_field(s, 1, 575, 174, 634, 183, 0);
	status_number(s, 441, 175, 14, 1, g->cash);
	status_number(s, 578, 175, 14, 1, g->bank);
	s->font = font;
	s->text_mode = mode;
	s->shadow_fg = fg;
	pit_present_dialog(g);
	s->visible = 1;
}

void
pit_ammo_text(const struct game *g, char *text, size_t size)
{
	unsigned ammo = g->equipment[1][0x12];
	if (ammo >= 1 && ammo <= 3) {
		unsigned count = ammo == 1 ? 1 : pit_word(g->player + (ammo == 2 ? 0x55 : 0x57));
		snprintf(text, size, "%-3u%c", count, g->projectile_codes[ammo - 1]);
	}
	else
		snprintf(text, size, "N/A");
}

void
pit_hero(struct game *g, int x, int y, bool healthy)
{
	bool armored = (int16_t)pit_word(g->equipment[2] + 0x17) >= 20;
	const char *name = armored ? (healthy ? "HERO3.PCC" : "HERO4.PCC") : (healthy ? "HERO1.PCC" : "HERO2.PCC");
	pit_check(g, pit_image(&g->screen, 1, x, y, pit_entry(pit_PITPCX_NDF, name), 0));
}

void
pit_village_screen(struct game *g, unsigned scene)
{
	pit_draw_scene(g, 20);
	pit_draw_scene(g, scene);
	struct pit_screen *s           = &g->screen;
	struct pit_data    menu_font   = s->font;
	unsigned           menu_shadow = s->shadow_fg;
	s->font                        = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	s->shadow_fg                   = 11;
	const uint8_t *alias           = g->player + 2;
	size_t         length          = 0;
	while (length < 36 && alias[length])
		++length;
	pit_aligned_text(s, 1, 291, 107, 231, false, alias, length, 11, 255);
	for (unsigned i = 0; i < 3; ++i)
		pit_text(s, 1, 387, 120 + (int)i * 11, g->equipment[i], 18, 11, 255);

	char text[32];
	pit_ammo_text(g, text, sizeof(text));
	status_text(s, 375, 153, 11, text);
	unsigned hp = pit_word(g->player + 0x4f), max_hp = pit_word(g->player + 0x4d);
	status_number(s, 462, 153, 12, 4, hp);
	status_number(s, 496, 153, 14, 4, max_hp);
	status_number(s, 568, 153, 11, 3, pit_word(g->player + 0x4b));
	status_number(s, 626, 153, 11, 1, g->player[0x51]);

	uint32_t wins = pit_dword(g->player + 0x6b), losses = pit_dword(g->player + 0x6f);
	status_number(s, 342, 164, 11, 1, pit_dword(g->player + 0x67));
	status_number(s, 460, 164, 11, 8, wins);
	status_number(s, 577, 164, 11, 8, losses);
	uint64_t played = (uint64_t)wins + losses;
	snprintf(text, sizeof(text), "%3.0f%%", played ? 100.0 * wins / played : 0.0);
	status_text(s, 332, 175, 11, text);
	status_number(s, 441, 175, 14, 1, g->cash);
	status_number(s, 578, 175, 14, 1, g->bank);

	static const uint8_t empty_inventory[12] = {0};
	snprintf(text, sizeof(text), "%c %c %c %c", memcmp(g->player + 0x5b, empty_inventory, 12) ? 'M' : ' ',
	    g->player[0x7b] ? 'P' : ' ', g->player[0x7c] ? 'D' : ' ', g->player[0x7d] ? 'B' : ' ');
	status_text(s, 291, 142, 8, text);
	s->font      = menu_font;
	s->shadow_fg = menu_shadow;

	pit_hero(g, 534, 107, hp == max_hp);
	if (scene == 51) {
		/* Magic shop menu 27 has no text rows. PTERM retains the village title. */
		unsigned mode = s->text_mode;
		s->text_mode  = 0;
		pit_menu_text(s, 0, 1, 7, 106, 269, 14);
		s->text_mode = mode;
	}
}

static void
village(struct game *g)
{
	static const char *const ambushes[] = {"A SHADOWY MAN ATTACKS YOU!", "YOU ARE ATTACKED BY ASSASSINS!"};
	for (size_t i = 0; i < sizeof(ambushes) / sizeof(*ambushes); ++i) {
		if (pit_number(g, 1)) {
			village_notice(g, ambushes[i]);
			pit_arena(g, PIT_ARENA_SPECIAL);
		}
	}
	int key = 0;
	for (;;) {
		pit_village_screen(g, 30);
		pit_present_dialog(g);
		if (key)
			pit_page_check(g);
		key = pit_input(g, "x+-iwm*lgaos!ct", true);
		g->screen.visible = 1;
		switch (key) {
			case 'x':
				pit_closing_status(g, NULL);
				return;
			case 'c':
				pit_rankings(g);
				break;
			case 't':
				pit_tavern(g);
				break;
			case 'a':
				pit_arena_menu(g);
				break;
			case 'o':
				pit_options(g);
				break;
			case 's':
				pit_draw_scene(g, 93);
				pit_present_dialog(g);
				if (pit_input(g, "yn", true) == 'y')
					reset_character(g);
				break;
			case '!':
				if (g->multiline)
					pit_chat(g);
				else {
					pit_draw_scene(g, 78);
					pit_input(g, NULL, true);
				}
				break;
			case '+':
			case '-':
				pit_bank(g, key == '+');
				break;
			case 'i':
				instructions(g);
				break;
			case 'w':
				pit_weapons(g);
				break;
			case 'm':
				pit_magic_shop(g);
				break;
			case '*':
				pit_healer(g, false);
				break;
			case 'l':
				pit_log(g);
				break;
			case 'g':
				pit_gambling(g);
				break;
		}
	}
}

static void
terminal_banner(struct pit_screen *s, unsigned version)
{
	char text[64];
	snprintf(text, sizeof(text), "PIT Term v%u.%02u - Copyright 1995 by Midas Touch Software",
	    version / 100, version % 100);
	pit_fill(s, 1, 4, 188, 370, 197, 4);
	pit_put(s, 1, 7, 188, text, 14);
}

int
pit_client_run(const struct pit_host *host, const char **exit_notice)
{
	if (exit_notice)
		*exit_notice = NULL;
	struct game *g = calloc(1, sizeof(*g));
	if (!g)
		return IO_ERROR_OUT_OF_MEMORY;
	struct pit_host session    = *host;
	session.wire.retry         = retry_footer;
	session.wire.retry_context = g;
	g->host                    = &session;
	if (!setjmp(g->exit)) {
		g->screen.visible = 1;
		g->screen.display_context = host->wire.context;
		g->screen.display = host->draw;
		g->mouse = true; /* New players have no profile until registration finishes. */
		pit_draw_scene(g, 0);
		pit_draw_scene(g, 7);
		/* DOS PTERM 4.17 uses wire version 415. Keep its banner until
		 * the door accepts a newer protocol. */
		terminal_banner(&g->screen, 417);
		pit_copy_page(&g->screen, 1, 0);
		g->displayed_minutes = -1;
		footer(g, "- IDLE STATE -");
		pit_draw_scene(g, 3);
		pit_present_dialog(g);
		pit_draw_scene(g, 4);
		pit_present_dialog(g);
		int activation = pit_activate(&g->host->wire, &g->wire_version);
		if (activation == PIT_ACTIVATION_REJECTED) {
			pit_draw_scene(g, 6);
			pit_present_dialog(g);
			pit_input(g, NULL, true);
			pit_leave(g, 0);
		}
		pit_check(g, activation);
		if (g->wire_version == PIT_WIRE_421) {
			session.wire.packet = &g->packet;
			terminal_banner(&g->screen, g->wire_version);
		}
		pit_draw_scene(g, 5);
		pit_present_dialog(g);
		login(g, exit_notice);
		village(g);
	}
	int status = g->result;
	free(g->packet.data);
	free(g->saved_dialog);
	free(g->saved_page);
	free(g);
	return status;
}

static const unsigned option_offsets[] = {2, 0x7e, 0xa2, 0xcf, 0xd0, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6};

static void
option_field(struct pit_screen *s, unsigned page, unsigned row, unsigned colour)
{
	int top = 33 + 11 * (int)row;
	pit_field(s, page, row < 3 ? 247 : 456, top, row < 3 ? 572 : row == 7 ? 529 : 493, top + 9, colour);
}

static void
option_value(struct game *g, unsigned page, unsigned row)
{
	struct pit_screen *s     = &g->screen;
	uint8_t           *value = g->player + option_offsets[row];
	int                y     = 34 + 11 * (int)row;
	option_field(s, page, row, 0);
	if (row < 3)
		pit_text(s, page, 251, y, value, 35, 15, 255);
	else {
		const char *text = row == 7 ? (*value == 0      ? "ENHANCED"
						  : *value == 1 ? "REGULAR "
								: "NONE    ")
		                            : (*value ? "YES" : "NO");
		pit_put(s, page, 460, y, text, 15);
	}
}

void
pit_options(struct game *g)
{
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, s->visible, 1);
	pit_copy_page(s, 1, 2);
	pit_draw_scene(g, 94);
	pit_catalog_arrows(s, 78, 52, 123);
	for (unsigned i = 0; i < 10; ++i)
		option_value(g, 1, i);
	pit_present_dialog(g);
	unsigned row = 0;
	pit_put(s, 0, 109, 34, ">", 14);
	for (;;) {
		int y   = 34 + 11 * (int)row;
		int key = pit_input(g, "82eq\r", true);
		if (key == 'q') {
			pit_restore_dialog(g, 2);
			return;
		}
		if (key == '8' || key == '2') {
			pit_fill(s, 0, 109, y, 117, y + 8, 0);
			row = (row + (key == '2' ? 1 : 9)) % 10;
			pit_put(s, 0, 109, 34 + 11 * (int)row, ">", 14);
			continue;
		}
		uint8_t *field = g->player + option_offsets[row];
		if (row < 3) {
			char value[36];
			memcpy(value, field, 35);
			value[35] = 0;
			for (;;) {
				option_field(s, 0, row, 9);
				pit_edit_text(g, 249, y, value, sizeof(value), 14, 9, true);
				if (row == 0 && alias_rejected(g)) {
					snprintf(value, sizeof(value), "%.35s", (const char *)g->player + 0x26);
					continue;
				}
				memcpy(field, value, strlen(value) + 1);
				break;
			}
		}
		else {
			bool ansi = row == 7;
			pit_copy_page(s, 0, 1);
			pit_option_choices(s, ansi);
			option_field(s, 1, row, 9);
			s->shadow_depth = 2;
			if (!ansi)
				pit_put(s, 1, 502, y, "<--<<", 15);
			if (row == 8)
				g->mouse = false;
			pit_present_dialog(g);
			if (ansi) {
				key    = pit_input(g, "ern", true);
				*field = key == 'e' ? 0 : key == 'r' ? 1 : 2;
			}
			else
				*field = pit_input(g, "yn", true) == 'y';
			g->mouse   = g->player[0xd5] != 0;
			s->choices = NULL;
			pit_copy_page(s, 0, 1);
			pit_fill(s, 1, 65, 154, 572, 164, 7);
			pit_menu_option(s, 1, 0, 14, 15);
			pit_menu_option(s, 1, 1, 14, 15);
			if (!ansi)
				pit_fill(s, 1, 502, y, 547, y + 9, 7);
			pit_present_dialog(g);
		}
		option_value(g, 0, row);
	}
}
