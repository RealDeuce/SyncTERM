/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

struct rank_entry {
	char     name[60];
	uint32_t wins, losses;
	unsigned state, node, hired;
};

struct ranking {
	unsigned total, first, last;
	struct rank_entry rows[12];
};

static void
rank_row(struct game *g, const struct ranking *r, unsigned rank, bool assassin)
{
	struct pit_screen       *s    = &g->screen;
	const struct rank_entry *e    = &r->rows[rank - r->first];
	int                      y    = 32 + 10 * (int)(rank - r->first);
	unsigned                 ink  = e->state ? 14 : 7;
	struct pit_data          font = s->font;
	s->font                       = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	char text[40];
	snprintf(text, sizeof(text), "%5u", rank);
	pit_put(s, 0, 25, y, text, ink);
	pit_put(s, 0, 80, y, e->name, ink);
	snprintf(text, sizeof(text), "%7lu", (unsigned long)e->wins);
	pit_put(s, 0, 399, y, text, ink);
	snprintf(text, sizeof(text), "%7lu", (unsigned long)e->losses);
	pit_put(s, 0, 470, y, text, ink);
	const char *status = "ERROR";
	switch (e->state) {
		case 0:
			status = "DEAD";
			break;
		case 1:
		case 2:
			if (assassin) {
				snprintf(text, sizeof(text), "%u SENT", e->hired);
				status = e->hired >= 20 ? "MAXIMIZED" : e->hired ? text : "NONE SENT";
				ink    = e->hired >= 20 ? 12 : e->hired ? 11 : 14;
			}
			else {
				status = e->state == 1 ? "ALIVE" : "BUSY";
				ink    = e->state == 1 ? 14 : 4;
			}
			break;
		case 3:
			status = "COMBAT";
			ink    = 12;
			break;
		case 4:
			snprintf(text, sizeof(text), "NODE %u", e->node);
			status = text;
			ink    = 12;
			break;
	}
	pit_put(s, 0, 541, y, status, ink);
	s->font = font;
}

static void
draw_ranks(struct game *g, const struct ranking *r, bool assassin)
{
	pit_draw_scene(g, assassin ? 86 : 80);
	pit_present_dialog(g);
	for (unsigned rank = r->first; rank && rank <= r->last; ++rank)
		rank_row(g, r, rank, assassin);
	pit_copy_page(&g->screen, 0, 1);
	g->screen.visible = 1;
}

static void
ranks(struct game *g, struct ranking *r, bool assassin)
{
	pit_draw_scene(g, assassin ? 86 : 80);
	pit_present_dialog(g);
	r->total = pit_number(g, 2);
	r->last  = pit_number(g, 2);
	r->first = pit_number(g, 2);
	if (r->last > r->total || (r->last >= r->first && r->last - r->first >= 12))
		pit_leave(g, IO_ERROR_PROTOCOL);
	for (unsigned rank = r->first; rank && rank <= r->last; ++rank) {
		struct rank_entry *e = &r->rows[rank - r->first];
		const uint8_t     *p = pit_read(g, 15);
		e->wins              = pit_dword(p + 6);
		e->losses            = pit_dword(p + 10);
		e->state             = p[14];
		pit_string(g, e->name, sizeof(e->name));
		e->node  = pit_number(g, 2);
		e->hired = assassin ? pit_number(g, 2) : 0;
		rank_row(g, r, rank, assassin);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	}
	pit_copy_page(&g->screen, 0, 1);
	g->screen.visible = 1;
}

