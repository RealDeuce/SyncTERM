// SPDX-License-Identifier: BSD-2-Clause
#include <stdlib.h>
#include <string.h>

#include "mk_assets.h"
#include "mk_world.h"

static const struct mk_site_type sites[] = {
    {"Mine",      92,  2, 31, 40,  1},
    {"Woodmill",  93,  0, 30, 80,  2},
    {"Oil Well",  111, 7, 46, 80,  2},
    {"Gold Mine", 132, 8, 32, 120, 3}
};

const struct mk_site_type *
mk_site(unsigned piece)
{
	for (size_t i = 0; i < sizeof(sites) / sizeof(*sites); ++i)
		if (sites[i].piece == piece)
			return &sites[i];
	return NULL;
}

bool
mk_freight(struct mk_game *g, unsigned site, unsigned truck, bool load)
{
	if (!truck || truck > g->last || !site || site > g->last)
		return false;
	struct mk_unit            *s = &g->unit[site], *t = &g->unit[truck];
	const struct mk_site_type *kind = mk_site(s->piece);
	if (!kind || !s->strength || !t->strength || (t->piece != 29 && t->piece != kind->loaded_truck))
		return false;
	if (load) {
		unsigned cap = g->player[g->slot].truck_capacity * t->strength / 8;
		if (s->ground < 5 || t->special >= cap)
			return false;
		s->ground -= 5;
		t->special += 5;
	}
	else {
		if (t->special < 5)
			return false;
		t->special -= 5;
		s->ground += 5;
	}
	t->piece = t->special ? kind->loaded_truck : 29;
	return true;
}

unsigned
mk_sell_freight(struct mk_game *g, unsigned city)
{
	unsigned              amount = 0;
	const struct mk_unit *u      = &g->unit[city];
	for (unsigned i = 1; i <= g->last; ++i) {
		struct mk_unit *truck = &g->unit[i];
		if (truck->x != u->x || truck->y != u->y)
			continue;
		for (size_t j = 0; j < sizeof(sites) / sizeof(*sites); ++j)
			if (truck->piece == sites[j].loaded_truck) {
				amount += truck->special * sites[j].sale;
				truck->piece   = 29;
				truck->special = 0;
				break;
			}
	}
	g->player[g->slot].budget += (uint16_t)amount;
	return amount;
}

static const int around[8][2] = {
    {1,  0 },
    {1,  1 },
    {0,  1 },
    {-1, 1 },
    {-1, 0 },
    {-1, -1},
    {0,  -1},
    {1,  -1}
};

static bool
on_map(const struct mk_map *m, int x, int y)
{
	return x >= 0 && y >= 0 && x < m->width && y < m->height;
}

unsigned
mk_farm_count(const struct mk_unit *city, const struct mk_map *m)
{
	unsigned farms = 0;
	for (unsigned i = 0; i < 8; ++i) {
		int x = city->x + around[i][0], y = city->y + around[i][1];
		if (on_map(m, x, y) && mk_terrain_class(m->tiles[y * m->width + x]) == 15)
			++farms;
	}
	return farms;
}

static bool
set_tile(struct mk_wire *w, struct mk_map *m, unsigned x, unsigned y, uint8_t value)
{
	if (!mk_change_tile(w, (uint8_t)x, (uint8_t)y, value))
		return false;
	m->tiles[y * m->width + x] = value;
	return true;
}

bool
mk_build_farm(struct mk_wire *w, struct mk_game *g, struct mk_map *m, unsigned slot)
{
	struct mk_unit   *u     = &g->unit[slot];
	struct mk_player *p     = &g->player[g->slot];
	unsigned          price = 20 + 10u * u->special;
	if (u->special >= 8 || p->budget < price)
		return true;
	for (unsigned pass = 0; pass < 2; ++pass) {
		for (unsigned i = 0; i < 8; ++i) {
			int x = u->x + around[i][0], y = u->y + around[i][1];
			if (!on_map(m, x, y) || x >= 100 || y >= 100
			    || mk_inspect_slot(g, (unsigned)x, (unsigned)y))
				continue;
			int t = mk_terrain_class(m->tiles[y * m->width + x]);
			if (pass ? (t != 4 && t != 18) : (t != 1 && t != 2 && t != 6 && t != 7))
				continue;
			if (!set_tile(w, m, (unsigned)x, (unsigned)y, pass ? 125 : (uint8_t)(124 + t)))
				return false;
			p->budget -= (uint16_t)price;
			++u->special;
			return true;
		}
	}
	return true;
}

