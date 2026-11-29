// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mk_combat.h"

static int
low_word(int64_t n)
{
	return (int)((uint16_t)n ^ 32768u) - 32768;
}

int
mk_roll(uint32_t *state, int power)
{
	if (!power)
		return 0;
	*state          = *state * UINT32_C(214013) + UINT32_C(2531011);
	int denominator = 32767 / power;
	return denominator ? (int)((*state >> 16) & 32767u) / denominator : 0;
}

static int
varied(uint32_t *rng, int power)
{
	return low_word(power + mk_roll(rng, power) - power / 2);
}

static bool
infantry(unsigned id)
{
	return id == 10 || id == 13 || id == 17 || id == 47;
}

static bool
aircraft(unsigned id)
{
	return id >= 40 && id <= 45;
}

unsigned
mk_enemy_at_step(const struct mk_game *g, unsigned slot, unsigned x, unsigned y)
{
	unsigned dest = mk_inspect_slot(g, x, y);
	if (!dest)
		return 0;
	bool mobile = g->unit[dest].piece >= 10;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i];
		if (u->x != x || u->y != y)
			continue;
		if (u->strength && u->owner != g->slot)
			return i;
		if (mobile && u->owner == g->slot && mk_carrier(u->piece) && i != g->unit[slot].transport)
			return 0;
	}
	return 0;
}

static void
casualties(struct mk_game *g, unsigned owner, unsigned lost, unsigned inflicted)
{
	g->player[owner].own_losses += (uint16_t)lost;
	g->player[owner].enemy_losses += (uint16_t)inflicted;
}

static void
experience(struct mk_unit *u, unsigned gain)
{
	if (gain) {
		unsigned xp   = u->experience + gain;
		u->experience = xp < 9 ? (uint8_t)xp : 9;
	}
}

static bool
make_hostile(struct mk_battle *b, struct mk_game *g, unsigned enemy)
{
	struct mk_player *p = &g->player[g->slot], *other = &g->player[enemy];
	if (p->diplomacy[enemy] == 3)
		return b->confirm(b->ui, "Break the treaty and attack?") && mk_break_treaty(g, enemy);
	if (other->diplomacy[g->slot] == 2)
		p->budget += p->treaty[enemy];
	p->diplomacy[enemy] = other->diplomacy[g->slot] = 1;
	return true;
}

static int
fortification(const struct mk_game *g, const struct mk_unit *u)
{
	if (u->piece != 3)
		return low_word(u->special) + 2 * !!u->transport + !!u->range + !!u->speed + 5 * !!u->defense;
	int population = 0;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *city = &g->unit[i];
		if (city->strength && city->owner == u->owner && mk_city(city->piece))
			population = low_word(population + city->ground);
	}
	return population / 500 + 5 * !!u->defense;
}

struct position {
	unsigned defender;
	int      attacker_cover, defender_cover;
};

static struct position
defenders(const struct mk_game *g, const struct mk_unit *a, unsigned target, unsigned x, unsigned y, bool distant)
{
	struct position pos     = {.defender = target};
	unsigned        patriot = 0;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i], *d = &g->unit[pos.defender];
		if (!u->strength)
			continue;
		bool fort = u->piece == 3 || mk_city(u->piece);
		if (fort && u->x == a->x && u->y == a->y && u->owner == a->owner)
			pos.attacker_cover = u->defense ? 50 : 25;
		if (u->x != x || u->y != y)
			continue;
		if (fort && u->owner == d->owner)
			pos.defender_cover = u->defense ? 50 : 25;
		if (u->owner != a->owner && (d->piece < 10 || d->transport == i))
			pos.defender = i;
		if (u->piece == 23)
			patriot = i;
	}
	if (distant && patriot)
		pos.defender = patriot;
	return pos;
}

static int
surround(const struct mk_game *g, const struct mk_unit *d, bool distant)
{
	int count = distant ? 0 : -1;
	for (int dy = -1; dy <= 1; ++dy)
		for (int dx = -1; dx <= 1; ++dx) {
			if (!dx && !dy)
				continue;
			unsigned slot = mk_inspect_slot(g, (unsigned)(d->x + dx), (unsigned)(d->y + dy));
			if (slot && g->unit[slot].owner == g->slot)
				++count;
		}
	return 100 - count * 10;
}

struct pools {
	int fire, armor;
};

static int
bonus(int value, int percent)
{
	return low_word(value + low_word(value * percent) / 100);
}

static struct pools
military(const struct mk_unit *u, const struct mk_unit *enemy, int cover)
{
	int power = low_word(u->strength * (aircraft(enemy->piece) ? u->air : u->ground));
	int armor = low_word(2 * u->strength * u->defense);
	return (struct pools) {bonus(power, u->experience * 5), bonus(bonus(armor, u->experience * 5), cover)};
}

static uint8_t
survivors(uint8_t strength, int armor, int incoming, int defense)
{
	int remaining = low_word(armor - incoming);
	if (remaining <= 0 || defense <= 0)
		return 0;
	uint8_t n = (uint8_t)(remaining / (2 * defense));
	return n < 128 && n > strength ? strength : n;
}

