// SPDX-License-Identifier: BSD-2-Clause
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mk_screen.h"
#include "mk_world.h"
#include "st_audio_runtime.h"
#include "st_builtin_fonts.h"
#include "st_codepage.h"
#include "st_event.h"
#include "st_term_mk.h"
#include "st_time.h"
#include "string_util.h"
#include "value_convert_time.h"

enum {
	MK_FIELD_CLICK = 512,
	MK_LIST_CLICK,
	MK_LOBBY_CLICK = 1024
};

struct mk_input {
	struct st_console_event event;
	struct mk_input        *next;
};

struct mk_terminal {
	struct mk_input             *input_head, *input_tail;
	st_term_session_t           *session;
	const struct st_term_config *cfg;
	struct mk_wire               wire;
	struct mk_battle             battle;
	struct mk_session            caller;
	struct mk_summary            summary;
	uint64_t                     entered;
	struct mk_lobby              lobby;
	struct mk_catalogue          catalogue;
	struct mk_game               game;
	struct mk_map                map;
	struct mk_picture            atlas, frame, scene_picture;
	struct mk_overlay            scene_overlay;
	const char                  *scene_name, *overlay_name;
	bool                         scene_loaded, overlay_loaded;
	struct mk_screen             screen;
	unsigned                     active, selected;
	bool                         done, close, uncertain, mouse, sound;
	audio_stream_t              *effects;
	int                          bindings[25][40], status;
	uint32_t                     modifiers;
};

bool
st_term_mk_invitation(unsigned *matched, uint8_t byte)
{
	static const char banner[] = "*METAL KNIGHTS*";
	*matched                   = byte == (uint8_t)banner[*matched] ? *matched + 1 : (byte == '*');
	if (*matched == sizeof(banner) - 1) {
		*matched = 0;
		return true;
	}
	return false;
}

static bool
transmit(void *ctx, const uint8_t *p, size_t n)
{
	struct mk_terminal *s = ctx;
	while (n) {
		ssize_t sent = st_connection_send_bytes(s->cfg->connection, p, n, 10000);
		if (sent <= 0) {
			s->status = sent ? (int)sent : IO_ERROR_NOT_CONNECTED;
			return false;
		}
		p += sent;
		n -= (size_t)sent;
	}
	return true;
}

/* Physical shortcuts stay live while the door is sending a record. Keep
 * ordinary input in order until the next command knows its screen layout. */
static int
receive_event(struct mk_terminal *s)
{
	struct st_console_event e;
	int status = st_console_event_try(s->cfg->console, &e);
	if (status)
		return status;
	if (e.type == ST_CONSOLE_EVENT_PHYSICAL_KEY) {
		bool consumed;
		return st_term_session_door_event(s->session, &e, &consumed);
	}
	if (e.type == ST_CONSOLE_EVENT_CLOSE) {
		s->close = true;
		return IO_ERROR_CANCELLED;
	}
	if (e.type == ST_CONSOLE_EVENT_KEY_CODE || e.type == ST_CONSOLE_EVENT_TEXT
	    || e.type == ST_CONSOLE_EVENT_CODEPAGE_BYTE
	    || (e.type == ST_CONSOLE_EVENT_MOUSE && e.data.mouse.action == ST_CONSOLE_MOUSE_BUTTON)) {
		struct mk_input *input = malloc(sizeof(*input));
		if (!input)
			return IO_ERROR_OUT_OF_MEMORY;
		*input = (struct mk_input) {.event = e};
		if (s->input_tail)
			s->input_tail->next = input;
		else
			s->input_head = input;
		s->input_tail = input;
	}
	return 0;
}

static bool
take_input(struct mk_terminal *s, struct st_console_event *e)
{
	struct mk_input *input = s->input_head;
	if (!input)
		return false;
	*e = input->event;
	s->input_head = input->next;
	if (!s->input_head)
		s->input_tail = NULL;
	free(input);
	return true;
}

static bool
receive(void *ctx, uint8_t *p, size_t n)
{
	struct mk_terminal *s = ctx;
	struct st_deadline  deadline;
	s->status = st_deadline_start(&deadline, 10000);
	while (!s->status && n) {
		ssize_t got = st_term_session_read_wire(s->session, s, p, n, true);
		if (got > 0) {
			p += got;
			n -= (size_t)got;
			if (n)
				s->status = st_deadline_start(&deadline, 10000);
		}
		else if (got == IO_ERROR_WOULD_BLOCK) {
			int64_t left;
			if ((s->status = st_deadline_remaining_ms(&deadline, &left)) != 0)
				break;
			if (!left) {
				s->status = IO_ERROR_TIMED_OUT;
				break;
			}
			s->status = receive_event(s);
			if (s->status != IO_ERROR_WOULD_BLOCK)
				continue;
			struct timespec until;
			s->status = st_time_utc_deadline_after_ms(&until, left);
			if (!s->status)
				s->status = st_console_wait_activity(s->cfg->console,
				    st_connection_activity(s->cfg->connection), &until);
		}
		else
			s->status = got ? (int)got : IO_ERROR_NOT_CONNECTED;
	}
	return !s->status;
}

static void
effect(struct mk_terminal *s, const char *name)
{
	if (!s->sound || !s->cfg->audio)
		return;
	size_t   frames;
	int16_t *pcm = mk_sound_load(name, AUDIO_SAMPLE_RATE, &frames);
	if (!pcm)
		return;
	if (!s->effects) {
		audio_engine_t *engine;
		if (st_audio_runtime_acquire(s->cfg->audio, &engine)
		    || audio_stream_create(&s->effects, engine, 0, 0)) {
			free(pcm);
			return;
		}
	}
	audio_stream_clear(s->effects);
	if (audio_stream_append_take(s->effects, pcm, frames, NULL))
		free(pcm);
}

static void
page(struct mk_terminal *s, enum mk_layout layout)
{
	memset(s->bindings, 0, sizeof(s->bindings));
	s->screen.layout = layout;
	if (layout == MK_FIELD)
		s->screen.scene = NULL;
	s->screen.overlay   = NULL;
	s->screen.territory = false;
	s->screen.inspect   = false;
	memset(s->screen.bars, 0, sizeof(s->screen.bars));
	s->screen.overview = MK_NO_OVERVIEW;
	memset(s->screen.lines, 0, sizeof(s->screen.lines));
}

static void
artwork(struct mk_terminal *s, const char *name, const char *overlay)
{
	if (name && (!s->scene_name || strcmp(name, s->scene_name))) {
		s->scene_name   = name;
		s->scene_loaded = mk_picture_load(name, &s->scene_picture);
	}
	s->screen.scene = name && s->scene_loaded ? &s->scene_picture : NULL;
	if (overlay && (!s->overlay_name || strcmp(overlay, s->overlay_name))) {
		s->overlay_name   = overlay;
		s->overlay_loaded = mk_overlay_load(overlay, &s->scene_overlay);
	}
	s->screen.overlay = overlay && s->overlay_loaded ? &s->scene_overlay : NULL;
}

static void
line(struct mk_terminal *s, unsigned row, const char *fmt, ...)
{
	if (row >= 25)
		return;
	va_list args;
	va_start(args, fmt);
	vsnprintf(s->screen.lines[row], sizeof(s->screen.lines[row]), fmt, args);
	va_end(args);
}

/* Bind a visible label through the end of its row. Bind later labels in
 * reading order so each action owns the text that follows its shortcut. */
static void
button(struct mk_terminal *s, unsigned row, const char *label, int keycode)
{
	const char *start = strstr(s->screen.lines[row], label);
	if (start)
		for (size_t col = (size_t)(start - s->screen.lines[row]); col < 40; ++col)
			s->bindings[row][col] = keycode;
}

static void
list_buttons(struct mk_terminal *s, unsigned start, unsigned rows)
{
	for (unsigned i = 0; i < rows; ++i)
		if (s->screen.lines[start + i][0])
			button(s, start + i, "", MK_LIST_CLICK + (int)i);
}

static void
paint_screen(struct mk_terminal *s)
{
	s->status = st_console_modify_pixels(s->cfg->console, mk_screen_paint, &s->screen);
	if (!s->status)
		s->status = st_console_present(s->cfg->console);
}

/* A repeated arrow retargets the pan from the last displayed position. */
static void
pan_from(struct mk_screen *v, unsigned left, unsigned top)
{
	v->pan_x += 15 * ((int)left - (int)v->left);
	v->pan_y += 15 * ((int)top - (int)v->top);
}

