// SPDX-License-Identifier: BSD-2-Clause
#include <string.h>

#include "mk_game.h"

/* The DOS client takes the low word before signed division. */
static int
signed_word(int64_t value)
{
	uint16_t w = (uint16_t)value;
	return (int)(w ^ 32768u) - 32768;
}

static int
projected(int population, int growth)
{
	return signed_word(population + signed_word(population * growth) / 100);
}

unsigned
mk_research_price(const struct mk_player *p, enum mk_branch branch)
{
	/* The wire record stores the queues in reverse order from the plans. */
	unsigned ground = p->plans[0] + p->queued[2];
	unsigned navy   = p->plans[1] + p->queued[1];
	unsigned air    = p->plans[2] + p->queued[0];
	switch (branch) {
		case MK_GROUND:
			return ground < 19 ? 3u * mk_types[ground].price - 40 : 0;
		case MK_NAVY:
			return navy < 24 ? 3u * mk_types[navy + 1].price - 80 : 0;
		case MK_AIR:
			if (air >= 32 || ground < 13 || (air == 31 && ground >= 19 && navy >= 24))
				return 0;
			return 4u * mk_types[air + 1].price - 80;
	}
	return 0;
}

bool
mk_order_research(struct mk_game *game, unsigned slot, enum mk_branch branch)
{
	if (!slot || slot > game->last)
		return false;
	struct mk_player *p    = &game->player[game->slot];
	struct mk_unit   *city = &game->unit[slot];
	unsigned          cost = mk_research_price(p, branch);
	if (!cost || p->budget < cost || city->range || !city->strength || city->owner != game->slot
	    || !mk_city(city->piece))
		return false;
	p->budget -= (uint16_t)cost;
	uint8_t *queue = &p->queued[2 - branch];
	city->range    = (uint8_t)(p->plans[branch] + ++*queue);
	/* Ordering forecasts metropolitan growth even at zero tax. */
	if (projected(signed_word(city->ground), 13 - signed_word(city->air) / 4) >= 500)
		++*queue;
	return true;
}

static int
city_growth(int tax)
{
	return tax ? 13 - tax / 4 : 20;
}

static int
food_remaining(const struct mk_unit *u, int pop, int growth)
{
	static const int harvest[] = {0, 2, 3, 5, 8, 12, 17, 23, 30};
	return ((int)(u->experience ^ 128u) - 128) + (u->special <= 8 ? harvest[u->special] : 0)
	       - projected(pop, growth) / 100;
}

static int
tax_income(const struct mk_unit *u, int pop, int tax)
{
	int income = signed_word(pop / 10 * tax) / 100;
	if (u->speed) {
		int interest = 3 * (pop / 100);
		income += interest > 20 ? 20 : interest;
	}
	return income;
}

struct mk_forecast
mk_city_forecast(struct mk_unit *u)
{
	struct mk_forecast f   = {0};
	int                tax = signed_word(u->air), pop = signed_word(u->ground), growth = city_growth(tax);
	f.food = food_remaining(u, pop, growth);
	if (f.food < 0) {
		u->experience = 0;
		growth        = -10;
	}
	f.population = projected(pop, growth);
	if (f.population > 3000)
		f.population = 3000;
	f.income = tax_income(u, f.population, tax);
	if (f.population < 90) {
		f.condition = MK_CITY_COLLAPSES;
		f.income    = -10;
	}
	else if (f.food < 0) {
		f.condition = MK_CITY_STARVES;
		f.income    = -(f.population / 100);
	}
	else if (u->hold && tax > 60) {
		f.condition = MK_CITY_REVOLTS;
		f.income    = 0;
	}
	return f;
}

unsigned
mk_starving_city(const struct mk_game *g, unsigned previous)
{
	for (unsigned n = 0; n < g->last; ++n) {
		unsigned              i = 1 + (previous + n) % g->last;
		const struct mk_unit *u = &g->unit[i];
		if (u->owner == g->slot && mk_city(u->piece) && u->strength
		    && (u->experience == 0 || u->experience >= 128))
			return i;
	}
	return previous <= g->last && g->unit[previous].owner == g->slot ? previous : 0;
}

void
mk_statistics(const struct mk_game *g, struct mk_statistics players[10])
{
	memset(players, 0, 10 * sizeof(*players));
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i];
		if (!u->strength || u->owner >= g->count)
			continue;
		struct mk_statistics *p = &players[u->owner];
		if (mk_city(u->piece)) {
			++p->cities;
			p->population += signed_word(u->ground * 10);
			p->growth += signed_word((signed_word(u->ground) / 10) * (13 - signed_word(u->air) / 4));
		}
		else if (u->piece > 9)
			++p->units;
		else {
			static const int output[10] = {10, 0, 5, 0, 0, 0, 0, 10, 15, 0};
			p->production += output[u->piece] * (u->air ? 2 : 1);
		}
	}
	for (unsigned i = 0; i < g->count; ++i) {
		struct mk_statistics *p = &players[i];
		p->growth               = p->population ? (int)((int64_t)p->growth * 1000 / p->population) : 0;
		p->destroyed            = signed_word(g->player[i].enemy_losses);
		p->lost                 = signed_word(g->player[i].own_losses);
	}
}

