// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mk_world.h"

struct playback {
	FILE       *file;
	uint32_t    remaining;
	int         sender;
	const char *label;
};

static bool
transfer(struct playback *s, int sender, uint8_t *readbuf, const uint8_t *expected, size_t n)
{
	for (size_t i = 0; i < n; ++i) {
		if (!s->remaining) {
			s->sender = fgetc(s->file);
			uint8_t len[4];
			if (fread(len, 1, 4, s->file) != 4)
				return false;
			s->remaining =
			    (uint32_t)len[0] << 24 | (uint32_t)len[1] << 16 | (uint32_t)len[2] << 8 | len[3];
		}
		int b = fgetc(s->file);
		if (!s->remaining || sender != s->sender || b == EOF || (expected && expected[i] != b)) {
			fprintf(stderr, "%s: exchange offset %ld, expected %c %02x, got %c %02x\n", s->label,
			    ftell(s->file), s->sender, b, sender, expected ? expected[i] : 0);
			return false;
		}
		if (readbuf)
			readbuf[i] = (uint8_t)b;
		--s->remaining;
	}
	return true;
}

static bool
input(void *ctx, uint8_t *buf, size_t n)
{
	return transfer(ctx, 'D', buf, NULL, n);
}

static bool
output(void *ctx, const uint8_t *buf, size_t n)
{
	return transfer(ctx, 'C', NULL, buf, n);
}

#define CHECK(expr)                                                       \
	do {                                                              \
		if (!(expr)) {                                            \
			fprintf(stderr, "Failed at line %d\n", __LINE__); \
			return 1;                                         \
		}                                                         \
	} while (0)

static int
first(struct playback *source, bool uncertain)
{
	static struct mk_game      game;
	static struct mk_catalogue maps;
	static struct mk_map       map;
	struct mk_session          session;
	struct mk_summary          info;
	struct mk_lobby            lobby;
	struct mk_wire             wire = {source, input, output};
	FILE                      *hall = tmpfile();
	CHECK(hall);
	uint8_t c;

	/* The original greeting was already on the wire when METAL.EXE answered. */
	do {
		CHECK(input(source, &c, 1));
	} while (c != 0xdb);
	CHECK(c == 0xdb && mk_handshake(&wire, &session) == MK_OK);
	CHECK(session.minutes == 90 && session.base_distance == 18);
	CHECK(mk_lobby(&wire, &lobby) && lobby.total == 0);
	CHECK(mk_catalogue(&wire, &maps) && maps.count == 26);
	CHECK(mk_catalogue(&wire, &maps) && memcmp(maps.entries[0], "ALDRICH.MAP", 11) == 0);
	CHECK(mk_create(&wire, (const uint8_t[12]) {"Ace"}, maps.entries[0], 10, (const uint8_t[9]) {0}));
	CHECK(mk_lobby(&wire, &lobby) && lobby.games[1][1] && lobby.games[2][1]);
	CHECK(mk_catalogue(&wire, &maps));
	CHECK(mk_text(&wire, '*', hall) && ftell(hall) > 0);
	fclose(hall);
	CHECK(mk_summary(&wire, 1, &info) == MK_OK && info.count == 1);
	CHECK(mk_summary(&wire, 1, &info) == MK_OK && info.count == 3);
	CHECK(mk_open(&wire, 1, &game) == MK_OK && game.player[0].budget == 300);
	CHECK(mk_battlefield(&wire, -1, &map) == MK_OK && map.width == 100 && map.height == 100);
	CHECK(game.last == 1 && game.unit[1].piece == 0);
	CHECK(mk_place_base(&game, &session, &map, 40, 32) == 1);
	CHECK(mk_purchase(&game, 1, 0) == 2);
	CHECK(mk_notify(&wire, 'H') && mk_notify(&wire, 'P'));
	if (uncertain) {
		CHECK(mk_save(&wire, &game) == MK_SAVE_UNCONFIRMED);
		return 0;
	}
	CHECK(mk_save(&wire, &game) == MK_OK);
	CHECK(mk_lobby(&wire, &lobby) && lobby.games[0][1] && lobby.games[2][1]);
	CHECK(mk_quit(&wire));
	CHECK(input(source, &c, 1) && c == 27);
	return 0;
}

static bool
yes(void *ctx, const char *question)
{
	(void)ctx;
	(void)question;
	return true;
}

static bool
no(void *ctx, const char *question)
{
	(void)ctx;
	(void)question;
	return false;
}

/* Playback inputs describe player decisions. Expected bytes in both directions
 * still come from the independently recorded DOS session. */
