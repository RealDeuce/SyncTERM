/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

static bool
owns(struct game *g, unsigned id)
{
	return id < 96 && (g->player[0x5b + id / 8] & (1u << (id % 8)));
}

static void
own(struct game *g, unsigned id, bool owned)
{
	if (id >= 96)
		pit_leave(g, IO_ERROR_PROTOCOL);
	uint8_t mask = (uint8_t)(1u << (id % 8));
	if (owned)
		g->player[0x5b + id / 8] |= mask;
	else
		g->player[0x5b + id / 8] &= (uint8_t)~mask;
}

static void
healer_message(struct pit_screen *s, unsigned page, const char *text)
{
	pit_field(s, page, 187, 90, 450, 99, 9);
	pit_center(s, page, 187, 91, 264, text, 15);
}

static void
healer_prices(struct game *g, unsigned level, unsigned missing, unsigned rows)
{
	char text[80];
	for (unsigned row = 0; row < rows; ++row) {
		int top = 104 + 11 * (int)row;
		if (row == 1)
			snprintf(text, sizeof(text), "%3u %s/health", 2 * level, g->abbreviation);
		else {
			uint64_t cost = row == 0 ? (uint64_t)missing * 2 * level : level * (row == 5 ? 100u : 5u);
			snprintf(text, sizeof(text), "%7llu %s", (unsigned long long)cost, g->abbreviation);
		}
		pit_field(&g->screen, 1, 353, top, 450, top + 9, 0);
		pit_center(&g->screen, 1, 353, top + 1, 98, text, 14);
	}
}

static unsigned
healer_amount(struct game *g, unsigned limit)
{
	struct pit_screen *s        = &g->screen;
	char               value[5] = "", text[24];
	pit_fill(s, 0, 187, 90, 450, 99, 7);
	pit_put(s, 0, 189, 91, "Max Healable:", 14);
	snprintf(text, sizeof(text), "%-4u", limit);
	pit_put(s, 0, 279, 91, text, 15);
	pit_put(s, 0, 317, 91, "Heal Amount:", 14);
	unsigned amount;
	do {
		pit_field(s, 0, 398, 90, 450, 99, 9);
		pit_edit_number(g, 401, 91, value, sizeof(value), 9, true);
		amount = (unsigned)strtoul(value, NULL, 10);
	} while (amount > limit);
	return amount;
}

void
pit_healer(struct game *g, bool alternate)
{
	struct pit_screen *s     = &g->screen;
	unsigned           level = pit_word(g->player + 0x4b), hp = pit_word(g->player + 0x4f);
	unsigned           maximum = pit_word(g->player + 0x4d), missing = maximum > hp ? maximum - hp : 0;
	const char        *waiting = "The healer patiently waits...", *chant = "The healer begins chanting...";
	const char        *poor = "You do not have enough money!";
	pit_copy_page(s, 1, 3);
	pit_draw_scene(g, 39);
	healer_message(s, 1, waiting);
	healer_prices(g, level, missing, 6);
	pit_present_dialog(g);
	pit_check(g,
	    pit_image(s, 1, 193, 21, pit_entry(pit_PITPCX_NDF, alternate ? "HEALER1.PCC" : "HEALER0.PCC"), 0));
	if (g->host->frame)
		pit_check(g, g->host->frame(g->host->wire.context, s, 500));
	pit_present_dialog(g);
	for (;;) {
		int key = pit_input(g, "aspdbhq", true);
		if (key == 'q') {
			pit_restore_dialog(g, 3);
			return;
		}
		const char *message;
		if (key == 'a' || key == 's') {
			unsigned amount = missing, unit = level * 2;
			unsigned limit = unit && g->cash / unit < missing ? g->cash / unit : missing;
			if (!missing)
				message = "You are already healed!";
			else if (!limit || (key == 'a' && limit < missing))
				message = poor;
			else {
				if (key == 's')
					amount = healer_amount(g, limit);
				if (amount) {
					healer_message(s, 0, chant);
					pit_check(g, g->host->draw(g->host->wire.context, s));
					pit_sound(g, alternate ? 55 : 54, false);
					missing -= amount;
					pit_set_word(g->player + 0x4f, maximum - missing);
					g->cash -= amount * unit;
				}
				healer_prices(g, level, missing, 2);
				pit_present_dialog(g);
				message = waiting;
			}
		}
		else if (key == 'h') {
			unsigned id = g->options[2];
			if (owns(g, id))
				message = "You already have a HEALING POTION...";
			else if (g->cash < 100 * level)
				message = poor;
			else {
				own(g, id, true);
				++g->player[0x5a];
				g->cash -= 100 * level;
				message = "You bought a HEALING POTION...";
			}
		}
		else {
			unsigned offset = key == 'p' ? 0x7b : key == 'd' ? 0x7c : 0x7d;
			if (!g->player[offset])
				message = key == 'p'   ? "You are not POISONED..."
				          : key == 'd' ? "You are not DISEASED..."
				                       : "You are not BLIND...";
			else if (g->cash < 5 * level)
				message = poor;
			else {
				g->cash -= 5 * level;
				g->player[offset] = 0;
				message           = chant;
				pit_sound(g, alternate ? 55 : 54, false);
			}
		}
		healer_message(s, 0, message);
	}
}

