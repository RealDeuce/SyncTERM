// SPDX-License-Identifier: BSD-2-Clause
#include <stdlib.h>
#include <string.h>

#include "mk_game.h"

/* Purchase order and terrain classifier from METAL.EXE 0.83 beta. */
const struct mk_type mk_types[35] = {
    {"Soldier",      17, 1,  0,  2,  1,  4,  26 },
    {"AlphaWarrior", 47, 3,  0,  3,  1,  5,  37 },
    {"Bulldozer",    28, 1,  0,  1,  1,  5,  25 },
    {"Truck",        29, 1,  0,  1,  1,  5,  24 },
    {"Transport",    14, 1,  0,  3,  1,  9,  33 },
    {"Porcupine",    48, 0,  0,  10, 0,  0,  25 },
    {"Panther",      10, 3,  0,  3,  1,  8,  40 },
    {"M-31",         11, 4,  0,  4,  1,  5,  43 },
    {"Elf",          12, 4,  0,  5,  1,  10, 50 },
    {"Commando",     13, 2,  0,  3,  1,  10, 48 },
    {"Striker",      24, 6,  0,  6,  4,  0,  57 },
    {"Tiger",        15, 8,  0,  5,  2,  7,  67 },
    {"Grizzli",      22, 7,  2,  7,  1,  8,  70 },
    {"Patriot",      23, 6,  0,  10, 10, 0,  89 },
    {"Artillery",    20, 11, 0,  3,  5,  11, 91 },
    {"AirFreedom",   26, 0,  12, 5,  6,  10, 90 },
    {"Scorpion",     18, 13, 2,  11, 1,  10, 104},
    {"Scud",         27, 15, 0,  1,  10, 4,  116},
    {"Metal Knight", 16, 18, 4,  13, 1,  11, 135},
    {"Scout",        34, 4,  0,  5,  1,  14, 54 },
    {"Cargo",        39, 0,  0,  5,  1,  12, 60 },
    {"Destroyer",    38, 6,  0,  7,  1,  13, 65 },
    {"Shark",        37, 6,  0,  8,  1,  9,  63 },
    {"Shooter",      35, 8,  3,  10, 7,  13, 112},
    {"Capitain",     36, 15, 4,  13, 1,  16, 128},
    {"HawkEye",      25, 0,  10, 1,  6,  0,  61 },
    {"Predator",     42, 5,  3,  3,  1,  18, 132},
    {"Hercule",      41, 0,  0,  5,  1,  14, 103},
    {"Apache",       40, 8,  5,  6,  1,  12, 150},
    {"Eagle",        44, 14, 1,  10, 1,  12, 170},
    {"Falcon",       43, 1,  14, 8,  1,  14, 155},
    {"Furtif",       45, 9,  12, 10, 1,  15, 246},
    {"Nuclear",      33, 99, 0,  0,  25, 0,  500},
    {"\xba",         0,  0,  0,  0,  0,  0,  5  },
    {"\xba",         85, 2,  1,  1,  4,  17, 56 },
};

static const uint8_t terrain_classes[] = {
    1,
    1,
    1,
    2,
    2,
    2,
    2,
    1,
    2,
    1,
    2,
    1,
    2,
    1,
    2,
    1,
    3,
    2,
    2,
    2,
    2,
    3,
    3,
    3,
    3,
    2,
    2,
    3,
    3,
    3,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    8,
    4,
    8,
    4,
    8,
    4,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    5,
    3,
    5,
    6,
    6,
    6,
    6,
    6,
    6,
    6,
    14,
    6,
    6,
    6,
    6,
    6,
    6,
    7,
    7,
    7,
    7,
    7,
    10,
    7,
    7,
    7,
    7,
    7,
    7,
    7,
    7,
    10,
    11,
    12,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    4,
    10,
    0,
    13,
    10,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    9,
    15,
    15,
    0,
    0,
    17,
    15,
    15,
    16,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
    18,
};