static int
moves(struct mk_wire *w, struct mk_game *g, struct mk_map *m, const char *commands)
{
	struct mk_battle battle = {.wire = w, .confirm = yes};
	unsigned         slot = 2, visit = 0;
	char             script[160];
	CHECK(strlen(commands) < sizeof(script));
	strcpy(script, commands);
	for (char *cmd = strtok(script, " "); cmd; cmd = strtok(NULL, " ")) {
		struct mk_unit *u = &g->unit[slot];
		if (!strncmp(cmd, "select", 6)) {
			slot = (unsigned)atoi(cmd + 6);
			CHECK(slot && slot <= g->last && mk_notify(w, 'P'));
			g->unit[slot].hold = 0;
		}
		else if (!strncmp(cmd, "seed", 4))
			battle.random_state = (uint32_t)strtoul(cmd + 4, NULL, 10);
		else if (!strcmp(cmd, "decline"))
			battle.confirm = no;
		else if (!strcmp(cmd, "inspect")) {
			CHECK(battle.inspect && mk_notify(w, 'V'));
			g->unit[battle.inspect].special = (uint16_t)mk_farm_count(&g->unit[battle.inspect], m);
		}
		else if (!strcmp(cmd, "load5") || !strcmp(cmd, "unload5"))
			CHECK(mk_freight(g, visit, slot, !strcmp(cmd, "load5")));
		else if (!strcmp(cmd, "hold"))
			u->hold = 1;
		else if (!strcmp(cmd, "sell"))
			mk_disband(g, slot);
		else if (!strcmp(cmd, "factory")) {
			const struct mk_site_type *site = mk_site(g->unit[visit].piece);
			CHECK(site && !g->unit[visit].air && g->player[g->slot].budget >= site->price);
			g->unit[visit].air = 1;
			g->player[g->slot].budget -= site->price;
		}
		else if (!strcmp(cmd, "visit-city") || !strcmp(cmd, "city-sale")) {
			CHECK(visit && mk_city(g->unit[visit].piece) && mk_notify(w, 'V'));
			g->unit[visit].special = (uint16_t)mk_farm_count(&g->unit[visit], m);
			if (!strcmp(cmd, "city-sale"))
				mk_sell_freight(g, visit);
		}
		else if (!strcmp(cmd, "load") || !strcmp(cmd, "unload")) {
			CHECK(visit && mk_site(g->unit[visit].piece));
			while (mk_freight(g, visit, slot, !strcmp(cmd, "load"))) {
			}
		}
		else if (!strncmp(cmd, "fire", 4)) {
			unsigned x = u->x + (unsigned)atoi(cmd + 4);
			CHECK(mk_attack(&battle, g, m, slot, mk_inspect_slot(g, x, u->y), x, u->y, false));
		}
		else {
			int dx = 0, dy = 0;
			if (!strcmp(cmd, "east"))
				dx = 1;
			else if (!strcmp(cmd, "north"))
				dy = -1;
			else if (!strcmp(cmd, "northwest"))
				dx = dy = -1;
			else if (!strcmp(cmd, "southeast"))
				dx = dy = 1;
			else
				CHECK(false);
			unsigned x = (unsigned)((int)u->x + dx), y = (unsigned)((int)u->y + dy);
			unsigned enemy = mk_enemy_at_step(g, slot, x, y);
			if (enemy) {
				CHECK(mk_attack(&battle, g, m, slot, enemy, x, y, true));
				visit = battle.freight;
			}
			else
				CHECK(mk_travel(&battle, g, m, slot, x, y, &visit));
		}
	}
	return 0;
}