static int
catalog_input(struct game *g, const char *title, const struct pit_shop_item *items, unsigned count, unsigned *row,
    bool first_visit)
{
	pit_village_screen(g, 31);
	pit_draw_scene(g, 32);
	pit_catalog_controls(&g->screen, title);
	/* PTERM builds a fresh list in row order. Subsequent selections and
	 * price updates paint the active row over the shared bottom scanline. */
	for (unsigned i = 0; i < count; ++i)
		if (first_visit || i != *row)
			pit_catalog_row(&g->screen, i, i == *row, &items[i], g->abbreviation);
	if (!first_visit)
		pit_catalog_row(&g->screen, *row, true, &items[*row], g->abbreviation);
	for (;;) {
		unsigned old = *row;
		int      key = pit_input(g, "82bhq", true);
		/* PIT tracks the same row on the door side and wraps at both ends. */
		if (key == '8')
			*row = old ? old - 1 : count - 1;
		else if (key == '2')
			*row = old + 1 < count ? old + 1 : 0;
		else
			return key;
		if (old != *row) {
			/* PTERM's rows share a scanline. Paint the new selection last. */
			pit_catalog_row(&g->screen, old, false, &items[old], g->abbreviation);
			pit_catalog_row(&g->screen, *row, true, &items[*row], g->abbreviation);
		}
	}
}

static void
discount(struct pit_shop_item *item, uint32_t original)
{
	uint32_t price = (uint32_t)((uint64_t)item->price * 9 / 10);
	item->haggled  = true;
	if (price > original / 2)
		item->price = price;
}

static void
purchase_refused(struct game *g, const char *reason)
{
	pit_copy_page(&g->screen, 1, 3);
	pit_draw_scene(g, 33);
	pit_aligned_text(&g->screen, 1, 141, 42, 356, false, (const uint8_t *)reason, strlen(reason), 14, 255);
	pit_present_dialog(g);
	pit_input(g, NULL, true);
	pit_restore_dialog(g, 3);
}

static void
haggle_limit(struct game *g, bool selling)
{
	pit_draw_scene(g, selling ? 36 : 34);
	pit_input(g, NULL, true);
	pit_sound(g, selling ? 60 : 59, true); /* WPNSHP03 / WPNSHP02 */
}