static bool
base_conquest(struct mk_battle *b, struct mk_game *g, const struct mk_map *m, struct mk_unit *a, struct mk_unit *d)
{
	unsigned          enemy = d->owner;
	struct mk_player *p = &g->player[g->slot], *loser = &g->player[enemy];
	char              mail[256];
	snprintf(mail, sizeof(mail),
	    " Message from your Superior\n\n\nYour base wasn't enough protected!\n"
	    "      A %.13s from\n    %.13s destroyed it!\x1b",
	    a->name, p->name);
	if (!mk_mail(b->wire, (uint8_t)enemy, (const uint8_t *)mail, strlen(mail)))
		return false;
	for (unsigned i = 1; i <= g->last; ++i) {
		struct mk_unit *u = &g->unit[i];
		if (u != d && u->strength && u->owner == enemy)
			u->piece = u->strength = 0;
	}
	int terrain = mk_terrain_class(m->tiles[d->y * m->width + d->x]);
	*d          = (struct mk_unit) {.x = d->x,
	    .y                    = d->y,
	    .air                  = 50,
	    .ground               = 250,
	    .transport            = 1,
	    .strength             = 1,
	    .owner                = (uint8_t)g->slot,
	    .experience           = 4,
	    .piece                = terrain == 2   ? 6
	                            : terrain == 7 ? 4
	                            : terrain == 6 ? 5
	                                           : 1};
	memcpy(d->name, loser->name, 13);
	loser->budget = 0;
	loser->status = 2;
	p->budget += 250;
	g->score += 5;
	for (unsigned i = 0; i < g->count; ++i)
		if (i != g->slot && !g->player[i].status)
			return true;
	if (g->count > 1 && p->status != 3) {
		p->status   = 3;
		p->last_day = g->day;
		g->score += 10;
	}
	return true;
}

static bool
city_conquest(struct mk_battle *b, struct mk_game *g, struct mk_unit *d)
{
	struct mk_player *p = &g->player[g->slot], *old = &g->player[d->owner];
	int               loot = low_word((low_word(d->ground) / 10) * low_word(d->air)) / 100;
	if (d->speed)
		loot = low_word(loot * 15) / 10;
	if (++d->spent <= 1)
		p->budget += (uint16_t)loot;
	for (unsigned i = 0; d->range && i < 3; ++i) {
		if (old->plans[i] <= p->plans[i])
			continue;
		unsigned type = p->plans[i] + !!i;
		if (type >= 35)
			break;
		char msg[256];
		snprintf(msg, sizeof(msg),
		    "   Message from %.13s\n\n\n  The enemy takes control\n"
		    "         of the city!\n\n         UNIVERSITY\n  %.13s stole the secrets of\n"
		    "       the %s!\x1b",
		    d->name, p->name, mk_types[type].name);
		if (!mk_mail(b->wire, d->owner, (const uint8_t *)msg, strlen(msg)))
			return false;
		d->range = (uint8_t)(50 + type);
		++p->plans[i];
		break;
	}
	d->owner    = (uint8_t)g->slot;
	d->strength = 8;
	return true;
}

static bool
fort_message(struct mk_battle *b, struct mk_game *g, const struct mk_unit *d)
{
	char msg[256], title[48];
	if (d->piece == 3)
		strcpy(title, "    Message from your Base");
	else
		snprintf(title, sizeof(title), "   Message from %.13s", d->name);
	snprintf(msg, sizeof(msg),
	    "%s\n\n\n          HELP!!\n\n     We are attacked by\n"
	    "               %.13s!\n\n  Still %u fortifications left.\x1b",
	    title, g->player[g->slot].name, d->strength == 255 ? 0 : d->strength);
	return mk_mail(b->wire, d->owner, (const uint8_t *)msg, strlen(msg));
}

static void
advance(struct mk_unit *a, unsigned x, unsigned y)
{
	a->x         = (uint8_t)x;
	a->y         = (uint8_t)y;
	a->transport = 0;
	++a->spent;
}

