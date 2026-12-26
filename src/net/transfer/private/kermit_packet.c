/* Kermit packet framing, negotiation and data quoting. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include "kermit.h"

static size_t
check_size(uint8_t method)
{
	return method == '3' ? 3 : method == '1' ? 1 : 2;
}

static void
block_check(uint8_t method, const uint8_t *bytes, size_t size, uint8_t *out)
{
	unsigned value = 0;
	if (method == '3') {
		/* CRC-16/KERMIT is reflected, initially zero, without a final XOR. */
		for (size_t i = 0; i < size; ++i) {
			value ^= bytes[i];
			for (unsigned bit = 0; bit < 8; ++bit)
				value = (value >> 1) ^ ((value & 1) ? 0x8408 : 0);
		}
		*out++ = (uint8_t)(32 + (value >> 12));
	}
	else {
		for (size_t i = 0; i < size; ++i)
			value += bytes[i];
		if (method == '1') {
			*out = (uint8_t)(32 + ((value + ((value >> 6) & 3)) & 63));
			return;
		}
	}
	unsigned base = method == 'B' ? 33 : 32;
	*out++        = (uint8_t)(base + ((value >> 6) & 63));
	*out          = (uint8_t)(base + (value & 63));
}

void
km_init(struct kermit *k, st_transfer_t *t)
{
	k->t       = t;
	k->window  = 1;
	k->timeout = 5000;
	k->limit   = 91;
	k->eol     = 13;
	k->force3  = t->config.kermit_mode == ST_KERMIT_FORCE3;
	k->check   = k->force3 ? '3' : '1';
	k->ctl = k->remote_ctl = '#';
}

void
km_offer(struct kermit *k, struct km_packet *p)
{
	bool    sender   = k->t->config.upload;
	bool    text     = km_text_mode(k->t->config.kermit_mode);
	uint8_t params[] = {'~', 37, ' ', '@', '-', k->ctl, k->eighth ? k->eighth : 'Y',
	    k->force3 ? '5'
	    : sender  ? '3'
		      : k->check,
	    sender      ? '~'
	    : k->repeat ? k->repeat
			: ' ',
	    32 + KM_LONG + KM_SLIDE + KM_ATTR + KM_RESEND + KM_LOCK, 32 + KM_WINDOW, 32 + KM_MAX / 95,
	    32 + KM_MAX % 95, '0', '_', '_', '_',
	    (uint8_t)(64 + (text ? 0 : 2) + (k->t->config.kermit_reliable ? 24 : 0))};
	memcpy(p->data, params, sizeof(params));
	p->size = sizeof(params);
}

/* The two MAXL values and control prefixes apply in opposite directions.
 * CHKT, the repeat prefix and the optional capabilities require agreement. */
static bool
prefix(unsigned ch)
{
	return (ch >= 33 && ch <= 62) || (ch >= 96 && ch <= 126);
}

int
km_negotiate(struct kermit *k, const struct km_packet *p)
{
	const uint8_t *d      = p->data;
	size_t         n      = p->size;
	bool           sender = k->t->config.upload;
	unsigned       length = n && d[0] >= 42 && d[0] <= 126 ? d[0] - 32 : 80;
	if (n > 1 && d[1] > 32 && d[1] <= 126)
		k->timeout = (d[1] - 32u) * 1000;
	if (n > 3 && d[2] >= 32 && d[2] <= 126) {
		k->npad = (uint8_t)(d[2] - 32);
		k->pad  = d[3] ^ 64;
	}
	if (n > 4 && d[4] > 32 && d[4] < 64)
		k->eol = (uint8_t)(d[4] - 32);
	if (n > 5 && prefix(d[5]))
		k->remote_ctl = d[5];
	if (n > 6 && prefix(d[6]) && d[6] != k->remote_ctl)
		k->eighth = d[6];
	if (k->force3)
		k->check = '3';
	else if (n > 7 && (d[7] == '3' || (!sender && (d[7] == '2' || d[7] == 'B'))))
		k->check = d[7];
	if (n > 8 && prefix(d[8]) && (!sender || d[8] == '~') && d[8] != k->remote_ctl && d[8] != k->eighth)
		k->repeat = d[8];
	if (k->eighth == k->ctl || k->repeat == k->ctl) {
		if (sender)
			return IO_ERROR_PROTOCOL;
		k->ctl = k->repeat == '!' || k->eighth == '!' ? '%' : '!';
	}
	if (n > 9) {
		size_t i = 9;
		k->caps  = (d[i] - 32u) & 62;
		do {
			if (i >= n || d[i] < 32 || d[i] > 95)
				return IO_ERROR_PROTOCOL;
		} while ((d[i++] - 32) & 1);
		if ((k->caps & KM_SLIDE) && i < n && d[i] > 33 && d[i] <= 63) {
			k->window = d[i] - 32u;
			if (k->window > KM_WINDOW)
				k->window = KM_WINDOW;
		}
		if (k->caps & KM_LONG) {
			length = 500;
			if (i + 2 < n && d[i + 1] >= 32 && d[i + 1] <= 126 && d[i + 2] >= 32 && d[i + 2] <= 126)
				length = (d[i + 1] - 32u) * 95 + d[i + 2] - 32u;
		}
		if (i + 7 < n && d[i + 7] >= 64 && d[i + 7] <= 95 && k->t->config.kermit_reliable) {
			k->stream = (d[i + 7] & 8) != 0;
			k->clear  = (d[i + 7] & 16) != 0;
		}
	}
	k->locking = k->eighth && (k->caps & KM_LOCK);
	if (length < 10 || length > KM_MAX)
		return IO_ERROR_PROTOCOL;
	k->limit = length - check_size(k->check) - (length <= 94 ? 2 : 0);
	return 0;
}