static int
city_income(struct mk_unit *u, const struct mk_map *map, int *total_population)
{
	int tax = signed_word(u->air), pop = signed_word(u->ground), growth = city_growth(tax);
	int food = food_remaining(u, pop, growth);
	food     = (int)(((uint8_t)food) ^ 128u) - 128;
	if (food > 99 || food < -99)
		food = 99;
	bool starving = food < 0;
	u->experience = starving ? 0 : (uint8_t)food;
	if (starving)
		growth = -10;
	if (*total_population < 1000 || growth < 0) {
		pop               = projected(pop, growth);
		*total_population = signed_word(*total_population + projected(pop, growth));
		if (pop > 3000)
			pop = 3000;
		u->ground = (uint16_t)pop;
	}
	int income = tax_income(u, pop, tax);
	if (starving)
		income = -(pop / 100);
	if (pop < 90) {
		u->strength = 0;
		income      = -10;
	}
	if (u->hold && tax > 60)
		income = 0;
	u->hold = tax > 60;
	if (pop > 500)
		u->piece = 9;
	else if (u->x < map->width && u->y < map->height) {
		switch (map->tiles[u->y * map->width + u->x]) {
			case 82:
				u->piece = 4;
				break;
			case 91:
				u->piece = 1;
				break;
			case 109:
				u->piece = 6;
				break;
			case 112:
				u->piece = 5;
				break;
		}
	}
	return income;
}

static unsigned
advance_plan(uint8_t *plans, unsigned cap, unsigned type, unsigned last_type)
{
	if (*plans + 1u >= cap) {
		*plans = (uint8_t)cap;
		return last_type;
	}
	++*plans;
	return type;
}

static void
complete_project(struct mk_game *g, struct mk_unit *city)
{
	struct mk_player *p = &g->player[g->slot];
	unsigned          r = city->range, type;
	if (r < 2 || r > 34)
		return;
	if (r <= 19)
		type = advance_plan(p->plans, 19, r - 1, 18);
	else if (r <= 26)
		type = advance_plan(p->plans + 1, 26, r, 26);
	else
		type = advance_plan(p->plans + 2, 34, r, 34);
	city->range = (uint8_t)(type + 50);
	mk_spawn(g, city, type, false);
	if (city->piece == 9) {
		/* Navy metropolises produce the same prototype a second time. */
		if (type >= 1 && type <= 18)
			type = advance_plan(p->plans, 19, type + 1, 18);
		else if (type >= 27 && type <= 33)
			type = advance_plan(p->plans + 2, 34, type + 1, 34);
		mk_spawn(g, city, type, false);
	}
}

void
mk_start_day(struct mk_game *g, const struct mk_map *map)
{
	struct mk_player *p = &g->player[g->slot];
	if (p->status == 2) {
		p->status = 1;
		g->score -= 3;
		return;
	}
	int elapsed = signed_word(g->day) - signed_word(p->last_day);
	if (p->status || elapsed <= 0)
		return;
	int      total_population = 0, income = 0;
	unsigned cities = 0;
	for (unsigned i = 1; i <= g->last; ++i) {
		struct mk_unit *u = &g->unit[i];
		if (u->owner != g->slot || !u->strength)
			continue;
		if (mk_city(u->piece)) {
			income += city_income(u, map, &total_population);
			++cities;
		}
		else if (u->piece == 0 || u->piece == 2 || u->piece == 7 || u->piece == 8)
			u->ground += (uint16_t)(elapsed * (u->air ? 10 : 5));
		u->spent = 0;
	}
	if (!p->established)
		income = 30;
	else if (!income && cities % 13 == 0)
		income = 5;
	int balance = signed_word(p->budget + (int64_t)income * elapsed);
	p->budget   = (uint16_t)(balance > 25000 ? 25000 : balance);
	p->last_day = g->day;
	memset(p->queued, 0, sizeof(p->queued));
	for (unsigned i = 1; i <= g->last; ++i) {
		struct mk_unit *u = &g->unit[i];
		if (u->owner == g->slot && mk_city(u->piece) && u->strength)
			complete_project(g, u);
	}
	for (unsigned i = 0; i < g->count; ++i) {
		if (p->diplomacy[i] == 4) {
			p->diplomacy[i]                 = 1;
			g->player[i].diplomacy[g->slot] = 1;
		}
	}
}
