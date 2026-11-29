/* Native terminal for The PIT! 4.17.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "pit_game.h"
#include "st_time.h"

bool
pit_invitation(size_t *matched, uint8_t byte)
{
	static const uint8_t prompt[] =
	    "Please activate your \033[0;1;36;44mGRAPHICS TERMINAL\033[0;1;37;44m now if you wish to use it."
	    "\033[0;37;44m      \xdb\033[3;1H\xdb       \033[0;1;37;44mOtherwise press the \033[0;1;33;44m<Space Bar>"
	    "\033[0;1;37;44m key to continue.\033[0;37;44m                       \xdb\033[4;1H\xdb"
	    "\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc"
	    "\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc\xdc"
	    "\xdb\033[1;1H\033[1;1H";
	*matched = byte == prompt[*matched] ? *matched + 1 : byte == prompt[0];
	if (*matched != sizeof(prompt) - 1)
		return false;
	*matched = 0;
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

const uint8_t *
pit_read(struct game *g, size_t size)
{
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
pit_label(struct game *g, int x, int y, const char *text)
{
	pit_text(&g->screen, 1, x, y, (const uint8_t *)text, strlen(text), 15, 0);
}

void
pit_sound(struct game *g, unsigned index)
{
	if (g->player[0xd2] && g->host->sound)
		g->host->sound(g->host->wire.context, index);
}

static void
raw(struct game *g, uint8_t byte)
{
	pit_check(g, g->host->wire.write(g->host->wire.context, &byte, 1));
}

uint8_t
pit_read_byte(struct game *g)
{
	struct st_deadline until;
	pit_check(g, st_deadline_start(&until, 10000));
	uint8_t byte;
	pit_check(g, g->host->wire.read(g->host->wire.context, &byte, until.end_ms));
	return byte;
}

static void
music(struct game *g)
{
	/* PIT interleaves raw ESC [ M ... SO tracks at input boundaries. */
	if (pit_read_byte(g) != '[' || pit_read_byte(g) != 'M')
		pit_leave(g, IO_ERROR_PROTOCOL);

	for (size_t i = 3; i < 512; ++i) {
		if (pit_read_byte(g) == 14)
			return;
	}
	pit_leave(g, IO_ERROR_PROTOCOL);
}

static void sysop_dialog(struct game *, unsigned);