static void
catalog(struct game *g, unsigned type)
{
	static const char *const titles[]   = {"BUY HAND WEAPON", "BUY RANGE WEAPON", "BUY ARMOR"};
	static const unsigned    equipped[] = {0x53, 0x54, 0x59};
	struct pit_catalog      *list       = &g->weapons[type];
	unsigned                 attempts = pit_number(g, 1), row = 0;
	if (!list->loaded) {
		memcpy(list->ids, pit_read(g, 7), 7);
		for (unsigned i = 0; i < 7; ++i) {
			pit_string(g, list->items[i].name, sizeof(list->items[i].name));
			list->items[i].price = pit_number(g, 4);
		}
		list->loaded = true;
	}
	struct pit_shop_item items[7];
	memcpy(items, list->items, sizeof(items));
	for (bool first_visit = true;; first_visit = false) {
		int k = catalog_input(g, titles[type], items, 7, &row, first_visit);
		if (k == 'q')
			return;
		if (k == 'h') {
			if (!attempts) {
				haggle_limit(g, false);
				return;
			}
			--attempts;
			if (pit_number(g, 1) == 1)
				discount(&items[row], list->items[row].price);
		}
		else if (k == 'b') {
			unsigned result = pit_number(g, 2);
			if (result != 65535)
				purchase_refused(g, result == 0   ? "YOU DON'T HAVE ENOUGH MONEY!"
						    : result == 1 ? "WHY WOULD YOU WANT THAT?"
						    : result == 2 ? "YOU ALREADY OWN ONE!"
								  : "Purchase refused.");
			else {
				g->cash                   = pit_number(g, 4);
				g->player[equipped[type]] = (uint8_t)pit_number(g, 1);
				pit_equipment(g);
			}
		}
	}
}

static void
projectiles(struct game *g)
{
	if (!g->projectile_catalog) {
		memcpy(g->projectiles, pit_read(g, 39), 39);
		memcpy(g->projectile_codes, pit_read(g, 3), 3);
		const uint8_t *p = pit_read(g, 12);
		for (unsigned i = 0; i < 3; ++i)
			g->projectile_prices[i] = pit_dword(p + 4 * i);
		g->projectile_catalog = true;
	}
	unsigned              tries = pit_number(g, 1), row = 0;
	static const unsigned quantity[] = {1, 20, 100};
	uint32_t              original[6];
	struct pit_shop_item  items[6] = {0};
	for (unsigned i = 0; i < 6; ++i) {
		original[i] = items[i].price = g->projectile_prices[1 + i % 2] * quantity[i / 2];
		snprintf(items[i].name, sizeof(items[i].name), "%-12.12s [%3u]",
		    (char *)g->projectiles + 13 * (1 + i % 2), quantity[i / 2]);
	}
	for (bool first_visit = true;; first_visit = false) {
		int k = catalog_input(g, "BUY PROJECTILES", items, 6, &row, first_visit);
		if (k == 'q')
			return;
		if (k == 'h') {
			if (!tries) {
				haggle_limit(g, false);
				return;
			}
			--tries;
			if (pit_number(g, 1) == 1)
				discount(&items[row], original[row]);
		}
		if (k == 'b') {
			uint8_t *ammo  = g->player + 0x55 + 2 * (row % 2);
			unsigned total = pit_word(ammo) + quantity[row / 2];
			if (g->equipment[1][18] != 2 + row % 2)
				purchase_refused(g, "YOUR WEAPON CAN'T USE THOSE!");
			else if (total > 999)
				purchase_refused(g, "ONLY 999 CAN BE CARRIED!");
			else if (items[row].price > g->cash)
				purchase_refused(g, "YOU DON'T HAVE ENOUGH MONEY!");
			else {
				g->cash -= items[row].price;
				pit_set_word(ammo, total);
			}
		}
	}
}