static int
key(struct mk_terminal *s)
{
	if (s->status || s->done)
		return -1;
	struct mk_screen *v = &s->screen;
	int pan_x = v->pan_x, pan_y = v->pan_y;
	uint64_t start = 0;
	if ((pan_x || pan_y) && st_time_monotonic_ms(&start))
		v->pan_x = v->pan_y = 0;
	mk_screen_layout(v);
	paint_screen(s);
	while (!s->status) {
		unsigned wait = 100;
		if (v->pan_x || v->pan_y) {
			uint64_t now;
			s->status = st_time_monotonic_ms(&now);
			if (s->status)
				break;
			uint64_t elapsed = now - start;
			/* Six refreshes over 100 ms, skipping expired frames. */
			int frame = elapsed >= 100 ? 6 : (int)(elapsed * 60 + 30) / 1000;
			int x = pan_x * (6 - frame) / 6, y = pan_y * (6 - frame) / 6;
			if (v->pan_x != x || v->pan_y != y) {
				v->pan_x = x;
				v->pan_y = y;
				paint_screen(s);
				if (s->status)
					break;
				/* Poll input now and measure the next wait after rendering. */
				wait = 0;
			}
			else
				wait = (unsigned)((frame + 1) * 1000 + 30) / 60 - (unsigned)elapsed;
		}
		/* The door may time out between commands. Leave its entire ANSI suffix
		 * in the session queue for the restored terminal. */
		uint8_t b;
		ssize_t n = st_term_session_read_wire(s->session, s, &b, 1, false);
		if (n != IO_ERROR_WOULD_BLOCK) {
			s->done = true;
			if (n < 0)
				s->status = (int)n;
			return -1;
		}
		struct st_console_event e;
		if (!take_input(s, &e))
			s->status = st_console_event_try(s->cfg->console, &e);
		if (s->status == IO_ERROR_WOULD_BLOCK) {
			struct timespec until;
			s->status = st_time_utc_deadline_after_ms(&until, wait);
			if (!s->status)
				s->status = st_console_wait_activity(s->cfg->console,
				    st_connection_activity(s->cfg->connection), &until);
			if (s->status == IO_ERROR_TIMED_OUT)
				s->status = 0;
			continue;
		}
		if (s->status)
			break;
		bool consumed;
		s->status = st_term_session_door_event(s->session, &e, &consumed);
		if (s->status)
			break;
		if (consumed)
			continue;
		s->modifiers = 0;
		switch (e.type) {
			case ST_CONSOLE_EVENT_CLOSE:
				s->close = s->done = true;
				mk_quit(&s->wire);
				return -1;
			case ST_CONSOLE_EVENT_KEY_CODE:
				s->modifiers = e.data.key.modifiers;
				return e.data.key.code;
			case ST_CONSOLE_EVENT_CODEPAGE_BYTE:
				return e.data.codepage_byte;
			case ST_CONSOLE_EVENT_TEXT:
				if (s->screen.layout == MK_SPLASH)
					return 13;
				if (st_codepage_from_unicode(&b, ST_CODEPAGE_CP437, e.data.text.codepoint))
					return b;
				break;
			case ST_CONSOLE_EVENT_MOUSE:
				if (!s->mouse || e.data.mouse.action != ST_CONSOLE_MOUSE_BUTTON)
					break;
				if (e.data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_RIGHT)
					return 27;
				if (!(e.data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT))
					break;
				int mx = e.data.mouse.pixel_x, my = e.data.mouse.pixel_y;
				for (unsigned row = 0; row < 25; ++row) {
					const struct mk_box *r = &s->screen.rows[row];
					if (mx >= r->x && mx < r->x + r->width && my >= r->y
					    && my < r->y + r->height) {
						int binding = s->bindings[row][(mx - r->x) / 6];
						if (binding)
							return binding;
					}
				}
				if (s->screen.overview) {
					int x = e.data.mouse.pixel_x, y = e.data.mouse.pixel_y;
					int ox = 115 - s->map.width / 2, oy = 93 - s->map.height / 2;
					if (s->screen.overview == MK_RADAR
					    && (e.data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT) && x >= ox
					    && x <= ox + s->map.width && y >= oy && y <= oy + s->map.height) {
						unsigned left  = (unsigned)(x - (x > 23 ? 23 : 18));
						unsigned top   = (unsigned)(y - (y > 61 ? 61 : 55));
						unsigned max_x = s->map.width > 15 ? s->map.width - 15u : 0;
						unsigned max_y = s->map.height > 12 ? s->map.height - 12u : 0;
						s->screen.left = left <= max_x ? left : max_x;
						s->screen.top  = top <= max_y        ? top
						                 : s->map.width > 12 ? s->map.width - 12u
						                                     : 0;
						return 13;
					}
					break;
				}
				if (s->screen.layout == MK_FIELD
				    && (e.data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT)
				    && e.data.mouse.pixel_x >= 5 && e.data.mouse.pixel_x < 230
				    && e.data.mouse.pixel_y >= 5 && e.data.mouse.pixel_y < 185) {
					unsigned x = (15 * (int)v->left + v->pan_x + mx - 5) / 15;
					unsigned y = (15 * (int)v->top + v->pan_y + my - 5) / 15;
					if (x < s->map.width && y < s->map.height) {
						s->screen.x = x;
						s->screen.y = y;
						return MK_FIELD_CLICK;
					}
				}
				break;
			default:
				break;
		}
	}
	return -1;
}

static int
command(struct mk_terminal *s)
{
	int k = key(s);
	return k >= 'a' && k <= 'z' ? k - 'a' + 'A' : k;
}

static void
notice(struct mk_terminal *s, const char *msg)
{
	page(s, MK_DIALOG);
	line(s, 2, "%s", msg);
	line(s, 23, "Press a key");
	button(s, 23, "", 13);
	key(s);
}

static bool
prompt(struct mk_terminal *s, const char *label, char *buf, size_t cap, bool secret)
{
	size_t used = 0;
	page(s, MK_PROMPT);
	line(s, 0, "%s", label);
	line(s, 23, "Enter accepts   Esc cancels");
	button(s, 23, "Enter", 13);
	button(s, 23, "Esc", 27);
	for (;;) {
		buf[used] = 0;
		if (secret) {
			memset(s->screen.lines[3], '*', used);
			s->screen.lines[3][used] = 0;
		}
		else
			line(s, 3, "%s", buf);
		int k = key(s);
		if (k < 0 || k == 27)
			return false;
		if (k == 13 || k == 10)
			return true;
		if ((k == 8 || k == 127) && used)
			--used;
		else if (k >= 32 && k <= 255 && k != 127 && used + 1 < cap)
			buf[used++] = (char)k;
	}
}

static unsigned
number(struct mk_terminal *s, const char *what, unsigned max)
{
	char buf[4], *end;
	if (!prompt(s, what, buf, sizeof(buf), false))
		return 0;
	unsigned long n = strtoul(buf, &end, 10);
	return !*end && n <= max ? (unsigned)n : 0;
}

static bool
confirm(struct mk_terminal *s, const char *what)
{
	page(s, MK_DIALOG);
	line(s, 2, "%s", what);
	line(s, 23, "Y Yes   N No");
	button(s, 23, "Y Yes", 'Y');
	button(s, 23, "N No", 'N');
	int k = command(s);
	return k == 'Y' || k == 'O';
}

static bool
wire_ok(struct mk_terminal *s, bool ok)
{
	if (!ok && !s->status)
		s->status = IO_ERROR_IO;
	return ok;
}

static void
show_text(struct mk_terminal *s, uint8_t cmd)
{
	/* A mailbox can span many 500-byte messages. Finish receiving it before
	 * waiting for local input so the door can return to its command loop. */
	FILE *text = tmpfile();
	if (!text) {
		notice(s, "Cannot open a temporary message file");
		return;
	}
	if (!wire_ok(s, mk_text(&s->wire, cmd, text)) || fseek(text, 0, SEEK_SET)) {
		fclose(text);
		return;
	}
	int b = fgetc(text);
	do {
		page(s, MK_DOCUMENT);
		if (cmd == '*')
			artwork(s, "TEMPLE.PIC", NULL);
		unsigned row = 1, col = 0;
		while (row < 23 && b != EOF) {
			if (b == '\n') {
				++row;
				col = 0;
			}
			else if (b >= 32) {
				s->screen.lines[row][col++] = (char)b;
				if (col == 40) {
					col = 0;
					++row;
				}
			}
			b = fgetc(text);
		}
		line(s, 24, b != EOF ? "More   Esc closes" : "Press a key");
		if (key(s) == 27)
			break;
	} while (!s->done && !s->status && b != EOF);
	fclose(text);
}

static void
center(struct mk_terminal *s, unsigned x, unsigned y)
{
	struct mk_screen *v = &s->screen;
	v->x                = x < s->map.width ? x : s->map.width - 1u;
	v->y                = y < s->map.height ? y : s->map.height - 1u;
	v->left             = v->x > 7 ? v->x - 7 : 0;
	v->top              = v->y > 6 ? v->y - 6 : 0;
	if (v->left + 15 > s->map.width)
		v->left = s->map.width > 15 ? s->map.width - 15u : 0;
	if (v->top + 12 > s->map.height)
		v->top = s->map.height > 12 ? s->map.height - 12u : 0;
}

static bool
direction(int k, int *dx, int *dy)
{
	*dx = *dy = 0;
	switch (k) {
		case ST_CONSOLE_KEY_LEFT:
		case '4':
			*dx = -1;
			break;
		case ST_CONSOLE_KEY_RIGHT:
		case '6':
			*dx = 1;
			break;
		case ST_CONSOLE_KEY_DOWN:
		case '2':
			*dy = 1;
			break;
		case ST_CONSOLE_KEY_UP:
		case '8':
			*dy = -1;
			break;
		case ST_CONSOLE_KEY_HOME:
		case '7':
			*dx = *dy = -1;
			break;
		case ST_CONSOLE_KEY_PAGE_UP:
		case '9':
			*dx = 1;
			*dy = -1;
			break;
		case ST_CONSOLE_KEY_END:
		case '1':
			*dx = -1;
			*dy = 1;
			break;
		case ST_CONSOLE_KEY_PAGE_DOWN:
		case '3':
			*dx = *dy = 1;
			break;
		default:
			return false;
	}
	return true;
}

static unsigned
pan_limit(int n, unsigned map, unsigned window)
{
	int end = map > window ? (int)(map - window) : 0;
	return (unsigned)(n < 0 ? 0 : n > end ? end : n);
}