static int
turn(struct playback *source, const char *action)
{
	static struct mk_game g;
	static struct mk_map  m;
	struct mk_wire        w = {source, input, output};
	if (!strcmp(action, "map") || !strcmp(action, "map-bad")) {
		enum mk_result result = mk_battlefield(&w, -1, &m);
		if (!strcmp(action, "map-bad"))
			CHECK(result != MK_OK);
		else {
			CHECK(result == MK_OK && m.width == 100 && m.height == 100);
			CHECK(!memcmp(m.description, "Boundary test", 13));
		}
		CHECK(!source->remaining && fgetc(source->file) == EOF);
		return 0;
	}
	CHECK(mk_open(&w, 1, &g) == MK_OK);
	if (!strcmp(action, "readback")) {
		CHECK(g.last == 36 && g.slot == 1 && g.player[2].budget == 222);
		CHECK(!strcmp((char *)g.unit[36].name, "Scout") && g.unit[36].owner == 2);
		CHECK(!source->remaining && fgetc(source->file) == EOF);
		return 0;
	}
	CHECK(mk_battlefield(&w, -1, &m) == MK_OK);
	if (g.mail) {
		FILE *msg = tmpfile();
		CHECK(msg && mk_text(&w, 'N', msg));
		fclose(msg);
	}
	mk_start_day(&g, &m);
	if (!strncmp(action, "moves ", 6))
		CHECK(!moves(&w, &g, &m, action + 6));
	else if (!strcmp(action, "accept") || !strcmp(action, "decline"))
		CHECK(mk_answer_offer(&g, 1, !strcmp(action, "accept")));
	else if (!strcmp(action, "break") || !strcmp(action, "poor"))
		CHECK(mk_break_treaty(&g, 1) == !strcmp(action, "break"));
	else if (*action >= '0' && *action <= '9')
		CHECK(mk_offer(&g, 1, (unsigned)atoi(action)));
	else if (!strcmp(action, "forecast")) {
		CHECK(mk_starving_city(&g, 0) == 5 && mk_starving_city(&g, 5) == 7);
		int total = 0;
		for (unsigned i = 1; i <= g.last; ++i)
			if (mk_city(g.unit[i].piece) && g.unit[i].owner == g.slot)
				total += mk_city_forecast(&g.unit[i]).income;
		CHECK(total == -1 && mk_starving_city(&g, 0) == 4);
		CHECK(mk_starving_city(&g, 5) == 6);
	}
	else if (!strcmp(action, "no-starvation")) {
		CHECK(mk_starving_city(&g, 0) == 0);
	}
	else if (!strcmp(action, "statistics")) {
		struct mk_statistics stats[10];
		mk_statistics(&g, stats);
		const int population[] = {1100, 6500, 0}, units[] = {4, 2, 1};
		const int production[] = {5, 30, 30}, destroyed[] = {23, 30, 1}, lost[] = {18, 2, 12};
		for (unsigned i = 0; i < 3; ++i) {
			CHECK(stats[i].population == population[i] && stats[i].units == units[i]);
			CHECK(stats[i].production == production[i] && stats[i].destroyed == destroyed[i]);
			CHECK(stats[i].lost == lost[i]);
		}
	}
	else if (!strcmp(action, "road")) {
		CHECK(mk_notify(&w, 'P'));
		CHECK(mk_build_road(&w, &g, &m, 2));
	}
	else if (!strcmp(action, "skip")) {
		CHECK(mk_next_unit(&g, 0) == 0);
	}
	else if (!strcmp(action, "east") || !strcmp(action, "claim") || !strncmp(action, "shop", 4)) {
		struct mk_battle battle = {.wire = &w};
		unsigned         visit;
		CHECK(mk_notify(&w, 'P'));
		CHECK(mk_travel(&battle, &g, &m, 2, 41, 32, &visit));
		if (!strcmp(action, "claim")) {
			CHECK(visit && mk_site(g.unit[visit].piece));
			CHECK(mk_notify(&w, 'P'));
		}
		if (!strncmp(action, "shop", 4)) {
			CHECK(visit && mk_city(g.unit[visit].piece));
			CHECK(mk_notify(&w, 'V'));
			g.unit[visit].special = (uint16_t)mk_farm_count(&g.unit[visit], &m);
			CHECK(mk_notify(&w, 'H'));
			unsigned bought = mk_purchase(&g, visit, (unsigned)atoi(action + 4));
			if (bought)
				CHECK(mk_notify(&w, 'P'));
		}
	}
	else if (strcmp(action, "day")) {
		CHECK(mk_notify(&w, 'P'));
		struct mk_battle battle = {.wire = &w,
		    .confirm                     = yes,
		    .random_state                = !strcmp(action, "contact") ? 3000u : 1u};
		bool             step   = strcmp(action, "ranged") != 0;
		unsigned         target = step ? mk_enemy_at_step(&g, 2, 41, 32) : mk_inspect_slot(&g, 41, 32);
		CHECK(mk_attack(&battle, &g, &m, 2, target, 41, 32, step));
	}
	CHECK(mk_save(&w, &g) == MK_OK);
	CHECK(!source->remaining && fgetc(source->file) == EOF);
	return 0;
}

int
main(int argc, char **argv)
{
	if (argc != 4)
		return 1;
	struct playback source = {.file = fopen(argv[2], "rb"), .label = argv[3]};
	CHECK(source.file);
	int result =
	    !strncmp(argv[1], "first", 5) ? first(&source, !strcmp(argv[1], "first-cut")) : turn(&source, argv[1]);
	fclose(source.file);
	return result;
}