static void
sell_equipment(struct game *g, unsigned type)
{
	static const unsigned prices[] = {0x27, 0x2c, 0x1c};
	static const unsigned ids[]    = {0x53, 0x54, 0x59};
	bool                  hands    = type == 0 && g->player[0x53] == 0 && g->player[0x105] == 0;
	uint32_t              value    = hands ? 100 : pit_dword(g->equipment[type] + prices[type]);
	/* The descriptor stores a signed price. Zero and one keep their face value. */
	uint32_t offer    = value > INT32_MAX ? 0 : value <= 1 ? value : value / 2;
	unsigned attempts = 3;
	char     currency[sizeof(g->currency)];
	for (size_t i = 0; i < sizeof(currency); ++i) {
		char ch     = g->currency[i];
		currency[i] = ch >= 'A' && ch <= 'Z' ? (char)(ch - 'A' + 'a') : ch;
		if (!ch)
			break;
	}
	pit_draw_scene(g, 35);
	pit_sound(g, 58, true); /* WPNSHP01.VOC */
	for (;;) {
		char text[112];
		snprintf(text, sizeof(text), "\"I offer %u %s(s)", (unsigned)offer, currency);
		pit_text(&g->screen, 1, 220, 91, (const uint8_t *)text, strlen(text), 14, 255);
		snprintf(text, sizeof(text), " for the %.18s.\"", (const char *)g->equipment[type]);
		pit_text(&g->screen, 1, 220, 101, (const uint8_t *)text, strlen(text), 14, 255);

		int choice = pit_input(g, "ahr", true);
		if (choice == 'r')
			return;
		if (choice == 'a') {
			uint64_t cash        = (uint64_t)g->cash + offer;
			g->cash              = cash > 99999999 ? 99999999 : (uint32_t)cash;
			g->player[ids[type]] = 0;
			if (hands) {
				g->player[0x105] = 1;
				pit_draw_scene(g, 37);
				pit_check(g, pit_image(&g->screen, 1, 182, 109,
						 pit_entry(pit_PITFAC_NDF, "FACE37.PCC"), 0));
				pit_input(g, NULL, true);
				static const unsigned troll[] = {56, 57, 26, 20, 28};
				for (size_t i = 0; i < sizeof(troll) / sizeof(*troll); ++i)
					pit_sound(g, troll[i], true);
				pit_closing_status(g, NULL);
				pit_leave(g, 0);
			}
			pit_equipment(g);
			return;
		}
		if (!attempts) {
			haggle_limit(g, true);
			return;
		}
		--attempts;
		if (pit_number(g, 1) == 1)
			offer += offer / 10;
		pit_draw_scene(g, 35);
	}
}

void
pit_weapons(struct game *g)
{
	for (;;) {
		pit_village_screen(g, 31);
		pit_present_dialog(g);
		pit_page_check(g);
		int k = pit_input(g, "hrapsmd+-q", true);
		g->screen.visible = 1;
		switch (k) {
			case 'q':
				return;
			case '+':
			case '-':
				pit_bank(g, k == '+');
				break;
			case 'h':
			case 'r':
			case 'a':
				catalog(g, k == 'h' ? 0 : k == 'r' ? 1 : 2);
				break;
			case 'p':
				projectiles(g);
				break;
			default:
				sell_equipment(g, k == 's' ? 0 : k == 'm' ? 1 : 2);
				break;
		}
	}
}

static int
magic_input(struct game *g, const char *allowed)
{
	pit_present_dialog(g);
	int key           = pit_input(g, allowed, true);
	g->screen.visible = 1;
	return key;
}

static void
magic_notice(struct game *g, const char *text)
{
	pit_copy_page(&g->screen, 1, 3);
	pit_draw_scene(g, 54);
	pit_center(&g->screen, 1, 141, 84, 356, text, 14);
	magic_input(g, NULL);
	pit_restore_dialog(g, 3);
}

