// SPDX-License-Identifier: BSD-2-Clause
#include <string.h>

#include "mk_wire.h"

static uint16_t
word(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

static void
put_word(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value >> 8);
	p[1] = (uint8_t)value;
}

static unsigned
sum(const uint8_t *p, size_t n)
{
	unsigned total = 0;
	for (size_t i = 0; i < n; ++i)
		total += p[i];
	return total;
}

static bool
send_byte(struct mk_wire *w, uint8_t byte)
{
	return w->write(w->ctx, &byte, 1);
}

static bool
expect(struct mk_wire *w, uint8_t expected)
{
	uint8_t byte;
	return w->read(w->ctx, &byte, 1) && byte == expected;
}

static bool
probe(struct mk_wire *w)
{
	return send_byte(w, 'Y') && expect(w, 1);
}

enum mk_result
mk_handshake(struct mk_wire *w, struct mk_session *s)
{
	static const uint8_t ident[26] = "Non-Enregistre";
	uint8_t              b, data[35];
	if (!send_byte(w, 1))
		return MK_IO_ERROR;
	do {
		if (!w->read(w->ctx, &b, 1))
			return MK_IO_ERROR;
	} while (b != 0xfe);
	for (;;) {
		if (!w->write(w->ctx, ident, sizeof(ident)) || !w->read(w->ctx, &b, 1))
			return MK_IO_ERROR;
		if (b != 12)
			return send_byte(w, 2) ? MK_REVISION : MK_IO_ERROR;
		if (!send_byte(w, 1) || !w->read(w->ctx, data, sizeof(data)))
			return MK_IO_ERROR;
		uint16_t check =
		    sum(ident, sizeof(ident)) + b + sum(data, 26) + word(data + 26) + sum(data + 28, 5);
		bool valid = check == word(data + 33);
		if (!send_byte(w, valid))
			return MK_IO_ERROR;
		if (valid)
			break;
	}
	memcpy(s->caller, data, 26);
	s->caller[26]    = 0;
	s->minutes       = word(data + 26);
	s->member        = data[28];
	s->caller_limit  = data[29];
	s->game_limit    = data[30];
	s->unit_distance = data[31];
	s->base_distance = data[32];
	return MK_OK;
}

bool
mk_lobby(struct mk_wire *w, struct mk_lobby *l)
{
	memset(l, 0, sizeof(*l));
	if (!probe(w) || !send_byte(w, 'G') || !expect(w, 0xfe))
		return false;
	for (size_t list = 0; list < 4; ++list) {
		uint8_t id;
		for (;;) {
			if (!w->read(w->ctx, &id, 1))
				return false;
			if (id == 0xfe)
				break;
			l->games[list][id] = true;
		}
	}
	return w->read(w->ctx, &l->total, 1);
}

bool
mk_catalogue(struct mk_wire *w, struct mk_catalogue *m)
{
	return send_byte(w, 'M') && w->read(w->ctx, &m->count, 1)
	       && (!m->count || w->read(w->ctx, &m->entries[0][0], (size_t)m->count * 68)) && expect(w, 0xfe);
}

bool
mk_create(struct mk_wire *w, const uint8_t name[12], const uint8_t map[12], uint8_t seats,
    const uint8_t password[9])
{
	uint8_t request[36] = {'C', 'C'};
	memcpy(request + 2, name, 12);
	memcpy(request + 14, map, 12);
	request[26] = seats;
	memcpy(request + 27, password, 9);
	return seats >= 3 && seats <= 10 && w->write(w->ctx, request, sizeof(request)) && expect(w, 0xfe);
}

enum mk_result
mk_summary(struct mk_wire *w, uint8_t id, struct mk_summary *s)
{
	uint8_t b, data[160];
	if (!w->write(w->ctx, (const uint8_t[]) {'S', id}, 2) || !w->read(w->ctx, &b, 1))
		return MK_IO_ERROR;
	if (b == 2)
		return MK_BUSY;
	if (b == 3)
		return MK_MISSING;
	if (b != 1)
		return MK_INVALID;
	if (!w->read(w->ctx, data, sizeof(data)))
		return MK_IO_ERROR;
	s->count = word(data);
	memcpy(s->stamp, data + 2, 4);
	memcpy(s->map, data + 6, 13);
	s->seats = data[19];
	memcpy(s->password, data + 20, 9);
	memcpy(s->names, data + 29, 130);
	s->slot = data[159];
	return s->count <= 10 && s->seats <= 10 && s->slot <= s->count ? MK_OK : MK_INVALID;
}