static int
remote_key(struct game *g)
{
	unsigned byte = pit_read_byte(g);
	if (byte == 27 && !g->sysop_chat) {
		music(g);
		return -1;
	}
	if (byte == 24 && g->chat) {
		pit_check(g, pit_receive_record(&g->host->wire, 1, &g->record, true));
		pit_message_event(g, g->record.bytes[0]);
		return -1;
	}
	if (byte != 5)
		return (int)byte;
	unsigned key = pit_number(g, 1);
	if (key != 6)
		return (int)key;
	unsigned event = pit_number(g, 1);
	switch (event) {
		case 5:
		case 6:
		case 7:
		case 12:
			if (g->in_arena && !g->duel)
				pit_number(g, 1);
			pit_leave(g, 0);
			break;
		case 8:
		case 9:
		case 13:
			if (event == 13 && g->sysop_chat) {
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
			return PIT_CHALLENGE_STATUS + (int)pit_number(g, 1);
		case 20:
		{
			unsigned challenge = pit_number(g, 1);
			pit_message_event(g, pit_number(g, 1));
			return challenge == 'C' ? PIT_CHALLENGE : -1;
		}
		case 15:
			if (g->duel)
				return PIT_DUEL_READY;
			g->suspended = !g->suspended;
			break;
	}
	return -1;
}

static int
read_input(struct game *g, const char *allowed, bool framed, int event)
{
	show(g);
	for (;;) {
		int key = g->host->next(g->host->wire.context, &g->screen, g->mouse);
		if (key < 0)
			pit_leave(g, key);
		bool remote = key == PIT_REMOTE;
		bool mouse_key = (key & PIT_MOUSE_KEY) != 0;
		if (remote)
			key = remote_key(g);
		else if (mouse_key)
			key &= ~PIT_MOUSE_KEY;
		if (event && (key == event || (event == PIT_CHALLENGE_STATUS && key >= event)))
			return key;
		if (key <= 0 || key > 255 || g->suspended)
			continue;
		int lower = key >= 'A' && key <= 'Z' ? key - 'A' + 'a' : key;

		if (!remote) {
			if (mouse_key || framed || (g->editing && g->editor_framed))
				pit_check(g, pit_key(&g->host->wire, (uint8_t)key));
			else
				raw(g, (uint8_t)key);
		}
		if (allowed && !strchr(allowed, lower))
			continue;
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
	pit_draw_scene(g, event == 13 ? 29 : event == 8 ? 28 : 27);
	show(g);
	unsigned toggles = 0;
	int      x[2] = {0, 0}, y[2] = {26, 115};
	g->sysop_chat = event == 13;
	while (event == 13 ? g->sysop_chat : toggles < 2) {
		int key = g->host->next(g->host->wire.context, &g->screen, false);
		if (key < 0)
			pit_leave(g, key);
		bool remote = key == PIT_REMOTE;
		if (remote)
			key = remote_key(g);
		if (key < 0 || key > 255)
			continue;
		if (event != 13) {
			if (remote && key == 15)
				++toggles;
			else if (remote && key == '\r' && g->editing && toggles == 1)
				g->editor_framed = true;
			else if (!remote && toggles == 1) {
				if (g->editing && !g->editor_framed)
					raw(g, (uint8_t)key);
				else
					pit_check(g, pit_key(&g->host->wire, (uint8_t)key));
			}
			continue;
		}
		if (!remote)
			raw(g, (uint8_t)key);
		int pane = remote ? 0 : 1;
		if (key == '\r' || x[pane] > 620) {
			x[pane] = 0;
			y[pane] += 10;
			if (y[pane] > (pane ? 180 : 90))
				y[pane] = pane ? 115 : 26;
		}
		else if (key == '\b') {
			if (x[pane] >= 8)
				x[pane] -= 8;
		}
		else if (key >= 32) {
			uint8_t glyph = (uint8_t)key;
			pit_text(&g->screen, 1, x[pane], y[pane], &glyph, 1, 15, 0);
			x[pane] += 8;
		}
		show(g);
	}
	if (event == 13 && g->editing)
		g->editor_framed = true;
	memcpy(&g->screen, g->saved_dialog, sizeof(g->screen));
	free(g->saved_dialog);
	g->saved_dialog = NULL;
	show(g);
}

void
pit_edit(struct game *g, int x, int y, char *value, size_t cap, bool numeric)
{
	bool hidden = g->screen.pointer_hidden;
	if (g->screen.menu == 7)
		g->screen.pointer_hidden = true;
	size_t n         = strlen(value);
	g->editing       = true;
	g->editor_framed = false;
	for (;;) {
		pit_label(g, x, y, value);
		int key = pit_input(g, numeric ? "0123456789\b\r" : NULL, false);
		if (key == '\r') {
			g->screen.pointer_hidden = hidden;
			g->editing       = false;
			g->editor_framed = false;
			return;
		}
		if (key == '\b' && n) {
			value[--n] = ' ';
			pit_label(g, x, y, value);
			value[n] = 0;
		}
		else if (key >= 32 && key < 127 && n + 1 < cap) {
			value[n++] = (char)key;
			value[n]   = 0;
		}
	}
}

void
pit_equipment(struct game *g)
{
	static const size_t sizes[] = {43, 48, 32};
	for (size_t i = 0; i < 3; ++i)
		memcpy(g->equipment[i], pit_read(g, sizes[i]), sizes[i]);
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
new_player(struct game *g)
{
	pit_equipment(g);
	pit_draw_scene(g, 8);
	pit_input(g, "yn", true);
	if (g->host->music)
		pit_check(g, g->host->music(g->host->wire.context, pit_01_ans.data, pit_01_ans.size));
	pit_draw_scene(g, 9);
	pit_input(g, "yn", true);
	pit_label(g, 300, 62, "(E)nhanced / (R)egular / (N)one");
	pit_input(g, "ern", true);
	for (;;) {
		char alias[36] = "";
		pit_edit(g, 300, 77, alias, sizeof(alias), false);
		if (pit_read_byte(g) != 5 || pit_number(g, 1) != 6 || pit_number(g, 1) != 15)
			pit_leave(g, IO_ERROR_PROTOCOL);
		if (!pit_number(g, 2))
			break;
		pit_label(g, 338, 125, "Choose another alias");
	}
	char phrase[36] = "";
	pit_edit(g, 300, 91, phrase, sizeof(phrase), false);
	phrase[0] = 0;
	pit_edit(g, 300, 105, phrase, sizeof(phrase), false);
	pit_draw_scene(g, 11);
	pit_input(g, NULL, true);
	player(g);
}

static void
login(struct game *g)
{
	g->multiline = pit_number(g, 2) != 0;
	memcpy(g->header, pit_read(g, 27), 27);
	pit_string(g, g->currency, sizeof(g->currency));
	pit_string(g, g->abbreviation, sizeof(g->abbreviation));
	memcpy(g->classes, pit_read(g, 180), 180);
	g->starting_cash = pit_number(g, 4);
	memcpy(g->options, pit_read(g, 4), 4);
	pit_read(g, 102);
	memcpy(g->item_map, pit_read(g, 24), 24);
	if ((int16_t)pit_number(g, 2) > 0 && (int16_t)pit_word(g->header + 10) > 0) {
		player(g);
		if (!pit_number(g, 2)) {
			pit_draw_scene(g, 89);
			pit_input(g, NULL, true);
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
	if (g->multiline && pit_number(g, 1) == 3) {
		pit_label(g, 160, 100, "Your simulation is being attacked.");
		pit_input(g, NULL, true);
		pit_leave(g, 0);
	}
	char reg[120], serial[80], date[80];
	pit_string(g, reg, sizeof(reg));
	pit_string(g, serial, sizeof(serial));
	pit_string(g, date, sizeof(date));
	pit_number(g, 2);
	pit_draw_scene(g, 13);
	pit_label(g, 277, 94, reg);
	pit_label(g, 277, 105, serial);
	pit_label(g, 277, 116, date);
	if (pit_input(g, "yn", true) == 'n') {
		pit_draw_scene(g, 15);
		if (pit_input(g, "yn", true) == 'y') {
			unsigned count = pit_number(g, 2);
			pit_draw_scene(g, count ? 16 : 17);
			for (unsigned i = 0; i < count; ++i) {
				const uint8_t *entry = pit_read(g, 48);
				if (i < 10)
					pit_text(&g->screen, 1, 90, 34 + (int)i * 13, entry, 36, 15, 0);
			}
			pit_input(g, NULL, true);
		}
		pit_draw_scene(g, 18);
		pit_input(g, NULL, true);
	}
	if (pit_number(g, 1) && pit_word(g->player + 0x4b) >= 8) {
		pit_draw_scene(g, 19);
		pit_input(g, NULL, true);
		pit_equipment(g);
		g->player[0x4b] = 1;
		g->player[0x4c] = 0;
		g->player[0x4d] = g->player[0x4f] = 10;
		g->player[0x4e] = g->player[0x50] = 0;
		memset(g->player + 0x51, 0, 0x7e - 0x51);
		g->cash = g->starting_cash;
		g->bank = 0;
	}
	unsigned level  = pit_word(g->player + 0x4b);
	g->player[0x51] = level < 10 ? 1 : level < 50 ? 2 : level < 200 ? 3 : 4;
	g->player[0x52] = level < 50 ? 2 : g->player[0x51];
	g->player[0x4a] = (uint8_t)pit_number(g, 1);
	if (g->player[0x4a] == 2) {
		if (pit_number(g, 1)) {
			pit_label(g, 150, 130, "Resume saved battle. Press a key.");
			pit_input(g, NULL, true);
			pit_arena(g, true);
		}
		return;
	}
	if (pit_number(g, 1))
		pit_leave(g, 0);
	if (!pit_number(g, 1)) {
		unsigned loss = pit_number(g, 2), health = pit_number(g, 2);
		char     note[90];
		snprintf(note, sizeof(note), "Hangup penalty: %u level(s), %u health.", loss, health);
		pit_label(g, 100, 100, note);
		pit_input(g, NULL, true);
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
		g->screen.visible = 1;
		pit_sound(g, 54);
		pit_input(g, NULL, true);
	}
}

void
pit_bank(struct game *g, bool deposit)
{
	uint32_t *source = deposit ? &g->cash : &g->bank;
	uint32_t *dest   = deposit ? &g->bank : &g->cash;
	uint32_t  limit  = *dest >= 99999999 ? 0 : 99999999 - *dest;
	if (limit > *source)
		limit = *source;
	pit_draw_scene(g, 38);
	char text[60];
	snprintf(text, sizeof(text), "%u", (unsigned)limit);
	pit_label(g, 390, 100, text);
	for (;;) {
		int      key    = pit_input(g, "asc", true);
		uint32_t amount = limit;
		if (key == 'c')
			return;
		if (key == 's') {
			char value[9] = "";
			pit_edit(g, 390, 125, value, sizeof(value), true);
			unsigned long requested = strtoul(value, NULL, 10);
			if (!requested || requested > limit)
				continue;
			amount = (uint32_t)requested;
		}
		*source -= amount;
		*dest += amount;
		return;
	}
}

static void
instructions(struct game *g)
{
	unsigned page = 0;
	for (;;) {
		pit_check(g, pit_scene(&g->screen, pit_INSTRUCT_GLF, page));
		if (page)
			pit_check(g, pit_scene(&g->screen, pit_INSTRUCT_GLF, 1));
		int key = pit_input(g, page ? "npcq" : "abcdefghijklmnoq", true);
		if (key == 'q') {
			if (!page)
				return;
			continue;
		}
		if (!page) {
			static const unsigned chapter[] = {2, 8, 16, 23, 27, 30, 31, 32, 41, 43, 44, 45, 46, 47,
			    48};
			page                            = chapter[key - 'a'];
		}
		else if (key == 'c')
			page = 0;
		else if (key == 'n' && page + 2 < pit_word(pit_INSTRUCT_GLF.data))
			++page;
		else if (key == 'p' && page > 1)
			--page;
	}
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
}

static void
village(struct game *g)
{
	pit_village_events(g);
	bool returning = false;
	for (;;) {
		pit_village_screen(g, 30);
		if (returning)
			pit_page_check(g);
		returning = true;
		int key = pit_input(g, "x+-iwm*lgaos!ct", true);
		switch (key) {
			case 'x':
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
				if (pit_input(g, "yn", true) == 'y')
					pit_leave(g, 0);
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
				pit_healer(g);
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

int
pit_client_run(const struct pit_host *host)
{
	struct game *g = calloc(1, sizeof(*g));
	if (!g)
		return IO_ERROR_OUT_OF_MEMORY;
	g->host = host;
	if (!setjmp(g->exit)) {
		g->screen.visible = 1;
		g->mouse          = true; /* New players have no profile until registration finishes. */
		pit_draw_scene(g, 0);
		pit_draw_scene(g, 4);
		show(g);
		pit_check(g, pit_activate(&host->wire, &g->record));
		pit_draw_scene(g, 5);
		show(g);
		login(g);
		village(g);
	}
	int status = g->result;
	free(g->saved_dialog);
	free(g->saved_page);
	free(g);
	return status;
}

void
pit_options(struct game *g)
{
	static const size_t offsets[] = {2, 0x7e, 0xa2, 0xcf, 0xd0, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6};
	static const char  *labels[]  = {"Alias", "Attack phrase", "Losing phrase", "Color monitor", "BBS music",
	      "Sound effects", "Victory status", "Menu type", "Mouse", "Joystick"};
	unsigned            row       = 0;
	for (;;) {
		pit_draw_scene(g, 94);
		pit_label(g, 114, 34 + (int)row * 11, ">");
		for (unsigned i = 0; i < 10; ++i) {
			const uint8_t *value = g->player + offsets[i];
			if (i < 3)
				pit_text(&g->screen, 1, 245, 34 + (int)i * 11, value, 35, 15, 0);
			else {
				const char *choice = i == 7 ? (*value == 0      ? "Enhanced"
								  : *value == 1 ? "Regular"
										: "None")
				                            : (*value ? "Yes" : "No");
				pit_label(g, 445, 34 + (int)i * 11, choice);
			}
		}
		pit_label(g, 320, 175, labels[row]);
		int key = pit_input(g, "82eq", true);
		if (key == 'q')
			return;
		if (key == '2') {
			row = (row + 1) % 10;
			continue;
		}
		if (key == '8') {
			row = (row + 9) % 10;
			continue;
		}
		uint8_t *field = g->player + offsets[row];
		if (row < 3) {
			do {
				char value[36];
				memcpy(value, field, 35);
				value[35] = 0;
				pit_edit(g, 300, 150, value, sizeof(value), false);
				if (row == 0) {
					if (pit_read_byte(g) != 5 || pit_number(g, 1) != 6
					    || pit_number(g, 1) != 15)
						pit_leave(g, IO_ERROR_PROTOCOL);
					if (pit_number(g, 2))
						continue;
				}
				memcpy(field, value, strlen(value) + 1);
				break;
			} while (true);
		}
		else if (row == 7) {
			key    = pit_input(g, "ern", true);
			*field = key == 'e' ? 0 : key == 'r' ? 1 : 2;
		}
		else {
			*field   = pit_input(g, "yn", true) == 'y';
			g->mouse = g->player[0xd5] != 0;
		}
	}
}
