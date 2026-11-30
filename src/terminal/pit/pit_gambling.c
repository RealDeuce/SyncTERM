/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

static bool
stake(struct game *g, uint32_t *wager, bool change)
{
	struct pit_screen *s = &g->screen;
	if (change || !*wager || *wager > g->cash) {
		char text[6] = "";
		if (*wager)
			snprintf(text, sizeof(text), "%u", (unsigned)*wager);
		const char *prompt = *wager ? NULL : "PLACE YOUR BET!";
		pit_copy_page(s, 1, 3);
		pit_draw_scene(g, 72);
		pit_present_dialog(g);
		for (;;) {
			if (prompt) {
				pit_field(s, 0, 225, 108, 414, 118, 0);
				pit_center(s, 0, 227, 109, 187, prompt, 15);
			}
			pit_edit_number(g, 278, 91, text, sizeof(text), 1, true);
			unsigned amount = (unsigned)strtoul(text, NULL, 10);
			if (amount > 25000)
				prompt = "THE MAXIMUM BET IS 25,000!";
			else if (amount > g->cash)
				prompt = "YOU DON'T HAVE THAT MUCH!";
			else {
				*wager = amount;
				break;
			}
		}
		pit_copy_page(s, 3, 1);
		s->visible = 1;
	}
	if (change || !*wager)
		return false;
	if (!g->player[0x106]) {
		pit_copy_page(s, 1, 3);
		pit_draw_scene(g, 106);
		pit_present_dialog(g);
		pit_input(g, NULL, true);
		pit_copy_page(s, 3, 1);
		s->visible = 1;
		return false;
	}
	--g->player[0x106];
	return true;
}

static void
balance(struct game *g, uint32_t bet)
{
	struct pit_screen *s = &g->screen;
	char text[96];
	pit_field(s, 1, 68, 75, 152, 84, 0);
	snprintf(text, sizeof(text), "%u %s", (unsigned)bet, g->abbreviation);
	pit_center(s, 1, 69, 76, 83, text, 14);
	pit_field(s, 1, 68, 86, 152, 95, 0);
	snprintf(text, sizeof(text), "%u", g->player[0x106]);
	pit_center(s, 1, 69, 87, 83, text, 14);
}

