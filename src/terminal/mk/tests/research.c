// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>

#include "mk_game.h"

#define CHECK(expr)                                                                      \
	do {                                                                             \
		if (!(expr)) {                                                           \
			fprintf(stderr, "Research check failed on line %d\n", __LINE__); \
			return 1;                                                        \
		}                                                                        \
	} while (0)

int
main(void)
{
	static struct mk_game g;
	g.count                = 1;
	g.last                 = 3;
	struct mk_player *p    = &g.player[0];
	struct mk_unit   *city = &g.unit[1];
	*city                  = (struct mk_unit) {.piece = 4, .strength = 8, .ground = 442};
	g.unit[2]              = *city;
	g.unit[3]              = *city;
	*p                     = (struct mk_player) {
	    .budget = 79,
	    .plans  = {6, 20, 25}
        };
	CHECK(mk_research_price(p, MK_GROUND) == 80);
	CHECK(!mk_order_research(&g, 1, MK_GROUND) && !city->range && p->budget == 79);
	p->budget = 80;
	CHECK(mk_order_research(&g, 1, MK_GROUND));
	/* At zero tax, 442 + trunc(442*13/100) = 499, leaving one queued. */
	CHECK(p->budget == 0 && p->queued[2] == 1 && city->range == 7);
	CHECK(mk_research_price(p, MK_GROUND) == 89);
	p->budget = 1000;
	CHECK(!mk_order_research(&g, 1, MK_NAVY) && p->budget == 1000);
	CHECK(mk_research_price(p, MK_NAVY) == 115);
	g.unit[2].ground = 443;
	CHECK(mk_order_research(&g, 2, MK_NAVY));
	CHECK(p->budget == 885 && p->queued[1] == 2 && g.unit[2].range == 21);
	CHECK(mk_research_price(p, MK_NAVY) == 256);
	CHECK(!mk_order_research(&g, 3, MK_AIR));
	p->plans[0] = 12; /* First order's queue takes effective Ground to 13. */
	CHECK(mk_research_price(p, MK_AIR) == 448);
	CHECK(mk_order_research(&g, 3, MK_AIR) && g.unit[3].range == 26);
	CHECK(p->budget == 437 && p->queued[0] == 1);

	*p = (struct mk_player) {
	    .budget = 1920,
	    .plans  = {19, 24, 31}
        };
	CHECK(!mk_research_price(p, MK_GROUND) && !mk_research_price(p, MK_NAVY));
	CHECK(!mk_research_price(p, MK_AIR));
	p->plans[1] = 23;
	CHECK(mk_research_price(p, MK_AIR) == 1920);
	*city = (struct mk_unit) {.piece = 9, .strength = 8, .ground = 550, .air = 50};
	CHECK(mk_order_research(&g, 1, MK_AIR) && city->range == 32);
	CHECK(!p->budget && p->queued[0] == 2 && !mk_research_price(p, MK_AIR));
	CHECK(p->plans[2] == 31 && !p->queued[1] && !p->queued[2]);
	return 0;
}
