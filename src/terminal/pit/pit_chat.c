/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

void
pit_page_check(struct game *g)
{
	if (!g->multiline)
		return;
	pit_present_page(g, g->screen.visible, 0);
	if (pit_number(g, 1) == 'P') {
		char body[100], from[64];
		pit_string(g, body, sizeof(body));
		pit_string(g, from, sizeof(from));
		g->saved_page = malloc(sizeof(g->screen));
		if (!g->saved_page)
			pit_leave(g, IO_ERROR_OUT_OF_MEMORY);
		*g->saved_page = g->screen;
		pit_draw_scene(g, 105);
		pit_text(&g->screen, 1, 203, 82, (const uint8_t *)from, strlen(from), 15, 255);
		pit_text(&g->screen, 1, 203, 99, (const uint8_t *)body, strlen(body), 11, 255);
		pit_present_dialog(g);
		g->screen.dismiss_on_click = true;
		pit_input(g, NULL, true);
		g->screen = *g->saved_page;
		free(g->saved_page);
		g->saved_page = NULL;
		pit_present_page(g, g->screen.visible, 0);
	}
}

static void
channel_count(struct game *g)
{
	g->channels = pit_number(g, 2);
	char value[12];
	snprintf(value, sizeof(value), "%-3u", g->channels);
	pit_field(&g->screen, 0, 218, 125, 259, 134, 0);
	pit_put(&g->screen, 0, 224, 126, value, 14);
}

static void
chat_status(struct game *g)
{
	g->chat_line = 0;
	pit_draw_scene(g, 95);
	pit_present_dialog(g);
	g->screen.shadow_depth = 2;
	channel_count(g);
	unsigned activity = pit_number(g, 1), enabled = pit_number(g, 1);
	pit_put(&g->screen, 0, 340, 126,
	    activity == 'F'   ? "Is in Combat..."
	    : activity == 'C' ? "Challenging... "
	    : activity == 'R' ? "Responding...  "
			      : "Reading Msgs...",
	    14);
	pit_put(&g->screen, 0, 588, 126, enabled ? "Y" : "N", 14);
}

void
pit_message_event(struct game *g, unsigned type)
{
	struct pit_screen *s      = &g->screen;
	unsigned target = pit_number(g, 2), source = pit_number(g, 2);
	char               name[48], body[128]               = "", line[80];
	pit_string(g, name, sizeof(name));
	pit_copy_page(s, s->visible, 1);
	if (type == 'M')
		pit_string(g, body, sizeof(body));
	else if (type && strchr("EXWLHT*", type))
		channel_count(g);
	const char *action = body;
	unsigned    colour = 9;
	switch (type) {
		case 'E':
			action = "<Enters Multiline Chat>";
			colour = 4;
			break;
		case 'X':
			action = "<Exits Multiline Chat>";
			colour = 2;
			break;
		case 'H':
			action = "<HUNG UP - Exits Game...>";
			break;
		case 'T':
			action = "<OUT OF TIME - Exits Game...>";
			break;
		case '*':
			action = "<Enters Multiline Arena>";
			break;
		case 'W':
			action = "<Wins Battle>";
			break;
		case 'L':
			action = "<Loses Battle>";
			break;
		case 'C':
			snprintf(body, sizeof(body), "<Challenge [%03u] to Combat>", target);
			break;
		case 'A':
			snprintf(body, sizeof(body), "<Accept Challenge by [%03u]>", target);
			break;
		case 'D':
			snprintf(body, sizeof(body), "<Decline Challenge by [%03u]>", target);
			break;
		case '@':
			snprintf(body, sizeof(body), "<Cancel Challenge to [%03u]>", target);
			break;
		case 'S':
			action = "[ SKIPPING AHEAD ]...";
			break;
	}
	if (g->chat_line == 11) {
		for (unsigned y = 9; y < 109; ++y)
			memcpy(s->pixels[1][y] + 18, s->pixels[1][y + 10] + 18, 608);
		for (unsigned y = 109; y < 119; ++y) {
			memset(s->pixels[1][y] + 18, 0, 241);
			memset(s->pixels[1][y] + 263, 0, 363);
		}
		--g->chat_line;
	}
	int             y      = 9 + 10 * (int)g->chat_line++;
	struct pit_data font   = s->font;
	unsigned        shadow = s->shadow_fg;
	int             depth  = s->shadow_depth;
	s->font                = pit_entry(pit_PITFNT_NDF, "CHG9.FNT");
	s->shadow_depth        = 1;
	s->shadow_fg           = 15;
	snprintf(line, sizeof(line), "[%03u] %-20.20s", source, name);
	pit_put(s, 1, 18, y, line, 15);
	s->shadow_fg = colour;
	pit_put(s, 1, 263, y, action, colour);
	s->font         = font;
	s->shadow_fg    = shadow;
	s->shadow_depth = depth;
	pit_present_dialog(g);
}