static void
view(struct game *g)
{
	int32_t price = (int32_t)pit_number(g, 4);
	struct pit_screen *s = &g->screen;
	char     label[96];
	snprintf(label, sizeof(label), "Well that will cost you %ld %s(s).'", (long)price, g->currency);
	pit_draw_scene(g, 83);
	pit_put(s, 1, 164, 134, label, 14);
	pit_present_dialog(g);
	for (;;) {
		if (pit_input(g, "ar", true) == 'r')
			return;
		if (price <= (int64_t)g->cash)
			break;
	}
	g->cash = (uint32_t)((int64_t)g->cash - price);
	char rival[60], equipment[3][64];
	pit_string(g, rival, sizeof(rival));
	for (size_t i = 0; i < sizeof(equipment) / sizeof(*equipment); ++i)
		pit_string(g, equipment[i], sizeof(equipment[i]));
	int32_t wins = (int32_t)pit_number(g, 4), losses = (int32_t)pit_number(g, 4);
	int32_t cash = (int32_t)pit_number(g, 4);
	pit_draw_scene(g, 84);
	pit_panel(s, 1, 158, 43, 479, 53, 4);
	s->font = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	s->shadow_fg = 15;
	pit_center(s, 1, 160, 45, 318, rival, 15);
	s->shadow_fg = 11;
	for (int i = 0; i < 3; ++i)
		pit_put(s, 1, 236, 59 + 11 * i, equipment[i], 11);
	snprintf(label, sizeof(label), "%ld", (long)wins);
	pit_put(s, 1, 236, 92, label, 11);
	snprintf(label, sizeof(label), "%ld", (long)losses);
	pit_put(s, 1, 236, 103, label, 11);
	int32_t games = (int32_t)((uint32_t)wins + (uint32_t)losses);
	snprintf(label, sizeof(label), "%3.0f%%", wins > 0 && games ? (float)(100.0 * wins / games) : 0.0);
	pit_put(s, 1, 236, 114, label, 11);
	snprintf(label, sizeof(label), "%ld %s", (long)cash, g->abbreviation);
	pit_put(s, 1, 236, 125, label, 11);
	s->dismiss_on_click = true;
	pit_present_dialog(g);
	pit_input(g, NULL, true);
}

enum rank_rejection {
	RANK_ALLOWED, RANK_LIMIT, RANK_SELF, RANK_MISSING, RANK_DEAD, RANK_WEAK, RANK_ONLINE, RANK_BUSY, RANK_HIRED
};

static enum rank_rejection
rank_rejection(struct game *g, unsigned rank, unsigned total, int key, bool assassin)
{
	if (rank > total)
		return RANK_MISSING;
	unsigned id = pit_number(g, 2), state = pit_number(g, 1);
	unsigned profile = state;
	int qualifier = 0;
	if (assassin) {
		profile = pit_number(g, 1);
		qualifier = (int16_t)pit_number(g, 2);
	}
	else if (key == 'c') {
		qualifier = (int16_t)pit_number(g, 2);
		profile = pit_number(g, 1);
	}
	if (id == pit_word(g->player))
		return RANK_SELF;
	if (!profile)
		return RANK_DEAD;
	if (key == 'c' && qualifier < (int16_t)pit_word(g->player + 0x4b) / 2)
		return RANK_WEAK;
	if (key != 'v' && state == 4)
		return RANK_ONLINE;
	if (key == 'c' && (profile == 2 || profile == 3))
		return RANK_BUSY;
	if (assassin && qualifier >= 20)
		return RANK_HIRED;
	return RANK_ALLOWED;
}

static void
show_rank_rejection(struct game *g, enum rank_rejection reason, int key, bool assassin)
{
	static const char *const first[] = {
	    [RANK_LIMIT]   = "You can't challenge more than",
	    [RANK_SELF]    = "You can't challenge YOURSELF.",
	    [RANK_MISSING] = "That player does not EXIST.",
	    [RANK_DEAD]    = "You can't fight DEAD players.",
	    [RANK_WEAK]    = "You can't fight that WEAKLING.",
	    [RANK_ONLINE]  = "That player is ONLINE. Enter",
	    [RANK_BUSY]    = "Player is already in BATTLE.",
	    [RANK_HIRED]   = "All Assassins have already",
	};
	const char *line = first[reason], *next = "Try again...";
	switch (reason) {
		case RANK_LIMIT:
			next = "three players per day.";
			break;
		case RANK_SELF:
			if (key == 'v')
				line = "Why would you view YOURSELF?";
			else if (assassin) {
				line = "Assassinate yourself? Are you";
				next = "nuts? Try again...";
			}
			break;
		case RANK_DEAD:
			if (key == 'v')
				line = "You can't view a DEAD player.";
			else if (assassin)
				line = "That player is already DEAD.";
			break;
		case RANK_ONLINE:
			if (assassin) {
				line = "We cannot attack a player ";
				next = "while they are ONLINE.";
			}
			else
				next = "MULTILINE CHAT/ARENA to fight.";
			break;
		case RANK_HIRED:
			next = "been sent to kill that player.";
			break;
		default:
			break;
	}
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, s->visible, 1);
	pit_draw_scene(g, 81);
	pit_put(s, 1, 219, 78, line, 14);
	pit_put(s, 1, 219, 89, next, 14);
	s->dismiss_on_click = true;
	pit_present_dialog(g);
	pit_input(g, NULL, true);
}

