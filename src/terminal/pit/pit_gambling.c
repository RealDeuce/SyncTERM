/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>

#include "pit_game.h"

static bool
stake(struct game *g, uint32_t *wager, bool change)
{
	if (change || !*wager || *wager > g->cash) {
		char          text[12] = "";
		unsigned long value;
		do {
			pit_draw_scene(g, 72);
			pit_edit(g, 280, 105, text, sizeof(text), true);
			value = strtoul(text, NULL, 10);
		} while (value > 25000 || value > g->cash);
		*wager = (uint32_t)value;
	}
	if (change || !*wager)
		return false;
	if (!g->player[0x106]) {
		pit_draw_scene(g, 106);
		pit_input(g, NULL, true);
		return false;
	}
	--g->player[0x106];
	return true;
}

static void
balance(struct game *g, uint32_t bet)
{
	char text[96];
	snprintf(text, sizeof(text), "Cash: %u %s   Bet: %u   Bets left: %u", (unsigned)g->cash, g->abbreviation,
	    (unsigned)bet, g->player[0x106]);
	pit_label(g, 20, 177, text);
}

static void
cards(struct game *g, uint8_t hand[5])
{
	const uint8_t *record = pit_read(g, 10);
	for (unsigned i = 0; i < 5; ++i) {
		unsigned card = pit_word(record + 2 * i);
		if (card >= 52)
			pit_leave(g, IO_ERROR_PROTOCOL);
		hand[i] = (uint8_t)card;
	}
}

static void
card_image(struct game *g, int x, int y, unsigned card)
{
	char name[20] = "COVER.PCC";
	if (card < 52)
		snprintf(name, sizeof(name), "CARD%u_%02u.PCC", 3 + card / 13, 1 + card % 13);
	pit_check(g, pit_image(&g->screen, 1, x, y, pit_entry(pit_PITCRD_NDF, name), 0));
}

static unsigned
total(const uint8_t hand[5], unsigned n)
{
	unsigned score = 0;
	bool     ace   = false;
	for (unsigned i = 0; i < n; ++i) {
		unsigned rank = 1 + hand[i] % 13;
		score += rank > 10 ? 10 : rank;
		ace |= rank == 1;
	}
	return ace && score <= 11 ? score + 10 : score;
}

static void
blackjack(struct game *g)
{
	uint32_t bet       = 0;
	uint8_t  player[5] = {0}, dealer[5] = {0};
	unsigned np = 0, nd = 0;
	bool     live = false, insurance = false, offer = false;
	for (;;) {
		pit_draw_scene(g, 73);
		for (unsigned i = 0; i < np; ++i)
			card_image(g, 90 + 50 * (int)i, 90, player[i]);
		for (unsigned i = 0; i < nd; ++i)
			card_image(g, 90 + 50 * (int)i, 30, live && i == 1 ? 52 : dealer[i]);
		balance(g, bet);
		int key = pit_input(g, "cphsidq", true);
		if (!live) {
			if (key == 'q')
				return;
			if (key == 'c') {
				stake(g, &bet, true);
				continue;
			}
			if (key != 'p' || !stake(g, &bet, false))
				continue;
			cards(g, player);
			cards(g, dealer);
			np = nd   = 2;
			insurance = false;
			offer     = dealer[0] % 13 == 0;
			live      = total(player, 2) != 21;
			if (!live)
				g->cash += bet + bet / 2;
			continue;
		}
		if (key == 'i' && offer && !insurance && g->cash >= bet + bet / 2) {
			insurance = true;
			offer     = false;
			continue;
		}
		if (key == 'h') {
			++np;
			offer = false;
			if (total(player, np) > 21) {
				g->cash -= bet;
				live = false;
			}
			else if (np == 5) {
				g->cash += bet + bet / 2;
				live = false;
			}
			continue;
		}
		if (key != 's' && key != 'd')
			continue;
		uint32_t amount = key == 's' ? bet : bet * (insurance ? 3 : 2);
		if (key == 'd') {
			if (g->cash < amount)
				continue;
			if (total(player, ++np) > 21) {
				g->cash -= amount;
				live = false;
				continue;
			}
		}
		live = false;
		while (nd < 5 && total(dealer, nd) < 17)
			++nd;
		unsigned d = total(dealer, nd), p = total(player, np);
		if (d > 21) {
			g->cash += amount;
			continue;
		}
		if (insurance) {
			uint32_t cost = key == 's' ? bet + bet / 2 : amount;
			g->cash += d == 21 ? cost : -cost;
		}
		if (p > d || (p == d && key == 'd'))
			g->cash += amount;
		else if (p < d)
			g->cash -= amount;
	}
}

static int
poker_payout(const uint8_t hand[5])
{
	unsigned ranks[14] = {0}, mask = 0, pairs = 0;
	bool     flush = true, three = false, four = false;
	for (unsigned i = 0; i < 5; ++i) {
		unsigned rank = hand[i] % 13;
		++ranks[rank];
		mask |= 1u << rank;
		flush &= hand[i] / 13 == hand[0] / 13;
	}
	for (unsigned i = 0; i < 13; ++i) {
		pairs += ranks[i] == 2;
		three |= ranks[i] == 3;
		four |= ranks[i] == 4;
	}
	bool royal = mask == 0x1e01, straight = royal;
	for (unsigned i = 0; i < 9; ++i)
		straight |= mask == (31u << i);
	if (flush && straight)
		return royal ? 74 : 49;
	if (four)
		return 24;
	if (three && pairs)
		return 9;
	if (flush)
		return 7;
	if (straight)
		return 4;
	if (three)
		return 2;
	return (int)pairs - 1;
}

