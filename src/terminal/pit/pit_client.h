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

enum { PIT_BIOS_TICK_US = 54925 };

struct pit_host {
	struct pit_wire wire;
	/* The replay host supplies the recording clock for display timers. */
	int             (*milliseconds)(void *, uint64_t *);
	int             (*frame)(void *, const struct pit_screen *, unsigned milliseconds);
	/* Present until this monotonic deadline. An expired frame may be skipped. */
	int             (*frame_until)(void *, const struct pit_screen *, uint64_t deadline);
	int             (*flush_keys)(void *);
	int             (*wait_release)(void *);
	bool            (*sound_configured)(void *);
	int             (*draw)(void *, const struct pit_screen *);
	int             (*next)(void *, const struct pit_screen *, bool mouse, uint64_t deadline);
	/* Wait for this sample to finish when requested by a scripted sequence. */
	void            (*sound)(void *, unsigned, bool wait);
	int             (*music)(void *, const uint8_t *, size_t);
	/* Local key or timeout. Leave queued BBS bytes for the restored terminal. */
	int (*local_wait)(void *, const struct pit_screen *, bool mouse, unsigned milliseconds);
};

int16_t *pit_decode_voice(unsigned, size_t *count, unsigned *rate);
struct pit_invitation {
	size_t matched;
	size_t block_byte;
};

bool pit_invitation(struct pit_invitation *, uint8_t byte);
/* Optional DOS text-mode notice to show after restoring the terminal. */
int pit_client_run(const struct pit_host *, const char **exit_notice);
#endif
