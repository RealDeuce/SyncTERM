/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "turbo_internal.h"

#define CHECK(x)                                                                \
	do {                                                                    \
		if (!(x)) {                                                     \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
			exit(1);                                                \
		}                                                               \
	} while (0)

struct fixture {
	char   *path;
	bool    overwrite, cancel, warned;
	uint8_t replies[32];
	size_t  used;
};

static void
reply(void *ctx, const uint8_t *bytes, size_t size)
{
	struct fixture *f = ctx;
	CHECK(size <= sizeof(f->replies) - f->used);
	memcpy(f->replies + f->used, bytes, size);
	f->used += size;
}

static void
alert(void *ctx, const char *title, const char *message)
{
	struct fixture *f = ctx;
	CHECK(*title && *message);
	f->warned = true;
}

static int
pick(void *ctx, const char *name, char **path, bool *overwrite)
{
	struct fixture *f = ctx;
	CHECK(strcmp(name, "DEMO.prg") == 0 || strcmp(name, "DEMO.seq") == 0);
	if (f->cancel)
		return 0;
	*path = malloc(strlen(f->path) + 1);
	CHECK(*path);
	memcpy(*path, f->path, strlen(f->path) + 1);
	*overwrite = f->overwrite;
	return 0;
}

static void
feed(struct st_turbo56k *t, const uint8_t *bytes, size_t size)
{
	for (size_t i = 0; i < size; ++i)
		CHECK(st_turbo56k_feed(t, bytes + i, 1) == 0);
}

static void
check_file(const char *path, const char *expected)
{
	char  bytes[32];
	FILE *file;
	CHECK(fs_open(&file, path, "rb") == 0);
	CHECK(file && fread(bytes, 1, sizeof(bytes), file) == strlen(expected));
	CHECK(memcmp(bytes, expected, strlen(expected)) == 0 && !ferror(file));
	CHECK(fclose(file) == 0);
}

static void
files(struct st_turbo56k *t, struct fixture *f, const char *base)
{
	FILE *file;
	CHECK(!fs_create_sibling_temp(&f->path, &file, base));
	CHECK(!fclose(file) && !fs_remove_file(f->path));
	uint8_t       start[] = {255, 0x86, 128, 'D', 'E', 'M', 'O', 0};
	uint8_t       block[] = {0, 9, 0, 0, '1', '2', '3', '4', '5', '6', '7', '8', '9'};
	const uint8_t end[]   = {0, 0, 0, 0};
	feed(t, start, sizeof(start));
	feed(t, block, sizeof(block));
	block[2] = 0x29;
	block[3] = 0xb1;
	feed(t, block, sizeof(block));
	feed(t, end, sizeof(end));
	CHECK(f->used == 3 && !memcmp(f->replies, "\x81\xaa\x81", 3));
	check_file(f->path, "123456789");

	/* A competing destination survives no-clobber publication. */
	f->used  = 0;
	start[2] = 0;
	feed(t, start, sizeof(start));
	feed(t, end, sizeof(end));
	CHECK(f->used == 1 && f->replies[0] == 0x81 && f->warned);
	check_file(f->path, "123456789");

	f->overwrite = true;
	feed(t, start, sizeof(start));
	feed(t, block, 6);
	st_turbo56k_finish(t);
	check_file(f->path, "123456789");
	f->cancel = true;
	feed(t, start, sizeof(start));
	CHECK(f->replies[f->used - 1] == 0x42);
	feed(t, end, sizeof(end));
	check_file(f->path, "123456789");
	f->cancel = false;
	feed(t, start, sizeof(start));
	feed(t, end, sizeof(end));
	check_file(f->path, "");
	CHECK(!fs_remove_file(f->path));
	free(f->path);
}

static void
sound(struct st_turbo56k *t, struct fixture *f)
{
	int16_t pcm[882 * 2];
	CHECK(!st_audio_runtime_create_pull(&t->config.audio));
	const uint8_t sample[] = {255, 0x83, 0xf1, 0, 0xfe};
	feed(t, sample, sizeof(sample));
	CHECK(!st_audio_runtime_pull(t->config.audio, pcm, 8));
	for (unsigned i = 0; i < 8; ++i) {
		CHECK(pcm[2 * i] == pcm[2 * i + 1]);
		CHECK(i < 3 ? pcm[2 * i] < 0 : i < 7 ? pcm[2 * i] > 0 : pcm[2 * i] == 0);
	}

	uint8_t order[27] = {255, 0x85};
	for (unsigned i = 0; i < 25; ++i)
		order[i + 2] = 24 - i;
	feed(t, order, sizeof(order));
	/* Reverse table: bits 0,18,19,20,23,24 are volume, SR, AD,
	 * control, frequency high and frequency low. */
	const uint8_t voice[] = {0x84, 255, 10, 1, 0x9c, 0, 1, 15, 0xf0, 0, 0x21, 0x20, 0};
	feed(t, voice, sizeof(voice));
	CHECK(!st_audio_runtime_pull(t->config.audio, pcm, 882));
	int low = 32767, high = -32768;
	for (unsigned i = 0; i < 882; ++i) {
		CHECK(pcm[2 * i] == pcm[2 * i + 1]);
		if (pcm[2 * i] < low)
			low = pcm[2 * i];
		if (pcm[2 * i] > high)
			high = pcm[2 * i];
	}
	CHECK(high - low > 1000);
	f->used              = 0;
	const uint8_t hold[] = {4, 0, 0, 0, 0};
	for (unsigned i = 2; i <= 150; ++i) {
		feed(t, hold, sizeof(hold));
		CHECK(!st_audio_runtime_pull(t->config.audio, pcm, 881));
		st_turbo56k_poll(t);
		CHECK(f->used == (size_t)(i > 50));
		CHECK(!st_audio_runtime_pull(t->config.audio, pcm, 1));
		st_turbo56k_poll(t);
		CHECK(f->used == (size_t)((i >= 50) + (i >= 150)));
	}
	CHECK(st_turbo56k_stop_audio(t) && st_turbo56k_stop_audio(t));
	CHECK(f->used == 3 && !memcmp(f->replies, "\x01\x01\xff", 3));
	const uint8_t end = 0;
	feed(t, &end, 1);
	CHECK(!st_turbo56k_stop_audio(t));
	st_turbo56k_finish(t);
	st_audio_runtime_destroy(t->config.audio);
}

int
main(int argc, char **argv)
{
	CHECK(argc == 2);
	struct fixture      fixture = {0};
	struct st_turbo56k *t       = calloc(1, sizeof(*t));
	CHECK(t);
	t->config = (struct st_turbo56k_config) {.reply = reply,
	    .context                                    = &fixture,
	    .pick_save                                  = pick,
	    .alert = alert, .ui_context = &fixture};
	const uint8_t query[] = {255, 0xa3, 0x91, 0xa3, 0x86, 0xfe};
	feed(t, query, sizeof(query));
	CHECK(fixture.used == 2 && fixture.replies[0] == 0x80 && fixture.replies[1] == 0);
	fixture.used = 0;
	files(t, &fixture, argv[1]);
	sound(t, &fixture);
	st_turbo56k_destroy(t);
	return 0;
}