bool
mk_join(struct mk_wire *w, uint8_t id, const uint8_t name[12])
{
	uint8_t request[15] = {'J', 'J', id};
	memcpy(request + 3, name, 12);
	return w->write(w->ctx, request, sizeof(request)) && expect(w, 0xfe);
}

bool
mk_text(struct mk_wire *w, uint8_t cmd, FILE *dest)
{
	uint8_t b;
	if ((cmd != '*' && cmd != 'N') || !send_byte(w, cmd) || (cmd == 'N' && !expect(w, 0xfe)))
		return false;
	while (w->read(w->ctx, &b, 1)) {
		if (b == 0xfe)
			return true;
		if (fputc(b, dest) == EOF)
			return false;
	}
	return false;
}

bool
mk_mail(struct mk_wire *w, uint8_t recipient, const uint8_t *text, size_t len)
{
	if (recipient > 9 || len > 500 || memchr(text, 0, len))
		return false;
	return w->write(w->ctx, (const uint8_t[]) {'E', (uint8_t)('0' + recipient)}, 2)
	       && w->write(w->ctx, text, len) && send_byte(w, 0) && expect(w, 0xfe);
}

bool
mk_notify(struct mk_wire *w, uint8_t cmd)
{
	return (cmd == 'P' || cmd == 'K' || cmd == 'V' || cmd == 'H') && send_byte(w, cmd);
}

bool
mk_buy_radar(struct mk_wire *w)
{
	return w->write(w->ctx, (const uint8_t[]) {'#', 'R'}, 2);
}

bool
mk_change_tile(struct mk_wire *w, uint8_t x, uint8_t y, uint8_t tile)
{
	return w->write(w->ctx, (const uint8_t[]) {'A', x, y, tile}, 4);
}

bool
mk_quit(struct mk_wire *w)
{
	return send_byte(w, 'Q');
}

static unsigned
player_sum(const uint8_t *p)
{
	return sum(p, 33) + word(p + 33) + word(p + 35) + word(p + 37) + word(p + 39) + sum(p + 41, 10);
}

static void
decode_player(struct mk_player *row, const uint8_t *p)
{
	memcpy(row->name, p, 13);
	memcpy(row->diplomacy, p + 13, 10);
	for (unsigned i = 0; i < 10; ++i)
		row->treaty[i] = p[23 + i];
	row->budget       = word(p + 33);
	row->enemy_losses = word(p + 35);
	row->own_losses   = word(p + 37);
	row->last_day     = word(p + 39);
	row->established  = p[41];
	row->radar        = p[42];
	row->status       = p[43];
	memcpy(row->plans, p + 44, 3);
	memcpy(row->queued, p + 47, 3);
	row->truck_capacity = p[50];
}

static void
encode_player(uint8_t *p, const struct mk_player *row)
{
	memcpy(p, row->name, 13);
	memcpy(p + 13, row->diplomacy, 10);
	for (unsigned i = 0; i < 10; ++i)
		p[23 + i] = (uint8_t)row->treaty[i];
	put_word(p + 33, row->budget);
	put_word(p + 35, row->enemy_losses);
	put_word(p + 37, row->own_losses);
	put_word(p + 39, row->last_day);
	p[41] = row->established;
	p[42] = row->radar;
	p[43] = row->status;
	memcpy(p + 44, row->plans, 3);
	memcpy(p + 47, row->queued, 3);
	p[50] = row->truck_capacity;
}

static uint16_t
roster_checksum(const uint8_t *p, bool upload)
{
	unsigned total =
	    word(p) + sum(p + 2, 4) + word(p + 6) + word(p + 8) + word(p + 10) + (upload ? word(p + 12) : p[12]);
	p += upload ? 14 : 13;
	for (size_t i = 0; i < 10; ++i, p += 51)
		total += player_sum(p);
	return (uint16_t)total;
}

static bool
download_ack(struct mk_wire *w, bool valid)
{
	return send_byte(w, valid) && (valid || (expect(w, 'O') && expect(w, 'K')));
}