int
mk_terrain_class(unsigned tile)
{
	return tile < sizeof(terrain_classes) ? terrain_classes[tile] : -1;
}

const char *
mk_terrain_name(unsigned tile)
{
	static const char *const names[] = {"Land", "Grass", "Forest", "Mountain", "Road", "Water", "Desert",
	    "Snow", "Bridge", "Coast", "Village", "Iron", "Wood", "Oil", "Desert", "Farm", "Gold", "Wreck",
	    "Path"};
	int                      k       = mk_terrain_class(tile);
	return k >= 0 ? names[k] : "Land";
}

bool
mk_city(unsigned piece)
{
	return piece == 1 || piece == 4 || piece == 5 || piece == 6 || piece == 9;
}

bool
mk_carrier(unsigned piece)
{
	return piece == 14 || piece == 39 || piece == 41;
}

bool
mk_visible(const struct mk_game *g, const struct mk_unit *u)
{
	if (!u->strength)
		return false;
	if (u->owner == g->slot)
		return true;
	if (u->piece == 13 || u->piece == 45)
		return false;
	if (u->piece == 21 || u->piece == 37 || u->piece == 48)
		return g->player[g->slot].radar != 0;
	return true;
}

unsigned
mk_display_slot(const struct mk_game *g, unsigned x, unsigned y)
{
	unsigned selected = 0;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i];
		if (u->x != x || u->y != y || !mk_visible(g, u))
			continue;
		if (!selected || u->piece < 10
		    || (g->unit[selected].piece >= 10 && mk_carrier(u->piece) && u->transport != selected))
			selected = i;
	}
	return selected;
}

unsigned
mk_inspect_slot(const struct mk_game *g, unsigned x, unsigned y)
{
	unsigned first = 0, carrier = 0;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i];
		if (!u->strength || u->x != x || u->y != y)
			continue;
		if (u->piece < 10)
			return i;
		if (!first)
			first = i;
		if (!carrier && mk_carrier(u->piece))
			carrier = i;
	}
	return carrier ? carrier : first;
}

unsigned
mk_free_slot(const struct mk_game *g)
{
	for (unsigned i = 1; i < 1024; ++i)
		if (!g->unit[i].strength)
			return i;
	return 0;
}

unsigned
mk_place_base(struct mk_game *g, const struct mk_session *s, const struct mk_map *m, unsigned x, unsigned y)
{
	struct mk_player *p = &g->player[g->slot];
	if (x >= m->width || y >= m->height || p->established || p->budget < 100)
		return 0;
	int terrain = mk_terrain_class(m->tiles[y * m->width + x]);
	if (terrain < 0 || terrain == 3 || terrain == 5 || (terrain >= 10 && terrain <= 13) || terrain == 17)
		return 0;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i];
		if (!u->strength)
			continue;
		int dx = abs((int)x - u->x), dy = abs((int)y - u->y);
		if ((dx < s->unit_distance && dy < s->unit_distance)
		    || (u->piece == 3 && dx < s->base_distance && dy < s->base_distance))
			return 0;
	}
	unsigned slot = mk_free_slot(g);
	if (slot) {
		g->unit[slot]  = (struct mk_unit) {.name = "Base",
		    .x                                  = (uint8_t)x,
		    .y                                  = (uint8_t)y,
		    .owner                              = (uint8_t)g->slot,
		    .piece                              = 3,
		    .strength                           = 8};
		p->established = 1;
		p->budget -= 100;
		if (slot > g->last)
			g->last = (uint16_t)slot;
	}
	return slot;
}

bool
mk_available(const struct mk_player *p, unsigned type)
{
	if (type < 19)
		/* The original first-turn capture buys row zero with zero Ground plans. */
		return type == 0 || type < p->plans[0];
	if (type < 25)
		return type <= p->plans[1];
	return type < 35 && type <= p->plans[2];
}