static void
page_row(struct game *g, unsigned node, unsigned row, bool selected)
{
	const uint8_t *p = pit_read(g, 3);
	char           name[60], line[96];
	bool           available = node != g->node && p[0] && !p[1] && p[2] != 'P';
	if (!available)
		snprintf(name, sizeof(name), "%s",
		    node == g->node ? "[<YOU ARE HERE>-------]"
		    : !p[0]         ? "[<INACTIVE NODE>------]"
		    : p[1]          ? "[<IN CHAT MODE>-------]"
				    : "[ USER HAS BEEN PAGED ]");
	else
		pit_string(g, name, sizeof(name));
	int      y  = 72 + 10 * (int)row;
	unsigned bg = selected ? 4 : 0;
	pit_fill(&g->screen, 1, 149, y, 190, y + 9, bg);
	pit_fill(&g->screen, 1, 196, y, 516, y + 9, bg);
	snprintf(line, sizeof(line), "%-3u", node);
	pit_put(&g->screen, 1, 156, y, line, 15);
	snprintf(line, sizeof(line), "%-35s", name);
	pit_put(&g->screen, 1, 199, y, line, available ? 14 : 11);
}

static void
page_rows(struct game *g, unsigned first, unsigned last)
{
	pit_fill(&g->screen, 1, 149, 71, 190, 121, 0);
	pit_fill(&g->screen, 1, 196, 71, 516, 121, 0);
	for (unsigned node = first; node <= last; ++node)
		page_row(g, node, node - first, false);
}

static void
page_player(struct game *g)
{
	unsigned max = pit_number(g, 2);
	unsigned first = 0, last = max < 4 ? max : 4, row = 0, previous = 0;
	pit_draw_scene(g, 98);
	pit_catalog_arrows(&g->screen, 126, 63, 116);
	page_rows(g, first, last);
	page_row(g, first, row, true);
	pit_present_dialog(g);
	for (;;) {
		int key = pit_input(g, "82tbpnsq", true);
		if (key == 'q')
			return;
		if (key == 's') {
			pit_copy_page(&g->screen, 1, 3);
			if (pit_number(g, 1)) {
				char name[48], body[36] = "";
				pit_string(g, name, sizeof(name));
				pit_draw_scene(g, 100);
				pit_caption(&g->screen, 190, 82, 530, 98, 14, 7, name);
				pit_present_dialog(g);
				pit_edit_text(g, 199, 103, body, sizeof(body), 14, 0, true);
			}
			else {
				pit_draw_scene(g, 99);
				g->screen.dismiss_on_click = true;
				pit_present_dialog(g);
				pit_input(g, NULL, true);
			}
			/* Reinstall the list hitboxes before restoring its selected row. */
			pit_draw_scene(g, 98);
			pit_copy_page(&g->screen, 3, 1);
			pit_present_dialog(g);
			continue;
		}
		switch (key) {
			case '8':
				if (!row)
					continue;
				previous = row--;
				break;
			case '2':
				if (row == last - first)
					continue;
				previous = row++;
				break;
			case 't':
				first    = 0;
				previous = row;
				row      = 0;
				break;
			case 'b':
				first    = max > 4 ? max - 4 : 0;
				previous = row;
				row      = max - first;
				break;
			case 'p':
				if (!first)
					continue;
				first = first > 5 ? first - 5 : 0;
				break;
			case 'n':
				if (first + 5 > max)
					continue;
				first += 5;
				break;
		}
		if (key != '8' && key != '2') {
			last = first + 4 < max ? first + 4 : max;
			page_rows(g, first, last);
			pit_present_dialog(g);
			if (row > last - first) {
				previous = row;
				row      = last - first;
			}
		}
		/* The door sends the old row only if it still fits on this page. */
		if (previous != row && previous <= last - first)
			page_row(g, first + previous, previous, false);
		page_row(g, first + row, row, true);
		pit_present_dialog(g);
	}
}