static void
machine(struct game *g, unsigned scene, int action)
{
	uint32_t bet    = 0;
	unsigned pocket = 0, pick = 1, parity = 0, reels[3] = {0};
	if (scene == 77)
		for (unsigned i = 0; i < 3; ++i)
			reels[i] = pit_number(g, 1);
	pit_draw_scene(g, scene);
	for (;;) {
		if (scene == 77) {
			for (unsigned i = 0; i < 3; ++i) {
				if (reels[i] >= 20)
					pit_leave(g, IO_ERROR_PROTOCOL);
				char name[16];
				snprintf(name, sizeof(name), "BAR%02u.PCC", reels[i]);
				pit_check(g, pit_image(&g->screen, 1, 100 + (int)i * 48, 65,
						 pit_entry(pit_PITBAR_NDF, name), 0));
			}
		}
		balance(g, bet);
		int k = pit_input(g,
		    scene == 75   ? "cnoesq"
		    : scene == 74 ? "cdq"
		    : scene == 76 ? "crq"
				  : "cpq",
		    true);
		if (k == 'q')
			return;
		if (k == 'c') {
			stake(g, &bet, true);
			pit_draw_scene(g, scene);
			continue;
		}
		if (scene == 75 && k == 'n') {
			char          text[12];
			unsigned long value;
			snprintf(text, sizeof(text), "%u", pick);
			do {
				pit_edit(g, 200, 110, text, sizeof(text), true);
				value = strtoul(text, NULL, 10);
			} while (!value || value > 36);
			pick = (unsigned)value;
			continue;
		}
		if (scene == 75 && (k == 'o' || k == 'e')) {
			parity = k == 'o';
			continue;
		}
		if (k != action || !stake(g, &bet, false))
			continue;
		pit_draw_scene(g, scene);
		int multiplier = -1;
		if (scene == 74) {
			uint8_t hand[5];
			cards(g, hand);
			for (unsigned i = 0; i < 5; ++i)
				card_image(g, 68 + (int)i * 58, 62, hand[i]);
			multiplier = poker_payout(hand);
		}
		else if (scene == 75) {
			pocket     = (pocket + pit_number(g, 1)) % 38;
			unsigned v = pit_word(pit_ROULETTE_NDF.data + 2 * pocket);
			multiplier = !v ? -1 : v == pick ? 10 : (v & 1) == parity ? 1 : -1;
			char msg[60];
			snprintf(msg, sizeof(msg), "Winning number: %u", v);
			pit_label(g, 90, 135, msg);
		}
		else if (scene == 76) {
			const uint8_t *dice  = pit_read(g, 2);
			unsigned       point = dice[0] + dice[1], sum = point;
			if (point != 7 && point != 11) {
				do {
					dice = pit_read(g, 2);
					sum  = dice[0] + dice[1];
				} while (sum != point && sum != 7);
			}
			multiplier = sum == point ? 1 : -1;
			char msg[60];
			snprintf(msg, sizeof(msg), "Roll: %u + %u", dice[0], dice[1]);
			pit_label(g, 90, 135, msg);
		}
		else {
			for (unsigned i = 0; i < 3; ++i)
				reels[i] = pit_number(g, 1);
			unsigned a = reels[0], b = reels[1], c = reels[2];
			if (a == b && b == c)
				multiplier = a == 0 ? 25 : a == 10 ? 20 : a == 1 ? 15 : 10;
			else if (a == b || a == c || b == c) {
				unsigned pair = a == b || a == c ? a : b;
				multiplier    = pair == 0 ? 5 : pair == 10 ? 3 : pair == 1 ? 2 : 1;
			}
		}
		if (multiplier < 0)
			g->cash -= bet;
		else
			g->cash += bet * (unsigned)multiplier;
	}
}

void
pit_gambling(struct game *g)
{
	bool check_page = true;
	for (;;) {
		g->screen.menu         = 44;
		g->screen.button_count = 0;
		pit_check(g, pit_image(&g->screen, 1, 0, 0, pit_entry(pit_PITPCX_NDF, "GAMBLE1.PCC"), 0));
		pit_label(g, 12, 145,
		    "B Blackjack   F Five Card Stud   R Roulette   C Craps   O Slots   Q Village");
		if (check_page)
			pit_page_check(g);
		int k = pit_input(g, "bf rco+-q", true);
		check_page = k != ' ' && k != '+' && k != '-';
		switch (k) {
			case 'q':
				return;
			case '+':
			case '-':
				pit_bank(g, k == '+');
				break;
			case 'b':
				blackjack(g);
				break;
			case 'f':
				machine(g, 74, 'd');
				break;
			case 'r':
				machine(g, 75, 's');
				break;
			case 'c':
				machine(g, 76, 'r');
				break;
			case 'o':
				machine(g, 77, 'p');
				break;
		}
	}
}