static const int cardinal[4][2] = {
    {0,  -1},
    {0,  1 },
    {-1, 0 },
    {1,  0 }
};

static bool
retile(struct mk_wire *w, struct mk_map *m, unsigned x, unsigned y)
{
	unsigned mask = 0;
	for (unsigned i = 0; i < 4; ++i) {
		int nx = (int)x + cardinal[i][0], ny = (int)y + cardinal[i][1];
		if (on_map(m, nx, ny)) {
			int t = mk_terrain_class(m->tiles[ny * m->width + nx]);
			if (t == 4 || t == 18)
				mask |= 1u << i;
		}
	}
	static const uint8_t plain[]  = {30, 35, 35, 35, 30, 31, 32, 39, 30, 34, 33, 40, 30, 37, 38, 36};
	static const uint8_t forest[] = {99, 98, 98, 98, 99, 97, 95, 103, 99, 96, 94, 104, 99, 101, 102, 100};
	uint8_t              id       = m->tiles[y * m->width + x];
	unsigned             path     = id == 77 || (id >= 133 && id <= 143)   ? 103
	                                : id == 63 || (id >= 144 && id <= 154) ? 114
	                                                                       : 0;
	bool                 trees    = id == 4 || id == 5 || (id >= 94 && id <= 104);
	uint8_t              east = (uint8_t)(30 + path), north = (uint8_t)(35 + path);
	if (trees) {
		east  = 99;
		north = 98;
	}
	else {
		if (id == 2 || id == 108)
			east = 108;
		else if (id == 3 || id == 107)
			east = 107;
		if (id == 14 || id == 106)
			north = 106;
		else if (id == 15 || id == 105)
			north = 105;
	}
	if (!(mask & 3) && !set_tile(w, m, x, y, east))
		return false;
	if (!(mask & 12) && !set_tile(w, m, x, y, north))
		return false;
	if ((mask & 3 && mask & 12) || !mask)
		return set_tile(w, m, x, y,
		    trees || (id >= 105 && id <= 108) ? forest[mask] : (uint8_t)(plain[mask] + path));
	return true;
}

bool
mk_build_road(struct mk_wire *w, struct mk_game *g, struct mk_map *m, unsigned slot)
{
	const struct mk_unit *u = &g->unit[slot];
	struct mk_player     *p = &g->player[g->slot];
	if (u->piece != 28 || !on_map(m, u->x, u->y) || p->budget < 2)
		return true;
	uint8_t id = m->tiles[u->y * m->width + u->x];
	int     t = mk_terrain_class(id), adjacent = id == 77 || id == 63 ? 18 : 4;
	if (adjacent == 4 && t != 1 && t != 2 && t != 15)
		return true;
	if (!retile(w, m, u->x, u->y))
		return false;
	for (unsigned i = 0; i < 4; ++i) {
		int x = u->x + cardinal[i][0], y = u->y + cardinal[i][1];
		if (on_map(m, x, y) && mk_terrain_class(m->tiles[y * m->width + x]) == adjacent
		    && !retile(w, m, (unsigned)x, (unsigned)y))
			return false;
	}
	p->budget -= 2;
	return true;
}

unsigned
mk_sale_value(const struct mk_unit *u)
{
	unsigned price = 0;
	for (unsigned i = 0; i < 35; ++i)
		if (u->piece == mk_types[i].piece)
			price = mk_types[i].price;
	if ((u->piece >= 30 && u->piece <= 32) || u->piece == 46)
		price = mk_types[29].price;
	return price / 2 * u->strength / 8;
}