static enum mk_result
download_players(struct mk_wire *w, struct mk_game *g)
{
	uint8_t data[525];
	bool    valid;
	do {
		if (!w->read(w->ctx, data, sizeof(data)))
			return MK_IO_ERROR;
		valid = word(data + 523) == roster_checksum(data, false);
		if (!download_ack(w, valid))
			return MK_IO_ERROR;
	} while (!valid);
	g->count = word(data);
	memcpy(g->stamp, data + 2, 4);
	g->slot      = word(data + 6);
	g->day       = word(data + 8);
	g->next_city = word(data + 10);
	g->mail      = data[12];
	g->score     = 0;
	if (g->count > 10 || g->slot >= g->count)
		return MK_INVALID;
	for (size_t i = 0; i < 10; ++i)
		decode_player(&g->player[i], data + 13 + 51 * i);
	return MK_OK;
}

static unsigned
unit_sum(const uint8_t *p)
{
	return (unsigned)word(p) + word(p + 2) + word(p + 4) + word(p + 6) + sum(p + 8, 11);
}

static enum mk_result
download_unit(struct mk_wire *w, struct mk_unit *u, unsigned *total)
{
	for (size_t i = 0;; ++i) {
		if (i == sizeof(u->name))
			return MK_INVALID;
		if (!w->read(w->ctx, u->name + i, 1))
			return MK_IO_ERROR;
		if (!u->name[i])
			break;
		*total += u->name[i];
	}
	uint8_t p[19];
	if (!w->read(w->ctx, p, sizeof(p)))
		return MK_IO_ERROR;
	u->air        = word(p);
	u->ground     = word(p + 2);
	u->transport  = word(p + 4);
	u->special    = word(p + 6);
	u->x          = p[8];
	u->y          = p[9];
	u->defense    = p[10];
	u->range      = p[11];
	u->strength   = p[12];
	u->owner      = p[13];
	u->piece      = p[14];
	u->experience = p[15];
	u->speed      = p[16];
	u->hold       = p[17];
	u->spent      = p[18];
	*total += unit_sum(p);
	return MK_OK;
}

enum mk_result
mk_open(struct mk_wire *w, uint8_t id, struct mk_game *g)
{
	uint8_t b, raw[2];
	if (!w->write(w->ctx, (const uint8_t[]) {'D', id}, 2) || !w->read(w->ctx, &b, 1))
		return MK_IO_ERROR;
	if (b)
		return b == 1 ? MK_BUSY : MK_INVALID;
	memset(g, 0, sizeof(*g));
	enum mk_result status = download_players(w, g);
	if (status != MK_OK)
		return status;
	if (!w->read(w->ctx, raw, 2))
		return MK_IO_ERROR;
	g->last = word(raw);
	if (g->last == 0 || g->last >= 1024)
		return MK_INVALID;
	for (unsigned first = 1; first <= g->last; first += 35) {
		bool valid;
		do {
			unsigned total = 0;
			for (unsigned i = first; i < first + 35 && i <= g->last; ++i) {
				status = download_unit(w, &g->unit[i], &total);
				if (status != MK_OK)
					return status;
			}
			if (!w->read(w->ctx, raw, 2))
				return MK_IO_ERROR;
			valid = word(raw) == (uint16_t)total;
			if (!download_ack(w, valid))
				return MK_IO_ERROR;
		} while (!valid);
	}
	return MK_OK;
}

static enum mk_result
upload_block(struct mk_wire *w, const uint8_t *p, size_t n)
{
	uint8_t ack;
	for (;;) {
		if (!w->write(w->ctx, p, n) || !w->read(w->ctx, &ack, 1))
			return MK_SAVE_UNCONFIRMED;
		if (ack == 1)
			return MK_OK;
		if (ack != 0 || !send_byte(w, 'O'))
			return MK_SAVE_UNCONFIRMED;
	}
}

static size_t
encode_unit(uint8_t *buf, const struct mk_unit *u, unsigned *total)
{
	const uint8_t *end = memchr(u->name, 0, sizeof(u->name));
	if (!end)
		return 0;
	size_t n = (size_t)(end - u->name) + 1;
	memcpy(buf, u->name, n);
	uint8_t *p = buf + n;
	put_word(p, u->air);
	put_word(p + 2, u->ground);
	put_word(p + 4, u->transport);
	put_word(p + 6, u->special);
	p[8]  = u->x;
	p[9]  = u->y;
	p[10] = u->defense;
	p[11] = u->range;
	p[12] = u->strength;
	p[13] = u->owner;
	p[14] = u->piece;
	p[15] = u->experience;
	p[16] = u->speed;
	p[17] = u->hold;
	p[18] = u->spent;
	*total += sum(buf, n) + unit_sum(p);
	return n + 19;
}