int
km_send(struct kermit *k, const struct km_packet *p)
{
	uint8_t *w = k->wire + k->npad;
	memset(k->wire, k->pad, k->npad);
	size_t check  = check_size(k->check);
	size_t length = p->size + check;
	if (length > KM_MAX || (length > 92 && !(k->caps & KM_LONG)))
		return IO_ERROR_OUT_OF_RANGE;
	w[0]       = 1;
	w[1]       = length > 92 ? 32 : (uint8_t)(34 + length);
	w[2]       = (uint8_t)(32 + p->seq);
	w[3]       = p->type;
	size_t pos = 4;
	if (length > 92) {
		w[4] = (uint8_t)(32 + length / 95);
		w[5] = (uint8_t)(32 + length % 95);
		block_check('1', w + 1, 5, w + 6);
		pos = 7;
	}
	memcpy(w + pos, p->data, p->size);
	pos += p->size;
	block_check(k->check, w + 1, pos - 1, w + pos);
	pos += check;
	w[pos++]         = k->eol;
	st_transfer_t *t = k->t;
	if (p->type == 'E' && st_transfer_cancelled(t)) {
		/* The regular short-write loop stops as soon as abort is set. */
		size_t sent = 0;
		while (sent < pos + k->npad) {
			ssize_t n =
			    t->config.send(t->config.send_context, k->wire + sent, pos + k->npad - sent, 100);
			if (n <= 0 || (size_t)n > pos + k->npad - sent)
				break;
			sent += (size_t)n;
		}
		return IO_ERROR_CANCELLED;
	}
	return st_transfer_send_bytes(t, k->wire, pos + k->npad, k->timeout);
}

static int
read_bytes(struct kermit *k, size_t start, size_t end)
{
	for (size_t i = start; i < end; ++i) {
		int ch = st_transfer_recv_ms(k->t, k->timeout);
		if (ch < 0) {
			if (st_transfer_cancelled(k->t))
				return IO_ERROR_CANCELLED;
			return st_transfer_connected(k->t) ? IO_ERROR_TIMED_OUT : IO_ERROR_NOT_CONNECTED;
		}
		k->wire[i] = (uint8_t)ch;
		/* The frame length bounds the read, including on clear channels
		 * where any byte value can appear in the payload. */
		if (i + 1 < end)
			i += st_transfer_recv_span(k->t, k->wire + i + 1, end - i - 1, NULL);
	}
	return 0;
}

int
km_read(struct kermit *k)
{
	uint8_t *w = k->wire;
	int      rc;
	do {
		rc = read_bytes(k, 0, 1);
		if (rc)
			return rc;
	} while (w[0] != 1);
	if ((rc = read_bytes(k, 1, 4)) != 0)
		return rc;
	if (w[1] < 32 || w[1] > 126 || w[2] < 32 || w[2] > 95)
		return IO_ERROR_INVALID_FORMAT;
	size_t  start = 4;
	size_t  length;
	uint8_t expected[3];
	if (w[1] == 32) {
		if (!(k->caps & KM_LONG))
			return IO_ERROR_INVALID_FORMAT;
		if ((rc = read_bytes(k, 4, 7)) != 0)
			return rc;
		block_check('1', w + 1, 5, expected);
		if (w[6] != expected[0] || w[4] < 32 || w[4] > 126 || w[5] < 32 || w[5] > 126)
			return IO_ERROR_INVALID_FORMAT;
		length = (w[4] - 32u) * 95 + w[5] - 32u;
		start  = 7;
	}
	else {
		if (w[1] < 35)
			return IO_ERROR_INVALID_FORMAT;
		length = w[1] - 34u;
	}
	if ((rc = read_bytes(k, start, start + length + 1)) != 0)
		return rc;
	/* FORCE-3 identifies itself inside the initial parameters. Verify
	 * the CRC before committing to the stronger initial block check. */
	bool    force  = w[3] == 'S' && length >= 11 && w[start + 7] == '5';
	uint8_t method = force ? '3' : w[3] == 'S' && !k->force3 ? '1' : k->check;
	size_t  check  = check_size(method);
	if (length < check || (w[start + length] != 13 && w[start + length] != 10))
		return IO_ERROR_INVALID_FORMAT;
	size_t pos = start + length - check;
	block_check(method, w + 1, pos - 1, expected);
	if (memcmp(w + pos, expected, check) != 0)
		return IO_ERROR_INVALID_FORMAT;
	if (force)
		k->force3 = true;
	struct km_packet *p = &k->input;
	p->seq              = (uint8_t)(w[2] - 32);
	p->type             = w[3];
	p->size             = length - check;
	memcpy(p->data, w + start, p->size);
	if (p->type == 'E') {
		k->peer_error = true;
		return IO_ERROR_PROTOCOL;
	}
	return 0;
}