static void
game_result(struct pit_screen *s, const char *outcome, const char *detail)
{
	for (int y = 51; y <= 72; ++y)
		memset(s->pixels[1][y] + 6, y < 62 ? 4 : 5, 152);
	pit_center(s, 1, 6, 52, 151, outcome, 15);
	pit_center(s, 1, 6, 63, 151, detail, 14);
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
	const char *outcome = "", *detail = "";
	for (;;) {
		pit_village_screen(g, 73);
		game_result(&g->screen, outcome, detail);
		if (!np) {
			card_image(g, 255, 3, 52);
			card_image(g, 255, 53, 52);
		}
		for (unsigned i = 0; i < np; ++i)
			card_image(g, 255 + 77 * (int)i, 53, player[i]);
		for (unsigned i = 0; i < nd; ++i)
			card_image(g, 255 + 77 * (int)i, 3, live && i == 1 ? 52 : dealer[i]);
		balance(g, bet);
		if (!live) {
			for (int y = 129; y < 173; ++y)
				memset(g->screen.pixels[1][y] + 5, 7, 273);
		}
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
			outcome = detail = "";
			cards(g, player);
			cards(g, dealer);
			np = nd   = 2;
			insurance = false;
			offer     = dealer[0] % 13 == 0;
			live      = total(player, 2) != 21;
			if (!live) {
				outcome = "BLACK JACK!";
				g->cash += bet + bet / 2;
			}
			continue;
		}
		if (key == 'i' && offer && !insurance && g->cash >= bet + bet / 2) {
			detail    = "YOU'RE INSURED!";
			insurance = true;
			offer     = false;
			continue;
		}
		if (key == 'h') {
			detail = "CARD DEALT...";
			++np;
			offer = false;
			if (total(player, np) > 21) {
				outcome = "YOU BUSTED!";
				g->cash -= bet;
				live = false;
			}
			else if (np == 5) {
				outcome = "FIVE CARD CHARLEY!";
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
			detail = "DOUBLED DOWN...";
			if (total(player, ++np) > 21) {
				outcome = "YOU BUSTED!";
				g->cash -= amount;
				live = false;
				continue;
			}
		}
		else
			detail = "STANDING PAT...";
		live = false;
		while (nd < 5 && total(dealer, nd) < 17)
			++nd;
		unsigned d = total(dealer, nd), p = total(player, np);
		if (d > 21) {
			outcome = "DEALER BUSTED!";
			g->cash += amount;
			continue;
		}
		if (insurance) {
			uint32_t cost = key == 's' ? bet + bet / 2 : amount;
			detail        = d == 21 ? "INSURANCE GAINED!" : "INSURANCE LOST!";
			g->cash += d == 21 ? cost : -cost;
		}
		if (p > d || (p == d && key == 'd')) {
			outcome = "YOU WON!";
			g->cash += amount;
		}
		else if (p < d) {
			outcome = "YOU LOST!";
			g->cash -= amount;
		}
		else
			outcome = "ITS A STANDOFF!";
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
draw_dice(struct game *g, const uint8_t dice[2])
{
	struct pit_screen *s = &g->screen;
	pit_check(g, pit_image(s, 1, 333, 20, pit_entry(pit_PITPCX_NDF, "CRAP3.PCC"), 0));
	/* CRAP3 has all seven pips. PTERM blanks the unused pips on each face. */
	static const unsigned faces[] = {0, 8, 20, 28, 85, 93, 119};
	const int             col[] = {0, 0, 0, 11, 23, 23, 23}, row[] = {0, 6, 12, 6, 0, 6, 12};
	for (unsigned die = 0; die < 2; ++die) {
		if (dice[die] < 1 || dice[die] > 6)
			pit_leave(g, IO_ERROR_PROTOCOL);
		for (unsigned pip = 0; pip < 7; ++pip) {
			if (faces[dice[die]] & (1u << pip))
				continue;
			for (int y = 27 + row[pip]; y < 33 + row[pip]; ++y)
				memset(s->pixels[1][y] + 344 + 66 * die + col[pip], 15, 8);
		}
	}
}

static void
wheel_ball(struct game *g, unsigned ball, bool erase)
{
	struct pit_screen *s   = &g->screen;
	const uint8_t     *pos = pit_ROULETTE_NDF.data + 76 + 4 * ball;
	int                x = pit_word(pos), y = pit_word(pos + 2);
	if (erase) {
		for (int row = y; row < y + 6; ++row)
			memcpy(s->pixels[1][row] + x, s->pixels[2][row] + x, 12);
		return;
	}
	pit_check(g, pit_image(s, 1, x, y, pit_entry(pit_PITPCX_NDF, "BALL_M.PCC"), 1));
	pit_check(g, pit_image(s, 1, x, y, pit_entry(pit_PITPCX_NDF, "BALL_I.PCC"), 2));
}

static void
wheel_pocket(struct pit_screen *s, unsigned pocket)
{
	char text[16];
	pit_field(s, 1, 407, 46, 429, 55, 0);
	snprintf(text, sizeof(text), "%-2u", pit_word(pit_ROULETTE_NDF.data + 2 * pocket));
	pit_put(s, 1, 411, 47, text, 15);
}

static void
wheel(struct game *g, unsigned pocket, unsigned ball, unsigned pick, unsigned parity)
{
	struct pit_screen *s = &g->screen;
	char               text[16];
	wheel_ball(g, ball, false);
	wheel_pocket(s, pocket);
	snprintf(text, sizeof(text), "%-2u", pick);
	pit_put(s, 1, 501, 77, text, 15);
	pit_put(s, 1, 501, 88, parity ? "ODD" : "EVEN", 15);
}

static void
machine(struct game *g, unsigned scene, int action)
{
	uint32_t bet    = 0;
	unsigned    pocket = 0, ball = 0, pick = 1, parity = 0, reels[3] = {0};
	const char *outcome = "", *hand_name = "";
	char        detail[36] = "";
	uint8_t     hand[5] = {0}, dice[2] = {3, 4};
	bool        dealt = false;
	if (scene == 77)
		for (unsigned i = 0; i < 3; ++i)
			reels[i] = pit_number(g, 1);
	for (;;) {
		pit_village_screen(g, scene);
		if (scene == 74 && dealt)
			for (unsigned i = 0; i < 5; ++i)
				card_image(g, 242 + (int)i * 77, 52, hand[i]);
		if (scene == 75)
			wheel(g, pocket, ball, pick, parity);
		if (scene == 76)
			draw_dice(g, dice);
		if (scene == 77) {
			for (unsigned i = 0; i < 3; ++i) {
				if (reels[i] >= 20)
					pit_leave(g, IO_ERROR_PROTOCOL);
				char name[16];
				snprintf(name, sizeof(name), "BAR%02u.PCC", reels[i]);
				pit_check(g, pit_image(&g->screen, 1, 392 + (int)i * 54, 9,
						 pit_entry(pit_PITBAR_NDF, name), 0));
			}
		}
		game_result(&g->screen, outcome, scene == 74 ? hand_name : detail);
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
			struct pit_screen *s = &g->screen;
			char text[3];
			unsigned long value;
			snprintf(text, sizeof(text), "%u", pick);
			pit_present_dialog(g);
			pit_field(s, 0, 498, 76, 528, 85, 1);
			pit_put(s, 0, 530, 77, "<-[1-36]", 14);
			do {
				pit_edit_number(g, 501, 77, text, sizeof(text), 1, true);
				value = strtoul(text, NULL, 10);
			} while (!value || value > 36);
			s->visible = 1;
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
			cards(g, hand);
			dealt      = true;
			multiplier = poker_payout(hand);
			switch (multiplier) {
				case 74:
					hand_name = "ROYAL FLUSH";
					break;
				case 49:
					hand_name = "STRAIGHT FLUSH";
					break;
				case 24:
					hand_name = "FOUR OF A KIND";
					break;
				case 9:
					hand_name = "FULL HOUSE";
					break;
				case 7:
					hand_name = "FLUSH";
					break;
				case 4:
					hand_name = "STRAIGHT";
					break;
				case 2:
					hand_name = "THREE OF A KIND";
					break;
				case 1:
					hand_name = "TWO PAIR";
					break;
				case 0:
					hand_name = "ONE PAIR";
					break;
				default:
					hand_name = "";
					break;
			}
		}
		else if (scene == 75) {
			unsigned steps = pit_number(g, 1);
			pit_copy_page(&g->screen, 1, 2);
			wheel(g, pocket, ball, pick, parity);
			balance(g, bet);
			for (unsigned i = 0; i < steps; ++i) {
				for (unsigned j = 0; j < 3; ++j) {
					wheel_ball(g, ball, true);
					ball = (ball + 1) % 24;
					wheel_ball(g, ball, false);
					if (g->host->frame)
						pit_check(g,
						    g->host->frame(g->host->wire.context, &g->screen, 18));
				}
				pocket = (pocket + 1) % 38;
				wheel_pocket(&g->screen, pocket);
			}
			unsigned v = pit_word(pit_ROULETTE_NDF.data + 2 * pocket);
			multiplier = !v ? -1 : v == pick ? 10 : (v & 1) == parity ? 1 : -1;
		}
		else if (scene == 76) {
			memcpy(dice, pit_read(g, 2), 2);
			unsigned       point = dice[0] + dice[1], sum = point;
			if (point != 7 && point != 11) {
				do {
					memcpy(dice, pit_read(g, 2), 2);
					sum  = dice[0] + dice[1];
				} while (sum != point && sum != 7);
			}
			multiplier = sum == point ? 1 : -1;
			if (point != 7 && point != 11)
				snprintf(detail, sizeof(detail), "POINT: %2u", point);
			else
				detail[0] = 0;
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
		outcome = multiplier < 0                    ? "YOU LOST!"
		          : scene == 77                     ? "JACK POT!"
		          : scene == 75 && multiplier == 10 ? "JACKPOT!"
		                                            : "YOU WON!";
		if (multiplier < 0)
			g->cash -= bet;
		else
			g->cash += bet * (unsigned)multiplier;
	}
}

void
pit_gambling(struct game *g)
{
	bool check_page = true, alternate = false;
	for (;;) {
		g->screen.menu = alternate ? 45 : 44;
		pit_village_screen(g, 71);
		pit_check(g, pit_image(&g->screen, 1, 0, 0,
				 pit_entry(pit_PITPCX_NDF, alternate ? "GAMBLE2.PCC" : "GAMBLE1.PCC"), 0));
		if (check_page)
			pit_page_check(g);
		int k = pit_input(g, "bf rco+-q", true);
		check_page = k != ' ' && k != '+' && k != '-';
		switch (k) {
			case ' ':
				alternate = !alternate;
				break;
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