enum mk_result
mk_save(struct mk_wire *w, const struct mk_game *g)
{
	uint8_t players[526], count[2];
	if (!g->last || g->last >= 1024 || g->count > 10 || g->slot >= g->count)
		return MK_INVALID;
	for (unsigned i = 1; i <= g->last; ++i)
		if (!memchr(g->unit[i].name, 0, sizeof(g->unit[i].name)))
			return MK_INVALID;
	if (!probe(w) || !w->write(w->ctx, (const uint8_t[]) {'U', 1, 2}, 3) || !expect(w, 0xfe))
		return MK_IO_ERROR;
	put_word(players, g->count);
	memcpy(players + 2, g->stamp, 4);
	put_word(players + 6, g->slot);
	put_word(players + 8, g->day);
	put_word(players + 10, g->next_city);
	put_word(players + 12, (uint16_t)g->score);
	for (size_t i = 0; i < 10; ++i)
		encode_player(players + 14 + 51 * i, &g->player[i]);
	put_word(players + 524, roster_checksum(players, true));
	enum mk_result status = upload_block(w, players, sizeof(players));
	if (status != MK_OK)
		return status;
	put_word(count, g->last);
	if (!w->write(w->ctx, count, 2))
		return MK_SAVE_UNCONFIRMED;
	for (unsigned first = 1; first <= g->last; first += 35) {
		uint8_t  batch[35 * (14 + 19) + 2];
		unsigned total = 0;
		size_t   used  = 0;
		for (unsigned i = first; i < first + 35 && i <= g->last; ++i)
			used += encode_unit(batch + used, &g->unit[i], &total);
		put_word(batch + used, (uint16_t)total);
		status = upload_block(w, batch, used + 2);
		if (status != MK_OK)
			return status;
	}
	return expect(w, 0xfe) ? MK_OK : MK_SAVE_UNCONFIRMED;
}

struct map_reader {
	struct mk_wire *wire;
	size_t          consumed;
	uint16_t        checksum;
};

static bool
map_ack(struct map_reader *r)
{
	uint8_t raw[2];
	if (!r->wire->read(r->wire->ctx, raw, 2))
		return false;
	bool valid  = word(raw) == r->checksum;
	r->checksum = 0;
	return send_byte(r->wire, valid) && valid;
}

static bool
map_byte(struct map_reader *r, uint8_t *out)
{
	if (r->consumed && r->consumed % 1000 == 0 && !map_ack(r))
		return false;
	if (!r->wire->read(r->wire->ctx, out, 1))
		return false;
	r->checksum += *out;
	++r->consumed;
	return true;
}

enum mk_result
mk_battlefield(struct mk_wire *w, int index, struct mk_map *m)
{
	uint8_t raw[2], b;
	if (index < -1 || index > 254)
		return MK_INVALID;
	if (index == -1) {
		if (!probe(w) || !send_byte(w, 'T'))
			return MK_IO_ERROR;
	}
	else if (!w->write(w->ctx, (const uint8_t[]) {'W', (uint8_t)index}, 2))
		return MK_IO_ERROR;
	if (!w->read(w->ctx, raw, 2))
		return MK_IO_ERROR;
	unsigned advertised = word(raw);
	if (!advertised)
		return expect(w, 0xbf) ? MK_MISSING : MK_INVALID;
	if (!w->read(w->ctx, raw, 2))
		return MK_IO_ERROR;
	size_t area = (size_t)raw[0] * raw[1];
	if (!area)
		return MK_INVALID;
	m->width            = raw[0];
	m->height           = raw[1];
	struct map_reader r = {.wire = w};
	for (size_t i = 0; i < area;) {
		if (r.consumed >= advertised || !map_byte(&r, &b))
			return MK_INVALID;
		size_t count = 1;
		if (b > 192) {
			count = b - 192;
			if (!map_byte(&r, &b))
				return MK_IO_ERROR;
		}
		if (count > area - i)
			return MK_INVALID;
		memset(m->tiles + i, b, count);
		i += count;
	}
	for (size_t i = 0; i < sizeof(m->description); ++i)
		if (!map_byte(&r, m->description + i))
			return MK_IO_ERROR;
	if (r.consumed != advertised && r.consumed + 5 != advertised)
		return MK_INVALID;
	if (!map_byte(&r, &b) || !expect(w, 0xbf) || !map_ack(&r))
		return MK_IO_ERROR;
	return MK_OK;
}