unsigned
mk_spawn(struct mk_game *g, const struct mk_unit *u, unsigned type, bool inherit_cargo)
{
	if (type >= 35)
		return 0;
	const struct mk_type *t    = &mk_types[type];
	unsigned              slot = mk_free_slot(g);
	if (!slot)
		return 0;
	struct mk_unit *bought  = &g->unit[slot];
	uint16_t        carrier = inherit_cargo ? bought->transport : 0;
	uint16_t        cargo   = inherit_cargo ? bought->special : 0;
	*bought                 = (struct mk_unit) {.x = u->x,
	    .y                         = u->y,
	    .strength                  = 8,
	    .owner                     = u->owner,
	    .piece                     = t->piece,
	    .air                       = t->air,
	    .ground                    = t->ground,
	    .defense                   = t->defense,
	    .range                     = t->range,
	    .speed                     = t->speed,
	    .transport                 = carrier,
	    .special                   = cargo};
	memcpy(bought->name, t->name, strlen(t->name) + 1);
	if (slot > g->last)
		g->last = (uint16_t)slot;
	return slot;
}

unsigned
mk_purchase(struct mk_game *g, unsigned shop, unsigned type)
{
	if (!shop || shop > g->last || type >= 35)
		return 0;
	const struct mk_unit *u = &g->unit[shop];
	if (!u->strength || u->owner != g->slot || (u->piece != 3 && !mk_city(u->piece)))
		return 0;
	bool              prototype = u->piece != 3 && !u->transport;
	struct mk_player *p         = &g->player[g->slot];
	if (prototype ? (u->range <= 50 || u->range - 50u != type) : !mk_available(p, type))
		return 0;
	if (p->budget < mk_types[type].price)
		return 0;
	unsigned slot = mk_spawn(g, u, type, prototype);
	if (slot)
		p->budget -= mk_types[type].price;
	return slot;
}

unsigned
mk_next_unit(const struct mk_game *g, unsigned previous)
{
	for (unsigned n = 0; n < 1023; ++n) {
		unsigned              i = (previous + n) % 1023 + 1;
		const struct mk_unit *u = &g->unit[i];
		if (u->owner == g->slot && u->strength && u->piece > 9 && !u->hold
		    && (u->spent < u->speed || (!u->speed && !u->spent)))
			return i;
	}
	return previous <= g->last && g->unit[previous].owner == g->slot ? previous : 0;
}

static unsigned
step_cost(unsigned piece, unsigned source, unsigned dest)
{
	int terrain = mk_terrain_class(dest);
	if (piece >= 40 && piece <= 45)
		return 1;
	if (piece >= 34 && piece <= 39) {
		if (terrain == 9)
			return 2;
		return terrain == 5 || terrain == 8 || terrain == 17;
	}
	if (terrain < 0 || terrain == 3 || terrain == 5 || terrain == 14 || terrain == 17
	    || (source >= 54 && source <= 57 && dest >= 54 && dest <= 57))
		return 0;
	if (terrain == 2 || terrain == 6 || terrain == 7)
		return 3;
	return terrain == 1 || terrain == 9 || terrain == 18 ? 2 : 1;
}

static void
move_passengers(struct mk_game *g, unsigned carrier, unsigned depth)
{
	struct mk_unit *u = &g->unit[carrier];
	for (unsigned i = 1; i <= g->last; ++i) {
		struct mk_unit *p = &g->unit[i];
		if (!p->strength || p->piece < 10 || p->transport != carrier || i == carrier)
			continue;
		p->x = u->x;
		p->y = u->y;
		if (depth > 1 && mk_carrier(p->piece))
			move_passengers(g, i, depth - 1);
	}
}

