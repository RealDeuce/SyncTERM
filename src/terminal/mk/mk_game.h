// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_GAME_H
#define ST_MK_GAME_H
#include "mk_wire.h"

struct mk_type {
	const char *name;
	uint8_t     piece, ground, air, defense, range, speed;
	uint16_t    price;
};
extern const struct mk_type mk_types[35];

bool mk_offer(struct mk_game *, unsigned other, unsigned amount);
bool mk_answer_offer(struct mk_game *, unsigned other, bool accept);
bool mk_break_treaty(struct mk_game *, unsigned other);

int         mk_terrain_class(unsigned tile);
const char *mk_terrain_name(unsigned tile);
bool        mk_city(unsigned piece);
bool        mk_carrier(unsigned piece);
bool        mk_visible(const struct mk_game *, const struct mk_unit *);
unsigned    mk_display_slot(const struct mk_game *, unsigned x, unsigned y);
unsigned    mk_inspect_slot(const struct mk_game *, unsigned x, unsigned y);
unsigned    mk_free_slot(const struct mk_game *);
unsigned mk_place_base(struct mk_game *, const struct mk_session *, const struct mk_map *, unsigned x, unsigned y);
bool     mk_available(const struct mk_player *, unsigned purchase);
unsigned mk_spawn(struct mk_game *, const struct mk_unit *at, unsigned type, bool inherit_cargo);

enum mk_city_condition {
	MK_CITY_GROWING,
	MK_CITY_COLLAPSES,
	MK_CITY_STARVES,
	MK_CITY_REVOLTS
};

struct mk_forecast {
	int                    population, food, income;
	enum mk_city_condition condition;
};

struct mk_statistics {
	int cities, population, growth, units, production, destroyed, lost;
};

enum mk_branch {
	MK_GROUND,
	MK_NAVY,
	MK_AIR
};

unsigned           mk_research_price(const struct mk_player *, enum mk_branch);
bool               mk_order_research(struct mk_game *, unsigned city, enum mk_branch);
struct mk_forecast mk_city_forecast(struct mk_unit *);
unsigned           mk_starving_city(const struct mk_game *, unsigned previous);
void               mk_statistics(const struct mk_game *, struct mk_statistics players[10]);
void               mk_start_day(struct mk_game *, const struct mk_map *);
unsigned           mk_purchase(struct mk_game *, unsigned shop, unsigned purchase);
bool               mk_move(struct mk_game *, const struct mk_map *, unsigned slot, unsigned x, unsigned y);
unsigned           mk_next_unit(const struct mk_game *, unsigned previous);

#endif