static void
challenge_target(struct pit_screen *s, unsigned node, const char *name)
{
	char text[64];
	snprintf(text, sizeof(text), "[%03u] %-20s", node, name);
	pit_put(s, 1, 244, 80, text, 15);
}

static void
challenge_panel(struct pit_screen *s)
{
	pit_panel(s, 1, 153, 75, 485, 115, 7);
	pit_panel(s, 1, 153, 119, 485, 137, 7);
	pit_caption(s, 161, 79, 235, 89, 14, 7, "OPPONENT");
	pit_field(s, 1, 242, 79, 477, 89, 0);
}

static void
challenge_result(struct game *g, unsigned node, const char *name, const char *response, const char *status)
{
	struct pit_screen *s = &g->screen;
	s->choices = NULL;
	s->button_count = 0;
	s->menu_hits = false;
	challenge_panel(s);
	challenge_target(s, node, name);
	pit_caption(s, 161, 90, 235, 100, 14, 7, "RESPONSE");
	pit_caption(s, 161, 101, 235, 111, 14, 7, "STATUS");
	pit_field(s, 1, 242, 90, 477, 100, 0);
	pit_field(s, 1, 242, 101, 477, 111, 0);
	pit_put(s, 1, 244, 91, response, 15);
	pit_put(s, 1, 244, 102, status, 15);
}

static void
challenge_failure(struct game *g, unsigned node, const char *name, const char *reason)
{
	challenge_result(g, node, name, reason, "Failure");
	pit_caption(&g->screen, 161, 123, 477, 133, 14, 4, "PRESS ANY KEY");
	g->screen.dismiss_on_click = true;
	pit_present_dialog(g);
	pit_input(g, NULL, true);
}

static void
restore_chat(struct game *g)
{
	pit_draw_scene(g, 95);
	pit_copy_page(&g->screen, 2, 1);
	pit_present_dialog(g);
	g->screen.shadow_depth = 2;
}

static void
wait_challenge(struct game *g, unsigned node, const char *name, bool incoming)
{
	bool waiting = incoming;
	const char *status = incoming ? "Creating Battle Files" : "Awaiting response...";
	for (;;) {
		challenge_result(g, node, name, waiting ? "None" : "Challenge Issued", status);
		if (waiting)
			pit_put(&g->screen, 1, 244, 124, "PLEASE WAIT . . .", 14);
		else
			pit_caption(&g->screen, 161, 123, 477, 133, 14, 4, "Cancel Challenge");
		pit_present_dialog(g);
		int key = pit_event_input(g, waiting ? "" : "c", PIT_CHALLENGE_STATUS);
		if (waiting && key == PIT_CHALLENGE_STATUS + 'R') {
			restore_chat(g);
			pit_duel(g, incoming);
			chat_status(g);
			return;
		}
		if (!waiting && key == PIT_CHALLENGE_STATUS + 'A') {
			waiting = true;
			status = "Waiting for Verification";
			continue;
		}
		if (!waiting && key == PIT_CHALLENGE_STATUS + 'D')
			challenge_failure(g, node, name, "Challenge was Declined");
		else if (key == PIT_CHALLENGE_STATUS + 'T')
			challenge_failure(g, node, name, "Challenge Timed Out");
		else if (waiting || (key != 'c' && key != PIT_CHALLENGE_STATUS + 'C'))
			continue;
		restore_chat(g);
		return;
	}
}