static int
map_list(struct mk_terminal *s, bool creating)
{
	if (!wire_ok(s, mk_catalogue(&s->wire, &s->catalogue)) || !s->catalogue.count)
		return -1;
	unsigned selection = 0;
	for (;;) {
		page(s, MK_DIALOG);
		artwork(s, "FOND.PIC", NULL);
		line(s, 0, "Metal Knights battlefields");
		unsigned first = selection / 15 * 15;
		for (unsigned i = first; i < first + 15 && i < s->catalogue.count; ++i)
			line(s, 2 + i - first, "%c %-12.12s %.23s", i == selection ? '>' : ' ',
			    s->catalogue.entries[i], s->catalogue.entries[i] + 12);
		line(s, 19, "%.22s", s->catalogue.entries[selection] + 46);
		line(s, 23, "Arrows select   V preview   Esc back");
		line(s, 24, creating ? "Enter chooses battlefield" : "Enter previews battlefield");
		list_buttons(s, 2, 15);
		int k = command(s);
		if (k >= MK_LIST_CLICK && k < MK_LIST_CLICK + 15) {
			unsigned picked = first + (unsigned)(k - MK_LIST_CLICK);
			k               = picked == selection ? 13 : 0;
			selection       = picked;
		}
		if (k < 0 || k == 27)
			return -1;
		if (k == ST_CONSOLE_KEY_UP && selection)
			--selection;
		if (k == ST_CONSOLE_KEY_DOWN && selection + 1 < s->catalogue.count)
			++selection;
		if (k == 13 && creating)
			return (int)selection;
		if (k == 'V' || k == 13) {
			const uint8_t *name = s->catalogue.entries[selection];
			if (!mk_map_cached(s->cfg->mk_directory, name, &s->map)) {
				enum mk_result r = mk_battlefield(&s->wire, (int)selection, &s->map);
				if (r == MK_MISSING) {
					notice(s, "Battlefield unavailable");
					continue;
				}
				if (!wire_ok(s, r == MK_OK))
					return -1;
				mk_cache_map(s->cfg->mk_directory, name, 0, &s->map);
			}
			page(s, MK_FIELD);
			s->screen.game = NULL;
			center(s, s->map.width / 2, s->map.height / 2);
			line(s, 23, "%.12s  %ux%u", name, s->map.width, s->map.height);
			line(s, 24, "Arrows pan   Esc returns");
			for (;;) {
				int move = key(s), dx, dy;
				if (!direction(move, &dx, &dy))
					break;
				unsigned x = pan_limit((int)s->screen.x + dx * 7, s->map.width, 1);
				unsigned y = pan_limit((int)s->screen.y + dy * 6, s->map.height, 1);
				unsigned left = s->screen.left, top = s->screen.top;
				center(s, x, y);
				pan_from(&s->screen, left, top);
			}
			s->screen.pan_x = s->screen.pan_y = 0;
			s->screen.game = &s->game;
		}
	}
}

static bool
codename(struct mk_terminal *s, uint8_t dest[12], const struct mk_summary *info)
{
	char buf[13];
	while (prompt(s, "Choose a codename (3-12 characters)", buf, sizeof(buf), false)) {
		if (strlen(buf) < 3)
			continue;
		bool capital = true;
		for (char *p = buf; *p; ++p) {
			*p      = capital ? (char)ascii_to_upper((uint8_t)*p) : (char)ascii_to_lower((uint8_t)*p);
			capital = *p == ' ' || *p == '-' || *p == '\'';
		}
		bool duplicate = false;
		for (unsigned i = 0; info && i < info->count; ++i) {
			char other[14] = {0};
			memcpy(other, info->names[i], 13);
			duplicate |= !ascii_case_compare(other, buf);
		}
		if (!duplicate) {
			memset(dest, 0, 12);
			memcpy(dest, buf, strlen(buf));
			return true;
		}
		notice(s, "Codename already in use");
	}
	return false;
}

static bool
enrollment_available(struct mk_terminal *s)
{
	unsigned enrolled = 0;
	for (unsigned id = 1; id < 256; ++id)
		enrolled += s->lobby.games[2][id];
	if (enrolled < s->caller.caller_limit)
		return true;
	notice(s, "You have reached your game limit");
	return false;
}

static void
create_game(struct mk_terminal *s)
{
	uint8_t name[12];
	char    password[9] = {0};
	if (s->lobby.total >= s->caller.game_limit) {
		notice(s, "The BBS game list is full");
		return;
	}
	if (!enrollment_available(s) || !codename(s, name, NULL))
		return;
	int map = map_list(s, true);
	if (map < 0)
		return;
	unsigned seats = number(s, "Maximum players (3-10)", 10);
	if (seats < 3 || !prompt(s, "Game password (Enter for none)", password, sizeof(password), true))
		return;
	/* Erase any characters deleted while editing the fixed-width password. */
	memset(password + strlen(password), 0, sizeof(password) - strlen(password));
	wire_ok(s,
	    mk_create(&s->wire, name, s->catalogue.entries[map], (uint8_t)seats, (const uint8_t *)password));
}

static void
inspect(struct mk_terminal *s, unsigned id, bool join)
{
	struct mk_summary info;
	enum mk_result    r = mk_summary(&s->wire, (uint8_t)id, &info);
	if (r == MK_BUSY || r == MK_MISSING) {
		notice(s, r == MK_BUSY ? "Game is locked by another player" : "Game is unavailable");
		return;
	}
	if (!wire_ok(s, r == MK_OK))
		return;
	page(s, MK_SUMMARY);
	line(s, 0, "Game %u", id);
	line(s, 1, "Warfield: %.13s", info.map);
	line(s, 2, "Max: %u players", info.seats);
	line(s, 3, "Players:");
	for (unsigned i = 0; i < info.count; ++i)
		line(s, 4 + i, "%.13s", info.names[i]);
	bool vacancy = join && info.slot == info.count && info.count < info.seats;
	line(s, 24, vacancy ? "Join this game?  Y Yes    N No" : "Press a key");
	button(s, 24, vacancy ? "Y Yes" : "", vacancy ? 'Y' : 13);
	if (vacancy)
		button(s, 24, "N No", 'N');
	int k = command(s);
	if (!vacancy || (k != 'Y' && k != 'O') || !enrollment_available(s))
		return;
	if (info.password[0]) {
		char password[9], expected[10] = {0};
		memcpy(expected, info.password, 9);
		if (!prompt(s, "Game password", password, sizeof(password), true))
			return;
		if (ascii_case_compare(expected, password)) {
			notice(s, "Incorrect password");
			return;
		}
	}
	uint8_t name[12];
	if (codename(s, name, &info))
		wire_ok(s, mk_join(&s->wire, (uint8_t)id, name));
}

static bool
activate(struct mk_terminal *s, unsigned slot)
{
	struct mk_unit *u = &s->game.unit[slot];
	if (!slot || !u->strength || u->owner != s->game.slot || u->piece < 10
	    || (u->spent && u->spent >= u->speed))
		return false;
	s->active = s->selected = slot;
	u->hold                 = 0;
	center(s, u->x, u->y);
	return wire_ok(s, mk_notify(&s->wire, 'P'));
}

static void
shop(struct mk_terminal *s, unsigned slot, unsigned first, unsigned last)
{
	if (!wire_ok(s, mk_notify(&s->wire, 'H')))
		return;
	unsigned                sel = first;
	const struct mk_player *p   = &s->game.player[s->game.slot];
	for (;;) {
		page(s, MK_SHOP);
		line(s, 0, "%s", first == 0 ? "Ground Units" : first == 19 ? "Navy" : "Air Force");
		line(s, 22, "Budget: %u$", p->budget);
		line(s, 1, "Grd Air Def Ran Spd Cst");
		unsigned start = first + (sel - first) / 8 * 8;
		for (unsigned i = start; i <= last && i < start + 8 && mk_available(p, i); ++i) {
			const struct mk_type *type = &mk_types[i];
			line(s, 2 + i - start, "   %-13.13s %3u %3u %3u %3u %3u %3u",
			    i < 33 ? type->name : "Unknown", type->ground, type->air, type->defense, type->range,
			    type->speed, type->price);
		}
		s->screen.shop_start    = start;
		s->screen.shop_selected = sel;
		line(s, 23, "Arrows select   Enter buys   Esc back");
		list_buttons(s, 2, 8);
		int k = command(s);
		if (k >= MK_LIST_CLICK && k < MK_LIST_CLICK + 8) {
			unsigned picked = start + (unsigned)(k - MK_LIST_CLICK);
			k               = picked == sel ? 13 : 0;
			sel             = picked;
		}
		if (k < 0 || k == 27)
			return;
		if (k == ST_CONSOLE_KEY_UP && sel > first)
			--sel;
		if (k == ST_CONSOLE_KEY_DOWN && sel < last && mk_available(p, sel + 1))
			++sel;
		if (k == 13) {
			unsigned bought = mk_purchase(&s->game, slot, sel);
			if (bought) {
				effect(s, "FRIC.SND");
				activate(s, bought);
				return;
			}
			notice(s, "Purchase unavailable");
		}
	}
}

