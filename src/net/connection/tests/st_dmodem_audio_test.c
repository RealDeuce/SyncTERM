/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>

#include "dmodem_audio.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static bool
check_output(st_audio_runtime_t *runtime, size_t frames, int expected)
{
	int16_t output[882 * AUDIO_CHANNELS];
	if (frames > 882 || st_audio_runtime_pull(runtime, output, frames))
		return false;
	for (size_t i = 0; i < frames * AUDIO_CHANNELS; ++i) {
		if (abs(output[i] - expected) > (expected ? 1 : 0)) {
			fprintf(stderr, "sample %zu: expected %d, got %d\n", i, expected, output[i]);
			return false;
		}
	}
	return true;
}

int
main(void)
{
	st_audio_runtime_t *runtime;
	struct st_dmodem_audio speaker = {0};
	int16_t rx[160], tx[160];
	for (size_t i = 0; i < 160; ++i) {
		rx[i] = 32000;
		tx[i] = 32000;
	}
	CHECK(!st_audio_runtime_create_pull(&runtime));
	st_dmodem_audio_start(&speaker, runtime);
	CHECK(check_output(runtime, 100, 0));
	/* 20 ms at 8 kHz becomes 882 stereo frames. Apply -15 dB to the
	 * full sum of the line signals, even above the signed 16-bit range.
	 * The mixer soft-limits 64000 * 10^(-15/20) to about 10944. */
	for (int i = 0; i < 10; ++i) {
		st_dmodem_audio_push(&speaker, rx, tx, 160, 8000, 2);
		CHECK(check_output(runtime, 311, 10944));
		CHECK(check_output(runtime, 571, 10944));
		CHECK(check_output(runtime, 1, 0));
	}
	for (size_t i = 0; i < 160; ++i)
		rx[i] = -32000;
	st_dmodem_audio_push(&speaker, rx, tx, 160, 8000, 3);
	CHECK(check_output(runtime, 882, 0));
	/* One frame into a rising edge, the interpolated sample is
	 * 32000 * 8000/44100 before gain and limiting. */
	int16_t edge[] = {0, 32000};
	int16_t zero[] = {0, 0};
	st_dmodem_audio_push(&speaker, edge, zero, 2, 8000, 2);
	CHECK(check_output(runtime, 1, 0));
	CHECK(check_output(runtime, 1, 1031));
	int16_t rising[4 * AUDIO_CHANNELS];
	CHECK(!st_audio_runtime_pull(runtime, rising, 4));
	CHECK(check_output(runtime, 6, 5633));
	CHECK(check_output(runtime, 1, 0));
	/* A stalled consumer must not block the modem or overwrite unread PCM. */
	st_dmodem_audio_push(&speaker, rx, rx, 160, 8000, 1);
	for (int i = 0; i < 100; ++i)
		st_dmodem_audio_push(&speaker, tx, tx, 160, 8000, 3);
	CHECK(check_output(runtime, 800, -10944));
	st_dmodem_audio_stop(&speaker);
	st_dmodem_audio_push(&speaker, tx, tx, 160, 8000, 2);
	CHECK(check_output(runtime, 882, 0));
	st_audio_runtime_destroy(runtime);

	struct st_dmodem_audio disabled = {0};
	CHECK(!st_audio_runtime_create(&runtime, 0));
	st_dmodem_audio_start(&disabled, runtime);
	CHECK(!disabled.stream);
	st_dmodem_audio_stop(&disabled);
	st_audio_runtime_destroy(runtime);
	return 0;
}