/* Stop-and-wait control exchanges. A NAK for n+1 also acknowledges n,
 * except where the ACK must convey a negotiated parameter or file offset. */
int
km_request(struct kermit *k, struct km_packet *p)
{
	p->seq = k->seq;
	for (unsigned tries = 0; tries < KM_RETRIES; ++tries) {
		int rc = km_send(k, p);
		if (rc)
			return rc;
		/* A duplicate ACK from a prior retransmission is not a request
		 * to replay a file header, attributes or EOF. */
		for (unsigned n = 0; n < KM_RETRIES; ++n) {
			rc = km_read(k);
			if (rc || k->input.type != 'Y' || k->input.seq == p->seq)
				break;
		}
		if (rc == IO_ERROR_TIMED_OUT || rc == IO_ERROR_INVALID_FORMAT)
			continue;
		if (rc)
			return rc;
		struct km_packet *ack = &k->input;
		if (ack->type == 'N' && ack->seq == km_next(p->seq) && p->type != 'S' && p->type != 'A')
			ack->size = 0;
		else if (ack->type != 'Y' || ack->seq != p->seq)
			continue;
		k->seq = km_next(k->seq);
		return 0;
	}
	return IO_ERROR_TIMED_OUT;
}

/* Quoting order is locking shift, literal-shift escape, run, single
 * shift, control prefix, byte. No prefixed unit crosses a packet boundary. */
size_t
km_encode(struct kermit *k, uint8_t *out, uint8_t byte, unsigned count)
{
	uint8_t *start = out;
	uint8_t  low   = byte & 127;
	bool     high  = byte >= 128;
	if (k->locking && high != k->shifted && count >= 4) {
		*out++     = k->ctl;
		*out++     = high ? 'N' : 'O';
		k->shifted = high;
	}
	if (k->locking && (low == 14 || low == 15 || low == 16)) {
		*out++ = k->ctl;
		*out++ = 'P';
	}
	if (count > 1) {
		*out++ = k->repeat;
		*out++ = (uint8_t)(32 + count);
	}
	if (k->eighth && high != k->shifted) {
		*out++ = k->eighth;
		byte   = low;
	}
	if (k->shifted)
		byte = low;
	if ((low < 32 || low == 127)
	    && (!k->clear || low == 1 || low == 3 || low == 13 || low == 17 || low == 19 || low == 127
		|| low == k->eol || k->locking)) {
		*out++ = k->ctl;
		byte ^= 64;
	}
	else if (low == k->ctl || (k->eighth && low == k->eighth) || (k->repeat && low == k->repeat))
		*out++ = k->ctl;
	*out++ = byte;
	return (size_t)(out - start);
}

int
km_decode(struct kermit *k, const struct km_packet *p, int (*sink)(void *, uint8_t, unsigned), void *context)
{
	bool   literal = false;
	size_t i       = 0;
	while (i < p->size) {
		unsigned count = 1;
		if (k->repeat && p->data[i] == k->repeat) {
			if (++i >= p->size || p->data[i] < 33 || p->data[i] > 126)
				return IO_ERROR_INVALID_FORMAT;
			count = p->data[i++] - 32u;
		}
		bool single = k->eighth && i < p->size && p->data[i] == k->eighth;
		if (single)
			++i;
		if (i >= p->size)
			return IO_ERROR_INVALID_FORMAT;
		uint8_t byte = p->data[i++];
		if (byte == k->remote_ctl) {
			if (i >= p->size)
				return IO_ERROR_INVALID_FORMAT;
			byte = p->data[i++];
			if ((byte & 127) >= 63 && (byte & 127) <= 95)
				byte ^= 64;
		}
		if (!literal && !single && k->locking && byte >= 14 && byte <= 16) {
			if (byte == 16)
				literal = true;
			else
				k->shifted = byte == 14;
			continue;
		}
		literal = false;
		if (single != k->shifted)
			byte |= 128;
		int rc = sink(context, byte, count);
		if (rc)
			return rc;
	}
	return literal ? IO_ERROR_INVALID_FORMAT : 0;
}