static void
site_menu(struct mk_terminal *s, unsigned slot, unsigned truck)
{
	struct mk_game            *g    = &s->game;
	struct mk_unit            *u    = &g->unit[slot];
	const struct mk_site_type *site = mk_site(u->piece);
	if (!site)
		return;
	if (!truck)
		for (unsigned i = 1; i <= g->last; ++i)
			if (g->unit[i].strength && g->unit[i].piece >= 10 && g->unit[i].x == u->x
			    && g->unit[i].y == u->y)
				truck = i;
	for (;;) {
		page(s, MK_SITE);
		const char *scene = u->piece == 0   ? "BOIS.PIC"
		                    : u->piece == 2 ? "MINE.PIC"
		                    : u->piece == 7 ? (u->air ? "PTRLUSIN.PIC" : "PETROLE.PIC")
		                                    : (u->air ? "ORUSINE.PIC" : "OR.PIC");
		artwork(s, NULL, scene);
		line(s, 0, "%.13s   %u tons", u->name, u->ground);
		line(s, 2, "Factory %s", u->air ? "built" : "available");
		line(s, 3, "Treasury %u", g->player[g->slot].budget);
		if (truck)
			line(s, 5, "%.13s cargo %u tons", g->unit[truck].name, g->unit[truck].special);
		line(s, 8, "F Factory (%u credits)", site->price);
		line(s, 9, "L Load five tons");
		line(s, 10, "U Unload five tons");
		button(s, 8, "F Factory", 'F');
		button(s, 9, "L Load", 'L');
		button(s, 10, "U Unload", 'U');
		line(s, 23, "Esc returns to battlefield");
		int k = command(s);
		if (k < 0 || k == 27)
			return;
		if ((k == 'L' || k == 'U') && !mk_freight(g, slot, truck, k == 'L'))
			notice(s, "Cannot transfer five tons");
		if (k == 'F' && !u->air && g->player[g->slot].budget >= site->price
		    && confirm(s, "Build this site's factory?")) {
			g->player[g->slot].budget -= site->price;
			u->air = 1;
		}
	}
}

static void
university(struct mk_terminal *s, unsigned slot)
{
	const struct mk_player *p = &s->game.player[s->game.slot];
	if (s->game.unit[slot].range) {
		notice(s, "This city already has a university.");
		return;
	}
	if (p->plans[0] + p->queued[2] >= 19 && p->plans[1] + p->queued[1] >= 26
	    && p->plans[2] + p->queued[0] >= 34) {
		notice(s, "All research branches are complete.");
		return;
	}
	static const char *const names[] = {"Ground", "Navy", "Air"};
	static const char        keys[]  = "GNA";
	page(s, MK_DIALOG);
	artwork(s, "VILLE.PIC", NULL);
	line(s, 0, "University research   Credits %u", p->budget);
	for (unsigned i = 0; i < 3; ++i) {
		unsigned cost = mk_research_price(p, (enum mk_branch)i);
		if (cost)
			line(s, 3 + i, "%c  %-8s %u credits", keys[i], names[i], cost);
		else
			line(s, 3 + i, "%c  %-8s unavailable", keys[i], names[i]);
		button(s, 3 + i, "", keys[i]);
	}
	line(s, 23, "Esc returns to buildings");
	button(s, 23, "", 27);
	int k = command(s);
	if (k != 'G' && k != 'N' && k != 'A')
		return;
	enum mk_branch branch = k == 'G' ? MK_GROUND : k == 'N' ? MK_NAVY : MK_AIR;
	unsigned       cost   = mk_research_price(p, branch);
	if (!cost)
		notice(s, "This branch is unavailable.");
	else if (p->budget < cost)
		notice(s, "Insufficient credits.");
	else {
		char msg[41];
		snprintf(msg, sizeof(msg), "Order %s research for %u?", names[branch], cost);
		if (confirm(s, msg) && mk_order_research(&s->game, slot, branch))
			effect(s, "UNIVERS.SND");
	}
}

static void
buildings(struct mk_terminal *s, unsigned slot)
{
	struct mk_unit   *u = &s->game.unit[slot];
	struct mk_player *p = &s->game.player[s->game.slot];
	for (;;) {
		page(s, MK_DIALOG);
		artwork(s, "VILLE.PIC", NULL);
		line(s, 0, "%.13s buildings   Credits %u", u->name, p->budget);
		line(s, 2, "F Farm   %u credits (%u built)", 20 + 10u * u->special, u->special);
		line(s, 3, "B Bank   %s", u->speed ? "already built" : "40 credits");
		line(s, 4, "M Military factory   %s", u->transport ? "sell for 75" : "150 credits");
		line(s, 5, "U University");
		line(s, 23, "Esc returns to city");
		button(s, 2, "F", 'F');
		button(s, 3, "B", 'B');
		button(s, 4, "M", 'M');
		button(s, 5, "U", 'U');
		button(s, 23, "Esc", 27);
		int k = command(s);
		if (k < 0 || k == 27)
			return;
		if (k == 'B' && !u->speed && p->budget >= 40 && confirm(s, "Build a bank for 40 credits?")) {
			p->budget -= 40;
			u->speed = 1;
		}
		else if (k == 'M') {
			if (u->transport && confirm(s, "Sell military factory for 75 credits?")) {
				u->transport = 0;
				p->budget += 75;
			}
			else if (!u->transport && p->budget >= 150
				 && confirm(s, "Build military factory for 150?")) {
				u->transport = 1;
				p->budget -= 150;
			}
		}
		else if (k == 'F' && confirm(s, "Build a farm?")) {
			unsigned farms = u->special;
			if (wire_ok(s, mk_build_farm(&s->wire, &s->game, &s->map, slot)) && farms == u->special)
				notice(s, "Cannot build a farm here");
		}
		else if (k == 'U')
			university(s, slot);
	}
}

static void
city_tax(struct mk_terminal *s, struct mk_unit *u)
{
	char input[4], *end;
	if (!prompt(s, "New tax rate (0-100 percent)", input, sizeof(input), false) || !*input)
		return;
	unsigned long tax = strtoul(input, &end, 10);
	if (*end || tax > 100)
		return;
	if (u->piece == 3) {
		for (unsigned i = 1; i <= s->game.last; ++i) {
			struct mk_unit *city = &s->game.unit[i];
			if (mk_city(city->piece) && city->owner == s->game.slot)
				city->air = (uint16_t)tax;
		}
	}
	else
		u->air = (uint16_t)tax;
}

static void
rename_city(struct mk_terminal *s, unsigned slot)
{
	char buf[13];
	while (prompt(s, "New city name", buf, sizeof(buf), false) && *buf) {
		bool capital = true, duplicate = false;
		for (char *p = buf; *p; ++p) {
			*p      = capital ? (char)ascii_to_upper((uint8_t)*p) : (char)ascii_to_lower((uint8_t)*p);
			capital = *p == ' ' || *p == '-' || *p == '\'';
		}
		for (unsigned i = 1; i <= s->game.last; ++i) {
			struct mk_unit *u = &s->game.unit[i];
			if (i != slot && u->owner == s->game.slot && mk_city(u->piece)
			    && !ascii_case_compare((char *)u->name, buf))
				duplicate = true;
		}
		if (!duplicate) {
			memcpy(s->game.unit[slot].name, buf, strlen(buf) + 1);
			return;
		}
		notice(s, "You already have a city with that name");
	}
}

static void
structure(struct mk_terminal *s, unsigned slot)
{
	struct mk_unit   *u = &s->game.unit[slot];
	struct mk_player *p = &s->game.player[s->game.slot];
	if (mk_city(u->piece)) {
		if (!wire_ok(s, mk_notify(&s->wire, 'V')))
			return;
		u->special = (uint16_t)mk_farm_count(u, &s->map);
	}
	for (;;) {
		page(s, u->piece == 3 ? MK_BASE : MK_CITY);
		artwork(s, u->piece == 3 ? "BASE.PIC" : "VILLE.PIC", NULL);
		line(s, 0, "City %.13s", u->name);
		line(s, 1, "Budget:");
		line(s, 2, "%u$", p->budget);
		bool factory = u->piece == 3 || u->transport;
		if (factory) {
			line(s, 3, "Ground Units (G)");
			line(s, 4, "Navy (N)");
			line(s, 5, "Air Force (A)");
		}
		else if (u->range >= 51 && u->range < 85)
			line(s, 3, "Buy %s (G)", mk_types[u->range - 50].name);
		else if (u->range)
			line(s, 3, "Research in progress");
		line(s, 7, u->piece == 3 ? "Fortify the Base (F)" : "Fortify the City (F)");
		if (u->piece == 3) {
			line(s, 8, p->radar ? "Radar installed" : "Buy a Radar (R)");
			unsigned cities = 0, owned = 0, units = 0;
			for (unsigned i = 1; i <= s->game.last; ++i) {
				const struct mk_unit *other = &s->game.unit[i];
				if (!other->strength)
					continue;
				if (mk_city(other->piece)) {
					++cities;
					owned += other->owner == s->game.slot;
				}
				else if (other->piece >= 10 && other->owner == s->game.slot)
					++units;
			}
			line(s, 13, "Nbr of cities:");
			line(s, 14, "%u", owned);
			line(s, 15, "%% of cities:");
			line(s, 16, "%u%%", cities ? 100 * owned / cities : 0);
			line(s, 17, "Nbr of Units:");
			line(s, 18, "%u", units);
		}
		else {
			line(s, 9, "Buildings Menu (B)");
			line(s, 12, "Rename city (E)");
			line(s, 10, "Unload Truck (U)");
			line(s, 13, "Population:");
			line(s, 14, "%u", u->ground * 10u);
			line(s, 15, "Taxation:");
			line(s, 16, "%u%%", u->air);
			line(s, 17, "Qty of Food:");
			line(s, 18, "%dt", (int)(u->experience ^ 128u) - 128);
		}
		line(s, 11, u->piece == 3 ? "Change city tax (T)" : "Change Tax Rate (T)");
		button(s, 3, factory ? "Ground" : "Buy", 'G');
		button(s, 4, "Navy", 'N');
		button(s, 5, "Air Force", 'A');
		button(s, 7, "Fortify", 'F');
		button(s, 8, "", 'R');
		button(s, 9, "Buildings", 'B');
		button(s, 12, "Rename", 'E');
		button(s, 10, "Unload", 'U');
		button(s, 11, "Change", 'T');
		line(s, 24, "Esc returns");
		button(s, 24, "", 27);
		int k = command(s);
		if (k == 'R' && u->piece == 3) {
			if (p->radar || p->budget < 150) {
				notice(s, p->radar ? "Radar already installed" : "Insufficient credits");
				continue;
			}
			if (confirm(s, "Buy radar for 150 credits?") && wire_ok(s, mk_buy_radar(&s->wire))) {
				effect(s, "FRIC.SND");
				p->radar = 1;
				p->budget -= 150;
			}
		}
		else if (k == 'F') {
			unsigned hp = u->strength <= 8 ? u->strength : 0;
			unsigned cost =
			    u->piece == 3 ? (u->defense ? 6 * (8 - hp) : 50) : (u->defense ? 5 * (8 - hp) : 40);
			char msg[41];
			snprintf(msg, sizeof(msg), "Fortify for %u credits?", cost);
			if (cost && p->budget >= cost && confirm(s, msg)) {
				u->defense  = u->piece == 3 ? 8 : 1;
				u->strength = 8;
				p->budget -= (uint16_t)cost;
			}
		}
		else if (k == 'B' && u->piece != 3)
			buildings(s, slot);
		else if (k == 'T')
			city_tax(s, u);
		else if (k == 'E' && u->piece != 3)
			rename_city(s, slot);
		else if (k == 'U' && u->piece != 3) {
			char     msg[41];
			unsigned amount = mk_sell_freight(&s->game, slot);
			snprintf(msg, sizeof(msg), "Freight sold for %u credits", amount);
			notice(s, msg);
		}
		else if (k == 'G' && !factory && u->range >= 51 && u->range < 85) {
			if (confirm(s, "Buy the discovered unit?")) {
				unsigned bought = mk_purchase(&s->game, slot, u->range - 50);
				if (bought) {
					activate(s, bought);
					return;
				}
				notice(s, "Insufficient credits or unit slots");
			}
		}
		else if (factory && (k == 'G' || k == 'N' || k == 'A')) {
			shop(s, slot, k == 'G' ? 0 : k == 'N' ? 19 : 25, k == 'G' ? 18 : k == 'N' ? 24 : 34);
			if (s->active)
				return;
		}
		else if (k < 0 || k == 27)
			return;
	}
}

