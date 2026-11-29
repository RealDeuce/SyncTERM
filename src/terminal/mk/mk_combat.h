// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_COMBAT_H
#define ST_MK_COMBAT_H
#include "mk_game.h"

struct mk_battle {
	struct mk_wire *wire;
	uint32_t        random_state;
	bool            (*confirm)(void *, const char *);
	void           *ui;
	unsigned        inspect, freight;
};

int      mk_roll(uint32_t *state, int power);
unsigned mk_enemy_at_step(const struct mk_game *, unsigned slot, unsigned x, unsigned y);
bool     mk_attack(struct mk_battle *, struct mk_game *, struct mk_map *, unsigned attacker, unsigned target,
    unsigned x, unsigned y, bool stepping);
#endif