bool
mk_attack(struct mk_battle *b, struct mk_game *g, struct mk_map *m, unsigned slot, unsigned target, unsigned x,
    unsigned y, bool stepping)
{
	if (!slot || slot > g->last || target > g->last || x >= m->width || y >= m->height)
		return true;
	struct mk_unit *a = &g->unit[slot];
	if (a->owner != g->slot || !a->strength || a->piece < 10)
		return true;
	int dx = abs((int)x - a->x), dy = abs((int)y - a->y);
	int dist = dx > dy ? dx : dy;
	if ((!stepping && dist > a->range) || (stepping && dist != 1))
		return true;
	b->inspect = b->freight = 0;
	if (!mk_notify(b->wire, 'K'))
		return false;
	if (a->piece == 33) {
		for (unsigned i = 1; i <= g->last; ++i) {
			struct mk_unit *u  = &g->unit[i];
			int             ox = abs(u->x - (int)x), oy = abs(u->y - (int)y);
			if (!u->strength || ox > 2 || oy > 2 || ox + oy > 3 || u->owner >= 10)
				continue;
			g->player[g->slot].enemy_losses += u->strength;
			g->player[u->owner].own_losses += u->strength;
			u->piece = u->strength = 0;
		}
		g->player[g->slot].own_losses += a->strength;
		a->strength = 0;
		return true;
	}
	if (!target || g->unit[target].owner == g->slot) {
		uint8_t *tile    = &m->tiles[y * m->width + x];
		int      terrain = mk_terrain_class(*tile);
		if (!stepping && a->ground >= 3 && (terrain == 8 || terrain == 4)) {
			uint8_t replacement = terrain == 8 ? 60 : *tile >= 94 && *tile <= 104 ? 4 : 0;
			if (!mk_change_tile(b->wire, (uint8_t)x, (uint8_t)y, replacement))
				return false;
			*tile = replacement;
		}
		return true;
	}
	if (g->unit[target].owner >= g->count || !make_hostile(b, g, g->unit[target].owner))
		return true;
	if (a->piece == 13 && mk_city(g->unit[target].piece) && !b->confirm(b->ui, "Attack the city?")) {
		b->inspect = target;
		return true;
	}
	struct position pos = defenders(g, a, target, x, y, dist > 1);
	struct mk_unit *d   = &g->unit[pos.defender];
	if (d->owner >= g->count)
		return true;
	if (d->piece == 48 && !aircraft(a->piece) && dist <= 1) {
		casualties(g, a->owner, a->strength, d->strength);
		casualties(g, d->owner, d->strength, a->strength);
		if (stepping)
			advance(a, x, y);
		a->strength = a->piece = d->strength = d->piece = 0;
		return true;
	}
	if (dist <= 1 && a->range > 1)
		return true;
	bool structure = d->piece < 10, fort = mk_city(d->piece) || d->piece == 3;
	if (structure && !fort) {
		unsigned compatible = d->piece == 2 ? 31 : d->piece == 0 ? 30 : d->piece == 7 ? 46 : 32;
		if (a->piece == 29 || a->piece == compatible) {
			++a->spent;
			b->freight = pos.defender;
		}
		else if (infantry(a->piece)) {
			d->owner    = a->owner;
			d->strength = 1;
			experience(a, 2);
			if (stepping)
				advance(a, x, y);
		}
		return true;
	}
	int  defense  = fort ? fortification(g, d) : d->defense;
	bool defended = !fort || (d->strength != 255 && defense > 0);
	if (defended) {
		if (fort && d->defense && !b->confirm(b->ui, "Attack the fortifications?"))
			return true;
		struct pools ap = military(a, d, pos.attacker_cover);
		struct pools dp;
		if (fort)
			dp = (struct pools) {low_word(defense * d->strength), low_word(2 * defense * d->strength)};
		else
			dp = military(d, a, pos.defender_cover);
		if ((dist > 1 && d->piece != 23) || (!fort && dist <= 1 && d->range > 1))
			dp.fire = 0;
		if (!fort) {
			int factor = surround(g, d, dist > 1);
			dp.fire    = low_word(dp.fire * factor) / 100;
			dp.armor   = low_word(dp.armor * factor) / 100;
		}
		int     attack = varied(&b->random_state, ap.fire), counter = varied(&b->random_state, dp.fire);
		uint8_t old_a = a->strength, old_d = d->strength;
		a->strength = survivors(old_a, ap.armor, counter, a->defense);
		d->strength = survivors(old_d, dp.armor, attack, defense);
		if (!fort)
			experience(a, (d->strength < old_d) + !d->strength);
		experience(d, (a->strength < old_a) + !a->strength);
		a->spent = a->speed ? a->speed : 1;
		if (!fort) {
			casualties(g, a->owner, old_a - a->strength, old_d - d->strength);
			casualties(g, d->owner, old_d - d->strength, old_a - a->strength);
			for (unsigned i = 1; i <= g->last; ++i) {
				struct mk_unit *u = &g->unit[i];
				if (u->piece > 9 && u->transport == pos.defender && u->strength < 128
				    && u->strength > d->strength)
					u->strength = d->strength;
			}
			if (stepping && !d->strength && a->strength && !mk_inspect_slot(g, x, y))
				advance(a, x, y);
			return true;
		}
		if (!d->strength)
			d->strength = 255;
		if (d->defense) {
			d->defense = 1;
			return fort_message(b, g, d);
		}
		if (d->strength != 255)
			return true;
	}
	if (!infantry(a->piece))
		return true;
	a->spent = a->speed ? a->speed : 1;
	if (d->piece == 3) {
		if (!base_conquest(b, g, m, a, d))
			return false;
	}
	else if (!city_conquest(b, g, d))
		return false;
	if (stepping && g->player[g->slot].status != 3)
		advance(a, x, y);
	return true;
}