bool
mk_move(struct mk_game *g, const struct mk_map *m, unsigned slot, unsigned x, unsigned y)
{
	if (!slot || slot > g->last || x >= m->width || y >= m->height)
		return false;
	struct mk_unit *u = &g->unit[slot];
	if (!u->strength || u->owner != g->slot || u->piece < 10 || u->x >= m->width || u->y >= m->height
	    || (u->spent && u->spent >= u->speed) || (x == u->x && y == u->y) || abs((int)x - u->x) > 1
	    || abs((int)y - u->y) > 1)
		return false;
	unsigned dest      = mk_inspect_slot(g, x, y);
	bool     structure = dest && g->unit[dest].piece < 10;
	unsigned carrier   = 0;
	if (structure && g->unit[dest].owner != g->slot)
		return false;
	if (dest && !structure) {
		for (unsigned i = 1; i <= g->last; ++i) {
			struct mk_unit *candidate = &g->unit[i];
			if (i == slot || i == u->transport || candidate->x != x || candidate->y != y)
				continue;
			if (candidate->strength && candidate->owner != g->slot)
				return false;
			if (candidate->owner != g->slot || !mk_carrier(candidate->piece))
				continue;
			unsigned aboard = 0;
			for (unsigned j = 1; j <= g->last; ++j)
				if (g->unit[j].strength && g->unit[j].transport == i)
					++aboard;
			unsigned limit = candidate->piece == 14 ? 3 : candidate->piece == 39 ? 8 : 5;
			if (aboard >= limit || candidate->piece == u->piece)
				return false;
			carrier = i;
			break;
		}
	}
	unsigned from = mk_inspect_slot(g, u->x, u->y);
	if (!u->speed && !u->transport && !(from && g->unit[from].piece < 10) && !structure && !carrier)
		return false;
	unsigned cost =
	    carrier ? 1 : step_cost(u->piece, m->tiles[u->y * m->width + u->x], m->tiles[y * m->width + x]);
	if (!cost && structure && u->piece >= 34 && u->piece <= 39)
		cost = 1;
	if (!cost)
		return false;
	u->transport   = (uint16_t)carrier;
	u->x           = (uint8_t)x;
	u->y           = (uint8_t)y;
	unsigned spent = u->spent + cost;
	u->spent       = !u->speed ? 1 : spent > u->speed ? u->speed : (uint8_t)spent;
	if (mk_carrier(u->piece))
		move_passengers(g, slot, carrier ? 1 : 2);
	return true;
}

bool
mk_offer(struct mk_game *g, unsigned other, unsigned amount)
{
	if (other >= g->count || other == g->slot || amount > 999)
		return false;
	struct mk_player *a = &g->player[g->slot], *b = &g->player[other];
	if (b->status || a->diplomacy[other] == 2 || a->diplomacy[other] == 3 || a->budget < amount)
		return false;
	a->budget -= (uint16_t)amount;
	b->diplomacy[g->slot] = 2;
	if (amount > a->treaty[other])
		b->treaty[g->slot] = a->treaty[other] = (uint16_t)amount;
	return true;
}

bool
mk_answer_offer(struct mk_game *g, unsigned other, bool accept)
{
	if (other >= g->count || other == g->slot)
		return false;
	struct mk_player *a = &g->player[g->slot], *b = &g->player[other];
	if (a->diplomacy[other] != 2)
		return false;
	struct mk_player *payee = accept ? a : b;
	payee->budget += a->treaty[other];
	a->diplomacy[other] = b->diplomacy[g->slot] = accept ? 3 : 1;
	return true;
}

bool
mk_break_treaty(struct mk_game *g, unsigned other)
{
	if (other >= g->count || other == g->slot)
		return false;
	struct mk_player *a = &g->player[g->slot], *b = &g->player[other];
	unsigned          stake = a->treaty[other];
	if (a->diplomacy[other] != 3 || a->budget < stake * 2)
		return false;
	a->budget -= (uint16_t)(stake * 2);
	b->budget += (uint16_t)stake;
	a->diplomacy[other]   = 1;
	b->diplomacy[g->slot] = 4;
	return true;
}
