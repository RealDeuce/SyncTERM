/* Native single-line arena for The PIT! 4.17.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

struct tile {
	int row, column;
};

struct actor {
	unsigned    type;
	uint32_t    score_override;
	uint8_t     descriptor[139], ranged[5], modifiers[33];
	struct tile pos;
	int         initiative, hp, attacks;
	unsigned    pose, step, melee_sound;
	char        equipment[3][19];
};

struct battle {
	struct actor actors[20];
	unsigned     count, displayed_actor;
	struct tile  player, wall;
	int          initiative, attacks, hp, max_hp, best_health, best_level;
	int          pending_turn;
	unsigned     pose, step, confusion, paralysis;
	bool         fear, mercy, optional_closing_decision;

	struct {
		struct tile pos;
		unsigned    sprite;
	} fallen[20];

	char     message[96];
	unsigned message_colour;
	unsigned deaths;
	uint8_t  modifiers[33];
};

static struct tile
position(const uint8_t *p)
{
	return (struct tile) {p[0], p[1]};
}

static bool
same(struct tile a, struct tile b)
{
	return a.row == b.row && a.column == b.column;
}

static bool
passable(const struct battle *b, struct tile t)
{
	return same(t, b->wall) || (t.row > 3 && t.row < 12 && t.column > 44 && t.column < 75);
}

static int
occupant(const struct battle *b, struct tile t)
{
	for (unsigned i = 0; i < b->count; ++i)
		if (same(t, b->actors[i].pos))
			return (int)i;
	return -1;
}

static struct tile
advance(struct tile t, int dr, int dc)
{
	return (struct tile) {t.row + dr, t.column + dc};
}

static struct tile
direction(struct tile pos, int key)
{
	int digit = key >= '1' && key <= '9' ? key - '1' : '4' - '1';
	return advance(pos, 1 - digit / 3, digit % 3 - 1);
}

static int
sign(int n)
{
	return (n > 0) - (n < 0);
}

static void player_message(struct game *, struct battle *, const char *, unsigned);

static void
refresh(struct game *g, struct battle *b)
{
	const uint8_t *p = pit_read(g, 4 * b->count);
	for (unsigned i = 0; i < b->count; ++i) {
		struct actor *a = b->actors + i;
		a->initiative   = (int16_t)pit_word(p + 4 * i);
		a->hp           = (int16_t)pit_word(p + 4 * i + 2);
		a->attacks      = a->descriptor[0x1a];
	}
	b->initiative = (int16_t)pit_number(g, 2);
	b->attacks    = g->player[0x51];
	if (b->confusion) {
		player_message(g, b, "You are DIZZY...", 4);
		--b->confusion;
	}
}

static void
receive_combatants(struct game *g, struct battle *b, bool resume)
{
	b->count = resume ? pit_word(pit_read(g, 4)) : pit_number(g, 1);
	if (!b->count || b->count > 20)
		pit_leave(g, IO_ERROR_PROTOCOL);
	for (unsigned i = 0; i < b->count; ++i) {
		struct actor *a = b->actors + i;
		if (resume) {
			const uint8_t *p = pit_read(g, 7);
			a->type          = pit_word(p);
			/* PTERM 4.17 reads its initial facing and cell past the seven
			 * received bytes at 0x2bd03 and 0x2bd2f. The stock resume
			 * and visibility captures show cell 25 until the first move. */
			a->pose          = 25;
			a->pos           = (struct tile) {(int)pit_word(p + 2), (int)pit_word(p + 4)};
		}
		else {
			a->type = pit_number(g, 2);
			if (i && a->type == b->actors[i - 1].type) {
				*a = b->actors[i - 1];
				continue;
			}
		}
		memcpy(a->descriptor, pit_read(g, 139), 139);
		if (resume) {
			a->initiative = (int16_t)pit_number(g, 2);
			a->attacks    = (int16_t)pit_number(g, 2);
			a->hp         = (int16_t)pit_number(g, 2);
			pit_number(g, 4);
			a->score_override = pit_number(g, 4);
		}
		pit_string(g, a->equipment[0], sizeof(a->equipment[0]));
		a->melee_sound = pit_number(g, 1);
		pit_string(g, a->equipment[1], sizeof(a->equipment[1]));
		memcpy(a->ranged, pit_read(g, 5), 5);
		pit_string(g, a->equipment[2], sizeof(a->equipment[2]));
		memcpy(a->modifiers, pit_read(g, 33), 33);
	}
	b->mercy       = true;
	b->best_level  = pit_word(g->player + 0x4b);
	b->best_health = pit_word(g->player + 0x4d);
	if (resume) {
		unsigned dead = pit_number(g, 1);
		if (dead > 20 - b->count)
			pit_leave(g, IO_ERROR_PROTOCOL);
		for (unsigned i = 0; i < dead; ++i)
			pit_read(g, 2);
		const uint8_t *p = pit_read(g, 154);
		b->initiative    = (int16_t)pit_word(p + 4);
		b->attacks       = p[6];
		b->confusion     = p[7];
		b->fear          = p[0x94] != 0;
		b->best_health   = pit_word(p + 0x92);
		b->best_level    = pit_word(p + 0x90);
		b->pose          = 3u * (p[18] % 4u) + p[19] % 3u;
		b->step          = p[20] ? 2u + (p[19] != 0) : (p[19] != 0);
		memcpy(g->equipment[0], p + 0x15, 43);
		memcpy(g->equipment[1], p + 0x40, 48);
		memcpy(g->equipment[2], p + 0x70, 32);
	}
	memcpy(b->modifiers, pit_read(g, 33), 33);
	b->hp     = pit_word(g->player + 0x4f);
	b->max_hp = pit_word(g->player + 0x4d);
	if (g->duel) {
		if (b->count != 1)
			pit_leave(g, IO_ERROR_PROTOCOL);
		b->actors[0].hp = pit_word(b->actors[0].descriptor + 0x18);
	}
}

/* PTERM polls the BIOS clock at 0040:006c for both its 2.5 and 25 ms
 * delays. Either delay expires on the next 54.9254 ms tick. */
enum { PROJECTILE_FPS = 60 };

static unsigned
tick_ms(unsigned ticks)
{
	return (ticks * PIT_BIOS_TICK_US + 500) / 1000;
}

static unsigned
tick_frame(unsigned ticks)
{
	return (ticks * PIT_BIOS_TICK_US * PROJECTILE_FPS + 500000) / 1000000;
}

static uint64_t
next_bios_tick(struct game *g)
{
	uint64_t now;
	pit_check(g, pit_milliseconds(g, &now));
	unsigned phase_us = (unsigned)(now % PIT_BIOS_TICK_US) * 1000 % PIT_BIOS_TICK_US;
	return now + (PIT_BIOS_TICK_US - phase_us + 999) / 1000;
}

static bool
visible(const struct game *g, const struct battle *b, const struct actor *a)
{
	return !a || (!g->player[0x7d] && (!a->modifiers[12] || b->modifiers[13]));
}

struct patch {
	uint8_t pixels[10][20];
};

static bool
on_screen(int x, int y)
{
	return x >= 0 && x <= PIT_WIDTH - 20 && y >= 0 && y <= PIT_HEIGHT - 10;
}

static void
save_tile(struct game *g, unsigned page, int x, int y, struct patch *patch)
{
	for (int row = 0; row < 10; ++row)
		memcpy(patch->pixels[row], g->screen.pixels[page][y + row] + x, 20);
}

static void
restore_tile(struct game *g, const struct patch *patch, int x, int y)
{
	for (int row = 0; row < 10; ++row)
		memcpy(g->screen.pixels[1][y + row] + x, patch->pixels[row], 20);
}

static void
walk(struct game *g, struct battle *b, struct actor *a, struct tile to)
{
	static const unsigned faces[9] = {3, 3, 1, 0, 0, 1, 0, 2, 2};
	static const unsigned cells[4] = {0, 1, 0, 2};
	struct tile *pos = a ? &a->pos : &b->player;
	unsigned    *pose = a ? &a->pose : &b->pose, *step = a ? &a->step : &b->step;
	int          dr = sign(to.row - pos->row), dc = sign(to.column - pos->column);
	int          x = 20 * (pos->column - 44), y = 10 * (pos->row - 3);
	*pose = 3 * faces[(dr + 1) * 3 + dc + 1] + cells[*step % 4];
	++*step;
	*pos = to;

	/* Attacks animate on page 1 before the next full combat redraw. */
	if (visible(g, b, a)) {
		if (on_screen(x, y)) {
			struct patch floor;
			save_tile(g, 2, x, y, &floor);
			restore_tile(g, &floor, x, y);
		}
		pit_sprite(&g->screen, 20 * (to.column - 44), 10 * (to.row - 3),
		    pit_PITICN_NDF, a ? a->descriptor[0x87] : 67, *pose);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	}
}

