/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_CLIENT_H
#define ST_PIT_CLIENT_H
#include "pit_screen.h"
#include "pit_wire.h"

/* All callbacks run on the connected session's owner thread. next returns
 * a DOS character (with PIT_MOUSE_KEY set for a menu click), or PIT_REMOTE
 * when a byte is waiting on the wire. */
enum {
	PIT_REMOTE = 256,
	PIT_MOUSE_KEY = 512
};

struct pit_host {
	struct pit_wire wire;
	int             (*frame)(void *, const struct pit_screen *, unsigned milliseconds);
	int             (*draw)(void *, const struct pit_screen *);
	int             (*next)(void *, const struct pit_screen *, bool mouse);
	void            (*sound)(void *, unsigned);
	int             (*music)(void *, const uint8_t *, size_t);
};

int16_t *pit_decode_voice(unsigned, size_t *count, unsigned *rate);
bool     pit_invitation(size_t *matched, uint8_t byte);
int      pit_client_run(const struct pit_host *);
#endif
