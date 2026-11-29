/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

struct ranking {
	unsigned total, first, last;
	char     rows[12][160];
};

static void
draw_ranks(struct game *g, const struct ranking *r, bool assassin)
{
	pit_draw_scene(g, assassin ? 86 : 80);
	for (unsigned rank = r->first; rank && rank <= r->last; ++rank)
		pit_label(g, 70, 36 + 10 * (int)(rank - r->first), r->rows[rank - r->first]);
}

static void
ranks(struct game *g, struct ranking *r, bool assassin)
{
	r->total = pit_number(g, 2);
	r->last  = pit_number(g, 2);
	r->first = pit_number(g, 2);
	if (r->last > r->total || (r->last >= r->first && r->last - r->first >= 12))
		pit_leave(g, IO_ERROR_PROTOCOL);
	for (unsigned rank = r->first; rank && rank <= r->last; ++rank) {
		const uint8_t *p     = pit_read(g, 15);
		uint32_t       score = pit_dword(p + 2), wins = pit_dword(p + 6), losses = pit_dword(p + 10);
		char           name[60];
		pit_string(g, name, sizeof(name));
		unsigned node  = pit_number(g, 2);
		unsigned hired = assassin ? pit_number(g, 2) : 0;
		snprintf(r->rows[rank - r->first], sizeof(r->rows[0]), "%3u  %-20s  %8u  %6u  %6u  %u", rank, name,
		    (unsigned)score, (unsigned)wins, (unsigned)losses, assassin ? hired : node);
	}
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
	pit_draw_scene(g, 88);
	pit_string(g, name, sizeof(name));
	pit_label(g, 300, 20, name);
	for (unsigned i = 0; i < 4; ++i) {
		pit_string(g, name, sizeof(name));
		pit_number(g, 1);
		char line[96];
		snprintf(line, sizeof(line), "%u. %s   %u", i + 1, name, (unsigned)prices[i]);
		pit_label(g, 120, 50 + 25 * (int)i, line);
	}
	for (;;) {
		int key = pit_input(g, "1234c", true);
		if (key == 'c')
			return;
		uint32_t price = prices[key - '1'];
		if (g->cash > price) {
			g->cash -= price;
			return;
		}
	}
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
	draw_ranks(g, &r, assassin);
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
			pit_draw_scene(g, key == 'v' ? 82 : assassin ? 87 : 85);
			char value[5] = "";
			pit_edit(g, 300, 121, value, sizeof(value), true);
			unsigned rank = (unsigned)strtoul(value, NULL, 10);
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
								pit_edit(g, 180, 125, comment, sizeof(comment),
								    false);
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
		snprintf(line, sizeof(line), "%s   %u %s", name, (unsigned)price, g->abbreviation);
		pit_label(g, 230, 122, line);
		if (pit_input(g, "ar", true) == 'a' && price <= g->cash) {
			static const unsigned slots[] = {0x53, 0x54, 0x59};
			if (kind >= 3)
				pit_leave(g, IO_ERROR_PROTOCOL);
			g->cash -= price;
			g->player[slots[kind]] = (uint8_t)id;
			pit_equipment(g);
			pit_draw_scene(g, 42);
			pit_input(g, NULL, true);
		}
	}
	else if (event <= 3) {
		unsigned position = pit_number(g, 1);
		pit_number(g, 1);
		pit_draw_scene(g, 42 + event);
		pit_label(g, 140 + (int)(position % 32) * 8, 110, "|");
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
		int key = g->host->next(g->host->wire.context, &g->screen, g->mouse);
		if (key < 0)
			pit_leave(g, key);
		if (key != PIT_REMOTE)
			pit_check(g, pit_key(&g->host->wire, (uint8_t)key));
		if (pit_number(g, 2) > 2) {
			if (event == 1)
				g->cash = 0;
			else {
				g->player[event == 2 ? 0x54 : 0x53] = 0;
				pit_equipment(g);
			}
		}
		pit_input(g, NULL, true);
	}
	else if (event == 4) {
		pit_draw_scene(g, 47);
		if (pit_input(g, "yn", true) == 'n')
			return;
		unsigned roll = pit_number(g, 2);
		pit_draw_scene(g, roll > 1 ? 49 : 48);
		pit_input(g, NULL, true);
		if (roll <= 1)
			pit_leave(g, 0);
		pit_read(g, 8);
		const uint8_t *p = pit_read(g, 16);
		uint32_t       prices[4];
		for (unsigned i = 0; i < 4; ++i)
			prices[i] = pit_dword(p + 4 * i);
		rank_menu(g, true, prices);
	}
	else
		pit_leave(g, IO_ERROR_PROTOCOL);
}

static void
tavern_menu(struct game *g)
{
	pit_draw_scene(g, 40);
	for (unsigned i = 0; i < 4; ++i) {
		char label[64];
		snprintf(label, sizeof(label), "%u. %.13s   %u", i + 1, (char *)g->drinks + 13 * i,
		    (unsigned)g->drink_prices[i]);
		pit_label(g, 400, 42 + (int)i * 12, label);
	}
	pit_page_check(g);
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
	tavern_menu(g);
	for (;;) {
		int key = pit_input(g, "1234t+-q", true);
		if (key == 'q')
			return;
		if (key == '+' || key == '-')
			pit_bank(g, key == '+');
		else if (key == 't') {
			if (g->cash) {
				--g->cash;
				g->screen.menu = 14 + pit_number(g, 1);
				pit_draw_scene(g, 42);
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
		tavern_menu(g);
		if (!draw)
			continue;
		if (alcohol >= 30) {
			pit_equipment(g);
			g->cash         = 0;
			g->player[0x53] = g->player[0x54] = g->player[0x59] = 0;
			pit_draw_scene(g, 46);
			pit_input(g, NULL, true);
			return;
		}
		unsigned band = alcohol >= 20 ? 4 : alcohol >= 10 ? 3 : alcohol >= 5 ? 2 : 1;
		draw          = band != last;
		last          = band;
		if (pit_number(g, 2) < threshold) {
			threshold = 0;
			encounter(g, pit_number(g, 1));
			tavern_menu(g);
		}
	}
}
