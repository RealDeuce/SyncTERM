/* SPDX-License-Identifier: BSD-2-Clause */
#include <string.h>

#include "lod.h"

bool
lod_invitation(struct lod_detector *d, uint8_t b)
{
	/* After a local exit, ignore menu refreshes until a new door welcome. */
	const char *pattern = d->exited ? "Welcome to Land Of Devastation." : "\\GE\b\b\b";
	if (b == (uint8_t)pattern[d->matched])
		++d->matched;
	else
		d->matched = b == (uint8_t)pattern[0];
	if (pattern[d->matched])
		return false;
	d->matched = 0;
	d->exited  = !d->exited;
	return d->exited;
}

bool
lod_unpack(const uint8_t *src, size_t n, uint8_t *dst, size_t size)
{
	while (n) {
		unsigned tag    = *src++;
		unsigned count  = tag > 128 ? tag - 128 : tag;
		unsigned stored = tag > 128 ? 1 : count;
		--n;
		if (count > size || stored > n)
			return false;
		if (tag > 128)
			memset(dst, *src, count);
		else
			memcpy(dst, src, count);
		src += stored;
		n -= stored;
		dst += count;
		size -= count;
	}
	return size == 0;
}

bool
lod_name(char out[9], const uint8_t *p)
{
	if (*p > 8)
		return false;
	for (unsigned i = 0; i < *p; ++i) {
		uint8_t c = p[i + 1];
		if (c >= 'a' && c <= 'z')
			c -= 'a' - 'A';
		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
			return false;
		out[i] = (char)c;
	}
	out[*p] = 0;
	return true;
}

static void
update(struct lod_client *c, unsigned id, const uint8_t *p, size_t n)
{
	struct lod_state     *s       = &c->state;
	static const unsigned sizes[] = {0, 815, 631, 0, 330, 610, 0, 0, 477, 0, 0, 0, 4004};
	uint8_t               record[4004];
	if (id >= sizeof(sizes) / sizeof(*sizes) || !sizes[id] || !lod_unpack(p, n, record, sizes[id]))
		return;
	switch (id) {
		case 1:
			memcpy(s->general, record, sizeof(s->general));
			if (record[649] & 1) {
				memcpy(s->lr, record, sizeof(s->lr));
				s->have_lr = true;
			}
			break;
		case 2:
			memcpy(s->general + 86, record, 566);
			memcpy(s->general + 750, record + 566, 9);
			memcpy(s->general + 767, record + 583, 48);
			break;
		case 4:
			memcpy(s->misc, record, sizeof(s->misc));
			c->got_status = true;
			break;
		case 5:
			memcpy(s->combat, record, sizeof(s->combat));
			memcpy(s->general + 97, record + 26, 552);
			memcpy(s->general + 86, record + 24, 2);
			break;
		case 8:
			memcpy(s->rank, record, sizeof(s->rank));
			break;
		case 12:
			memcpy(s->mapper, record, sizeof(s->mapper));
			s->have_mapper = true;
			c->need_map    = false;
			break;
	}
	if (id == 1 || id == 2) {
		s->combat[582] = 0;
		c->need_map =
		    (s->general[649] & 8) && (!s->have_mapper || lod_word(s->mapper + 2) != s->general[81]);
	}
	s->dirty = true;
}

static int
dispatch(struct lod_client *c)
{
	const uint8_t *f = c->frame, *p = f + 3;
	size_t         n   = c->total - 5;
	unsigned       sum = 0, id = f[0] & 63;
	for (size_t i = 0; i < n + 3; ++i)
		sum += f[i];
	if ((sum & 65535) != (unsigned)p[n] * 256 + p[n + 1])
		return c->host.reply(c->host.ctx, 0x15);
	char name[9];
	if (id == 7) {
		size_t         size = 0;
		const uint8_t *ansi = NULL;
		if (n == 43 && c->host.ansi && c->host.local_text && lod_name(name, p + 2))
			ansi = c->host.ansi(c->host.ctx, name, lod_word(p), &size);
		int status = c->host.reply(c->host.ctx, ansi && size ? 5 : 6);
		if (!status && ansi && size)
			status = c->host.local_text(c->host.ctx, ansi, size);
		return status;
	}
	int status = f[0] & 128 ? 0 : c->host.reply(c->host.ctx, 6);
	if (!status) {
		if (id == 11 && n == 9 && c->host.music && lod_name(name, p))
			c->host.music(c->host.ctx, name);
		else
			update(c, id, p, n);
	}
	return status;
}

int
lod_timeout(struct lod_client *c)
{
	if (!c->total && !c->discard)
		return 0;
	c->used = c->total = c->discard = 0;
	return c->host.reply(c->host.ctx, 0x15);
}

static int
probe(struct lod_client *c, uint8_t b, bool *taken)
{
	size_t at  = c->pending_probe;
	*taken     = true;
	bool match = at == 0   ? b == '\\'
	             : at == 1 ? (b == 'G' || b == 'H')
	             : at == 2 ? (c->probe[1] == 'G' ? b == 'E' : b >= 'A' && b <= 'Z')
	                       : b == 8;
	if (!match) {
		*taken           = false;
		c->pending_probe = 0;
		return at ? c->host.text(c->host.ctx, c->probe, at) : 0;
	}
	c->probe[c->pending_probe++] = b;
	if (c->pending_probe < 6)
		return 0;
	c->pending_probe = 0;
	if (c->probe[1] == 'G')
		return c->host.reply(c->host.ctx, 0xaf);
	if (c->need_map)
		return c->host.reply(c->host.ctx, 0xb0);
	if (!c->got_status && c->status_probes < 4) {
		++c->status_probes;
		return c->host.reply(c->host.ctx, 0xb1);
	}
	return 0;
}

int
lod_feed(struct lod_client *c, const uint8_t *p, size_t n)
{
	while (n) {
		int status = 0;
		if (c->discard) {
			size_t take = n < c->discard ? n : c->discard;
			p += take;
			n -= take;
			c->discard -= take;
			if (!c->discard)
				status = c->host.reply(c->host.ctx, 0x15);
		}
		else if (c->total) {
			c->frame[c->used++] = *p++;
			--n;
			if (c->used == 3) {
				size_t length = 256u * c->frame[1] + c->frame[2];
				if (!length || length > 4096) {
					c->total = c->used = 0;
					c->discard         = length + 2;
				}
				else
					c->total = length + 5;
			}
			else if (c->used == c->total) {
				status   = dispatch(c);
				c->total = c->used = 0;
			}
		}
		else if (c->pending_probe || *p == '\\') {
			bool taken;
			status = probe(c, *p, &taken);
			if (taken) {
				++p;
				--n;
			}
		}
		else if (*p == 1) {
			c->total = 3;
			++p;
			--n;
		}
		else {
			size_t take = 1;
			while (take < n && p[take] != 1 && p[take] != '\\')
				++take;
			status = c->host.text(c->host.ctx, p, take);
			p += take;
			n -= take;
		}
		if (status)
			return status;
	}
	return 0;
}
