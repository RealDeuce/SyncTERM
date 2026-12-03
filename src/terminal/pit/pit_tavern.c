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
	uint32_t price = pit_number(g, 4);
	char     label[96];
	snprintf(label, sizeof(label), "View contestant for %u %s?", (unsigned)price, g->abbreviation);
	pit_draw_scene(g, 83);
	pit_label(g, 167, 115, label);
	for (;;) {
		if (pit_input(g, "ar", true) == 'r')
			return;
		if (price <= g->cash)
			break;
	}
	g->cash -= price;
	pit_draw_scene(g, 84);
	for (int i = 0; i < 4; ++i) {
		char value[64];
		pit_string(g, value, sizeof(value));
		pit_label(g, 320, 50 + 12 * i, value);
	}
	uint32_t wins = pit_number(g, 4), losses = pit_number(g, 4), cash = pit_number(g, 4);
	snprintf(label, sizeof(label), "Wins %u   Losses %u   Cash %u", (unsigned)wins, (unsigned)losses,
	    (unsigned)cash);
	pit_label(g, 180, 118, label);
	pit_input(g, NULL, true);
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
	pit_copy_page(&g->screen, 2, 1);
}

static void
rank_menu(struct game *g, bool assassin, const uint32_t *prices)
{
	struct ranking r;
	if (!assassin) {
		pit_draw_scene(g, 80);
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
		for (;;) {
			pit_copy_page(&g->screen, 1, 2);
			pit_draw_scene(g, key == 'v' ? 82 : assassin ? 87 : 85);
			char value[5] = "";
			pit_present_dialog(g);
			pit_edit_number(g, 298, 159, value, sizeof(value), 9, false);
			g->screen.visible = 1;
			unsigned rank = (unsigned)strtoul(value, NULL, 10);
			pit_copy_page(&g->screen, 2, 1);
			if (!rank)
				break;
			if (rank <= r.total) {
				unsigned id = pit_number(g, 2), state = pit_number(g, 1);
				bool     self = id == pit_word(g->player);
				if (key == 'v') {
					if (!self && state) {
						view(g);
						break;
					}
				}
				else {
					unsigned profile, qualifier;
					if (assassin) {
						profile   = pit_number(g, 1);
						qualifier = pit_number(g, 2);
					}
					else {
						qualifier = pit_number(g, 2);
						profile   = pit_number(g, 1);
					}
					if (!self && state != 4 && profile != 0
					    && (assassin ? qualifier < 20
							 : profile != 2 && profile != 3
							       && qualifier >= pit_word(g->player + 0x4b) / 2)) {
						if (pit_number(g, 1)) {
							ranks(g, &r, false);
							draw_ranks(g, &r, false);
							pit_label(g, 150, 130, "Rankings have changed.");
							pit_input(g, NULL, true);
							break;
						}
						if (assassin)
							hire(g, prices);
						else {
							pit_number(g, 2);
							state   = pit_number(g, 1);
							profile = pit_number(g, 1);
							if (state == 4 || profile == 2 || profile == 3) {
								pit_label(g, 150, 130, "Contestant unavailable.");
								pit_input(g, NULL, true);
								break;
							}
							if (pit_arena(g, false)) {
								char comment[31] = "";
								pit_draw_scene(g, 102);
								pit_present_dialog(g);
								pit_edit_text(g, 250, 95, comment, sizeof(comment), 14, 9, false);
								g->screen.visible = 1;
							}
						}
						ranks(g, &r, assassin);
						break;
					}
				}
			}
			pit_label(g, 150, 136, "Select another contestant.");
			pit_input(g, NULL, true);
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
			pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
			pit_sound(g, 61, true); /* CACKLE.VOC */
			pit_sound(g, 32, true); /* LASER02.VOC */
			pit_input(g, NULL, true);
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
		pit_present_dialog(g);
		pit_number(g, 1);
		for (unsigned step = 1; step < 31; ++step) {
			uint64_t now;
			pit_check(g, pit_milliseconds(g, &now));
			pit_fill(s, 0, 277, 136, 278 + 6 * (int)step, 142, 4);
			pit_check(g, g->host->draw(g->host->wire.context, s));
			int key = g->host->next(g->host->wire.context, s, g->mouse, now + 50);
			if (key == IO_ERROR_TIMED_OUT)
				continue;
			if (key < 0)
				pit_leave(g, key);
			if (key != PIT_REMOTE)
				pit_check(g, pit_key(&g->host->wire, (uint8_t)key, false));
			break;
		}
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
			pit_goodbye(g);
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
tavern_menu(struct game *g, unsigned band)
{
	g->screen.menu = 9;
	pit_village_screen(g, 40);
	for (unsigned i = 0; i < 4; ++i) {
		char label[32];
		pit_option_caption(&g->screen, 1, i, g->drinks + 13 * i, 13);
		snprintf(label, sizeof(label), "%3u", (unsigned)g->drink_prices[i]);
		pit_put(&g->screen, 1, i < 2 ? 110 : 248, 141 + 11 * (int)(i % 2), label, 14);
	}
	static const char *const warnings[] = {"", "That hit the spot!", "You're feeling good now!",
	    "The room is spinning!", "You're getting sick!"};
	pit_center(&g->screen, 1, 9, 122, 267, warnings[band], 15);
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
	tavern_menu(g, last);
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
				tavern_menu(g, last);
				pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
				unsigned advice = pit_number(g, 1);
				pit_draw_scene(g, 46);
				const int y[] = {62, 77, 90, 103};
				for (unsigned i = 0; i < 4; ++i)
					pit_menu_text(&g->screen, 14 + advice, i, 69, y[i], 501, i ? 14 : 15);
				pit_input(g, NULL, true);
			}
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
		}
		tavern_menu(g, last);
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
		last          = band;
		tavern_menu(g, last);
		if (pit_number(g, 2) < threshold) {
			threshold = 0;
			encounter(g, pit_number(g, 1));
			tavern_menu(g, last);
			pit_page_check(g);
		}
	}
}