static void
magic_row(struct game *g, unsigned i, bool selected, const uint8_t *item)
{
	struct pit_screen *s  = &g->screen;
	unsigned           bg = selected ? 4 : 0;
	int                y  = 87 + (int)i * 10;
	char               name[32], amount[64];
	snprintf(name, sizeof(name), "%-17.17s", (const char *)item + 1);
	snprintf(amount, sizeof(amount), "%8u %-3s", (unsigned)pit_dword(item + 22), g->abbreviation);
	for (int row = y - 1; row < y + 9; ++row)
		memset(s->pixels[1][row] + 266, bg, 283);
	unsigned fg = s->shadow_fg, shadow_bg = s->shadow_bg;
	s->shadow_fg = 14;
	s->shadow_bg = bg;
	pit_text(s, 1, 269, y, (const uint8_t *)name, strlen(name), 14, bg);
	pit_text(s, 1, 438, y, (const uint8_t *)amount, strlen(amount), 14, bg);
	s->shadow_fg = fg;
	s->shadow_bg = shadow_bg;
}

static void
buy_magic(struct game *g)
{
	g->screen.menu = 28;
	pit_copy_page(&g->screen, 1, 2);
	pit_draw_scene(g, 52);
	int key = magic_input(g, "12345c");
	if (key == 'c') {
		pit_restore_dialog(g, 2);
		return;
	}
	pit_copy_page(&g->screen, 2, 1);
	unsigned cat = (unsigned)(key - '1'), count = pit_number(g, 1), row = 0;
	if (count > 4 || !count)
		pit_leave(g, IO_ERROR_PROTOCOL);
	uint8_t items[4][30];
	for (unsigned i = 0; i < count; ++i)
		memcpy(items[i], pit_read(g, 30), 30);
	for (bool first = true;; first = false) {
		pit_copy_page(&g->screen, 2, 1);
		pit_draw_scene(g, 53);
		pit_catalog_arrows(&g->screen, 223, 89, 122);
		pit_magic_title(&g->screen, 82, 67, 566, "BUY ITEM: ", cat, "");
		for (unsigned i = 0; i < count; ++i)
			magic_row(g, i, i == row, items[i]);
		pit_present_dialog(g);
		if (first)
			pit_sound(g, 62, true); /* PICKONE.VOC */
		while ((key = pit_input(g, "82bq", true)) == 'b') {
			g->screen.visible = 1;
			unsigned id = g->item_map[4 * cat + row];
			uint32_t price    = pit_dword(items[row] + 22);
			if (owns(g, id) || price > g->cash) {
				magic_notice(g, owns(g, id) ? "YOU ALREADY OWN ONE OF THOSE!"
							    : "YOU DO NOT HAVE ENOUGH MONEY TO BUY THAT!");
				break;
			}
			g->cash -= price;
			own(g, id, true);
			++g->player[0x5a];
			pit_equipment(g);
			/* The catalog backup retains its original balance. */
			struct pit_screen *s      = &g->screen;
			struct pit_data    font   = s->font;
			unsigned           shadow = s->shadow_fg;
			s->font                   = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
			s->shadow_fg              = 14;
			pit_field(s, 0, 438, 174, 497, 183, 0);
			char cash[16];
			snprintf(cash, sizeof(cash), "%-9u", (unsigned)g->cash);
			pit_put(s, 0, 441, 175, cash, 14);
			s->font      = font;
			s->shadow_fg = shadow;
			s->visible   = 0;
		}
		g->screen.visible = 1;
		if (key == 'q')
			return;
		if (key == '8')
			row = row ? row - 1 : count - 1;
		else if (key == '2')
			row = row + 1 < count ? row + 1 : 0;
	}
}

