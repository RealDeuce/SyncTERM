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
game_result(struct pit_screen *s, unsigned page, const char *outcome, const char *detail)
{
	pit_fill(s, page, 6, 51, 157, 61, 4);
	pit_fill(s, page, 6, 62, 157, 72, 5);
	pit_center(s, page, 6, 52, 151, outcome, 15);
	pit_center(s, page, 6, 63, 151, detail, 14);
}

static void
start_wager(struct game *g, uint32_t bet)
{
	game_result(&g->screen, 1, "", "");
	balance(g, bet);
	pit_copy_page(&g->screen, 1, 0);
	g->screen.visible = 0;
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
card_image(struct game *g, unsigned page, int x, int y, unsigned card)
{
	char name[20] = "COVER.PCC";
	if (card < 52)
		snprintf(name, sizeof(name), "CARD%u_%02u.PCC", 3 + card / 13, 1 + card % 13);
	pit_check(g, pit_image(&g->screen, page, x, y, pit_entry(pit_PITCRD_NDF, name), 0));
}

static void
deal_card(struct game *g, int x, int y, unsigned card)
{
	/* Stamp intervals in the stock PC-speaker and effects-off DOS captures. */
	card_image(g, 0, x, y, card);
	pit_sound(g, 0x31, false);
	pit_present_page(g, 0, g->player[0xd2] ? 188 : 8);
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
	bool     first = true, live = false, insurance = false, offer = false;
	const char *outcome = "", *detail = "";
	for (;;) {
		pit_village_screen(g, 73);
		game_result(&g->screen, 1, outcome, detail);
		if (!np && !first) {
			card_image(g, 1, 255, 3, 52);
			card_image(g, 1, 255, 53, 52);
		}
		for (unsigned i = 0; i < np; ++i)
			card_image(g, 1, 255 + 77 * (int)i, 53, player[i]);
		for (unsigned i = 0; i < nd; ++i)
			card_image(g, 1, 255 + 77 * (int)i, 3, dealer[i]);
		if (nd == 1)
			card_image(g, 1, 332, 3, 52);
		balance(g, bet);
		if (live) {
			pit_fill(&g->screen, 1, 5, 118, 139, 128, 7);
			pit_fill(&g->screen, 1, 143, 118, 277, 128, 7);
			pit_fill(&g->screen, 1, 143, offer ? 173 : 162, 277, 183, 7);
		}
		else
			pit_fill(&g->screen, 1, 5, 129, 277, 172, 7);
		pit_present_dialog(g);
		if (first) {
			deal_card(g, 255, 3, 52);
			deal_card(g, 255, 53, 52);
			pit_copy_page(&g->screen, 0, 1);
			first = false;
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
			pit_fill(&g->screen, 1, 143, 118, 277, 128, 7);
			start_wager(g, bet);
			cards(g, player);
			cards(g, dealer);
			if (np) {
				pit_draw_scene(g, 73);
				/* Clear the previous hand's card positions. */
				for (int y = 3; y < 98; ++y)
					memcpy(g->screen.pixels[0][y] + 255, g->screen.pixels[1][y] + 255, 4 * 77 + 69);
				deal_card(g, 255, 3, 52);
				deal_card(g, 255, 53, 52);
			}
			deal_card(g, 255, 53, player[0]);
			deal_card(g, 255, 3, dealer[0]);
			deal_card(g, 332, 53, player[1]);
			deal_card(g, 332, 3, 52);
			np        = 2;
			nd        = 1;
			insurance = false;
			offer     = dealer[0] % 13 == 0;
			live      = total(player, 2) != 21;
			if (!live) {
				outcome = "BLACK JACK!";
				g->cash += bet + bet / 2;
			}
			continue;
		}
		if (key == 'i' && offer && !insurance) {
			if (g->cash < bet + bet / 2) {
				detail = "CAN'T AFFORD 1.5X BET!";
				continue;
			}
			detail    = "YOU'RE INSURED!";
			insurance = true;
			offer     = false;
			continue;
		}
		if (key == 'h') {
			detail = "CARD DEALT...";
			game_result(&g->screen, 0, "", detail);
			deal_card(g, 255 + 77 * (int)np, 53, player[np]);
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
			if (g->cash < amount) {
				detail = insurance ? "NO GOLD FOR 3X BET!" : "NO GOLD FOR 2X BET!";
				continue;
			}
			detail = "DOUBLED DOWN...";
			game_result(&g->screen, 0, "", detail);
			deal_card(g, 255 + 77 * (int)np, 53, player[np]);
			if (total(player, ++np) > 21) {
				outcome = "YOU BUSTED!";
				g->cash -= amount;
				live = false;
				continue;
			}
		}
		else {
			detail = "STANDING PAT...";
			game_result(&g->screen, 0, "", detail);
		}
		deal_card(g, 332, 3, dealer[1]);
		nd = 2;
		live = false;
		while (nd < 5 && total(dealer, nd) < 17) {
			deal_card(g, 255 + 77 * (int)nd, 3, dealer[nd]);
			++nd;
		}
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
mask_dice(struct pit_screen *s, unsigned page, const uint8_t dice[2])
{
	/* Inclusive rectangles removed from CRAP3's seven-pip template. */
	static const uint8_t masks[6][2][4] = {
		{{0, 0, 7, 17},  {23, 0, 30, 17}},
		{{0, 0, 18, 11}, {23, 6, 30, 17}},
		{{0, 0, 7, 11},  {23, 6, 30, 17}},
		{{0, 6, 30, 11}},
		{{0, 6, 7, 11},  {23, 6, 30, 11}},
		{{11, 6, 18, 11}}
	};
	for (unsigned die = 0; die < 2; ++die) {
		unsigned face = dice[die];
		int x = 344 + 66 * (int)die;
		for (unsigned j = 0; j < (face == 4 || face == 6 ? 1u : 2u); ++j) {
			const uint8_t *r = masks[face - 1][j];
			pit_fill(s, page, x + r[0], 27 + r[1], x + r[2], 27 + r[3], 15);
		}
	}
}

static void
dice_pose(struct game *g, unsigned page, bool rolling)
{
	pit_check(g, pit_image(&g->screen, page, rolling ? 327 : 333, rolling ? 13 : 20,
	    pit_entry(pit_PITPCX_NDF, rolling ? "CRAP2.PCC" : "CRAP3.PCC"), 0));
}

static bool
roll_dice(struct game *g, uint8_t dice[2], char *detail, size_t size)
{
	struct pit_screen *s = &g->screen;
	unsigned point = 0;
	for (;;) {
		memcpy(dice, pit_read(g, 2), 2);
		if (dice[0] < 1 || dice[0] > 6 || dice[1] < 1 || dice[1] > 6)
			pit_leave(g, IO_ERROR_PROTOCOL);
		pit_copy_page(s, 0, 3);
		dice_pose(g, 3, true);
		pit_present_page(g, 3, point ? 31 : 42);
		unsigned sum = dice[0] + dice[1];
		if (!point) {
			if (sum != 7 && sum != 11)
				snprintf(detail, size, "POINT: %2u", sum);
			pit_copy_page(s, 0, 1);
			game_result(s, 1, "", detail);
			dice_pose(g, 1, false);
		}
		pit_copy_page(s, 1, 2);
		mask_dice(s, 2, dice);
		pit_present_page(g, 2, 11);
		pit_copy_page(s, 2, 0);
		pit_present_page(g, 0, 18);
		if (!point) {
			if (sum == 7 || sum == 11)
				return true;
			point = sum;
		}
		else if (sum == point || sum == 7)
			return sum == point;
	}
}

static void
reel_image(struct game *g, unsigned page, int reel, const char *name)
{
	pit_check(g, pit_image(&g->screen, page, 392 + reel * 54, 9, pit_entry(pit_PITBAR_NDF, name), 0));
}

static void
reel_symbol(struct game *g, unsigned page, int reel, unsigned symbol)
{
	char name[16];
	if (symbol >= 20)
		pit_leave(g, IO_ERROR_PROTOCOL);
	snprintf(name, sizeof(name), "BAR%02u.PCC", symbol);
	reel_image(g, page, reel, name);
}

static void
pull_handle(struct game *g, unsigned reels[3])
{
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, 0, 1);
	pit_check(g, pit_image(s, 1, 493, 20, pit_entry(pit_PITPCX_NDF, "BANDIT2.PCC"), 0));
	reel_image(g, 1, 2, "BUSY.PCC");
	/* The traced center and left stamps finish 24 and 30 ms after the flip. */
	pit_present_page(g, 1, 24);
	for (int i = 2; i >= 0; --i) {
		reel_image(g, 1, i, "BUSY.PCC");
		reel_image(g, 0, i, "BUSY.PCC");
		if (i < 2)
			pit_present_page(g, 1, 6);
	}
	pit_present_page(g, 0, 0);
	for (int i = 0; i < 3; ++i) {
		reels[i] = pit_number(g, 1);
		reel_symbol(g, 0, i, reels[i]);
		pit_present_page(g, 0, 0);
	}
}

struct ball_position {
	int x, y;
};

static struct ball_position
wheel_position(unsigned ball)
{
	const uint8_t *pos = pit_ROULETTE_NDF.data + 76 + 4 * (ball % 24);
	return (struct ball_position) {pit_word(pos), pit_word(pos + 2)};
}

static void
wheel_ball(struct game *g, unsigned page, struct ball_position pos, bool erase)
{
	struct pit_screen *s = &g->screen;
	int x = pos.x, y = pos.y;
	if (erase) {
		for (int row = y; row < y + 6; ++row)
			memcpy(s->pixels[page][row] + x, s->pixels[2][row] + x, 12);
		return;
	}
	pit_check(g, pit_image(s, page, x, y, pit_entry(pit_PITPCX_NDF, "BALL_M.PCC"), 1));
	pit_check(g, pit_image(s, page, x, y, pit_entry(pit_PITPCX_NDF, "BALL_I.PCC"), 2));
}

static void
wheel_pocket(struct pit_screen *s, unsigned page, unsigned pocket)
{
	char text[16];
	pit_field(s, page, 407, 46, 429, 55, 0);
	snprintf(text, sizeof(text), "%-2u", pit_word(pit_ROULETTE_NDF.data + 2 * pocket));
	pit_put(s, page, 411, 47, text, 15);
}

/* Three table positions per 56 ms pocket, sampled at 60 Hz. */
static unsigned
wheel_frame(unsigned stamps)
{
	return (stamps * 56 * 60 + 1500) / 3000;
}

static void
spin_wheel(struct game *g, unsigned *ball, unsigned *pocket)
{
	wheel_ball(g, 0, wheel_position(*ball), true);
	pit_present_page(g, 0, 0);
	unsigned steps = pit_number(g, 1);
	unsigned stamps = 3 * steps;
	uint64_t start;
	pit_check(g, pit_milliseconds(g, &start));

	/* Interpolate around the recorded polygon. Anchor each lap at index
	 * zero and the last draw at the parked position on the nearest refresh. */
	unsigned first = *ball + 1;
	unsigned begin = 0, end = 0, pockets = 0;
	for (unsigned f = 0; f < wheel_frame(stamps); ++f) {
		if (f == wheel_frame(end) && end + 1 < stamps) {
			begin = end;
			end += 24 - (first + begin) % 24;
			if (end >= stamps)
				end = stamps - 1;
		}
		unsigned index = first + end;
		struct ball_position pos = wheel_position(index);
		if (f < wheel_frame(end)) {
			unsigned count = wheel_frame(end) - wheel_frame(begin);
			unsigned phase = (f - wheel_frame(begin)) * (end - begin);
			index = first + begin + phase / count;
			struct ball_position a = wheel_position(index), b = wheel_position(index + 1);
			int part = (int)(phase % count), n = (int)count;
			pos.x = (a.x * (n - part) + b.x * part + n / 2) / n;
			pos.y = (a.y * (n - part) + b.y * part + n / 2) / n;
		}
		wheel_ball(g, 0, pos, false);
		unsigned until = f + 1 == wheel_frame(stamps) ? steps * 56 : ((f + 1) * 1000 + 30) / 60;
		if (g->host->frame_until)
			pit_check(g, g->host->frame_until(g->host->wire.context, &g->screen, start + until));
		else
			pit_present_page(g, 0, until - (f * 1000 + 30) / 60);
		wheel_ball(g, 0, pos, true);
		if (f + 1 == wheel_frame(3 * (pockets + 1))) {
			++pockets;
			*pocket = (*pocket + 1) % 38;
			wheel_pocket(&g->screen, 0, *pocket);
		}
	}
	*ball = (*ball + stamps) % 24;
	wheel_ball(g, 0, wheel_position(*ball), false);
	pit_present_page(g, 0, 0);
}

static void
wheel(struct game *g, unsigned pocket, unsigned ball, unsigned pick, unsigned parity)
{
	struct pit_screen *s = &g->screen;
	char               text[16];
	wheel_ball(g, 1, wheel_position(ball), false);
	wheel_pocket(s, 1, pocket);
	snprintf(text, sizeof(text), "%-2u", pick);
	pit_put(s, 1, 501, 77, text, 15);
	pit_put(s, 1, 501, 88, parity ? "ODD" : "EVEN", 15);
}

static void
machine(struct game *g, unsigned scene, int action)
{
	uint32_t    bet = 0;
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
				card_image(g, 1, 242 + (int)i * 77, 52, hand[i]);
		if (scene == 75) {
			pit_copy_page(&g->screen, 1, 2);
			wheel(g, pocket, ball, pick, parity);
		}
		if (scene == 76) {
			dice_pose(g, 1, false);
			mask_dice(&g->screen, 1, dice);
		}
		if (scene == 77)
			for (int i = 0; i < 3; ++i)
				reel_symbol(g, 1, i, reels[i]);
		game_result(&g->screen, 1, outcome, scene == 74 ? hand_name : detail);
		balance(g, bet);
		pit_present_dialog(g);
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
		start_wager(g, bet);
		int multiplier = -1;
		if (scene == 74) {
			pit_sound(g, 48, true); /* SHUFFLE.VOC plays twice before #PK_10. */
			pit_sound(g, 48, true);
			cards(g, hand);
			for (int i = 0; i < 5; ++i)
				deal_card(g, 242 + i * 77, 52, 52);
			for (int i = 0; i < 5; ++i)
				deal_card(g, 242 + i * 77, 52, hand[i]);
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
			spin_wheel(g, &ball, &pocket);
			unsigned v = pit_word(pit_ROULETTE_NDF.data + 2 * pocket);
			multiplier = !v ? -1 : v == pick ? 10 : (v & 1) == parity ? 1 : -1;
		}
		else if (scene == 76) {
			detail[0] = 0;
			multiplier = roll_dice(g, dice, detail, sizeof(detail)) ? 1 : -1;
		}
		else {
			pull_handle(g, reels);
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

static void
slide_lobby(struct game *g, bool alternate)
{
	struct pit_screen *s = &g->screen;
	unsigned strip = alternate ? 80 : 160;
	bool hidden = s->pointer_hidden;
	s->pointer_hidden = true;
	for (unsigned offset = 0; offset < PIT_WIDTH; offset += strip) {
		/* PTERM displays the previous position on page 3 while updating page 0.
		 * Each display call waits for one Mode 0Eh vertical retrace (~14 ms). */
		memcpy(s->pixels[3], s->pixels[0], 101 * PIT_WIDTH);
		pit_present_page(g, 3, 14);
		for (int y = 0; y <= 100; ++y) {
			uint8_t *row = s->pixels[0][y];
			uint8_t *next = s->pixels[1][y];
			uint8_t *saved = s->pixels[2][y];
			if (alternate) {
				memcpy(saved, row, strip);
				memmove(row, row + strip, PIT_WIDTH - strip);
				memcpy(row + PIT_WIDTH - strip, next, strip);
				memmove(next, next + strip, PIT_WIDTH - strip);
				memcpy(next + PIT_WIDTH - strip, saved, strip);
			}
			else {
				memcpy(saved, row + PIT_WIDTH - strip, strip);
				memmove(row + strip, row, PIT_WIDTH - strip);
				memcpy(row, next + PIT_WIDTH - strip, strip);
				memmove(next + strip, next, PIT_WIDTH - strip);
				memcpy(next, saved, strip);
			}
		}
		pit_present_page(g, 0, 14);
	}
	s->pointer_hidden = hidden;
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
		pit_present_dialog(g);
		pit_check(g, pit_image(&g->screen, 1, 0, 0,
				 pit_entry(pit_PITPCX_NDF, alternate ? "GAMBLE1.PCC" : "GAMBLE2.PCC"), 0));
		pit_copy_page(&g->screen, 0, 3);
		if (check_page)
			pit_page_check(g);
		int k;
		while ((k = pit_input(g, "bf rco+-q", true)) == ' ') {
			alternate = !alternate;
			g->screen.menu = alternate ? 45 : 44;
			slide_lobby(g, alternate);
		}
		pit_copy_page(&g->screen, 0, 1);
		check_page = k != '+' && k != '-';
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