static void
radar(struct mk_terminal *s, enum mk_overview mode)
{
	struct mk_screen *v = &s->screen;
	if (mode == MK_RADAR && !s->game.player[s->game.slot].radar) {
		notice(s, "Buy radar at your base first");
		return;
	}
	unsigned cx = v->x - v->left, cy = v->y - v->top;
	for (;;) {
		page(s, MK_FIELD);
		v->overview = mode;
		if (mode == MK_SATELLITE)
			line(s, 0, "%.12s", s->summary.map);
		if (mode == MK_RADAR) {
			for (unsigned i = 0; i < s->game.count; ++i)
				line(s, 2 + i, "%.10s", s->game.player[i].name);
		}
		else {
			line(s, 2, "Grass");
			line(s, 3, "Forest");
			line(s, 4, "Mont/Road");
			line(s, 5, "Water");
			line(s, 6, "Desert");
			line(s, 7, "Snow");
			line(s, 8, "Cities");
			line(s, 9, "Resources");
		}
		line(s, 24, "Arrows pan   Esc returns");
		int k = command(s), dx, dy;
		if (k == 13 || k == 27 || k < 0)
			break;
		if (direction(k, &dx, &dy)) {
			unsigned left = v->left, top = v->top;
			v->left = pan_limit((int)v->left + 2 * dx, s->map.width, 15);
			v->top  = pan_limit((int)v->top + 2 * dy, s->map.height, 12);
			pan_from(v, left, top);
		}
	}
	v->pan_x = v->pan_y = 0;
	v->x = v->left + cx;
	v->y = v->top + cy;
	if (v->x >= s->map.width)
		v->x = s->map.width - 1u;
	if (v->y >= s->map.height)
		v->y = s->map.height - 1u;
	v->overview = MK_NO_OVERVIEW;
}

static bool
battle_prompt(void *ctx, const char *msg)
{
	return confirm(ctx, msg);
}

static void
resolve_attack(struct mk_terminal *s, unsigned target, unsigned x, unsigned y, bool step)
{
	struct mk_game *g        = &s->game;
	struct mk_unit *u        = &g->unit[s->active];
	uint8_t         strength = u->strength, defender = target ? g->unit[target].strength : 0;
	unsigned        owner = target ? g->unit[target].owner : 0;
	if (!wire_ok(s, mk_attack(&s->battle, g, &s->map, s->active, target, x, y, step)))
		return;
	if (target && owner != g->unit[target].owner)
		effect(s, "CONQUETE.SND");
	else if (strength != u->strength || (target && defender != g->unit[target].strength))
		effect(s, "EXPLSN.SND");
	if (s->battle.freight)
		site_menu(s, s->battle.freight, s->active);
	else if (s->battle.inspect) {
		struct mk_unit *city = &g->unit[s->battle.inspect];
		if (wire_ok(s, mk_notify(&s->wire, 'V'))) {
			city->special = (uint16_t)mk_farm_count(city, &s->map);
			page(s, MK_DIALOG);
			line(s, 0, "%.13s", city->name);
			line(s, 2, "Population %u   Tax %u%%", city->ground * 10u, city->air);
			line(s, 3, "Food %u   Farms %u", city->experience, city->special);
			line(s, 24, "Press a key");
			key(s);
		}
	}
	else if (g->player[g->slot].status == 3) {
		effect(s, "FIN.SND");
		page(s, MK_VICTORY);
		artwork(s, "FIN.PIC", NULL);
		line(s, 0, "Victory!");
		line(s, 24, "Save your turn to record your score");
		button(s, 24, "", 13);
		key(s);
	}
	else if (target && (strength != u->strength || defender != g->unit[target].strength)) {
		page(s, MK_DIALOG);
		line(s, 0, "Battle at %u,%u", x, y);
		line(s, 2, "%.13s  %u -> %u", u->name, strength, u->strength);
		line(s, 3, "%.13s  %u -> %u", g->unit[target].name, defender, g->unit[target].strength);
		line(s, 24, "Press a key");
		key(s);
	}
	center(s, u->x, u->y);
	if (!u->strength || (u->spent && u->spent >= u->speed) || g->player[g->slot].status)
		s->active = 0;
}

static void
aim(struct mk_terminal *s)
{
	struct mk_unit *u = &s->game.unit[s->active];
	if (!u->ground && !u->air)
		return;
	center(s, u->x, u->y);
	for (;;) {
		page(s, MK_FIELD);
		line(s, 0, "Attack");
		line(s, 2, "%.11s", u->name);
		line(s, 4, "Range %u", u->range);
		line(s, 23, "Arrows aim   Enter fires   Esc cancels");
		int k = command(s), dx, dy;
		int x = (int)s->screen.x, y = (int)s->screen.y;
		if (k == 13 || k == ' ' || k == MK_FIELD_CLICK) {
			x = (int)s->screen.x;
			y = (int)s->screen.y;
			if (abs(x - u->x) <= u->range && abs(y - u->y) <= u->range) {
				unsigned target = mk_inspect_slot(&s->game, (unsigned)x, (unsigned)y);
				resolve_attack(s, target, (unsigned)x, (unsigned)y, false);
				return;
			}
		}
		else if (k < 0 || k == 27) {
			center(s, u->x, u->y);
			return;
		}
		else if (direction(k, &dx, &dy)) {
			x += dx;
			y += dy;
			if (x >= 0 && x < s->map.width && y >= 0 && y < s->map.height && abs(x - u->x) <= u->range
			    && abs(y - u->y) <= u->range)
				center(s, (unsigned)x, (unsigned)y);
		}
	}
}

static void
treaties(struct mk_terminal *s)
{
	struct mk_game   *g = &s->game;
	struct mk_player *p = &g->player[g->slot];
	for (unsigned i = 0; i < g->count; ++i) {
		if (p->diplomacy[i] == 2) {
			char question[41];
			snprintf(question, sizeof(question), "Treaty with %.12s for %u?", g->player[i].name,
			    p->treaty[i]);
			bool yes = confirm(s, question);
			if (s->done || s->status)
				return;
			mk_answer_offer(g, i, yes);
		}
	}
	unsigned selected = 0;
	for (;;) {
		page(s, MK_TREATIES);
		artwork(s, "PAIX.PIC", NULL);
		line(s, 0, "PEACE TREATY");
		line(s, 1, "Treasury %u", p->budget);
		for (unsigned i = 0; i < g->count; ++i) {
			static const char *const state[] = {"Neutral", "Hostile", "Offered", "Allied", "Broken"};
			unsigned                 rel     = p->diplomacy[i];
			line(s, 2 + i, "%c %-12.12s %-8s %3u", selected == i ? '>' : ' ', g->player[i].name,
			    i == g->slot ? "You"
			    : rel < 5    ? state[rel]
					 : "Unknown",
			    p->treaty[i]);
		}
		line(s, 22, "Enter offers   B breaks");
		line(s, 24, "Esc returns to battlefield");
		list_buttons(s, 2, 10);
		int k = command(s);
		if (k >= MK_LIST_CLICK && k < MK_LIST_CLICK + 10) {
			unsigned picked = 0 + (unsigned)(k - MK_LIST_CLICK);
			k               = picked == selected ? 13 : 0;
			selected        = picked;
		}
		if (k < 0 || k == 27)
			return;
		if (k == ST_CONSOLE_KEY_UP && selected)
			--selected;
		else if (k == ST_CONSOLE_KEY_DOWN && selected + 1 < g->count)
			++selected;
		else if (k == 'B' && p->diplomacy[selected] == 3) {
			char question[41];
			snprintf(question, sizeof(question), "Break treaty for %u credits?",
			    p->treaty[selected] * 2u);
			if (confirm(s, question) && !mk_break_treaty(g, selected))
				notice(s, "Insufficient funds to break treaty");
		}
		else if (k == 13 && selected != g->slot && !g->player[selected].status) {
			char amount[4], *end;
			if (!prompt(s, "Offer how many credits?", amount, sizeof(amount), false) || !*amount)
				continue;
			unsigned long value = strtoul(amount, &end, 10);
			if (*end || value > 999 || !mk_offer(g, selected, (unsigned)value))
				notice(s, "Treaty offer unavailable");
		}
	}
}