static bool
select_rank(struct game *g, unsigned total, int key, bool assassin)
{
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 1, 2);
	if (key == 'c' && (int8_t)g->player[0xc6] > 3) {
		show_rank_rejection(g, RANK_LIMIT, key, assassin);
		return false;
	}
	for (;;) {
		pit_copy_page(s, 2, 1);
		pit_draw_scene(g, key == 'v' ? 82 : assassin ? 87 : 85);
		char value[5] = "";
		pit_present_dialog(g);
		pit_edit_number(g, 298, 159, value, sizeof(value), 9, false);
		unsigned rank = (unsigned)strtoul(value, NULL, 10);
		enum rank_rejection reason = rank ? rank_rejection(g, rank, total, key, assassin) : RANK_ALLOWED;
		if (reason == RANK_ALLOWED) {
			pit_restore_dialog(g, 2);
			return rank != 0;
		}
		show_rank_rejection(g, reason, key, assassin);
	}
}

static void
hire(struct game *g, const uint32_t *prices)
{
	char name[64];
	pit_copy_page(&g->screen, 1, 2);
	pit_draw_scene(g, 88);
	pit_string(g, name, sizeof(name));
	pit_put(&g->screen, 1, 163, 25, name, 15);
	for (unsigned i = 0; i < 4; ++i) {
		pit_string(g, name, sizeof(name));
		unsigned face = pit_number(g, 1);
		char     file[20], line[96];
		snprintf(file, sizeof(file), "FACE%02u.PCC", face);
		int             x = 95 + 229 * (int)(i / 2), y = 43 + 56 * (int)(i % 2);
		struct pit_data portrait = pit_entry(pit_PITFAC_NDF, file);
		if (portrait.size)
			pit_check(g, pit_image(&g->screen, 1, x, y, portrait, 0));
		snprintf(line, sizeof(line), "%u %s", (unsigned)prices[i], g->abbreviation);
		pit_put(&g->screen, 1, x + 157, y + 15, line, 14);
		pit_option_caption(&g->screen, 1, i, (const uint8_t *)name, strlen(name));
	}
	pit_present_dialog(g);
	for (;;) {
		int key = pit_input(g, "1234c", true);
		if (key == 'c')
			break;
		uint32_t price = prices[key - '1'];
		if (g->cash > price) {
			g->cash -= price;
			break;
		}
	}
	pit_restore_dialog(g, 2);
}

static void
rank_menu(struct game *g, bool assassin, const uint32_t *prices)
{
	struct ranking r;
	if (!assassin) {
		pit_draw_scene(g, 80);
		pit_present_dialog(g);
		pit_page_check(g);
	}
	ranks(g, &r, assassin);
	for (;;) {
		int key = pit_input(g, assassin ? "atbpnq" : "vctbpnq", true);
		if (key == 'q')
			return;
		if (key == 'n' || key == 'p' || key == 'b' || key == 't') {
			if ((key != 'n' || r.first + 12 <= r.total) && (key != 'p' || r.first > 1))
				ranks(g, &r, assassin);
			draw_ranks(g, &r, assassin);
			if (!assassin)
				pit_page_check(g);
			continue;
		}
		if (select_rank(g, r.total, key, assassin)) {
			if (key == 'v')
				view(g);
			else if (pit_number(g, 1)) {
				/* A changed ranking is refreshed without a rejection dialog. */
				ranks(g, &r, false);
				if (assassin)
					g->screen.menu = 54;
				else
					pit_page_check(g);
				continue;
			}
			else if (assassin) {
				hire(g, prices);
				ranks(g, &r, true);
			}
			else {
				pit_number(g, 2);
				unsigned state = pit_number(g, 1), profile = pit_number(g, 1);
				if (state != 4 && profile != 2 && profile != 3) {
					++g->player[0xc6];
					pit_arena(g, PIT_ARENA_OFFLINE);
					ranks(g, &r, false);
				}
			}
		}
		draw_ranks(g, &r, assassin);
		if (!assassin)
			pit_page_check(g);
	}
}

void
pit_rankings(struct game *g)
{
	rank_menu(g, false, NULL);
}

