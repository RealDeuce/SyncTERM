/* Land of Devastation 5.11 terminal records. SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_LOD_H
#define ST_LOD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct lod_detector {
	size_t matched;
	bool   exited;
};

bool lod_invitation(struct lod_detector *, uint8_t);

struct lod_state {
	/* Shared FULL/NOMAP fields use FULL offsets. All words are little-endian. */
	uint8_t general[815], misc[330], combat[610], rank[477], mapper[4004];
	uint8_t lr[84]; /* terrain, map number, X and Y */
	bool    have_map, have_status, have_lr, have_mapper, dirty;
};

struct lod_host {
	void *ctx;
	int   (*reply)(void *, uint8_t);
	int   (*text)(void *, const uint8_t *, size_t);
	/* Borrowed decoded CP437 screen on a matching resource and checksum. */
	const uint8_t *(*ansi)(void *, const char *, unsigned, size_t *);
	int            (*local_text)(void *, const uint8_t *, size_t);
	void           (*music)(void *, const char *);
};

struct lod_client {
	struct lod_host  host;
	struct lod_state state;
	uint8_t          frame[4101], probe[6];
	size_t           used, total, pending_probe, discard;
	unsigned         status_probes;
	bool             got_status, need_map;
	size_t           team_heading, registered_notice, shareware_notice;
	bool             saw_standings, door_closed;
};

static inline unsigned
lod_word(const uint8_t *p)
{
	return p[0] + 256u * p[1];
}

bool lod_unpack(const uint8_t *, size_t, uint8_t *, size_t);
bool lod_name(char out[9], const uint8_t *pascal);
int  lod_feed(struct lod_client *, const uint8_t *, size_t, size_t *consumed);
int  lod_timeout(struct lod_client *);
#endif
