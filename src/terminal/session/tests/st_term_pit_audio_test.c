/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "st_term_pit.h"

static int
check_voices(array_list_t *channels, audio_engine_t *engine)
{
	/* Frame counts and samples at 0 and 30 ms from the extracted WAVs,
	 * resampled to the mixer rate and run through its unity-gain soft clip. */
	static const struct {
		unsigned index;
		size_t   frames;
		int      first, at_30_ms;
	} expected[] = {{65, 85317, 0, -767}, {63, 42390, -511, 511}, {64, 41955, 4074, -6319}};
	for (size_t i = 0; i < sizeof(expected) / sizeof(*expected); ++i) {
		int16_t pcm[AUDIO_SAMPLE_RATE * 3 / 100 * AUDIO_CHANNELS];
		audio_stream_t *stream = st_term_pit_play_effect(channels, engine, expected[i].index);
		if (!stream || audio_stream_buffered_frames(stream) != expected[i].frames
		    || audio_engine_pull(engine, pcm, AUDIO_SAMPLE_RATE * 3 / 100)
		    || abs(pcm[0] - expected[i].first) > 1 || pcm[0] != pcm[1]
		    || audio_engine_pull(engine, pcm, 1)
		    || abs(pcm[0] - expected[i].at_30_ms) > 1 || pcm[0] != pcm[1]) {
			fprintf(stderr, "PIT voice %u did not match reference PCM\n", expected[i].index);
			return EXIT_FAILURE;
		}
		for (size_t left = audio_stream_buffered_frames(stream); left;) {
			size_t frames = left > AUDIO_SAMPLE_RATE * 3 / 100 ? AUDIO_SAMPLE_RATE * 3 / 100 : left;
			if (audio_engine_pull(engine, pcm, frames))
				return EXIT_FAILURE;
			left -= frames;
		}
		if (!audio_stream_is_idle(stream) || audio_engine_pull(engine, pcm, 1) || pcm[0] || pcm[1])
			return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}

int
st_term_pit_audio_test_main(void)
{
	/* First stereo frame at each marked time, from the independently extracted
	 * PITVOC WAVs at unity gain through the mixer's soft clip. At 20 ms the
	 * source samples are 3200 (HIT01), -3712 (first MOVE01), 1536 (second). */
	static const struct {
		unsigned tick;
		int      sample;
	} expected[] = {{0, 7904}, {1, -6320}, {2, 1021}, {3, 254}, {4, 894}, {22, -6072}, {23, 0}};
	audio_engine_t *engine;
	if (audio_engine_create_pull(&engine))
		return EXIT_FAILURE;
	int    result = EXIT_FAILURE;
	size_t next   = 0;
	array_list_t channels = NULL;
	st_term_pit_play_effect(&channels, engine, 18); /* HIT01 lasts 224 ms. */
	for (unsigned tick = 0; next < sizeof(expected) / sizeof(*expected); ++tick) {
		int16_t pcm[AUDIO_SAMPLE_RATE / 100 * AUDIO_CHANNELS];
		if (tick == 1 || tick == 2)
			st_term_pit_play_effect(&channels, engine, 35); /* MOVE01 lasts 19 ms. */
		if (tick == 5) {
			/* HIT01 occupies channel 0. Both movement channels are now idle. */
			st_term_pit_play_effect(&channels, engine, 35);
			if (array_list_count(channels) != 3 || audio_stream_is_idle(channels[1])
			    || !audio_stream_is_idle(channels[2])) {
				fprintf(stderr, "PIT movement did not reuse channel 1\n");
				goto done;
			}
		}
		if (audio_engine_pull(engine, pcm, AUDIO_SAMPLE_RATE / 100))
			goto done;
		if (tick != expected[next].tick)
			continue;
		if (abs(pcm[0] - expected[next].sample) > 1 || pcm[1] != pcm[0]) {
			fprintf(stderr, "PIT effects at %u ms: expected %d, got %d/%d\n",
			    tick * 10, expected[next].sample, (int)pcm[0], (int)pcm[1]);
			goto done;
		}
		++next;
	}
	st_term_pit_play_effect(&channels, engine, 35);
	if (array_list_count(channels) != 3 || audio_stream_is_idle(channels[0])
	    || !audio_stream_is_idle(channels[1]) || !audio_stream_is_idle(channels[2]))
		fprintf(stderr, "PIT movement did not reuse channel 0\n");
	else {
		st_term_pit_free_effects(&channels);
		result = check_voices(&channels, engine);
	}
done:
	st_term_pit_free_effects(&channels);
	audio_engine_destroy(engine);
	return result;
}
