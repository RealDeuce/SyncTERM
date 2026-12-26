/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PRIVATE_KERMIT_H
#define ST_PRIVATE_KERMIT_H
#include "transfer_internal.h"

enum {
	KM_MAX     = 9024,
	KM_WINDOW  = 8,
	KM_RETRIES = 10,
	KM_LONG    = 2,
	KM_SLIDE   = 4,
	KM_ATTR    = 8,
	KM_RESEND  = 16,
	KM_LOCK    = 32
};

struct km_packet {
	uint8_t seq, type;
	uint8_t data[KM_MAX];
	size_t  size;
};

struct km_slot {
	struct km_packet packet;
	int64_t          offset;
	unsigned         retries;
	bool             present, acked;
};

/* One per worker. Only D packets can occupy more than one window slot. */
struct kermit {
	st_transfer_t   *t;
	unsigned         timeout, window, caps;
	size_t           limit;
	uint8_t          seq, check, pad, npad, eol, ctl, remote_ctl, eighth, repeat;
	bool             locking, shifted, stream, clear, peer_error, force3;
	struct km_packet input, reply;
	struct km_slot   slots[KM_WINDOW];
	uint8_t          wire[KM_MAX + 110];
};

static inline bool
km_text_mode(enum st_kermit_mode mode)
{
	return mode == ST_KERMIT_UTF8 || mode == ST_KERMIT_CP437 || mode == ST_KERMIT_ASCII;
}

static inline uint8_t
km_next(uint8_t n)
{
	return (uint8_t)((n + 1) & 63);
}

void   km_init(struct kermit *k, st_transfer_t *t);
void   km_offer(struct kermit *k, struct km_packet *p);
int    km_negotiate(struct kermit *k, const struct km_packet *p);
int    km_send(struct kermit *k, const struct km_packet *p);
int    km_read(struct kermit *k);
int    km_request(struct kermit *k, struct km_packet *p);
size_t km_encode(struct kermit *k, uint8_t *out, uint8_t byte, unsigned count);
int km_decode(struct kermit *k, const struct km_packet *p, int (*sink)(void *, uint8_t, unsigned), void *context);
#endif
