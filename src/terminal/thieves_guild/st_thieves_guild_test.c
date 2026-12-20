/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "st_thieves_guild.h"

#define CHECK(expr)                                                        \
	do {                                                               \
		if (!(expr)) {                                             \
			fprintf(stderr, "line %d: %s\n", __LINE__, #expr); \
			return 1;                                          \
		}                                                          \
	} while (0)

struct trace {
	char   text[80], reply[16];
	size_t text_size, reply_size;
};

static int
pass(void *context, const uint8_t *data, size_t size, size_t *used)
{
	struct trace *trace = context;
	if (size > sizeof(trace->text) - trace->text_size)
		return -1;
	memcpy(trace->text + trace->text_size, data, size);
	trace->text_size += size;
	*used = size;
	return 0;
}

static int
reply(void *context, const uint8_t *data, size_t size)
{
	struct trace *trace = context;
	if (size > sizeof(trace->reply) - trace->reply_size)
		return -1;
	memcpy(trace->reply + trace->reply_size, data, size);
	trace->reply_size += size;
	return 0;
}

static bool
feed(struct st_thieves_guild *tg, const char *data, size_t size)
{
	size_t used = 0;
	return !st_tg_feed(tg, (const uint8_t *)data, size, &used) && used == size;
}

static int
peak(st_audio_runtime_t *runtime)
{
	int16_t stereo[8192 * 2];
	if (st_audio_runtime_pull(runtime, stereo, 8192))
		return -1;
	int level = 0;
	for (size_t i = 0; i < 8192 * 2; ++i) {
		int sample = abs((int)stereo[i]);
		if (sample > level)
			level = sample;
	}
	return level;
}

int
main(void)
{
	static const char banner[] = "Reading the Scrolls...\r\n";
	static const char wire[] =
	    "Reading the Scrolls...\r\n\x12\x14"
	    "\x12" "1x\x14" "\x12" "00000\x14" "\x12" "1"
	    "\x12" "124\x14OK" "\x12" "0\x14" "\x12hello";
	static const char        expected[] = "Reading the Scrolls...\r\nOK\022hello";
	struct st_cterm_config   config     = {0};
	struct trace             trace;
	struct st_tg_device      device = {.config = &config, .context = &trace, .pass = pass, .reply = reply};
	struct st_thieves_guild *tg     = NULL;
	for (size_t split = 0; split < sizeof(wire); ++split) {
		memset(&trace, 0, sizeof(trace));
		CHECK(!st_tg_create(&tg, &device));
		CHECK(feed(tg, wire, split) && feed(tg, wire + split, sizeof(wire) - 1 - split));
		CHECK(trace.reply_size == 7 && !memcmp(trace.reply, "\x12" "0001\x12\x11", 7));
		CHECK(trace.text_size == sizeof(expected) - 1
		      && !memcmp(trace.text, expected, sizeof(expected) - 1));
		CHECK(!st_tg_close(&tg));
	}
	/* The mixer is driven entirely by this test. Teardown also cancels a
	 * playing sample and quiesces the running ocean source. */
	CHECK(!st_audio_runtime_create_pull(&config.audio));
	memset(&trace, 0, sizeof(trace));
	CHECK(!st_tg_create(&tg, &device));
	CHECK(feed(tg, banner, sizeof(banner) - 1));
	CHECK(!st_tg_waiting(tg));
	/* Startup queues 4500 then 3800 samples at 24576/5 Hz. The sixth
	 * 8192-frame pull begins in the second clip at output frame 40960. */
	for (unsigned block = 0; block < 10; ++block)
		CHECK(peak(config.audio) > 0);
	CHECK(peak(config.audio) == 0);
	CHECK(trace.reply_size == 6 && !memcmp(trace.reply, "\x12" "0001\x12", 6));
	CHECK(!st_tg_close(&tg));

	const struct {
		const char *code;
		bool waits;
		int min_peak;
	} effects[] = {
		{"104", true, 1},
		{"115", true, 5827}, /* Short login greeting, at least -15 dBFS. */
		{"130", true, 1},
		{"131", false, 1},
	};
	for (size_t i = 0; i < sizeof(effects) / sizeof(*effects); ++i) {
		memset(&trace, 0, sizeof(trace));
		CHECK(!st_tg_create(&tg, &device));
		CHECK(feed(tg, banner, sizeof(banner) - 1));
		CHECK(feed(tg, "OK", 2));
		CHECK(peak(config.audio) == 0);
		char command[8];
		int  size = snprintf(command, sizeof(command), "\022%s\024", effects[i].code);
		CHECK(feed(tg, command, (size_t)size));
		CHECK(st_tg_waiting(tg) == effects[i].waits);
		CHECK(trace.reply_size == (effects[i].waits ? 6u : 7u));
		CHECK(peak(config.audio) >= effects[i].min_peak);
		CHECK(st_tg_audio(tg, false));
		CHECK(st_tg_audio(tg, true));
		CHECK(!st_tg_audio(tg, false) && peak(config.audio) == 0);
		CHECK(!st_tg_close(&tg) && tg == NULL);
		CHECK(peak(config.audio) == 0);
	}
	st_audio_runtime_destroy(config.audio);
	return EXIT_SUCCESS;
}