static void
actor_animation(struct game *g, struct tile t, unsigned id, unsigned first, bool hit)
{
	int x = 20 * (t.column - 44), y = 10 * (t.row - 3);
	if (!on_screen(x, y) || !g->host->frame_until)
		return;
	bool         defeated = !hit && first == 12;
	struct patch original, base;
	save_tile(g, 1, x, y, &original);
	save_tile(g, hit ? 1 : 2, x, y, &base);
	uint64_t first_tick = next_bios_tick(g);
	for (unsigned i = 0; i < (hit ? 8u : 3u); ++i) {
		if (!defeated || i)
			restore_tile(g, &base, x, y);
		pit_sprite(&g->screen, x, y, hit ? pit_PITMSL_NDF : pit_PITICN_NDF, id, first + i);
		pit_check(g, g->host->frame_until(g->host->wire.context, &g->screen, first_tick + tick_ms(i)));
	}
	if (defeated) {
		restore_tile(g, &base, x, y);
		pit_sprite(&g->screen, x, y, pit_PITICN_NDF, id, 14);
		for (int row = y; row < y + 10; ++row)
			memcpy(g->screen.pixels[2][row] + x, g->screen.pixels[1][row] + x, 20);
	}
	else
		restore_tile(g, &original, x, y);
	/* A hit may now block waiting for the door's damage record. */
	if (hit)
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

/* A beam leaves its completed stamps on the page. Its temporary moving
 * tip uses the same operation, including the background pass on retraction. */
static void
missile_stamp(struct game *g, int x, int y, unsigned id, unsigned cell, bool erase)
{
	if (erase) {
		struct patch floor;
		save_tile(g, 2, x, y, &floor);
		restore_tile(g, &floor, x, y);
	}
	else
		pit_sprite(&g->screen, x, y, pit_PITMSL_NDF, id, cell);
}

static void
projectile(struct game *g, struct tile origin, struct tile dest, unsigned id, unsigned style)
{
	int      dr = dest.row - origin.row, dc = dest.column - origin.column;
	unsigned distance = (unsigned)(abs(dr) > abs(dc) ? abs(dr) : abs(dc));
	if (distance < 2 || distance > 31 || (dr && dc && abs(dr) != abs(dc))
	    || g->player[0x7d] || !g->host->frame_until)
		return;
	int x0 = (origin.column - 44) * 20, y0 = (origin.row - 3) * 10;
	int tx = (dest.column - 44) * 20, ty = (dest.row - 3) * 10;
	if (!on_screen(x0, y0) || !on_screen(tx, ty))
		return;

	static const unsigned cells[9] = {5, 6, 7, 3, 0, 4, 0, 1, 2};
	int dx = sign(dc), dy = sign(dr);
	unsigned direction = cells[(dy + 1) * 3 + dx + 1];
	bool beam = style == 3;
	int stride = beam ? 10 : 20;
	unsigned first = beam || style == 0 ? 2 : 1;
	unsigned stamps = beam ? 2 * (distance - 1) : distance - first + 1;
	unsigned ticks = beam ? 2 * stamps : stamps;
	struct patch target;
	if (beam)
		save_tile(g, 1, tx, ty, &target);
	uint64_t start;
	pit_check(g, pit_milliseconds(g, &start));
	for (unsigned tick = 0; tick < ticks; ++tick) {
		unsigned step = tick % stamps;
		bool erase = tick >= stamps;
		unsigned cell = style == 0 ? 0 : style == 1 ? step % 8 : direction;
		int offset = (int)(first + step) * stride;
		int x = x0 + dx * offset, y = y0 + dy * (offset / 2);
		if (beam)
			missile_stamp(g, x, y, id, cell, erase);

		/* Map each DOS stamp to the nearest 60 Hz frame. Interpolate only
		 * between stamps, holding the last one for its original tick. */
		unsigned begin = tick_frame(tick), end = tick_frame(tick + 1);
		bool moving = step + 1 < stamps;
		unsigned increment = moving ? 1 : end - begin;
		for (unsigned f = begin; f < end; f += increment) {
			int part = (int)(f - begin), count = (int)(end - begin);
			int px = x + dx * ((stride * part + count / 2) / count);
			int py = y + dy * ((stride / 2 * part + count / 2) / count);
			struct patch saved;
			save_tile(g, 1, px, py, &saved);
			if (!beam || part)
				missile_stamp(g, px, py, id, cell, erase);
			unsigned next = f + increment;
			unsigned until = next == tick_frame(ticks) ? tick_ms(ticks)
			    : (next * 1000 + PROJECTILE_FPS / 2) / PROJECTILE_FPS;
			pit_check(g, g->host->frame_until(g->host->wire.context, &g->screen, start + until));
			restore_tile(g, &saved, px, py);
		}
	}
	if (beam)
		restore_tile(g, &target, tx, ty);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

static void
attack_pose(struct game *g, struct battle *b, const struct actor *a, struct tile aim, bool ranged)
{
	static const unsigned groups[9] = {6, 3, 7, 0, 0, 1, 4, 2, 5};
	struct tile           from      = a ? a->pos : b->player;
	int                   dy = sign(aim.row - from.row), dx = sign(aim.column - from.column);
	unsigned              group = groups[(dy + 1) * 3 + dx + 1];
	bool                  show_actor = visible(g, b, a);
	if (ranged)
		pit_sound(g, a ? a->ranged[4] : g->equipment[1][0x2a], false);
	else if (show_actor)
		pit_sound(g, a ? a->melee_sound : g->equipment[0][0x25], false);
	if (show_actor)
		actor_animation(g, from, a ? a->descriptor[0x87] : 67, (ranged ? 39 : 15) + 3 * group, false);
}

static void
animate_attack(struct game *g, struct battle *b, const struct actor *a, struct tile dest, bool ranged)
{
	attack_pose(g, b, a, dest, ranged);
	if (ranged)
		projectile(g, a ? a->pos : b->player, dest, a ? a->ranged[2] : g->equipment[1][0x28],
		    a ? a->ranged[3] : g->equipment[1][0x29]);
}

static void
animate_hit(struct game *g, struct tile target)
{
	pit_sound(g, 18, false);
	actor_animation(g, target, 20, 0, true);
}

/* The two gauges use the largest maximum health in the fight as a common scale. */
static void
health_bar(struct pit_screen *s, int x, int hp, int maximum, unsigned ink)
{
	int height = hp > 0 ? (int)((int64_t)hp * 37 / maximum) : 0;
	if (hp > 0 && !height)
		height = 1;
	for (int y = 106; y <= 143; ++y)
		memset(s->pixels[1][y] + x, y >= 143 - height ? ink : 0, 6);
}

static void
arena_title(struct pit_screen *s, int x, int y, int width, const uint8_t *field, size_t length)
{
	const uint8_t *end = memchr(field, 0, length);
	s->shadow_fg = 15;
	pit_aligned_text(s, 1, x, y, width, false, field, end ? (size_t)(end - field) : length, 15, 255);
}

static void
combat_actions(struct game *g, const struct battle *b)
{
	struct pit_screen *s = &g->screen;
	/* Clear the direction keypad and any actions that are no longer available. */
	pit_fill(s, 1, 207, 146, 430, 171, 7);
	unsigned ammo = g->equipment[1][0x12];
	if (b->attacks > 0) {
		pit_menu_option(s, 1, 0, 14, 15);
		if (g->player[0x54] && ammo && (ammo != 2 || pit_word(g->player + 0x55))
		    && (ammo != 3 || pit_word(g->player + 0x57)))
			pit_menu_option(s, 1, 1, 14, 15);
		const uint8_t empty[12] = {0};
		if (memcmp(g->player + 0x5b, empty, sizeof(empty)))
			pit_menu_option(s, 1, 2, 14, 15);
	}
	if (b->mercy)
		pit_menu_option(s, 1, 3, 14, 15);
}

static void
combat_number(struct pit_screen *s, int x, int width, int value, unsigned colour)
{
	char text[16];
	snprintf(text, sizeof(text), "%*d", width, value);
	s->shadow_fg = colour;
	pit_put(s, 1, x, 163, text, colour);
}

static void
combat_health_stats(struct game *g, const struct battle *b)
{
	struct pit_screen *s = &g->screen;
	struct pit_data font = s->font;
	unsigned shadow = s->shadow_fg;
	s->font = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	pit_field(s, 1, 59, 162, 91, 171, 0);
	pit_field(s, 1, 93, 162, 125, 171, 0);
	combat_number(s, 62, 4, b->hp > 0 ? b->hp : 0, 12);
	combat_number(s, 96, 4, b->max_hp, 14);
	s->font = font;
	s->shadow_fg = shadow;
	pit_hero(g, 209, 107, b->hp == b->max_hp);
}

static void
combat_status(struct game *g, const struct battle *b)
{
	struct pit_screen  *s = &g->screen;
	const struct actor *a = &b->actors[b->displayed_actor];
	struct pit_data font = s->font;
	unsigned shadow = s->shadow_fg;
	s->font = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	arena_title(s, 8, 106, 191, g->player + 2, 36);
	arena_title(s, 440, 106, 191, a->descriptor, 20);
	arena_title(s, 325, 175, 308, a->descriptor + 0x3a, 36);
	s->shadow_fg = 11;
	for (unsigned i = 0; i < 3; ++i) {
		int y = 119 + 11 * (int)i;
		pit_text(s, 1, 62, y, g->equipment[i], 18, 11, 255);
		pit_text(s, 1, 494, y, (const uint8_t *)a->equipment[i], 18, 11, 255);
	}
	char text[32];
	pit_ammo_text(g, text, sizeof(text));
	pit_text(s, 1, 62, 152, (const uint8_t *)text, strlen(text), 11, 255);
	combat_number(s, 174, 3, pit_word(g->player + 0x4b), 15);
	s->font = font;
	s->shadow_fg = shadow;
	combat_health_stats(g, b);
	snprintf(text, sizeof(text), "FACE%02u.PCC", a->descriptor[0x88]);
	struct pit_data face = pit_entry(pit_PITFAC_NDF, text);
	if (face.size)
		pit_check(g, pit_image(s, 1, 334, 107, face, 0));
}

static void
combat_gauge(struct game *g, const struct battle *b, const struct actor *a)
{
	struct pit_screen *s = &g->screen;
	int maximum = b->max_hp > 0 ? b->max_hp : 1;
	for (unsigned i = 0; i < b->count; ++i) {
		int actor_max = (int16_t)pit_word(b->actors[i].descriptor + 0x18);
		if (actor_max > maximum)
			maximum = actor_max;
	}
	if (!a) {
		health_bar(s, 313, b->hp, maximum, 14);
		return;
	}
	unsigned ink = a->descriptor[0x85] & 15;
	health_bar(s, 322, a->hp, maximum, ink == 3 ? 11 : ink);
}

static void
present_health(struct game *g, const struct battle *b, const struct actor *a)
{
	if (!a)
		combat_health_stats(g, b);
	combat_gauge(g, b, a);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

static void
arena_message(struct pit_screen *s, bool opponent, const char *text, unsigned colour)
{
	struct pit_data font   = s->font;
	unsigned        shadow = s->shadow_fg, mode = s->text_mode, bg = s->shadow_bg;
	int             depth = s->shadow_depth;
	s->font               = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	s->text_mode          = 1;
	s->shadow_fg          = colour;
	s->shadow_bg          = 255;
	s->shadow_depth       = 1;
	for (unsigned p = 0; p <= 1; ++p) {
		pit_field(s, p, opponent ? 322 : 6, 174, opponent ? 632 : 318, 183, 0);
		pit_aligned_text(s, p, opponent ? 325 : 9, 175, 308, false, (const uint8_t *)text, strlen(text),
		    colour, 255);
	}
	s->font         = font;
	s->shadow_fg    = shadow;
	s->shadow_bg    = bg;
	s->text_mode    = mode;
	s->shadow_depth = depth;
}

static void
player_message(struct game *g, struct battle *b, const char *text, unsigned colour)
{
	snprintf(b->message, sizeof(b->message), "%s", text);
	b->message_colour = colour;
	arena_message(&g->screen, false, b->message, b->message_colour);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

static void
combat_scene(struct game *g)
{
	g->screen.menu = 36;
	g->screen.pointer_hidden = true;
	pit_draw_scene(g, 64);
	pit_draw_scene(g, 65);
}

static void
combat_opening(struct game *g, const struct battle *b, unsigned page)
{
	int      col = b->wall.column == 44 ? 0 : b->wall.column == 75 ? 2 : 1;
	int      row = b->wall.row == 12 ? 0 : b->wall.row == 3 ? 2 : 1;
	unsigned id  = 1 + row * 3 + col;
	int      x = col == 0 || id == 5 ? 0 : col == 1 ? 20 * (b->wall.column - 44) : id == 6 ? 614 : 600;
	int      y = row == 2 || id == 5 ? 0 : row == 0 ? 80 : 10 * (b->wall.row - 3);
	char     file[20];
	snprintf(file, sizeof(file), "OPEN%02u.PCC", id);
	pit_check(g, pit_image(&g->screen, page, x, y, pit_entry(pit_PITPCX_NDF, file), 0));
}

static void
combat_opponents(struct game *g, const struct battle *b)
{
	for (unsigned i = 0; i < b->count; ++i) {
		const struct actor *a = b->actors + i;
		if (visible(g, b, a))
			pit_sprite(&g->screen, 20 * (a->pos.column - 44), 10 * (a->pos.row - 3),
			    pit_PITICN_NDF, a->descriptor[0x87], a->pose);
	}
}

static void
combat_player(struct game *g, const struct battle *b)
{
	pit_sprite(&g->screen, 20 * (b->player.column - 44), 10 * (b->player.row - 3), pit_PITICN_NDF, 67,
	    b->pose);
}

static void
clear_arena(struct game *g, const struct battle *b)
{
	struct pit_screen *s = &g->screen;
	pit_copy_page(s, s->visible, 2);
	pit_check(g, pit_image(s, 2, 0, 0, pit_entry(pit_PITPCX_NDF, "ARENA.PCC"), 0));
	pit_present_page(g, 2, 0);
	pit_copy_page(s, 2, 0);
	pit_present_page(g, 0, 0);
	/* SyncTERM composes subsequent actor updates on page 1. */
	pit_copy_page(s, 0, 1);
	s->visible = 1;
	if (b) {
		combat_player(g, b);
		pit_present_page(g, 1, 0);
	}
}

static void
draw_combat(struct game *g, const struct battle *b)
{
	combat_scene(g);
	bool blind = g->player[0x7d] != 0;
	if (!blind) {
		combat_opening(g, b, 1);
		for (unsigned i = 0; i < b->deaths; ++i)
			pit_sprite(&g->screen, 20 * (b->fallen[i].pos.column - 44),
			    10 * (b->fallen[i].pos.row - 3), pit_PITICN_NDF, b->fallen[i].sprite, 14);
	}
	memcpy(g->screen.pixels[2], g->screen.pixels[1], 101 * PIT_WIDTH);
	combat_opponents(g, b);
	combat_player(g, b);
	combat_actions(g, b);
	combat_status(g, b);
	combat_gauge(g, b, NULL);
	combat_gauge(g, b, &b->actors[b->displayed_actor]);
	if (b->message[0])
		arena_message(&g->screen, false, b->message, b->message_colour);
}

static void
combat_entrance(struct game *g, const struct battle *b)
{
	combat_scene(g);
	combat_status(g, b);
	g->screen.visible = 1;
	memcpy(g->screen.pixels[2], g->screen.pixels[1], 101 * PIT_WIDTH);
	pit_present_dialog(g);
	g->screen.visible = 1;
	pit_sound(g, 52, false);
}

static void
enter_combat(struct game *g, struct battle *b, bool resume)
{
	receive_combatants(g, b, resume);
	combat_entrance(g, b);

	if (!resume) {
		const uint8_t *p = pit_read(g, 2 * b->count);
		for (unsigned i = 0; i < b->count; ++i)
			b->actors[i].pos = position(p + 2 * i);
	}
	combat_opponents(g, b);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	b->player = position(pit_read(g, 2));
	combat_player(g, b);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	b->wall.row    = (int)pit_number(g, 1);
	b->wall.column = (int)pit_number(g, 1);
	if (!g->player[0x7d]) {
		combat_opening(g, b, 1);
		combat_opening(g, b, 2);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	}
	if (!resume)
		refresh(g, b);
	combat_gauge(g, b, NULL);
	combat_gauge(g, b, &b->actors[b->displayed_actor]);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

static void
present_combat_actions(struct game *g, const struct battle *b)
{
	/* Restore the Arena if an item or loot prompt replaced it. */
	if (g->screen.menu == 37)
		combat_actions(g, b);
	else
		draw_combat(g, b);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

static void
status_notice(struct game *g, struct battle *b, const char *text, const char *prompt)
{
	char message[96];
	snprintf(message, sizeof(message), "%s%s", text, g->duel ? "" : prompt);
	player_message(g, b, message, 14);
	if (!g->duel) {
		pit_input(g, NULL, true);
		player_message(g, b, "", 14);
	}
}

static void
defeat(struct game *g, const struct battle *b)
{
	g->closing_battle = NULL;
	struct pit_screen *s = &g->screen;
	s->menu              = pit_number(g, 1);
	/* No actions remain available at the lethal-hit wait. */
	pit_fill(s, 1, 211, 148, 318, 169, 7);
	pit_fill(s, 1, 322, 148, 426, 169, 7);
	combat_health_stats(g, b);
	pit_draw_scene(g, 70);
	pit_present_dialog(g);
	g->screen.pointer_hidden = false;
	pit_input(g, NULL, true);
	g->player[0x4a] = 0;
	pit_closing_status(g, NULL);
	pit_leave(g, 0);
}

static void
level(struct game *g, struct battle *b, unsigned next)
{
	if (next == pit_word(g->player + 0x4b))
		return;
	int delta = (int16_t)pit_number(g, 2);
	b->max_hp += delta;
	b->hp += delta;
	pit_set_word(g->player + 0x4b, next);
	pit_update_allowances(g);
}

static bool
take_offer(struct game *g, enum pit_offer_type type, const uint8_t *found, const uint8_t *owned)
{
	struct pit_screen *s = &g->screen;
	/* Scene 69 draws onto page zero over a copy of the arena. */
	pit_copy_page(s, 1, 0);
	pit_draw_scene(g, 69);
	s->pointer_hidden = false;
	pit_offer_details(s, type, found, owned);
	s->visible = 0;
	int key    = pit_input(g, "tl", true);
	s->visible = 1;
	return key == 't';
}

static void
reward(struct game *g, struct battle *b, struct actor *a, bool retreat)
{
	/* PTERM refreshes a departing actor when initiative equals its movement rate. */
	if (!g->duel && a->initiative == a->descriptor[0x2d])
		combat_gauge(g, b, a);
	char phrase[40];
	snprintf(phrase, sizeof(phrase), "\"%.36s\"", (const char *)a->descriptor + 0x5e);
	arena_message(&g->screen, true, phrase, 15);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	if (!retreat) {
		pit_sound(g, a->descriptor[0x84], false);
		if (visible(g, b, a) && b->deaths < 20) {
			actor_animation(g, a->pos, a->descriptor[0x87], 12, false);
			b->fallen[b->deaths].pos      = a->pos;
			b->fallen[b->deaths++].sprite = a->descriptor[0x87];
		}
	}
	uint32_t award = pit_number(g, 4);
	uint32_t score = pit_dword(g->player + 0x67) + award;
	uint32_t gold  = 0;
	pit_set_dword(g->player + 0x67, score);
	if (!retreat) {
		gold = pit_number(g, 4);
		g->cash += gold;
	}
	unsigned next = pit_number(g, 2);
	int gained = (int)next - (int)pit_word(g->player + 0x4b);
	if (g->player[0xd3] && !retreat) {
		pit_copy_page(&g->screen, 1, 3);
		pit_draw_scene(g, 68);
		pit_present_dialog(g);
	}
	if (!retreat) {
		static const size_t   sizes[]   = {43, 48, 32};
		static const unsigned offsets[] = {0x53, 0x54, 0x59};
		bool                  offered   = false;
		for (enum pit_offer_type i = PIT_OFFER_MELEE; i <= PIT_OFFER_ARMOR; ++i) {
			if (!pit_number(g, 1))
				continue;
			offered           = true;
			unsigned       id = i == 0 ? pit_number(g, 1) : a->descriptor[i == 1 ? 0x27 : 0x28];
			const uint8_t *p  = pit_read(g, sizes[i]);
			if (g->player[0xd3]) {
				char name[48];
				snprintf(name, sizeof(name), "You found: %.18s", (const char *)p);
				pit_copy_page(&g->screen, 1, 0);
				g->screen.visible = 0;
				pit_put(&g->screen, 0, 192, 68 + 10 * (int)i, name, 11);
				pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
			}
			if (take_offer(g, i, p, g->equipment[i])) {
				g->player[offsets[i]] = (uint8_t)id;
				memcpy(g->equipment[i], pit_read(g, sizes[i]), sizes[i]);
				if (g->player[0xd3]) {
					char name[48];
					snprintf(name, sizeof(name), "You take : %.18s", (const char *)g->equipment[i]);
					pit_put(&g->screen, 1, 192, 68 + 10 * (int)i, name, 14);
				}
			}
		}
		for (;;) {
			unsigned id = pit_number(g, 1);
			if (id == 96)
				break;
			if (id > 95)
				pit_leave(g, IO_ERROR_PROTOCOL);
			offered          = true;
			const uint8_t *p = pit_read(g, 102);
			if (take_offer(g, PIT_OFFER_MAGIC, p, NULL))
				g->player[0x5b + id / 8] |= 1u << (id % 8);
		}
		if (offered)
			memcpy(b->modifiers, pit_read(g, 33), 33);
	}
	level(g, b, next);
	if (g->player[0xd3]) {
		struct pit_screen *s = &g->screen;
		unsigned page = retreat ? 1 : 0;
		if (retreat) {
			pit_copy_page(s, 1, 3);
			pit_draw_scene(g, 67);
		}
		else {
			pit_copy_page(s, 1, 0);
			s->visible = 0;
		}
		char text[128];
		if (!retreat) {
			snprintf(text, sizeof(text), "You find %ld gold pieces.", (long)(int32_t)gold);
			pit_put(s, 0, 192, 98, text, 14);
		}
		snprintf(text, sizeof(text), "Your SCORE increases %ld pts.", (long)(int32_t)award);
		pit_put(s, page, 192, retreat ? 87 : 108, text, 14);
		if (gained) {
			snprintf(text, sizeof(text), "You gain %d level(s)...", gained);
			pit_put(s, page, 192, retreat ? 99 : 118, text, retreat ? 11 : 14);
		}
		if (retreat)
			pit_present_dialog(g);
		pit_input(g, NULL, true);
		pit_restore_dialog(g, 3);
	}
	size_t index = (size_t)(a - b->actors);
	--b->count;
	if (b->displayed_actor > index)
		--b->displayed_actor;
	else if (b->displayed_actor == index)
		b->displayed_actor = 0;
	memmove(a, a + 1, (b->count - index) * sizeof(*a));
	if (b->count > 1) {
		snprintf(phrase, sizeof(phrase), "\"%.36s\"", (const char *)b->actors[0].descriptor + 0x3a);
		arena_message(&g->screen, true, phrase, 15);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	}
}

static bool
failed_defense(struct game *g, const uint8_t *mod, unsigned offset)
{
	return (int16_t)pit_number(g, 2) >= (int16_t)pit_word(mod + offset);
}

static int
damage(struct game *g, struct battle *b, struct actor *enemy)
{
	animate_hit(g, enemy ? enemy->pos : b->player);
	uint8_t d[22];
	memcpy(d, pit_read(g, 22), 22);
	const uint8_t *mod    = enemy ? enemy->modifiers : b->modifiers;
	int           *hp     = enemy ? &enemy->hp : &b->hp;
	int            amount = (int16_t)pit_word(d) * (pit_word(d + 2) ? 2 : 1) + (int16_t)pit_word(d + 4);
	if (!enemy) {
		if (d[6] && !g->player[0x7b] && failed_defense(g, mod, 0x14))
			g->player[0x7b] = 1;
		if (d[7] && !g->player[0x7c] && failed_defense(g, mod, 0x10))
			g->player[0x7c] = 1;
	}
	if (d[8] && failed_defense(g, mod, 0x12)) {
		if (enemy)
			enemy->attacks = enemy->initiative = 0;
		else {
			b->attacks = b->initiative = 0;
			status_notice(g, b, "YOU ARE PARALYZED!", " <Press Any Key>");
		}
	}
	if (!enemy && d[9] && !g->player[0x7d] && failed_defense(g, mod, 0xe)) {
		g->player[0x7d] = 1;
		status_notice(g, b, "YOU ARE BLINDED!", " <Press Any Key>");
		clear_arena(g, b);
	}
	if (d[10] && (enemy ? !enemy->descriptor[0x2c] : !b->fear) && failed_defense(g, mod, 0x16) && !enemy)
		b->fear = true;
	for (unsigned i = 0; i < 3; ++i) {
		int element = (int16_t)pit_word(d + 11 + 2 * i);
		if (element && failed_defense(g, mod, 0x18 + 2 * i))
			amount += element;
	}
	int drain = (int16_t)pit_word(d + 17);
	if (drain && !mod[0x1f]) {
		int lost = (int16_t)pit_word(d + 19);
		if (enemy)
			amount += lost;
		else {
			int lvl = (int)pit_word(g->player + 0x4b) - drain;
			pit_set_word(g->player + 0x4b, lvl > 0 ? lvl : 0);
			b->max_hp -= lost;
			b->hp = lvl > 0 ? b->hp - lost : 0;
			status_notice(g, b, "LEVEL DRAINED!", " <Press Any Key>");
		}
	}
	if (amount > *hp)
		amount = *hp;
	if (amount < 0)
		amount = 0;
	amount += (int)((int64_t)amount * (int16_t)pit_word(mod + 6) / 100);
	if (d[21] && !mod[32]) {
		amount = *hp;
		if (!enemy)
			status_notice(g, b, "INSTANT KILL...", " <Press Any Key>");
	}
	/* In a duel the peer health record supplies the opponent's new total. */
	if (enemy && g->duel)
		return amount;
	*hp -= amount;
	if (*hp < 0)
		*hp = 0;
	if (!enemy)
		present_health(g, b, NULL);
	return amount;
}

static void
hit_message(struct game *g, struct battle *b, int amount)
{
	char message[64];
	snprintf(message, sizeof(message), "YOU HIT doing %d pts. of damage.", amount);
	player_message(g, b, message, 4);
}

static bool
can_shoot(const struct battle *b, const struct actor *a)
{
	int dr = b->player.row - a->pos.row, dc = b->player.column - a->pos.column;
	int dist = abs(dr) > abs(dc) ? abs(dr) : abs(dc);
	if (dist < 2 || dist > a->ranged[0] || (dr && dc && abs(dr) != abs(dc)))
		return false;
	struct tile t = a->pos;
	for (int i = 1; i < dist; ++i) {
		t = advance(t, sign(dr), sign(dc));
		if (!passable(b, t) || occupant(b, t) >= 0)
			return false;
	}
	return true;
}

static void
enemy_turns(struct game *g, struct battle *b)
{
	while (b->count) {
		unsigned idx = 0;
		for (unsigned i = 1; i < b->count; ++i)
			if (b->actors[i].initiative > b->actors[idx].initiative)
				idx = i;
		struct actor *a = b->actors + idx;
		if (a->initiative <= 0 || a->initiative <= b->initiative)
			return;
		if (idx != b->displayed_actor) {
			b->displayed_actor = idx;
			draw_combat(g, b);
		}
		else
			combat_gauge(g, b, a);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
		unsigned strategy = a->descriptor[0x2c];
		int      tenth    = (int)pit_word(a->descriptor + 0x18) / 10;
		bool     retreat  = !strategy || (strategy <= 7 && (strategy & 1) && a->hp <= (tenth ? tenth : 1));
		bool     fire     = !retreat && a->attacks > 0 && a->descriptor[0x27] && can_shoot(b, a);
		bool     melee    = !retreat && a->attacks > 0 && abs(b->player.row - a->pos.row) <= 1
		             && abs(b->player.column - a->pos.column) <= 1;
		if (fire || melee) {
			if (!fire && a->descriptor[0x1a] > 1) {
				pit_string(g, a->equipment[0], sizeof(a->equipment[0]));
				a->melee_sound = pit_number(g, 1);
			}
			unsigned shots = fire ? a->ranged[1] + a->modifiers[30] : 1;
			for (unsigned i = 0; i < shots; ++i) {
				animate_attack(g, b, a, b->player, fire);
				if (pit_number(g, 1))
					damage(g, b, NULL);
			}
			--a->attacks;
			if (!g->duel && b->hp <= 0)
				defeat(g, b);
		}
		else if (retreat || a->attacks > 0) {
			if (retreat) {
				char message[48];
				snprintf(message, sizeof(message), "%.20s is Retreating...", (const char *)a->descriptor);
				player_message(g, b, message, 15);
			}
			struct tile pos = position(pit_read(g, 2));
			walk(g, b, a, pos);
			pit_sound(g, a->descriptor[0x82], false);
			if (retreat && same(pos, b->wall))
				reward(g, b, a, true);
		}
		if (idx < b->count)
			--b->actors[idx].initiative;
	}
}

static int
direction_key(struct game *g, int event)
{
	pit_check(g, pit_image(&g->screen, 1, 207, 146, pit_entry(pit_PITPCX_NDF, "ARENA-A.PCC"), 0));
	return pit_event_input(g, "12346789c\xfe", event);
}

static bool
attack(struct game *g, struct battle *b, bool ranged)
{
	unsigned ammo  = g->equipment[1][0x12];
	uint8_t *stock = ammo == 2 ? g->player + 0x55 : ammo == 3 ? g->player + 0x57 : NULL;
	if (b->attacks <= 0 || (ranged && !g->duel && !ammo))
		return false;
	b->mercy = false;
	/* Some 4.18 doors advance an unarmed Fire immediately; others wait
	 * for the normal direction or announce its cancellation. */
	bool optional = ranged && g->duel && !ammo && g->door_version >= 418;
	int key = direction_key(g, optional ? PIT_FIRE_TURN : 0);
	if (key == PIT_FIRE_TURN) {
		b->pending_turn = g->record.bytes[0];
		return false;
	}
	if (optional || key == 'c' || key == 254)
		return false;
	if (ranged && stock && !pit_word(stock)) {
		player_message(g, b, "You have run out of MISSLES...", 4);
		return false;
	}
	char message[96];
	snprintf(message, sizeof(message), "%s: %.18s...", ranged ? "FIRING" : "SWINGING",
	    (const char *)g->equipment[ranged ? 1 : 0]);
	player_message(g, b, message, 4);
	bool        blocked = false;
	struct tile t      = b->player;
	unsigned    range  = ranged ? g->equipment[1][0x13] : 1;
	int         target = -1;
	for (unsigned i = 0; i < range; ++i) {
		t = direction(t, key);
		if (!passable(b, t))
			break;
		target = occupant(b, t);
		if (target >= 0) {
			if (ranged && !i) {
				blocked = true;
				target = -1;
			}
			break;
		}
	}
	unsigned shots = ranged && target >= 0 ? g->equipment[1][0x14] + b->modifiers[30] : 1;
	for (unsigned i = 0; i < shots; ++i) {
		if (ranged && stock) {
			unsigned n = pit_word(stock);
			if (!n)
				break;
			pit_set_word(stock, n - 1);
		}
		if (!blocked)
			animate_attack(g, b, NULL, t, ranged);
		if (target < 0) {
			player_message(g, b,
			    !ranged   ? (g->duel ? "You Missed..." : "There is NO ONE THERE!")
			    : blocked ? "The Enemy BLOCKED your shot..."
				      : "You MISSED by a mile...",
			    4);
			/* Both short duel result waits expire on the next BIOS tick. */
			if (g->duel && !ranged && g->host->frame_until)
				pit_check(g, g->host->frame_until(g->host->wire.context, &g->screen, next_bios_tick(g)));
			continue;
		}
		b->displayed_actor = (unsigned)target;
		int threshold = (int16_t)pit_number(g, 2);
		int roll      = (int16_t)pit_number(g, 2);
		int bonus     = (int16_t)pit_number(g, 2);
		if (roll > 94 || (roll > 5 && roll + bonus >= threshold)) {
			struct actor *a = b->actors + target;
			int amount = damage(g, b, a);
			hit_message(g, b, amount);
			if (g->duel && ranged && g->host->frame_until)
				pit_check(g, g->host->frame_until(g->host->wire.context, &g->screen, next_bios_tick(g)));
			if (!g->duel && a->hp <= 0) {
				reward(g, b, a, false);
				break;
			}
			if (!g->duel)
				present_health(g, b, a);
		}
		else
			player_message(g, b, "You MISSED...", 4);
	}
	--b->attacks;
	return true;
}

static void
modify(uint8_t *p, int delta)
{
	pit_set_word(p, pit_word(p) + delta);
}

static void
spell_hit(struct game *g, struct battle *b, unsigned target, bool aimed)
{
	int amount = damage(g, b, &b->actors[target]);
	if (aimed || amount != 0)
		hit_message(g, b, amount);
	if (!g->duel) {
		if (b->actors[target].hp <= 0)
			reward(g, b, &b->actors[target], false);
		if (target < b->count)
			present_health(g, b, &b->actors[target]);
	}
}

static void
aimed_spell(struct game *g, struct battle *b, const uint8_t *item, const char *name)
{
	int key = direction_key(g, 0);
	if (key == 'c' || key == 254)
		return;
	char message[64];
	snprintf(message, sizeof(message), "FIRING: %s Missle...", name);
	player_message(g, b, message, 4);
	struct tile t = b->player;
	int target = -1;
	unsigned step;
	for (step = 0; step < item[0x5d]; ++step) {
		t = direction(t, key);
		if (!passable(b, t))
			break;
		target = occupant(b, t);
		if (target >= 0)
			break;
	}
	if (target >= 0 && !step) {
		player_message(g, b, "The Enemy BLOCKED your shot...", 4);
		return;
	}
	attack_pose(g, b, NULL, direction(b->player, key), true);
	if (target >= 0) {
		projectile(g, b->player, t, item[0x5e], item[0x5f]);
		spell_hit(g, b, (unsigned)target, true);
	}
	else {
		projectile(g, b->player, t, g->equipment[1][0x28], g->equipment[1][0x29]);
		player_message(g, b, "You MISSED by a mile...", 4);
	}
}

static void
spell(struct game *g, struct battle *b, const uint8_t *item)
{
	static const char *const missile_names[] = {
		[17] = "Confusion", [21] = "Blindness", [25] = "Diseased", [29] = "Paralysis",
		[33] = "Poisonous", [37] = "Fear", [40] = "Cold", [44] = "Flame",
		[48] = "Electric", [51] = "Explosive", [61] = "Level Drain",
	};
	unsigned effect  = item[0x12];
	int      percent = (int16_t)pit_word(item + 0x15), value = (int16_t)pit_word(item + 0x17);
	uint8_t *m = b->modifiers;
	if (effect && effect <= 10) {
		unsigned offset = effect > 8 ? 6 : (effect - 1) / 2 * 2;
		modify(m + offset, effect % 2 ? percent : -percent);
		return;
	}
	switch (effect) {
		case 11:
			if (g->duel)
				b->paralysis = 3;
			else
				b->initiative = 0;
			break;
		case 12:
		case 13:
			modify(m + 10, effect == 12 ? value : -value);
			break;
		case 14:
		case 15:
			m[effect - 2] = 1;
			break;
		case 16:
			b->confusion = g->duel ? 3 : 1;
			break;
		case 18:
		case 19:
			g->player[0x7d] = effect == 18;
			status_notice(g, b, effect == 18 ? "YOU ARE BLINDED!" : "BLINDNESS CURED!", " <Press Any Key>");
			if (effect == 18)
				clear_arena(g, b);
			break;
		case 22:
		case 23:
			g->player[0x7c] = effect == 22;
			if (effect == 23)
				status_notice(g, b, "DISEASE CURED!", " <Press Any Key>");
			break;
		case 26:
			if (g->duel)
				b->paralysis = 3;
			else
				b->initiative = b->attacks = 0;
			status_notice(g, b, "YOU ARE PARALYZED!", " <Press Any Key>");
			break;
		case 27:
			if (g->duel) {
				b->paralysis = 0;
				player_message(g, b, "PARALYSIS CURED!", 14);
			}
			break;
		case 30:
		case 31:
			g->player[0x7b] = effect == 30;
			status_notice(g, b,
			    effect == 30 ? "YOU ARE POISONED!" : "POISON CURED!",
			    effect == 30 ? "<Press Any Key>" : " <Press Any Key>");
			break;
		case 34:
		case 35:
			b->fear = effect == 34;
			break;
		case 20:
		case 24:
		case 28:
		case 32:
		case 36:
			modify(m + 14 + (effect - 20) / 2, percent);
			break;
		case 39:
		case 43:
		case 47:
			modify(m + 24 + (effect - 39) / 2, percent);
			break;
		case 38:
		case 42:
		case 46:
		case 52:
		case 57:
			damage(g, b, NULL);
			break;
		case 41:
		case 45:
		case 49:
		case 53:
			for (unsigned i = 0; i < b->count;) {
				unsigned n = b->count;
				spell_hit(g, b, i, false);
				if (n == b->count)
					++i;
			}
			break;
		case 50:
			b->confusion     = g->duel ? 3 : 1;
			b->player.row    = (int)pit_number(g, 1);
			b->player.column = (int)pit_number(g, 1);
			break;
		case 54:
			m[30] += (uint8_t)value;
			break;
		case 55:
		{
			unsigned outcome = pit_number(g, 1);
			if (outcome >= 1 && outcome <= 3)
				status_notice(g, b,
				    outcome == 1   ? "There is no effect..."
				    : outcome == 2 ? "A bright note sounds..."
						   : "A sour note sounds...", " <Any Key>");
			if (outcome == 2) {
				unsigned index = g->duel ? 0 : pit_number(g, 1);
				if (index >= b->count)
					pit_leave(g, IO_ERROR_PROTOCOL);
				spell_hit(g, b, index, false);
			}
			if (outcome == 3)
				damage(g, b, NULL);
			break;
		}
		case 56:
		{
			int divisor = percent ? 100 / percent : 100;
			if (divisor)
				b->hp += b->max_hp / divisor;
			break;
		}
		case 58:
			b->hp += (int16_t)pit_number(g, 2);
			break;
		case 59:
		case 60:
		{
			int old  = (int)pit_word(g->player + 0x4b);
			int gain = (int16_t)pit_number(g, 2);
			if (effect == 60)
				gain = -gain;
			int next  = old + gain;
			int delta = old ? b->max_hp / old * gain : 0;
			b->max_hp += delta;
			b->hp += delta;
			if (next <= 0) {
				next  = 0;
				b->hp = effect == 60;
			}
			if (effect == 60 && b->max_hp < 10)
				b->max_hp = b->hp = 10;
			pit_set_word(g->player + 0x4b, next);
			if (next > b->best_level) {
				b->best_level  = next;
				b->best_health = b->max_hp;
			}
			char text[64];
			if (effect == 59)
				snprintf(text, sizeof(text), "YOU GAINED %d LEVELS!", gain);
			else
				strcpy(text, "LEVEL DRAINED!");
			status_notice(g, b, text, effect == 59 ? " <Any Key>" : " <Press Any Key>");
			break;
		}
		case 62:
			pit_set_word(g->player + 0x4b, b->best_level);
			b->max_hp = b->best_health;
			break;
		default:
			if (effect < sizeof(missile_names) / sizeof(missile_names[0]) && missile_names[effect])
				aimed_spell(g, b, item, missile_names[effect]);
			break;
	}
	if (b->hp > b->max_hp)
		b->hp = b->max_hp;
	if (effect == 56 || effect == 58)
		present_health(g, b, NULL);
	if (!g->duel && b->hp <= 0)
		defeat(g, b);
}

static unsigned
battle_turn(struct game *g, struct battle *b)
{
	if (b->pending_turn < 0)
		return pit_number(g, 1);
	unsigned turn = (unsigned)b->pending_turn;
	b->pending_turn = -1;
	return turn;
}

static bool
arena_item_names(struct game *g, struct battle *b, unsigned category, unsigned owned)
{
	bool first = true;
	for (unsigned slot = 0; slot < 16; ++slot) {
		unsigned bit = 1u << slot;
		if (!(owned & bit))
			continue;
		const uint8_t *p = pit_read(g, 0);
		/* An empty category sends no names. PIT 4.15 can remove an item
		 * between visits, so the first reply may already be the next turn.
		 * Zero also encodes an unnamed item. Only interpret it as a turn
		 * when every expected slot previously had a nonempty name. */
		if (first && g->record.size == 1
		    && (p[0] == 1 || (p[0] == 0 && (owned & g->named_magic[category]) == owned))) {
			pit_set_word(g->player + 0x5b + 2 * category, 0);
			b->pending_turn = p[0];
			return false;
		}
		const uint8_t *end = memchr(p, 0, g->record.size);
		if (!end)
			pit_leave(g, IO_ERROR_PROTOCOL);
		if (end != p)
			g->named_magic[category] |= bit;
		else
			g->named_magic[category] &= ~bit;
		pit_option_caption(&g->screen, 1, slot, p, (size_t)(end - p));
		first = false;
	}
	return true;
}

static int
select_arena_item(struct game *g, struct battle *b)
{
	struct pit_screen *s = &g->screen;
	unsigned           arena_page = s->visible;
	bool               pointer_hidden = s->pointer_hidden;
	pit_copy_page(s, arena_page, 3);
	pit_copy_page(s, 3, 1);
	s->menu = 30;
	pit_draw_scene(g, 55);
	pit_caption(s, 202, 69, 436, 79, 14, 7, "USE ITEM");
	s->pointer_hidden = true;
	pit_present_dialog(g);
	int category = pit_input(g, "123456c\xfe", true);
	int selected = -1;
	if (category >= '1' && category <= '6') {
		unsigned index = (unsigned)(category - '1');
		unsigned base  = 16 * index;
		unsigned owned = pit_word(g->player + 0x5b + base / 8);
		if (owned) {
			pit_copy_page(s, 3, 1);
			pit_draw_scene(g, 56);
			pit_magic_title(s, 51, 65, 587, "SELECT ", index, " MENU");
			if (!arena_item_names(g, b, index, owned))
				goto restore;
			pit_present_dialog(g);
			for (;;) {
				int choice = pit_input(g, "abcdefghijklmnopq\xfe", true);
				if (choice == 'q' || choice == 254)
					break;
				unsigned slot = (unsigned)(choice - 'a');
				if (owned & (1u << slot)) {
					selected = (int)(base + slot);
					break;
				}
			}
		}
	}
restore:
	pit_restore_dialog(g, 3);
	s->visible = arena_page;
	s->pointer_hidden = pointer_hidden;
	return selected;
}

static bool
use_item(struct game *g, struct battle *b)
{
	if (b->attacks <= 0)
		return false;
	b->mercy = false;
	int selected = select_arena_item(g, b);
	if (selected < 0)
		return false;
	if (!g->duel) {
		draw_combat(g, b);
		pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
	}
	uint8_t desc[102];
	memcpy(desc, pit_read(g, 102), 102);
	char message[32];
	snprintf(message, sizeof(message), "%.31s", (const char *)desc + 30);
	player_message(g, b, message, 14);
	spell(g, b, desc);
	if (desc[0x1d]) {
		unsigned id = (unsigned)selected;
		g->player[0x5b + id / 8] &= (uint8_t)~(1u << (id % 8));
	}
	b->attacks = 0;
	if (!g->duel && b->count)
		draw_combat(g, b);
	return true;
}

static uint32_t
actor_award(const struct actor *actor)
{
	if (actor->score_override)
		return actor->score_override;
	const uint8_t *d   = actor->descriptor;
	int64_t        lvl = (int16_t)pit_word(d + 0x16), hp = (int16_t)pit_word(d + 0x18);
	int64_t        score = lvl < 25 ? 25 * lvl * lvl + hp * lvl : 5 * lvl * lvl;
	if (d[0x1a] > 1)
		score += 500 * lvl * (d[0x1a] - 1);
	if (d[0x2d] > 3)
		score += 250 * lvl * (d[0x2d] - 3);
	score += 100 * hp * d[0x2b];
	unsigned powers = pit_word(d + 0x29);
	for (int bit = 3; bit >= 0; --bit) {
		if (powers & (1u << bit)) {
			score += (100 + 25 * bit) * lvl;
			break;
		}
	}
	const int64_t bonuses[] = {50 * lvl, 50 * lvl, 100 * lvl, 100 * lvl, 0, 15 * hp, 20 * hp, 25 * hp,
	    100 * hp, 150 * hp, 500 * hp, 1000 * lvl};
	for (unsigned bit = 4; bit < 16; ++bit)
		if (powers & (1u << bit))
			score += bonuses[bit - 4];
	return (uint32_t)score;
}

void
pit_arena_closing(struct game *g)
{
	if (g->closing_battle->optional_closing_decision) {
		bool present;
		pit_check(g, pit_record_follows(&g->host->wire, &present));
		if (!present)
			return;
	}
	struct pit_screen *s     = &g->screen;
	bool               saved = pit_number(g, 1) != 0;
	if (s->visible != 1)
		pit_copy_page(s, s->visible, 1);
	pit_draw_scene(g, 103);
	pit_caption(s, 196, 66, 441, 76, 14, 7,
	    saved ? "YOUR BATTLE HAS BEEN SAVED" : "YOUR ENEMIES FORFEIT THE BATTLE");
	if (saved) {
		pit_put(s, 1, 204, 83, "The next time you enter THE PIT this", 15);
		pit_put(s, 1, 204, 96, "battle will continue...", 15);
	}
	else {
		uint32_t award = 0;
		for (unsigned i = 0; i < g->closing_battle->count; ++i)
			award += actor_award(&g->closing_battle->actors[i]);
		int32_t total = (int32_t)(pit_dword(g->player + 0x67) + award);
		if (total > 999999999)
			total = 999999999;
		int lvl = 1;
		if (total >= 64000)
			lvl = 10 + (total - 64000) / 100000;
		else
			for (int threshold = 250; threshold <= 32000 && total > threshold; threshold *= 2)
				++lvl;
		char text[64];
		snprintf(text, sizeof(text), "Your SCORE increases %ld pts.", (long)(int32_t)award);
		pit_put(s, 1, 204, 83, text, 15);
		int delta = lvl - (int)pit_word(g->player + 0x4b);
		if (delta) {
			snprintf(text, sizeof(text), "You gain %d level(s)...", delta);
			pit_put(s, 1, 204, 96, text, 15);
		}
	}
	s->pointer_hidden   = false;
	s->dismiss_on_click = false;
	s->button_count     = 0;
	s->menu             = 37;
	pit_present_dialog(g);
	if (g->host->local_wait)
		pit_check(g, g->host->local_wait(g->host->wire.context, s, g->mouse, 3000));
}

void
pit_arena(struct game *g, enum pit_arena_entry entry)
{
	struct battle b = {.pending_turn = -1};
	g->in_arena     = true;
	/* The released 4.18 door also sends a decision for special fights. */
	bool special = entry == PIT_ARENA_SPECIAL || entry == PIT_ARENA_OFFLINE;
	b.optional_closing_decision = special && g->door_version == 418;
	g->closing_battle = !special || b.optional_closing_decision ? &b : NULL;
	enter_combat(g, &b, entry == PIT_ARENA_RESUME);
	bool retry = false;
	while (b.count) {
		if (battle_turn(g, &b))
			pit_immortal_promotion(g);
		bool exhausted = false;
		if (!retry) {
			enemy_turns(g, &b);
			if (!b.count)
				break;
			exhausted = true;
			for (unsigned i = 0; i < b.count; ++i)
				if (b.actors[i].initiative > 0)
					exhausted = false;
			if (!b.initiative)
				refresh(g, &b);
		}
		retry = false;
		draw_combat(g, &b);
		unsigned opponents = b.count;
		int key = pit_input(g, NULL, true);
		if (b.fear) {
			player_message(g, &b, "You are AFRAID...", 4);
			key = (int)pit_number(g, 2);
		}
		if (b.confusion)
			key = (int)pit_number(g, 2);
		if (key == 'a' || key == 'f' || key == 'u') {
			retry = key == 'u' ? !use_item(g, &b) : !attack(g, &b, key == 'f');
			if (b.count)
				present_combat_actions(g, &b);
		}
		else if (key == 'b') {
			if (!b.mercy)
				retry = true;
			else if ((int16_t)pit_number(g, 2) < 6) {
				/* Tagged 4.18 settles mercy before waiting for dismissal. */
				b.optional_closing_decision = g->door_version == 418;
				player_message(g, &b, "Your Opponent(s) let you go...<Any Key>", 4);
				pit_input(g, NULL, true);
				break;
			}
		}
		else if (key >= '1' && key <= '9' && key != '5') {
			struct tile t = direction(b.player, key);
			if (passable(&b, t) && occupant(&b, t) < 0) {
				walk(g, &b, NULL, t);
				pit_sound(g, 35, false);
				if (same(t, b.wall))
					break;
			}
			else
				retry = true;
		}
		else if (key == '5' || key == ' ')
			player_message(g, &b, "PASSED your move...", 4);
		else if (key != 254 && exhausted) {
			refresh(g, &b);
			continue;
		}
		if (retry)
			continue;
		if (b.count < opponents) {
			pit_set_dword(g->player + 0x6b, pit_dword(g->player + 0x6b) + 1);
			continue;
		}
		if (--b.initiative < 0) {
			refresh(g, &b);
			present_combat_actions(g, &b);
		}
		int regeneration = (int16_t)pit_word(b.modifiers + 10);
		if (regeneration)
			player_message(g, &b,
			    regeneration > 0 ? "You are REGENERATING..." : "You are DEGENERATING...", 4);
		b.hp += regeneration;
		if (b.hp > b.max_hp)
			b.hp = b.max_hp;
		if (regeneration && b.hp > 0)
			present_health(g, &b, NULL);
		if (g->player[0x7b] && b.hp > 0) {
			player_message(g, &b, "You are POISONED...", 4);
			b.hp -= g->player[0x7b];
			if (b.hp > 0)
				present_health(g, &b, NULL);
		}
		if (g->player[0x7c] && b.hp > 0) {
			player_message(g, &b, "You have a DISEASE...", 4);
			--b.hp;
			if (b.hp > 0)
				present_health(g, &b, NULL);
		}
		if (b.hp <= 0)
			defeat(g, &b);
		if (g->player[0x7d])
			player_message(g, &b, "You are BLIND...", 4);
	}
	if (entry == PIT_ARENA_OFFLINE && !b.count) {
		char comment[36] = "";
		pit_copy_page(&g->screen, g->screen.visible, 1);
		pit_copy_page(&g->screen, 1, 2);
		pit_draw_scene(g, 102);
		pit_present_dialog(g);
		pit_edit_text(g, 250, 95, comment, sizeof(comment), 14, 9, false);
		pit_restore_dialog(g, 2);
	}
	clear_arena(g, NULL);
	/* Mercy and escape both count the opponents still in the arena as losses. */
	pit_set_dword(g->player + 0x6f, pit_dword(g->player + 0x6f) + b.count);
	g->closing_battle = NULL;
	g->in_arena = false;
	g->screen.pointer_hidden = false;
	pit_set_word(g->player + 0x4d, b.max_hp);
	pit_set_word(g->player + 0x4f, b.hp);
}

void
pit_arena_menu(struct game *g)
{
	int key = 0;
	for (;;) {
		g->screen.menu = 36;
		pit_village_screen(g, 64);
		pit_present_dialog(g);
		pit_page_check(g);
		key = pit_input(g, "abcdefghijkl*o+-q", true);
		g->screen.visible = 1;
		if (key == 'q')
			return;
		if (key == 'o')
			pit_options(g);
		else if (key == '*')
			pit_healer(g, true);
		else if (key == '+' || key == '-')
			pit_bank(g, key == '+');
		else
			pit_arena(g, PIT_ARENA_FRESH);
	}
}

static bool
peer_ready(struct game *g)
{
	for (;;) {
		int key = pit_event_input(g, "", PIT_DUEL_READY);
		if (key == PIT_DUEL_READY)
			return pit_number(g, 1) != 0;
	}
}

static void
duel_loss(struct game *g, struct battle *b)
{
	b->hp = b->max_hp / 2;
	player_message(g, b, "ENEMY IS TAKING YOUR STUFF...", 14);
	while (peer_ready(g)) {
		pit_number(g, 2);
		if (pit_number(g, 1) != 'E')
			continue;
		g->player[0x53] = (uint8_t)pit_number(g, 1);
		g->player[0x54] = (uint8_t)pit_number(g, 1);
		g->player[0x59] = (uint8_t)pit_number(g, 1);
		memcpy(g->player + 0x5b, pit_read(g, 12), 12);
		g->cash = 0;
		pit_equipment(g);
		break;
	}
}

static void
peer_damage(struct game *g, struct battle *b)
{
	animate_hit(g, b->player);
	uint8_t d[22];
	memcpy(d, pit_read(g, 22), 22);
	const uint8_t *m = b->modifiers;
	if (d[6] && !g->player[0x7b] && failed_defense(g, m, 20)) {
		g->player[0x7b] = 1;
		player_message(g, b, "YOU ARE POISONED!", 14);
	}
	if (d[7] && !g->player[0x7c] && failed_defense(g, m, 16)) {
		g->player[0x7c] = 1;
		player_message(g, b, "YOU ARE DISEASED!", 14);
	}
	if (d[8] && failed_defense(g, m, 18)) {
		b->paralysis = 3;
		player_message(g, b, "YOU ARE PARALYZED!", 14);
	}
	if (d[9] && !g->player[0x7d] && failed_defense(g, m, 14)) {
		g->player[0x7d] = 1;
		player_message(g, b, "YOU ARE BLINDED!", 14);
		clear_arena(g, b);
	}
	if (d[10] && !b->fear && failed_defense(g, m, 22))
		b->fear = true;
	if (pit_word(d + 17) && !m[31]) {
		int lvl = (int)pit_word(g->player + 0x4b) - (int16_t)pit_word(d + 17);
		pit_set_word(g->player + 0x4b, lvl > 0 ? lvl : 0);
		b->max_hp -= (int16_t)pit_word(d + 19);
		b->hp = lvl > 0 ? b->hp - (int16_t)pit_word(d + 19) : 0;
		player_message(g, b, "YOU ARE LEVEL DRAINED!", 14);
	}
	if (d[21] && !m[32])
		player_message(g, b, "INSTANT KILL...", 14);
	b->hp -= (int16_t)pit_number(g, 2);
	if (b->hp < 0)
		b->hp = 0;
	present_health(g, b, NULL);
}

static void
peer_attack(struct game *g, struct battle *b, bool ranged, unsigned missile, unsigned style)
{
	const uint8_t *p = pit_read(g, ranged ? 4 : 2);
	struct actor  *a = b->actors;
	int result = (int8_t)p[0];
	attack_pose(g, b, a, direction(a->pos, p[1]), ranged);
	if (ranged)
		projectile(g, a->pos, position(p + 2), missile, style);
	if (result > 0)
		peer_damage(g, b);
}

static void
peer_item(struct game *g, struct battle *b)
{
	const uint8_t *item   = pit_read(g, 102);
	unsigned       effect = item[18];
	player_message(g, b, "Opponent uses Magic Item...", 14);
	switch (effect) {
		case 14:
		case 15:
			b->actors[0].modifiers[effect - 2] = 1;
			break;
		case 17:
		case 21:
		case 25:
		case 29:
		case 33:
		case 37:
		case 40:
		case 44:
		case 48:
		case 51:
		case 61:
			peer_attack(g, b, true, item[0x5e], item[0x5f]);
			break;
		case 41:
		case 45:
		case 49:
		case 53:
			peer_damage(g, b);
			break;
		case 55:
		{
			unsigned note = pit_number(g, 1);
			if (note == 2) {
				player_message(g, b, "A bright note sounds...", 14);
				peer_damage(g, b);
			}
			else if (note == 3)
				player_message(g, b, "A sour note sounds...", 14);
			break;
		}
	}
}

static bool
peer_turn(struct game *g, struct battle *b)
{
	if (!peer_ready(g))
		return false;
	struct actor *a = b->actors;
	int hp = (int16_t)pit_number(g, 2);
	if (a->hp != hp) {
		a->hp = hp;
		present_health(g, b, a);
	}
	unsigned status = pit_number(g, 1);
	if (status == 'P' || status == 'H' || status == 'T')
		return false;
	if (status == 'D') {
		if (b->hp < b->max_hp / 2)
			b->hp = b->max_hp / 2;
		reward(g, b, a, false);
		return false;
	}
	unsigned action = pit_number(g, 1);
	if (action == 'M') {
		unsigned result = pit_number(g, 1);
		if (result == 0 || result == 2) {
			struct tile pos = position(pit_read(g, 2));
			if (!same(a->pos, pos)) {
				walk(g, b, a, pos);
				pit_sound(g, a->descriptor[0x82], false);
			}
			if (result == 2) {
				reward(g, b, a, true);
				return false;
			}
		}
	}
	else if (action == 'U')
		peer_item(g, b);
	else if (action == 'A' || action == 'F')
		peer_attack(g, b, action == 'F', a->ranged[2], a->ranged[3]);
	return true;
}

void
pit_duel(struct game *g, bool incoming)
{
	struct battle b = {.pending_turn = -1};
	g->duel         = true;
	g->in_arena     = true;
	receive_combatants(g, &b, false);
	combat_entrance(g, &b);
	bool active = true, paralysis_notice = false;
	if (incoming) {
		active = peer_ready(g);
		if (active) {
			const uint8_t *p = pit_read(g, 8);
			b.wall           = position(p);
			b.actors[0].pos  = position(p + 2);
			b.player         = position(p + 5);
		}
	}
	else {
		b.actors[0].pos = position(pit_read(g, 2));
		b.player        = position(pit_read(g, 2));
		b.wall          = position(pit_read(g, 2));
	}
	while (active) {
		b.attacks = 1;
		draw_combat(g, &b);
		unsigned turn = battle_turn(g, &b);
		if (!turn) {
			active = peer_turn(g, &b);
			continue;
		}
		if (b.hp <= 0) {
			duel_loss(g, &b);
			break;
		}
		int key = 0;
		if (b.paralysis) {
			player_message(g, &b, "You are PARALYZED...", 4);
			--b.paralysis;
			paralysis_notice = true;
		}
		else {
			if (paralysis_notice) {
				player_message(g, &b, "", 4);
				paralysis_notice = false;
			}
			key = pit_input(g, NULL, true);
		}
		if (b.fear) {
			player_message(g, &b, "You are AFRAID...", 4);
			key = (int)pit_number(g, 2);
		}
		if (b.confusion) {
			--b.confusion;
			key = (int)pit_number(g, 1);
		}
		if (key == 'a' || key == 'f')
			attack(g, &b, key == 'f');
		if (key == 'u')
			use_item(g, &b);
		if (key == '5' || key == ' ')
			player_message(g, &b, "PASSED your move...", 4);
		else if (key >= '1' && key <= '9') {
			struct tile t = direction(b.player, key);
			if (passable(&b, t) && occupant(&b, t) < 0) {
				walk(g, &b, NULL, t);
				pit_sound(g, 35, false);
				if (same(t, b.wall))
					break;
			}
		}
		int loss = (g->player[0x7b] != 0) + (g->player[0x7c] != 0);
		if (loss) {
			b.hp -= loss;
			present_health(g, &b, NULL);
		}
	}
	pit_set_word(g->player + 0x4f, b.hp);
	pit_set_word(g->player + 0x4d, b.max_hp);
	g->duel     = false;
	g->in_arena = false;
	g->screen.pointer_hidden = false;
}