static void
encounter(struct game *g, unsigned event)
{
	if (event == 0) {
		unsigned kind = pit_number(g, 2), id = pit_number(g, 2);
		uint32_t price = pit_number(g, 4);
		char     name[64], line[120];
		pit_string(g, name, sizeof(name));
		pit_draw_scene(g, 41);
		const char *const types[] = {"Hand Weapon", "Range Weapon", "Armor"};
		if (kind >= 3)
			pit_leave(g, IO_ERROR_PROTOCOL);
		char field[128];
		snprintf(line, sizeof(line), "I'll trade you this %s", types[kind]);
		snprintf(field, sizeof(field), "%-33s", line);
		pit_center(&g->screen, 1, 326, 89, 237, field, 14);
		snprintf(line, sizeof(line), "for yours and %u %-11s", (unsigned)price, g->currency);
		snprintf(field, sizeof(field), "%-33s", line);
		pit_center(&g->screen, 1, 326, 102, 237, field, 14);
		snprintf(line, sizeof(line), "It is a %s.\"", name);
		snprintf(field, sizeof(field), "%-33s", line);
		pit_center(&g->screen, 1, 326, 115, 237, field, 14);
		if (pit_input(g, "ar", true) == 'a' && price <= g->cash) {
			static const unsigned slots[] = {0x53, 0x54, 0x59};
			g->cash -= price;
			g->player[slots[kind]] = (uint8_t)id;
			pit_equipment(g);
			pit_draw_scene(g, 42);
			pit_input(g, NULL, true);
			pit_sound(g, 61, true); /* CACKLE.VOC */
			pit_sound(g, 32, true); /* LASER02.VOC */
		}
	}
	else if (event <= 3) {
		unsigned position = pit_number(g, 1);
		struct pit_screen *s        = &g->screen;
		pit_draw_scene(g, 42 + event);
		int target = 278 + 6 * (int)position;
		pit_field(s, 1, 277, 135, 458, 142, 0);
		pit_fill(s, 1, 278, 139, 458, 139, 9);
		for (int x = 278; x <= 458; x += 2)
			pit_fill(s, 1, x, (x - 278) % 10 ? 138 : 136, x, (x - 278) % 10 ? 140 : 142, 9);
		pit_fill(s, 1, target, 136, target, 142, 11);
		pit_fill(s, 1, 266, 147, target, 147, 14);
		pit_fill(s, 1, 266, 148, target, 148, 8);
		for (int dy = 0; dy < 4; ++dy) {
			int width = dy == 3 ? 0 : dy;
			pit_fill(s, 1, target - width, 143 + dy, target + width + 1, 143 + dy, 14);
		}
		s->pointer_hidden = true;
		pit_present_dialog(g);
		pit_present_page(g, 0, 1500);
		if (g->host->flush_keys)
			pit_check(g, g->host->flush_keys(g->host->wire.context));
		s->dismiss_on_click = true;
		s->pointer_hidden = false;
		pit_present_page(g, 0, 0);
		pit_number(g, 1);
		unsigned hold = 0;
		bool mouse_stop = false;
		for (unsigned step = 1; step < 31; ++step) {
			uint64_t now;
			pit_check(g, pit_milliseconds(g, &now));
			if (pit_poll_stop(g, now, &hold, &mouse_stop))
				break;
			pit_fill(s, 0, 277, 136, 278 + 6 * (int)step, 142, 4);
			if (g->host->frame_until)
				pit_check(g, g->host->frame_until(g->host->wire.context, s, now + 50));
			else
				pit_present_page(g, 0, 50);
		}
		const struct pit_button_outline timer = {173, 158, 466, 168, 4};
		pit_flash_option(g, &timer, hold, mouse_stop);
		s->pointer_hidden = true;
		bool lost = pit_number(g, 2) > 2;
		if (lost) {
			if (event == 1)
				g->cash = 0;
			else {
				g->player[event == 2 ? 0x54 : 0x53] = 0;
				pit_equipment(g);
			}
		}
		pit_fill(s, 1, 171, 135, 468, 148, 7);
		pit_menu_text(s, 11 + event, lost ? 3 : 2, 167, 138, 306, 11);
		s->pointer_hidden = false;
		pit_present_dialog(g);
		pit_input(g, NULL, true);
		s->visible = 1;
	}
	else if (event == 4) {
		pit_copy_page(&g->screen, 1, 2);
		pit_draw_scene(g, 47);
		int answer = pit_input(g, "yn", true);
		pit_copy_page(&g->screen, 2, 1);
		if (answer == 'n')
			return;
		unsigned roll = pit_number(g, 2);
		pit_draw_scene(g, roll > 1 ? 49 : 48);
		pit_input(g, NULL, true);
		pit_copy_page(&g->screen, 2, 1);
		if (roll <= 1) {
			pit_closing_status(g, NULL);
			pit_leave(g, 0);
		}
		if (!g->assassins_loaded) {
			pit_read(g, 8);
			const uint8_t *prices = pit_read(g, 16);
			for (unsigned i = 0; i < 4; ++i)
				g->assassin_prices[i] = pit_dword(prices + 4 * i);
			g->assassins_loaded = true;
		}
		rank_menu(g, true, g->assassin_prices);
	}
	else
		pit_leave(g, IO_ERROR_PROTOCOL);
}