static void
trade_magic(struct game *g, bool identify)
{
	g->screen.menu = identify ? 33 : 30;
	pit_copy_page(&g->screen, 1, 2);
	pit_draw_scene(g, identify ? 61 : 55);
	int k = magic_input(g, "123456c");
	if (k == 'c') {
		pit_restore_dialog(g, 2);
		return;
	}
	pit_copy_page(&g->screen, 2, 1);
	unsigned category = (unsigned)(k - '1');
	if (!pit_word(g->player + 0x5b + 2 * category)) {
		magic_notice(g, "YOU DO NOT HAVE ANY OF THOSE!");
		return;
	}
	unsigned base          = category * 16;
	char     names[16][48] = {{0}};
	pit_draw_scene(g, identify ? 62 : 56);
	/* PTERM leaves scene 56 at SELL RINGS even for other categories. */
	pit_magic_title(&g->screen, 51, 65, 587, identify ? "IDENTIFY " : "SELL ", category, identify ? " MENU" : "");
	for (unsigned i = 0; i < 16; ++i) {
		if (!owns(g, base + i))
			continue;
		pit_string(g, names[i], sizeof(names[i]));
		pit_option_caption(&g->screen, 1, i, (const uint8_t *)names[i], strlen(names[i]));
	}
	for (;;) {
		k = magic_input(g, "abcdefghijklmnopq");
		if (k == 'q') {
			pit_restore_dialog(g, 2);
			return;
		}
		unsigned id = base + (unsigned)(k - 'a');
		if (!owns(g, id))
			continue;
		pit_restore_dialog(g, 2);
		char     name[80];
		uint8_t  description[102] = {0};
		uint32_t price;
		if (identify) {
			memcpy(description, pit_read(g, 102), 102);
			price = pit_dword(description + 98) / 10;
		}
		else {
			pit_string(g, name, sizeof(name));
			price = pit_number(g, 4) / 2;
			if (id == g->options[2])
				price = 50 * pit_word(g->player + 0x4b);
		}
		if (!price)
			price = 1;
		struct pit_screen *s = &g->screen;
		pit_copy_page(s, 2, 1);
		pit_draw_scene(g, identify ? 63 : 57);
		char text[160], padded[160];
		snprintf(text, sizeof(text), identify ? "studies the %s." : "%s and offers",
		    identify ? names[id - base] : name);
		snprintf(padded, sizeof(padded), "%-*.*s", identify ? 33 : 27, 130, text);
		pit_center(s, 1, 141, identify ? 77 : 83, 356, padded, 14);
		snprintf(text, sizeof(text), identify ? "%u %s(s)." : "%u %s(s) for it.", (unsigned)price,
		    g->currency);
		snprintf(padded, sizeof(padded), "%-*.*s", identify ? 33 : 27, 130, text);
		pit_center(s, 1, 141, identify ? 99 : 94, 356, padded, 14);
		if (magic_input(g, "ar") == 'a') {
			if (identify) {
				if (price <= g->cash) {
					g->cash -= price;
					pit_fill(s, 1, 141, 64, 496, 111, 7);
					pit_caption(s, 147, 120, 490, 130, 14, 4, "PRESS ANY KEY");
					pit_center(s, 1, 141, 66, 356, "The Shop Owner tells you that the", 14);
					snprintf(text, sizeof(text), "power of %s is:", names[id - base]);
					snprintf(padded, sizeof(padded), "%-33.130s", text);
					pit_center(s, 1, 141, 77, 356, padded, 14);
					snprintf(text, sizeof(text), "%.37s", (const char *)description + 61);
					pit_center(s, 1, 141, 99, 356, text, 11);
					magic_input(g, NULL);
				}
				else
					magic_notice(g, "YOU CANNOT AFFORD THAT!");
			}
			else {
				g->cash += price;
				own(g, id, false);
			}
		}
		return;
	}
}

