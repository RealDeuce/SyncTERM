/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_GAME_H
#define ST_PIT_GAME_H
#include <setjmp.h>

#include "io_error.h"
#include "pit_client.h"

struct battle;

struct game {
	struct battle         *battle;
	const struct pit_host *host;
	struct pit_screen      screen;
	struct pit_record      record;
	/* One synchronous protocol stack owns the session. All its storage is
	 * here, so a carrier loss at any nested prompt can unwind directly. */
	jmp_buf            exit;
	int                result;
	struct pit_screen *saved_dialog, *saved_page;
	bool               chat, duel, editor_framed, sysop_chat;
	unsigned           node, channels, chat_line;
	int                log_count;
	bool               mouse, multiline, suspended, in_arena;
	uint8_t            player[293], header[27], equipment[3][48], classes[180], item_map[24], options[4];
	uint8_t            magic_classes[6][17];
	char               currency[64], abbreviation[32];
	uint32_t           cash, bank, seconds, starting_cash;
	uint64_t           clock_start;
	bool               clock_started;
	char               link_status[32];
	int                displayed_minutes;

	struct pit_catalog {
		bool                 loaded;
		uint8_t              ids[7];
		struct pit_shop_item items[7];
	} weapons[3];

	bool     projectile_catalog, drinks_loaded, assassins_loaded;
	uint8_t  projectiles[39], projectile_codes[3], drinks[52];
	uint32_t projectile_prices[3], drink_prices[4], assassin_prices[4];
};

int            pit_milliseconds(struct game *, uint64_t *);
void           pit_edit_number(struct game *, int x, int y, char *, size_t, unsigned background, bool hide_pointer);
void           pit_edit_text(struct game *, int x, int y, char *, size_t, unsigned colour, unsigned background,
                   bool hide_pointer);
void           pit_leave(struct game *, int);
void           pit_check(struct game *, int);
const uint8_t *pit_read(struct game *, size_t);
unsigned       pit_number(struct game *, size_t);
void           pit_string(struct game *, char *, size_t);
void           pit_draw_scene(struct game *, unsigned);
void           pit_present_dialog(struct game *);
void           pit_closing_status(struct game *, const char *);
void           pit_goodbye(struct game *);
void           pit_arena_closing(struct game *);
void           pit_immortal_promotion(struct game *);
void           pit_sound(struct game *, unsigned, bool wait);
void           pit_label(struct game *, int, int, const char *);
int            pit_input(struct game *, const char *, bool);
void           pit_equipment(struct game *);

enum {
	PIT_CHALLENGE = 257,
	PIT_DUEL_READY,
	PIT_CHALLENGE_STATUS
};

int     pit_event_input(struct game *, const char *allowed, int event);
uint8_t pit_read_byte(struct game *);
void    pit_chat(struct game *);
void    pit_page_check(struct game *);
void    pit_message_event(struct game *, unsigned);
void    pit_duel(struct game *, bool);
void    pit_options(struct game *);
void    pit_arena_menu(struct game *);
bool    pit_arena(struct game *, bool resume);
void    pit_ammo_text(const struct game *, char *, size_t);
void    pit_hero(struct game *, int x, int y, bool healthy);
void    pit_village_screen(struct game *, unsigned scene);
void    pit_village_events(struct game *);
void    pit_tavern(struct game *);
void    pit_rankings(struct game *);
void    pit_bank(struct game *, bool);
void    pit_healer(struct game *, bool alternate);
void    pit_weapons(struct game *);
void    pit_magic_shop(struct game *);
void    pit_log(struct game *);
void    pit_gambling(struct game *);
#endif