static void
tavern_menu(struct game *g, const char *message)
{
	g->screen.menu = 9;
	pit_village_screen(g, 40);
	g->screen.visible = 1;
	for (unsigned i = 0; i < 4; ++i) {
		char label[32];
		pit_option_caption(&g->screen, 1, i, g->drinks + 13 * i, 13);
		snprintf(label, sizeof(label), "%3u", (unsigned)g->drink_prices[i]);
		pit_put(&g->screen, 1, i < 2 ? 110 : 248, 141 + 11 * (int)(i % 2), label, 14);
	}
	pit_center(&g->screen, 1, 9, 122, 267, message, 15);
	pit_present_dialog(g);
	g->screen.visible = 1;
}

void
pit_tavern(struct game *g)
{
	if (!g->drinks_loaded) {
		memcpy(g->drinks, pit_read(g, 52), 52);
		const uint8_t *p = pit_read(g, 16);
		for (unsigned i = 0; i < 4; ++i)
			g->drink_prices[i] = pit_dword(p + 4 * i);
		g->drinks_loaded = true;
	}
	unsigned alcohol = 0, threshold = 0, last = 0;
	bool     draw = false;
	const char *message = "";
	static const char *const warnings[] = {"", "That hit the spot!", "You're feeling good now!",
	    "The room is spinning!", "You're getting sick!"};
	tavern_menu(g, message);
	pit_page_check(g);
	for (;;) {
		int key = pit_input(g, "1234t+-q", true);
		if (key == 'q')
			return;
		if (key == '+' || key == '-')
			pit_bank(g, key == '+');
		else if (key == 't') {
			if (g->cash) {
				--g->cash;
				tavern_menu(g, message);
				pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
				unsigned advice = pit_number(g, 1);
				pit_draw_scene(g, 46);
				const int y[] = {62, 77, 90, 103};
				for (unsigned i = 0; i < 4; ++i)
					pit_menu_text(&g->screen, 14 + advice, i, 69, y[i], 501, i ? 14 : 15);
				pit_input(g, NULL, true);
			}
			else
				message = "You don't have any tip money!";
		}
		else {
			static const unsigned cost[] = {1, 2, 5, 10}, odds[] = {3, 4, 7, 12};
			unsigned              i = (unsigned)(key - '1');
			if (g->cash >= cost[i] + (i >= 2)) {
				g->cash -= cost[i];
				alcohol += cost[i];
				threshold += odds[i];
				draw = true;
			}
			else
				message = "You can't afford that!";
		}
		tavern_menu(g, message);
		pit_page_check(g);
		if (!draw)
			continue;
		if (alcohol >= 30) {
			pit_equipment(g);
			g->cash         = 0;
			g->player[0x53] = g->player[0x54] = g->player[0x59] = 0;
			pit_draw_scene(g, 50);
			pit_input(g, NULL, true);
			return;
		}
		unsigned band = alcohol >= 20 ? 4 : alcohol >= 10 ? 3 : alcohol >= 5 ? 2 : 1;
		draw          = band != last;
		if (draw)
			message = warnings[band];
		last = band;
		tavern_menu(g, message);
		if (pit_number(g, 2) < threshold) {
			threshold = 0;
			encounter(g, pit_number(g, 1));
			tavern_menu(g, message);
			pit_page_check(g);
		}
	}
}
