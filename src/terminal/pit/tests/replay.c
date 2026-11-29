/* Byte-for-byte playback of original PIT/PTERM serial captures.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>

#include "pit_client.h"

struct replay {
	uint8_t *data;
	size_t   pos, size;
};

static int
read_byte(void *ctx, uint8_t *v, uint64_t deadline)
{
	struct replay *r = ctx;
	(void)deadline;
	if (r->size - r->pos < 2 || r->data[r->pos] != 'H')
		return -28;
	*v = r->data[r->pos + 1];
	r->pos += 2;
	return 0;
}

static int
write_bytes(void *ctx, const uint8_t *v, size_t n)
{
	struct replay *r = ctx;
	for (size_t i = 0; i < n; ++i) {
		if (r->size - r->pos < 2 || r->data[r->pos] != 'C' || r->data[r->pos + 1] != v[i]) {
			fprintf(stderr, "unexpected write %02x at byte %zu\n", v[i], r->pos / 2);
			return -34;
		}
		r->pos += 2;
	}
	return 0;
}

static int
key(void *ctx, const struct pit_screen *screen, bool mouse)
{
	struct replay *r = ctx;
	static size_t  prev;
	(void)mouse;
	if (r->pos == prev || r->size - r->pos < 2) {
		fprintf(stderr, "unexpected key wait at %zu, menu %u\n", r->pos / 2, screen->menu);
		return -34;
	}
	prev = r->pos;
	if (r->data[r->pos] == 'H')
		return PIT_REMOTE;
	const uint8_t *p = r->data + r->pos;
	if (r->size - r->pos >= 16 && p[1] == 5 && p[3] == 24 && p[5] == 1 && !p[7])
		return p[9];
	return p[1];
}

static int
draw(void *ctx, const struct pit_screen *s)
{
	(void)ctx;
	(void)s;
	return 0;
}

int
main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f || fseek(f, 0, SEEK_END))
		return 2;
	long len = ftell(f);
	if (len < 0 || len > 10000000 || len % 2 || fseek(f, 0, SEEK_SET))
		return 2;
	struct replay r = {.data = malloc((size_t)len), .size = (size_t)len};
	if (!r.data || fread(r.data, 1, r.size, f) != r.size)
		return 2;
	fclose(f);
	while (r.pos < r.size && r.data[r.pos] == 'H')
		r.pos += 2;
	const struct pit_host host = {
	    {&r, read_byte, write_bytes},
            NULL, draw, key, NULL, NULL
        };
	int status = pit_client_run(&host);
	fprintf(stderr, "status %d, consumed %zu/%zu bytes\n", status, r.pos / 2, r.size / 2);
	/* Only raw terminal output may follow the acknowledged handoff. */
	for (size_t i = r.pos; i < r.size; i += 2)
		if (r.data[i] != 'H' || r.data[i + 1] == 24)
			status = -34;
	free(r.data);
	return status != 0;
}