static void
challenge(struct game *g)
{
	char number[4] = "";
	pit_draw_scene(g, 96);
	pit_present_dialog(g);
	for (;;) {
		g->screen.visible = 0;
		pit_edit_number(g, 369, 124, number, sizeof(number), 0, false);
		g->screen.visible = 1;
		unsigned node = (unsigned)strtoul(number, NULL, 10);
		if (!node) {
			restore_chat(g);
			return;
		}
		if (node == g->node || node > 500)
			continue;
		const uint8_t *p = pit_read(g, 2);
		if (!p[0] || !p[1])
			continue;
		p              = pit_read(g, 2);
		const char *refusal = !p[1] ? "Challenge Mode is OFF"
		    : p[0] == 'C' ? "Already being Challenged"
		    : p[0] == 'B' ? "Busy fighting in Arena"
		                 : NULL;
		char name[48];
		pit_string(g, name, sizeof(name));
		if (!refusal) {
			challenge_panel(&g->screen);
			challenge_target(&g->screen, node, name);
			pit_put(&g->screen, 1, 197, 102, "IS THIS WHO YOU WISH TO CHALLENGE?", 4);
			pit_challenge_choices(&g->screen);
			pit_present_dialog(g);
			if (pit_input(g, "yn", true) != 'y') {
				restore_chat(g);
				return;
			}
			p = pit_read(g, 2);
			g->screen.choices = NULL;
			if (p[0] && !p[1]) {
				wait_challenge(g, node, name, false);
				return;
			}
			refusal = "Already being Challenged";
		}
		challenge_failure(g, node, name, refusal);
		restore_chat(g);
		return;
	}
}

void
pit_chat(struct game *g)
{
	g->node = pit_number(g, 2);
	chat_status(g);
	for (;;) {
		int key = pit_event_input(g, "mptc*q", PIT_CHALLENGE);
		if (key == 'q')
			break;
		if (key == 't') {
			channel_count(g);
			pit_field(&g->screen, 0, 582, 125, 607, 134, 0);
			pit_put(&g->screen, 0, 588, 126, pit_number(g, 1) ? "Y" : "N", 14);
		}
		if (key == 'm') {
			char msg[46] = "";
			pit_copy_page(&g->screen, 0, 1);
			g->screen.visible = 0;
			pit_edit_text(g, 126, 140, msg, sizeof(msg), 11, 0, true);
			pit_field(&g->screen, 1, 124, 139, 553, 148, 0);
			pit_present_dialog(g);
		}
		if (key == '*') {
			pit_copy_page(&g->screen, 0, 2);
			g->screen.visible = 1;
			pit_healer(g, false);
			pit_draw_scene(g, 95);
			g->screen.shadow_depth = 2;
			pit_copy_page(&g->screen, 2, 1);
			pit_present_dialog(g);
			channel_count(g);
		}
		if (key == 'p') {
			pit_copy_page(&g->screen, 0, 2);
			g->screen.visible = 1;
			page_player(g);
			pit_draw_scene(g, 95);
			pit_copy_page(&g->screen, 2, 1);
			pit_present_dialog(g);
			g->screen.shadow_depth = 2;
			channel_count(g);
		}
		if (key == 'c') {
			pit_copy_page(&g->screen, 0, 2);
			pit_copy_page(&g->screen, 0, 1);
			g->screen.visible = 1;
			challenge(g);
		}
		if (key == PIT_CHALLENGE) {
			unsigned node = pit_number(g, 2);
			char name[48];
			pit_string(g, name, sizeof(name));
			pit_copy_page(&g->screen, 0, 2);
			pit_copy_page(&g->screen, 0, 1);
			pit_draw_scene(g, 97);
			challenge_target(&g->screen, node, name);
			pit_present_dialog(g);
			if (pit_input(g, "ad", true) == 'a')
				wait_challenge(g, node, name, true);
			else
				restore_chat(g);
		}
	}
	g->screen.visible = 1;
}