static void
compose_mail(struct mk_terminal *s)
{
	struct mk_game *g         = &s->game;
	unsigned        recipient = number(s, "Send mail to player number", g->count);
	if (!recipient)
		return;
	uint8_t msg[501];
	int    header = snprintf((char *)msg, sizeof(msg), "     Message from %.13s\n\n", g->player[g->slot].name);
	size_t n      = (size_t)header;
	for (;;) {
		page(s, MK_DOCUMENT);
		line(s, 0, "To %.13s", g->player[recipient - 1].name);
		unsigned row = 2, col = 0;
		for (size_t i = (size_t)header; i < n; ++i) {
			if (msg[i] == '\n' || col == 40) {
				col = 0;
				if (++row == 21) {
					memmove(s->screen.lines[2], s->screen.lines[3],
					    18 * sizeof(s->screen.lines[0]));
					memset(s->screen.lines[20], 0, sizeof(s->screen.lines[20]));
					row = 20;
				}
			}
			if (msg[i] != '\n')
				s->screen.lines[row][col++] = (char)msg[i];
		}
		line(s, 22, "%zu bytes available", 499 - n);
		line(s, 24, "Enter new line   Esc finish");
		int k = key(s);
		if (k < 0)
			return;
		if (k == 27) {
			if (n > (size_t)header && confirm(s, "Send this message now?")) {
				msg[n++] = 27;
				wire_ok(s, mk_mail(&s->wire, (uint8_t)(recipient - 1), msg, n));
			}
			return;
		}
		if (k == 8 || k == 127) {
			if (n > (size_t)header)
				--n;
		}
		else if (n < 499) {
			if (k == 13 || k == 10)
				msg[n++] = '\n';
			else if (k >= 32 && k <= 255 && k != 254)
				msg[n++] = (uint8_t)k;
		}
	}
}

static void
city_jump(struct mk_terminal *s, bool starvation)
{
	unsigned        slot = 0;
	struct mk_game *g    = &s->game;
	if (starvation)
		slot = s->selected = mk_starving_city(g, s->selected);
	else {
		char name[14] = {0};
		prompt(s, "Find city by name", name, sizeof(name), false);
		if (s->done || s->status)
			return;
		for (unsigned i = 1; i <= g->last; ++i)
			if (g->unit[i].owner == g->slot && mk_city(g->unit[i].piece)
			    && !ascii_case_ncompare((const char *)g->unit[i].name, name, strlen(name))) {
				slot = i;
				break;
			}
		if (!slot) {
			notice(s, "You don't have such a city!");
			return;
		}
	}
	s->active = 0;
	center(s, g->unit[slot].x, g->unit[slot].y);
	if ((int)s->screen.y > (int)s->map.height - 6) {
		unsigned top  = starvation ? 88 : s->map.width > 12 ? s->map.width - 12u : 0;
		s->screen.top = pan_limit((int)top, s->map.height, 12);
	}
}

static void
city_report(struct mk_terminal *s, bool budgets)
{
	unsigned i = 1, page_size = budgets ? 12 : 8;
	int      total = 0;
	do {
		page(s, budgets ? MK_BUDGET : MK_FACILITIES);
		line(s, 0, budgets ? "City Budget" : "City Buildings");
		line(s, 2,
		    budgets ? "City         Pop   Tax  Food Income" : "City        Bank  Factory University");
		unsigned row = 0;
		while (row < page_size && i <= s->game.last) {
			struct mk_unit *u = &s->game.unit[i++];
			if (u->owner != s->game.slot || !mk_city(u->piece))
				continue;
			if (budgets) {
				struct mk_forecast       f       = mk_city_forecast(u);
				static const char *const flags[] = {"", "FALL", "STARVE", "REVOLT"};
				char                     people[12];
				snprintf(people, sizeof(people), "%d", f.population * 10);
				int food = (int)(u->experience ^ 128u) - 128;
				line(s, 4 + row, "%-12.12s%6s %3u%% %3d%c %4d$", u->name,
				    f.condition ? flags[f.condition] : people, u->air, food,
				    food == f.food  ? ' '
				    : food < f.food ? '+'
						    : '-',
				    f.income);
				total += f.income;
			}
			else {
				if (!u->speed && !u->transport && u->range <= 50)
					continue;
				const char *university = u->range <= 50   ? "No"
				                         : u->range <= 82 ? mk_types[u->range - 50].name
				                                          : "Unknown";
				line(s, 4 + row, "%-12.12s%-6s%-8s%.10s", u->name, u->speed ? "Yes" : "No",
				    u->transport ? "Yes" : "No", university);
			}
			++row;
		}
		if (budgets)
			line(s, 21, "Forecast income  %+d", total);
		line(s, 24, i <= s->game.last ? "More   Esc closes" : "Press a key");
		int k = key(s);
		if (k < 0 || k == 27)
			break;
	} while (i <= s->game.last);
}

static void
stacked_units(struct mk_terminal *s)
{
	unsigned slots[1024], count = 0;
	bool     friendly = false;
	for (unsigned i = 1; i <= s->game.last; ++i) {
		const struct mk_unit *u = &s->game.unit[i];
		if (u->x != s->screen.x || u->y != s->screen.y || !u->strength || u->piece < 10)
			continue;
		slots[count++] = i;
		friendly |= u->owner == s->game.slot;
	}
	if (!friendly)
		return;
	unsigned selected = 0;
	for (;;) {
		page(s, MK_DIALOG);
		line(s, 0, "Select a unit     %u,%u", s->screen.x, s->screen.y);
		line(s, 2, "Unit             Player          Moves");
		unsigned start = selected / 8 * 8;
		for (unsigned i = start; i < count && i < start + 8; ++i) {
			const struct mk_unit *u    = &s->game.unit[slots[i]];
			int                   left = u->speed ? (int)u->speed - u->spent : !u->spent;
			line(s, 4 + i - start, "%c %-13.13s %-13.13s  %3d", i == selected ? '>' : ' ', u->name,
			    u->owner < s->game.count ? (char *)s->game.player[u->owner].name : "",
			    left < 0 ? 0 : left);
		}
		line(s, 23, "Arrows select   Enter activates");
		list_buttons(s, 4, 8);
		int k = key(s);
		if (k >= MK_LIST_CLICK && k < MK_LIST_CLICK + 8) {
			unsigned picked = start + (unsigned)(k - MK_LIST_CLICK);
			k               = picked == selected ? 13 : 0;
			selected        = picked;
		}
		if (k < 0 || k == 27)
			return;
		if ((k == ST_CONSOLE_KEY_DOWN || k == ST_CONSOLE_KEY_RIGHT) && selected + 1 < count)
			++selected;
		if ((k == ST_CONSOLE_KEY_UP || k == ST_CONSOLE_KEY_LEFT) && selected)
			--selected;
		if (k == 13) {
			activate(s, slots[selected]);
			return;
		}
	}
}

static void
session_info(struct mk_terminal *s)
{
	page(s, MK_INFO);
	line(s, 0, "INFORMATION");
	line(s, 1, "BBS Name: %.26s", s->caller.caller);
	line(s, 2, "Member?: %s", s->caller.member ? "YES" : "NO");
	uint64_t now, minutes = 0;
	if (!st_time_monotonic_ms(&now) && s->entered && now >= s->entered)
		minutes = (now - s->entered) / 60000;
	line(s, 3, "Time left: %u min", minutes > s->caller.minutes ? 0u : s->caller.minutes - (unsigned)minutes);
	struct tm local;
	time_t    current = time(NULL);
	if (current != (time_t)-1 && value_convert_localtime(current, &local))
		line(s, 4, "Time: %02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
	line(s, 5, "Max players allowed: %u", s->summary.seats);
	line(s, 6, "Password: %.9s", s->summary.password[0] ? (char *)s->summary.password : "None");
	key(s);
}

static void
statistics(struct mk_terminal *s)
{
	struct mk_statistics stats[10];
	mk_statistics(&s->game, stats);
	static const char *const names[] = {"Territory", "Number of cities", "Total population",
	    "Population growth per 1000", "Number of units", "Total production", "Units destroyed", "Units lost"};
	for (unsigned panel = 0; panel < 8; ++panel) {
		page(s, MK_STATISTICS);
		s->screen.territory = panel == 0;
		line(s, 0, "%s", names[panel]);
		int values[10], largest = 0;
		for (unsigned i = 0; i < s->game.count; ++i) {
			struct mk_statistics *p = &stats[i];
			int figures[]           = {0, p->cities, p->population, p->growth, p->units, p->production,
			    p->destroyed, p->lost};
			values[i]               = figures[panel];
			if (values[i] > largest)
				largest = values[i];
		}
		for (unsigned i = 0; i < s->game.count; ++i) {
			if (panel == 0)
				line(s, 3 + i * 2, "%.13s", s->game.player[i].name);
			else {
				line(s, 3 + i * 2, "%-13.13s %10d", s->game.player[i].name, values[i]);
				if (values[i] > 0)
					s->screen.bars[i] = (unsigned)((int64_t)64 * values[i] / largest);
			}
		}
		line(s, 24, "Day %u   Enter advances   Esc closes", s->game.day);
		int k;
		do {
			k = key(s);
		} while (k >= 0 && k != 27 && k != 13 && k != 10);
		if (k < 0 || k == 27)
			break;
	}
}

static void
battlefield_help(struct mk_terminal *s)
{
	static const char *const actions[] = {"Arrows / keypad   Look or move",
	    "Enter / Space     Inspect or select", "Tab   Select from stacked units",
	    "N     Next unit       G   Guard", "B     Place base      C   Build road",
	    "A     Aim weapon      D   Disband", "F2    Satellite       R   Radar",
	    "Z     Center view     S   Mouse toggle", "T     Find city       F   Find starving",
	    "V     City budgets    U   Facilities", "M     Send mail       L   Read mail",
	    "P     Treaties        I   Player info", "F10   Statistics      X   Sound toggle",
	    "Esc   Leave unit or end turn and save"};
	page(s, MK_DIALOG);
	line(s, 0, "Metal Knights battlefield commands");
	for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i)
		line(s, 2 + i, "%s", actions[i]);
	line(s, 24, "Press a key");
	key(s);
}

