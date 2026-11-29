// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_WORLD_H
#define ST_MK_WORLD_H
#include "mk_combat.h"

struct mk_site_type {
	const char *name;
	uint8_t     tile, piece, loaded_truck, price, sale;
};
const struct mk_site_type *mk_site(unsigned piece);
bool                       mk_freight(struct mk_game *, unsigned site, unsigned truck, bool load);
unsigned                   mk_sell_freight(struct mk_game *, unsigned city);
unsigned                   mk_farm_count(const struct mk_unit *, const struct mk_map *);
bool                       mk_build_farm(struct mk_wire *, struct mk_game *, struct mk_map *, unsigned city);
bool                       mk_build_road(struct mk_wire *, struct mk_game *, struct mk_map *, unsigned unit);
unsigned                   mk_sale_value(const struct mk_unit *);
void                       mk_disband(struct mk_game *, unsigned slot);
/* Returns false on a wire failure. A refused step leaves coordinates unchanged. */
bool mk_travel(struct mk_battle *, struct mk_game *, struct mk_map *, unsigned slot, unsigned x, unsigned y,
    const char *directory, unsigned *visit);
#endif