void
pit_magic_shop(struct game *g)
{
	for (;;) {
		pit_village_screen(g, 51);
		pit_present_dialog(g);
		pit_page_check(g);
		int k = pit_input(g, "bsihra+-q", true);
		g->screen.visible = 1;
		switch (k) {
			case 'q':
				return;
			case '+':
			case '-':
				pit_bank(g, k == '+');
				break;
			case 'b':
				buy_magic(g);
				break;
			case 's':
			case 'i':
				trade_magic(g, k == 'i');
				break;
			default:
			{
				unsigned       type    = k == 'h' ? 0 : k == 'r' ? 1 : 2;
				const size_t   sizes[] = {43, 48, 32};
				const uint8_t *item    = pit_read(g, sizes[type]);
				pit_draw_scene(g, 58 + type);
				struct pit_screen *s = &g->screen;
				pit_text(s, 1, 288, 69, item, 18, 15, 255);
				char     value[80];
				unsigned effects, price;
				if (type == 2) {
					snprintf(value, sizeof(value), "%d%%", (int16_t)pit_word(item + 23));
					effects = item[18] || pit_word(item + 25);
					price   = pit_dword(item + 27);
				}
				else {
					const uint8_t *weapon = item + (type == 1 ? 3 : 0);
					unsigned       bonus  = pit_word(weapon + 33);
					snprintf(value, sizeof(value), "%d to %d health",
					    (int16_t)(pit_word(weapon + 19) + bonus),
					    (int16_t)(pit_word(weapon + 21) + bonus));
					effects = weapon[18] || pit_word(weapon + 35);
					price   = pit_dword(item + sizes[type] - 4);
				}
				pit_put(s, 1, 288, 80, value, 15);
				pit_put(s, 1, 288, 91, effects ? "Yes" : "No", 15);
				if (type == 1) {
					snprintf(value, sizeof(value), "%u square(s)", item[19]);
					pit_put(s, 1, 288, 102, value, 15);
				}
				snprintf(value, sizeof(value), "%u %s", price, g->abbreviation);
				pit_put(s, 1, 288, type == 1 ? 113 : 102, value, 15);
				magic_input(g, NULL);
			}
		}
	}
}

static bool
log_line(struct game *g, unsigned index, int row)
{
	if (!pit_number(g, 1))
		return false;
	g->log_count = (int16_t)pit_number(g, 2);
	if ((int)index >= g->log_count || !pit_number(g, 1))
		return false;
	char text[90];
	pit_string(g, text, sizeof(text));
	unsigned color = pit_number(g, 1) & 15;
	if (row >= 0) {
		g->screen.shadow_fg = color;
		pit_put(&g->screen, 0, 21, 31 + row * 10, text, color);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	}
	return true;
}

static void
log_rows(struct game *g, unsigned first, bool today)
{
	g->screen.font = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	unsigned shown = 0;
	while (shown < 11 && log_line(g, first + shown, (int)shown))
		++shown;
	bool more = log_line(g, first + shown, -1);
	struct pit_screen *s = &g->screen;
	s->shadow_fg = 4;
	pit_put(s, 0, 21, 31 + 10 * (int)shown,
	    more ? "<More on Next Page>" : today ? "[End of Today's Log]" : "[End of Yesterday's Log]", 4);
	const uint8_t *date = g->header + (today ? 0x10 : 0x0c);
	char heading[20];
	snprintf(heading, sizeof(heading), "%02u/%02u/%02u", (unsigned)date[0], (unsigned)date[1],
	    (unsigned)pit_word(date + 2) % 100);
	s->shadow_fg = 14;
	pit_put(s, 0, 102, 19, heading, 14);
	pit_check(g, g->host->draw(g->host->wire.context, s));
}

void
pit_log(struct game *g)
{
	unsigned first = 0;
	bool today = true;
	pit_draw_scene(g, 79);
	pit_present_dialog(g);
	pit_page_check(g);
	log_rows(g, first, today);
	for (;;) {
		int key = pit_input(g, "tynq", true);
		if (key == 'q') {
			g->screen.visible = 1;
			return;
		}
		/* Even a failed seek updates the count. A failed open retains it. */
		if (key != 'n' || (int)(first + 11) < g->log_count) {
			first = key == 'n' ? first + 11 : 0;
			if (key != 'n')
				today = key == 't';
			pit_copy_page(&g->screen, 1, 0);
			log_rows(g, first, today);
		}
		pit_page_check(g);
	}
}
