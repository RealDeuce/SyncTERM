/* Byte-for-byte playback of original PIT/PTERM serial captures.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "pit_client.h"

struct replay {
	uint8_t *data;
	size_t             pos, size, snapshot_at;
	FILE              *snapshots;
	uint64_t          *timestamps, now;
	struct pit_pointer pointer;
	bool               mouse, trace_sounds;
};

static int
read_byte(void *ctx, uint8_t *v, uint64_t deadline, bool consume)
{
	struct replay *r = ctx;
	(void)deadline;
	if (r->pos == r->size)
		return IO_ERROR_NOT_CONNECTED;
	if (r->data[r->pos] != 'H')
		return IO_ERROR_PROTOCOL;
	*v = r->data[r->pos + 1];
	if (consume)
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
			return IO_ERROR_PROTOCOL;
		}
		r->pos += 2;
	}
	return 0;
}

static int draw(void *ctx, const struct pit_screen *s);

static int
key(void *ctx, const struct pit_screen *screen, bool mouse, uint64_t deadline)
{
	struct replay *r = ctx;
	static size_t  prev;
	if (r->mouse != mouse) {
		r->mouse = mouse;
		if (draw(ctx, screen))
			return IO_ERROR_IO;
	}
	if (r->timestamps && deadline <= r->timestamps[r->pos / 2]) {
		r->now = deadline;
		return IO_ERROR_TIMED_OUT;
	}
	if (r->pos == r->size)
		return IO_ERROR_NOT_CONNECTED;
	if (r->pos == prev) {
		fprintf(stderr, "unexpected key wait at %zu, menu %u\n", r->pos / 2, screen->menu);
		return IO_ERROR_PROTOCOL;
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
frame(void *ctx, const struct pit_screen *s, unsigned milliseconds)
{
	struct replay *r = ctx;
	if (r->snapshots && r->pos / 2 == r->snapshot_at) {
		printf("page %u %u\n", s->visible, milliseconds);
		for (int y = 0; y < PIT_HEIGHT; ++y) {
			const uint8_t *row = s->pixels[s->visible][y];
			uint8_t        cursor[16];
			size_t         count = 0;
			if (r->mouse && !s->pointer_hidden && y < 8) {
				count = sizeof(cursor);
				for (size_t x = 0; x < count; ++x)
					cursor[x] = pit_pointer_colour(&r->pointer, (int)x, y, row[x]);
				if (fwrite(cursor, 1, count, r->snapshots) != count)
					return IO_ERROR_IO;
			}
			if (fwrite(row + count, 1, PIT_WIDTH - count, r->snapshots) != PIT_WIDTH - count)
				return IO_ERROR_IO;
		}
	}
	return 0;
}

static int
milliseconds(void *ctx, uint64_t *now)
{
	const struct replay *r    = ctx;
	uint64_t             last = r->timestamps && r->pos ? r->timestamps[r->pos / 2 - 1] : 0;
	*now                      = r->now > last ? r->now : last;
	return 0;
}

static int
frame_until(void *ctx, const struct pit_screen *s, uint64_t deadline)
{
	struct replay *r = ctx;
	uint64_t now;
	milliseconds(ctx, &now);
	if (now >= deadline)
		return 0;
	r->now = deadline;
	return frame(ctx, s, (unsigned)(deadline - now));
}

static int
draw(void *ctx, const struct pit_screen *s)
{
	return frame(ctx, s, 0);
}

static void
sound(void *ctx, unsigned index, bool wait)
{
	struct replay *r = ctx;
	if (r->trace_sounds)
		printf("%zu %u %d\n", r->pos / 2, index, wait);
	if (r->snapshots && r->pos / 2 == r->snapshot_at)
		printf("sound %u\n", index);
}

int
main(int argc, char **argv)
{
	bool no_audio = argc > 2 && !strcmp(argv[argc - 1], "--no-audio");
	if (no_audio)
		--argc;
	bool trace_sounds = (argc == 3 || argc == 4) && !strcmp(argv[2], "--sounds");
	bool allow_eof = ((trace_sounds && argc == 4) || argc == 6)
	    && !strcmp(argv[argc - 1], "--allow-eof");
	if (trace_sounds && argc == 4 && !allow_eof)
		return 2;
	if (argc != 2 && argc != 5 && !allow_eof && !trace_sounds)
		return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f || fseek(f, 0, SEEK_END))
		return 2;
	long len = ftell(f);
	if (len < 0 || len > 10000000 || len % 2 || fseek(f, 0, SEEK_SET))
		return 2;
	struct replay r = {.data = malloc((size_t)len), .size = (size_t)len, .trace_sounds = trace_sounds};
	if (!r.data || fread(r.data, 1, r.size, f) != r.size)
		return 2;
	fclose(f);
	while (r.pos < r.size && r.data[r.pos] == 'H')
		r.pos += 2;
	if (argc >= 5) {
		if (pit_load_pointer(&r.pointer))
			return 2;
		FILE *times  = fopen(argv[4], "rb");
		r.timestamps = malloc((r.size / 2 + 1) * sizeof(*r.timestamps));
		if (!times || !r.timestamps
		    || fread(r.timestamps, sizeof(*r.timestamps), r.size / 2 + 1, times) != r.size / 2 + 1)
			return 2;
		fclose(times);
		r.snapshot_at = strtoul(argv[2], NULL, 10);
		r.snapshots   = fopen(argv[3], "wb");
		if (!r.snapshots)
			return 2;
	}
	const struct pit_host host = {
	    .wire         = {.context = &r, .read = read_byte, .write = write_bytes},
	    .draw         = draw,
	    .frame        = frame,
	    .frame_until  = frame_until,
	    .sound        = no_audio ? NULL : sound,
	    .next         = key,
	    .milliseconds = milliseconds
        };
	int status = pit_client_run(&host, NULL);
	fprintf(stderr, "status %d, consumed %zu/%zu bytes\n", status, r.pos / 2, r.size / 2);
	/* Only raw terminal output may follow the acknowledged handoff. */
	for (size_t i = r.pos; i < r.size; i += 2)
		if (r.data[i] != 'H' || r.data[i + 1] == 24)
			status = IO_ERROR_PROTOCOL;
	/* Some recordings stop at an input wait or mid-conversation. */
	if (allow_eof && r.pos == r.size && status == IO_ERROR_NOT_CONNECTED)
		status = 0;
	if (r.snapshots && fclose(r.snapshots))
		status = IO_ERROR_IO;
	free(r.timestamps);
	free(r.data);
	return status != 0;
}
