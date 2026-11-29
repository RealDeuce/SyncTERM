// SPDX-License-Identifier: BSD-2-Clause
#ifndef ST_MK_WIRE_H
#define ST_MK_WIRE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum mk_result {
	MK_OK,
	MK_IO_ERROR,
	MK_INVALID,
	MK_REVISION,
	MK_BUSY,
	MK_MISSING,
	MK_SAVE_UNCONFIRMED
};

struct mk_wire {
	void *ctx;
	/* Transfer exactly n bytes. A failure ends the binary exchange. */
	bool (*read)(void *ctx, uint8_t *data, size_t n);
	bool (*write)(void *ctx, const uint8_t *data, size_t n);
};

struct mk_session {
	uint8_t  caller[27];
	uint16_t minutes;
	uint8_t  member, caller_limit, game_limit, unit_distance, base_distance;
};

struct mk_lobby {
	bool    games[4][256];
	uint8_t total;
};

struct mk_catalogue {
	uint8_t count;
	uint8_t entries[255][68];
};

struct mk_summary {
	uint16_t count;
	uint8_t  stamp[4], map[13], seats, password[9], names[10][13], slot;
};

struct mk_player {
	uint8_t  name[13], diplomacy[10];
	uint16_t treaty[10]; /* The door stores the low byte of each in-turn stake. */
	uint16_t budget, enemy_losses, own_losses, last_day;
	uint8_t  established, radar, status, plans[3], queued[3], truck_capacity;
};

struct mk_unit {
	uint8_t  name[14];
	uint16_t air, ground, transport, special;
	uint8_t  x, y, defense, range, strength, owner, piece, experience, speed, hold, spent;
};

struct mk_game {
	uint16_t         count, slot, day, next_city, last;
	uint8_t          stamp[4], mail;
	int16_t          score;
	struct mk_player player[10];
	struct mk_unit   unit[1024]; /* Slot zero is reserved. Keep holes when saving. */
};

struct mk_map {
	uint8_t width, height, description[46];
	uint8_t tiles[255 * 255];
};

enum mk_result mk_handshake(struct mk_wire *, struct mk_session *);
bool           mk_lobby(struct mk_wire *, struct mk_lobby *);
bool           mk_catalogue(struct mk_wire *, struct mk_catalogue *);
bool           mk_create(struct mk_wire *, const uint8_t name[12], const uint8_t map[12], uint8_t seats,
    const uint8_t password[9]);
enum mk_result mk_summary(struct mk_wire *, uint8_t game, struct mk_summary *);
bool           mk_join(struct mk_wire *, uint8_t game, const uint8_t name[12]);
enum mk_result mk_open(struct mk_wire *, uint8_t game, struct mk_game *);
enum mk_result mk_battlefield(struct mk_wire *, int catalogue_index, struct mk_map *);
bool           mk_text(struct mk_wire *, uint8_t command, FILE *dest);
bool           mk_mail(struct mk_wire *, uint8_t recipient, const uint8_t *text, size_t length);
bool           mk_notify(struct mk_wire *, uint8_t command);
bool           mk_buy_radar(struct mk_wire *);
bool           mk_change_tile(struct mk_wire *, uint8_t x, uint8_t y, uint8_t tile);
enum mk_result mk_save(struct mk_wire *, const struct mk_game *);
bool           mk_quit(struct mk_wire *);

#endif
