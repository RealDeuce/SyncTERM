/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pit_game.h"

void
pit_page_check(struct game *g)
{
	if (g->multiline && pit_number(g, 1) == 'P') {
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
		g->screen.visible          = 1;
		g->screen.dismiss_on_click = true;
		pit_input(g, NULL, true);
		g->screen = *g->saved_page;
		free(g->saved_page);
		g->saved_page = NULL;
	}
}

static void
chat_status(struct game *g)
{
	g->channels       = pit_number(g, 2);
	unsigned activity = pit_number(g, 1), enabled = pit_number(g, 1);
	char     label[90];
	snprintf(label, sizeof(label), "Node %u   %u online   %s   Challenges %s", g->node, g->channels,
	    activity == 'F'   ? "Fighting"
	    : activity == 'C' ? "Challenging"
			      : "Reading messages",
	    enabled ? "on" : "off");
	pit_draw_scene(g, 95);
	pit_label(g, 48, 149, label);
}

void
pit_message_event(struct game *g, unsigned type)
{
	unsigned target = pit_number(g, 2), source = pit_number(g, 2);
	char     name[48], body[128]               = "", line[230];
	pit_string(g, name, sizeof(name));
	if (type == 'M')
		pit_string(g, body, sizeof(body));
	else if (type && strchr("EXWLHT*", type))
		g->channels = pit_number(g, 2);
	const char *action = "";
	switch (type) {
		case 'E':
			action = "entered";
			break;
		case 'X':
		case 'H':
		case 'T':
			action = "left";
			break;
		case '*':
			action = "entered the arena";
			break;
		case 'W':
			action = "won";
			break;
		case 'L':
			action = "lost";
			break;
		case 'C':
			action = "challenged";
			break;
		case 'A':
			action = "accepted";
			break;
		case 'D':
			action = "declined";
			break;
		case '@':
			action = "cancelled";
			break;
		case 'S':
			action = "skipped older messages";
			break;
	}
	if (target)
		snprintf(line, sizeof(line), "%03u %s %s %03u %s", source, name, action, target, body);
	else
		snprintf(line, sizeof(line), "%03u %s %s %s", source, name, action, body);
	pit_label(g, 20, 27 + 10 * (int)(g->chat_line++ % 10), line);
	pit_check(g, g->host->draw(g->host->wire.context, &g->screen));
}

static void
page_row(struct game *g, unsigned node, unsigned first)
{
	const uint8_t *p = pit_read(g, 3);
	char           name[60], line[96];
	if (node == g->node || !p[0] || p[1] || p[2] == 'P')
		snprintf(name, sizeof(name), "%s",
		    node == g->node ? "This node"
		    : !p[0]         ? "Inactive"
		    : p[1]          ? "In chat"
				    : "Paged");
	else
		pit_string(g, name, sizeof(name));
	snprintf(line, sizeof(line), "%03u  %s", node, name);
	pit_label(g, 140, 57 + 12 * (int)(node - first), line);
}

static void
page_player(struct game *g)
{
	unsigned max = pit_number(g, 2), row = 0, first = 0;
	int      key = 't';
	for (;;) {
		if (key == 't' || key == 'b' || key == 'n' || key == 'p') {
			pit_draw_scene(g, 98);
			for (unsigned i = first; i <= max && i < first + 5; ++i)
				page_row(g, i, first);
			if (key != 't' || row != first || g->page_max)
				page_row(g, row, first);
			page_row(g, row, first);
			g->page_max = max;
		}
		key = pit_input(g, "82tbpnsq\r", true);
		if (key == 'q')
			break;
		if (key == '8' || key == '2') {
			unsigned next = key == '8' ? (row ? row - 1 : 0) : (row < max ? row + 1 : max);
			if (next == row)
				continue;
			if (next < first || next >= first + 5) {
				row = first = next;
				key         = 'n';
				continue;
			}
			page_row(g, row, first);
			row = next;
			page_row(g, row, first);
			continue;
		}
		if (key == 's') {
			if (pit_number(g, 1)) {
				char name[48], body[81] = "";
				pit_string(g, name, sizeof(name));
				pit_label(g, 180, 128, name);
				pit_edit(g, 100, 142, body, sizeof(body), false);
			}
		}
		if (key == 't')
			first = row = 0;
		if (key == 'b')
			first = row = max > 4 ? max - 4 : 0;
		if (key == 'n')
			first = row = (first + 5 <= max ? first + 5 : first);
		if (key == 'p')
			first = row = (first >= 5 ? first - 5 : 0);
	}
	g->channels = pit_number(g, 2);
}

static void
wait_challenge(struct game *g, bool incoming)
{
	for (;;) {
		int key = pit_event_input(g, "c", PIT_CHALLENGE_STATUS);
		if (key == 'c')
			return;
		if (key == PIT_CHALLENGE_STATUS + 'A')
			continue;
		if (key == PIT_CHALLENGE_STATUS + 'R') {
			pit_duel(g, incoming);
			chat_status(g);
			return;
		}
		if (key >= PIT_CHALLENGE_STATUS) {
			pit_label(g, 140, 125, "The challenge has ended.");
			pit_input(g, NULL, true);
			return;
		}
	}
}

static void
challenge(struct game *g)
{
	char number[5] = "";
	pit_draw_scene(g, 96);
	for (;;) {
		pit_edit(g, 300, 115, number, sizeof(number), true);
		unsigned node = (unsigned)strtoul(number, NULL, 10);
		if (!node)
			return;
		if (node == g->node || node > 500)
			continue;
		const uint8_t *p = pit_read(g, 2);
		if (!p[0] || !p[1])
			continue;
		p              = pit_read(g, 2);
		bool available = p[1] && p[0] != 'B' && p[0] != 'C';
		char name[48];
		pit_string(g, name, sizeof(name));
		pit_label(g, 205, 125, name);
		if (available) {
			if (pit_input(g, "yn", true) != 'y')
				return;
			p = pit_read(g, 2);
			if (p[0] && !p[1]) {
				wait_challenge(g, false);
				return;
			}
		}
		pit_label(g, 180, 150, "Player unavailable.");
		pit_input(g, NULL, true);
		return;
	}
}

void
pit_chat(struct game *g)
{
	g->node = pit_number(g, 2);
	g->chat = true;
	chat_status(g);
	for (;;) {
		int key = pit_event_input(g, "mptc*q", PIT_CHALLENGE);
		if (key == 'q')
			break;
		if (key == 't') {
			g->channels = pit_number(g, 2);
			pit_label(g, 360, 149, pit_number(g, 1) ? "Challenges on " : "Challenges off");
		}
		if (key == 'm') {
			char msg[81] = "";
			pit_edit(g, 80, 130, msg, sizeof(msg), false);
		}
		if (key == '*')
			pit_healer(g);
		if (key == 'p')
			page_player(g);
		if (key == 'c')
			challenge(g);
		if (key == PIT_CHALLENGE) {
			pit_number(g, 2);
			char name[48];
			pit_string(g, name, sizeof(name));
			pit_draw_scene(g, 97);
			pit_label(g, 260, 86, name);
			if (pit_input(g, "ad", true) == 'a')
				wait_challenge(g, true);
		}
	}
	g->chat = false;
}