static void
play(struct mk_terminal *s, unsigned id)
{
	enum mk_result r = mk_summary(&s->wire, (uint8_t)id, &s->summary);
	if (r == MK_MISSING || r == MK_BUSY) {
		notice(s, r == MK_MISSING ? "Game is unavailable" : "Another player has the game open");
		return;
	}
	if (!wire_ok(s, r == MK_OK))
		return;
	r = mk_open(&s->wire, (uint8_t)id, &s->game);
	if (r == MK_BUSY) {
		notice(s, "Another player has the game open");
		return;
	}
	if (!wire_ok(s, r == MK_OK))
		return;
	r = mk_battlefield(&s->wire, -1, &s->map);
	if (r == MK_MISSING) {
		notice(s, "Missing battlefield. Leaving the door.");
		if (!s->done)
			wire_ok(s, mk_quit(&s->wire));
		s->done = true;
		return;
	}
	if (!wire_ok(s, r == MK_OK))
		return;
	mk_cache_map(s->cfg->mk_directory, NULL, id, &s->map);
	s->screen.battlefield = true;
	s->screen.scene       = NULL;
	struct mk_game *g = &s->game;
	s->selected = s->active = 0;
	center(s, s->map.width * 2u / 5, s->map.height * 8u / 25);
	for (unsigned i = 1; i <= g->last; ++i)
		if (g->unit[i].strength && g->unit[i].owner == g->slot && g->unit[i].piece == 3) {
			center(s, g->unit[i].x, g->unit[i].y);
			break;
		}
	if (g->mail)
		show_text(s, 'N');
	struct mk_player *player   = &g->player[g->slot];
	uint16_t          last_day = player->last_day, budget = player->budget;
	bool              defeated = player->status == 2;
	bool              research = false;
	for (unsigned i = 1; i <= g->last; ++i) {
		const struct mk_unit *u = &g->unit[i];
		if (u->owner == g->slot && u->strength && mk_city(u->piece) && u->range >= 2 && u->range <= 34)
			research = true;
	}
	mk_start_day(g, &s->map);
	if (defeated)
		notice(s, "Your base has fallen. Save to resign.");
	else if (player->last_day != last_day) {
		effect(s, research ? "UNIVERS.SND" : "FRIC.SND");
		page(s, MK_DIALOG);
		line(s, 0, "Day %u", g->day);
		line(s, 2, "Treasury  %u -> %u", budget, player->budget);
		line(s, 4, "Your units have refreshed movement.");
		line(s, 23, "Press a key for the battlefield");
		key(s);
	}
	while (!s->done && !s->status) {
		struct mk_screen *v = &s->screen;
		page(s, MK_FIELD);
		line(s, 0, "Game %u", id);
		line(s, 2, "Day %u", g->day);
		line(s, 4, "$%u", g->player[g->slot].budget);
		line(s, 6, "%u,%u", v->x, v->y);
		unsigned slot = mk_inspect_slot(g, v->x, v->y);
		if (s->active)
			slot = s->active;
		s->screen.inspect      = true;
		s->screen.inspect_slot = slot && mk_visible(g, &g->unit[slot]) ? slot : 0;
		if (s->screen.inspect_slot) {
			const struct mk_unit *u = &g->unit[slot];
			line(s, 8, "%.11s", u->name);
			line(s, 10, "Strength %u", u->strength);
			line(s, 11, "Owner %u", u->owner + 1);
			if (u->piece >= 10) {
				line(s, 13, "Ground %u", u->ground);
				line(s, 14, "Air %u", u->air);
				line(s, 15, "Defense %u", u->defense);
				line(s, 16, "Range %u", u->range);
				line(s, 17, "Moves %u",
				    u->spent >= u->speed ? 0u : (unsigned)(u->speed - u->spent));
				line(s, 18, "Exp %u", u->experience);
			}
		}
		else
			line(s, 8, "%s", mk_terrain_name(s->map.tiles[v->y * s->map.width + v->x]));
		line(s, 23, s->active ? "Arrows move  G hold  Esc inspect" : "Arrows look  Enter inspect");
		line(s, 24, s->active ? "F1 help" : "N next B base F1 help Esc");
		int k = command(s);
		int dx, dy;
		if (player->status && k != 27 && k != 'Q')
			continue;
		bool clicked_step = false;
		if (k == MK_FIELD_CLICK) {
			if (s->active) {
				struct mk_unit *mover = &g->unit[s->active];
				dx                    = (int)v->x - mover->x;
				dy                    = (int)v->y - mover->y;
				v->x                  = mover->x;
				v->y                  = mover->y;
				clicked_step          = (dx || dy) && abs(dx) <= 1 && abs(dy) <= 1;
			}
			else {
				slot = mk_inspect_slot(g, v->x, v->y);
				k    = 13;
			}
		}
		if (clicked_step || direction(k, &dx, &dy)) {
			int stride = !s->active && (s->modifiers & ST_CONSOLE_MODIFIER_CONTROL) ? 5 : 1;
			int x = (int)v->x + dx * stride, y = (int)v->y + dy * stride;
			if (stride > 1) {
				x = (int)pan_limit(x, s->map.width, 1);
				y = (int)pan_limit(y, s->map.height, 1);
			}
			if (x < 0 || y < 0 || x >= s->map.width || y >= s->map.height)
				continue;
			if (s->active) {
				unsigned enemy = mk_enemy_at_step(g, s->active, (unsigned)x, (unsigned)y);
				if (enemy) {
					resolve_attack(s, enemy, (unsigned)x, (unsigned)y, true);
					continue;
				}
				unsigned        visit;
				struct mk_unit *u = &g->unit[s->active];
				bool     wreck    = u->piece == 37
				                    && mk_terrain_class(s->map.tiles[y * s->map.width + x]) == 17
				                    && !mk_inspect_slot(g, (unsigned)x, (unsigned)y);
				uint16_t previous_budget = player->budget;
				unsigned previous_plans  = player->plans[1];
				if (!wire_ok(s, mk_travel(&s->battle, g, &s->map, s->active, (unsigned)x,
						    (unsigned)y, &visit))
				    || u->x != x || u->y != y)
					continue;
				if (wreck) {
					char reward[41];
					if (!u->strength) {
						effect(s, "EXPLSN.SND");
						notice(s, "Your Shark exploded in the wreck.");
					}
					else if (player->plans[1] != previous_plans)
						notice(s, "Recovered naval plans from the wreck.");
					else {
						snprintf(reward, sizeof(reward),
						    "Recovered %u credits from the wreck.",
						    (unsigned)(uint16_t)(player->budget - previous_budget));
						notice(s, reward);
					}
				}
				if (visit) {
					unsigned mover = s->active;
					s->active      = 0;
					if (mk_site(g->unit[visit].piece)) {
						site_menu(s, visit, mover);
						if (!s->status && !s->done)
							activate(s, mover);
					}
					else
						structure(s, visit);
				}
				else if (u->spent >= u->speed || u->transport || !u->strength)
					s->active = 0;
			}
			if ((unsigned)x < v->left || (unsigned)x >= v->left + 15 || (unsigned)y < v->top
			    || (unsigned)y >= v->top + 12)
				center(s, (unsigned)x, (unsigned)y);
			else {
				v->x = (unsigned)x;
				v->y = (unsigned)y;
			}
		}
		else if (k == 'B' && !g->player[g->slot].established) {
			if (confirm(s, "Establish your base here for 100?")) {
				if (mk_place_base(g, &s->caller, &s->map, v->x, v->y))
					effect(s, "ETABLIR.SND");
				else
					notice(s, "Cannot establish a base here");
			}
		}
		else if (k == 'N')
			activate(s, mk_next_unit(g, s->selected));
		else if (k == 'A' && s->active)
			aim(s);
		else if (k == 'C' && s->active)
			wire_ok(s, mk_build_road(&s->wire, g, &s->map, s->active));
		else if (k == 'D' && s->active) {
			char question[41];
			snprintf(question, sizeof(question), "Disband for %u credits?",
			    mk_sale_value(&g->unit[s->active]));
			if (confirm(s, question)) {
				mk_disband(g, s->active);
				effect(s, "SPOUITCH.SND");
			}
			s->active = 0;
		}
		else if (k == 'G' && s->active) {
			g->unit[s->active].hold = 1;
			s->active               = 0;
		}
		else if ((k == 13 || k == ' ') && slot && g->unit[slot].owner == g->slot) {
			if (g->unit[slot].piece == 3 || mk_city(g->unit[slot].piece))
				structure(s, slot);
			else if (mk_site(g->unit[slot].piece))
				site_menu(s, slot, 0);
			else
				activate(s, slot);
		}
		else if (k == ST_CONSOLE_KEY_F1)
			battlefield_help(s);
		else if (k == 'I')
			session_info(s);
		else if (k == ST_CONSOLE_KEY_F10)
			statistics(s);
		else if (k == 9)
			stacked_units(s);
		else if (k == 'F' || k == 'T')
			city_jump(s, k == 'F');
		else if (k == 'V' || k == 'U')
			city_report(s, k == 'V');
		else if (k == 'Z')
			center(s, v->x, v->y);
		else if (k == 'R' || k == ST_CONSOLE_KEY_F2)
			radar(s, k == 'R' ? MK_RADAR : MK_SATELLITE);
		else if (k == 'S')
			s->mouse = !s->mouse;
		else if (k == 'X') {
			s->sound = !s->sound;
			if (s->sound)
				effect(s, "PINPON.SND");
			else if (s->effects)
				audio_stream_clear(s->effects);
		}
		else if (k == 'M')
			compose_mail(s);
		else if (k == 'P')
			treaties(s);
		else if (k == 'L') {
			if (g->mail)
				show_text(s, 'N');
			else
				notice(s, "No incoming mail");
		}
		else if (k == 27 && s->active)
			s->active = 0;
		else if (k == 27 && confirm(s, "End turn and save to the door?")) {
			r            = mk_save(&s->wire, g);
			s->uncertain = r == MK_SAVE_UNCONFIRMED;
			if (wire_ok(s, r == MK_OK)) {
				mk_cache_map(s->cfg->mk_directory, NULL, id, &s->map);
				effect(s, "FINTOUR.SND");
			}
			return;
		}
		else if (k == 'Q' && confirm(s, "Quit the door and discard this turn?")) {
			wire_ok(s, mk_quit(&s->wire));
			s->done = true;
		}
	}
}