void
mk_disband(struct mk_game *g, unsigned slot)
{
	struct mk_unit *u = &g->unit[slot];
	if (!u->strength || u->owner != g->slot || u->piece < 10)
		return;
	g->player[g->slot].budget += (uint16_t)mk_sale_value(u);
	u->strength = 0;
	if (mk_carrier(u->piece))
		for (unsigned i = 1; i <= g->last; ++i)
			if (g->unit[i].piece >= 10 && g->unit[i].transport == slot)
				g->unit[i].transport = 0;
}

static void
arrive(struct mk_unit *u, unsigned x, unsigned y, unsigned cost)
{
	u->x         = (uint8_t)x;
	u->y         = (uint8_t)y;
	u->transport = 0;
	u->spent += (uint8_t)cost;
}

bool
mk_travel(struct mk_battle *b, struct mk_game *g, struct mk_map *m, unsigned slot, unsigned x, unsigned y,
    const char *directory, unsigned *visit)
{
	struct mk_unit   *u = &g->unit[slot];
	struct mk_player *p = &g->player[g->slot];
	*visit              = 0;
	if (x >= m->width || y >= m->height || !u->strength || u->owner != g->slot
	    || (u->spent && u->spent >= u->speed) || abs((int)x - u->x) > 1 || abs((int)y - u->y) > 1
	    || (u->x == x && u->y == y))
		return true;
	unsigned dest = mk_inspect_slot(g, x, y);
	uint8_t  tile = m->tiles[y * m->width + x];
	if (dest) {
		struct mk_unit            *structure = &g->unit[dest];
		const struct mk_site_type *site      = mk_site(structure->piece);
		if (structure->owner == g->slot
		    && ((site && (u->piece == 29 || u->piece == site->loaded_truck))
			|| (mk_city(structure->piece) && u->piece >= 30 && u->piece <= 32))) {
			arrive(u, x, y, 1);
			*visit = dest;
			return true;
		}
	}
	else if (u->piece == 37 && mk_terrain_class(tile) == 17) {
		if (!set_tile(b->wire, m, x, y, 60))
			return false;
		int prize = 25 * (mk_roll(&b->random_state, 7) + 1);
		arrive(u, x, y, 1);
		if (prize == 25)
			u->strength = u->piece = 0;
		else if (prize == 50 && p->plans[1] < 26)
			++p->plans[1];
		else
			p->budget += (uint16_t)prize;
		return true;
	}
	else {
		const struct mk_site_type *site = NULL;
		if (u->piece == 28)
			for (size_t i = 0; i < sizeof(sites) / sizeof(*sites); ++i)
				if (sites[i].tile == tile)
					site = &sites[i];
		unsigned city = 0;
		if (u->piece == 10 || u->piece == 13 || u->piece == 17 || u->piece == 47)
			city = tile == 82 ? 4 : tile == 91 ? 1 : tile == 109 ? 6 : tile == 112 ? 5 : 0;
		if (city || site) {
			unsigned index = mk_free_slot(g);
			if (!index)
				return true;
			struct mk_unit *new = &g->unit[index];
			*new = (struct mk_unit) {.x = (uint8_t)x, .y = (uint8_t)y, .owner = u->owner};
			if (site) {
				new->piece    = site->piece;
				new->ground   = 5;
				new->strength = 1;
				memcpy(new->name, site->name, strlen(site->name) + 1);
			}
			else {
				new->piece      = (uint8_t)city;
				new->air        = 50;
				new->ground     = (uint16_t)(100 + mk_roll(&b->random_state, 30));
				new->strength   = 8;
				new->experience = 4;
				mk_city_name(directory, g->next_city, new->name);
				g->next_city = (uint16_t)((g->next_city + 1) % 478);
			}
			if (index > g->last)
				g->last = (uint16_t)index;
			arrive(u, x, y, 2);
			*visit = index;
			return true;
		}
	}
	mk_move(g, m, slot, x, y);
	return true;
}