static int
lobby_command(struct mk_terminal *s)
{
	unsigned first = 0;
	for (;;) {
		page(s, MK_LOBBY);
		s->screen.battlefield = false;
		artwork(s, "FOND.PIC", NULL);
		line(s, 0, "Metal Knights!");
		line(s, 1, "%u Games", s->lobby.total);
		line(s, 2, "%.26s", s->caller.caller);
		line(s, 3, "(%u min)", s->caller.minutes);
		static const char *const titles[] = {"In progress:", "Waiting:", "Your games:", "Your turn:"};
		bool                     more     = false;
		for (unsigned list = 0; list < 4; ++list) {
			unsigned row = 5 + 2 * list;
			line(s, row - 1, "%s", titles[list]);
			char    *ids     = s->screen.lines[row];
			unsigned ordinal = 0;
			for (unsigned id = 1; id < 256; ++id) {
				if (!s->lobby.games[list][id] || ordinal++ < first)
					continue;
				if (ordinal > first + 9) {
					more = true;
					break;
				}
				size_t col = strlen(ids);
				snprintf(ids + col, sizeof(s->screen.lines[row]) - col, "%s%u", col ? " " : "",
				    id);
				for (; col < strlen(ids); ++col)
					s->bindings[row][col] = (int)(MK_LOBBY_CLICK + 256 * list + id);
			}
		}
		if (first || more) {
			line(s, 12, "Page %u    PgUp previous   PgDn next", 1 + first / 9);
			button(s, 12, "PgUp", ST_CONSOLE_KEY_PAGE_UP);
			button(s, 12, "PgDn", ST_CONSOLE_KEY_PAGE_DOWN);
		}
		else if (s->lobby.total < 2)
			line(s, 12, "Start a new game or join a waiting game.");
		static const char *const commands[] = {"C)reate a New Game", "J)oin a Game", "M)aps",
		    "H)all of Fame", "Q)uit to BBS", "P)lay a Turn", "S) Inspect a Game", "R)efresh"};
		for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
			line(s, 13 + i, "%s", commands[i]);
			button(s, 13 + i, "", commands[i][0]);
		}
		int k = command(s);
		if (k == ST_CONSOLE_KEY_PAGE_UP && first)
			first -= 9;
		else if (k == ST_CONSOLE_KEY_PAGE_DOWN && more)
			first += 9;
		else if (k != ST_CONSOLE_KEY_PAGE_UP && k != ST_CONSOLE_KEY_PAGE_DOWN)
			return k;
	}
}

static void
lobby(struct mk_terminal *s)
{
	while (!s->done && !s->status && wire_ok(s, mk_lobby(&s->wire, &s->lobby))) {
		int      k  = lobby_command(s);
		unsigned id = 0;
		if (k >= MK_LOBBY_CLICK) {
			unsigned item = (unsigned)(k - MK_LOBBY_CLICK);
			id            = item % 256;
			k             = item / 256 == 3 ? 'P' : item / 256 == 1 ? 'J' : 'S';
		}
		if (k == 'Q' || k == 27) {
			wire_ok(s, mk_quit(&s->wire));
			s->done = true;
		}
		else if (k == 'M')
			map_list(s, false);
		else if (k == 'C')
			create_game(s);
		else if (k == 'H')
			show_text(s, '*');
		else if (k == 'P' || k == 'S' || k == 'J') {
			if (!id)
				id = number(s, "Game number", 255);
			if (!id)
				continue;
			if (k == 'P') {
				if (s->lobby.games[3][id])
					play(s, id);
				else
					notice(s, "A turn is unavailable for this game");
			}
			else
				inspect(s, id, k == 'J');
		}
	}
}

int
st_term_mk_run(st_term_session_t *session, const struct st_term_config *cfg)
{
	struct mk_terminal *s = calloc(1, sizeof(*s));
	if (!s)
		return IO_ERROR_OUT_OF_MEMORY;
	s->cfg   = cfg;
	s->mouse = s->sound = true;
	s->session          = session;
	s->wire             = (struct mk_wire) {s, receive, transmit};
	uint64_t now        = 0;
	st_time_monotonic_ms(&now);
	s->entered = now;
	s->battle  = (struct mk_battle) {.wire = &s->wire,
	    .ui                               = s,
	    .confirm                          = battle_prompt,
	    .random_state                     = (uint16_t)(10 * now)};
	int status = st_term_session_claim_wire(session, s);
	if (status) {
		free(s);
		return status;
	}
	bool                     binary = st_connection_binary_mode(cfg->connection), installed = false;
	struct st_console_config original;
	st_console_snapshot_t   *saved = NULL;
	status                         = st_connection_set_binary_mode(cfg->connection, true);
	if (!status)
		status = st_cterm_text_boundary(st_term_session_cterm(session));
	if (!status)
		status = st_console_get_config(cfg->console, &original);
	if (!status)
		status = st_console_snapshot_create(&saved, cfg->console);
	struct st_console_font font;
	if (!status && !st_builtin_font_get(0, 8, 8, &font))
		status = IO_ERROR_NOT_SUPPORTED;
	if (!status) {
		struct st_console_config cfg_page = original;
		cfg_page.columns                  = 40;
		cfg_page.rows                     = 25;
		cfg_page.cell_width = cfg_page.cell_height = 8;
		cfg_page.pixel_width                       = 320;
		cfg_page.pixel_height                      = 200;
		cfg_page.aspect_width                      = 4;
		cfg_page.aspect_height                     = 3;
		cfg_page.preserve_window_size              = true;
		status = st_console_replace_page(cfg->console, &cfg_page, &installed);
	}
	if (!status)
		status = st_console_set_cursor(cfg->console, false, ST_CONSOLE_CURSOR_BLOCK);
	if (!status) {
		s->screen.font   = font.bitmap;
		s->screen.map    = &s->map;
		s->screen.game   = &s->game;
		enum mk_result r = mk_handshake(&s->wire, &s->caller);
		if (r == MK_OK) {
			mk_cache_prepare(cfg->mk_directory);
			if (mk_picture_load("DATA.PIC", &s->atlas))
				s->screen.atlas = &s->atlas;
			if (mk_picture_load("ECRAN.PIC", &s->frame))
				s->screen.frame = &s->frame;
			page(s, MK_SPLASH);
			artwork(s, "INTRO.PIC", NULL);
			line(s, 24, "Press any key to continue");
			button(s, 24, "", 13);
			effect(s, "METAL.SND");
			if (key(s) >= 0)
				lobby(s);
		}
		else if (r != MK_REVISION && !s->status)
			s->status = IO_ERROR_IO;
		status = s->status;
	}
	bool cancelled = status == IO_ERROR_CANCELLED;
	if (cancelled)
		status = 0;
	if (installed) {
		int restore = st_console_replace_page(cfg->console, &original, NULL);
		if (!restore)
			restore = st_console_snapshot_restore(cfg->console, saved, NULL);
		if (!status)
			status = restore;
	}
	audio_stream_destroy(s->effects);
	st_console_snapshot_destroy(saved);
	int restore = st_connection_set_binary_mode(cfg->connection, binary);
	st_term_session_release_wire(session, s);
	struct st_console_event pending;
	while (take_input(s, &pending))
		st_console_post_event(cfg->console, &pending);
	if (s->close)
		st_console_post_event(cfg->console, &(struct st_console_event) {.type = ST_CONSOLE_EVENT_CLOSE});
	if (!cancelled && (status || s->uncertain) && cfg->graphics_alert)
		cfg->graphics_alert(cfg->graphics_ui_context, "Metal Knights",
		    s->uncertain ? "Save unconfirmed. Reconnect and inspect the game before playing again."
				 : "The door transfer ended. Reconnect for a fresh game snapshot.");
	free(s);
	return status ? status : restore;
}
