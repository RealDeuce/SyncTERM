/* Exercise the real backend dispatcher with device-free adapters. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>

#include "music_internal.h"

#define CHECK(e)                                                   \
	do {                                                       \
		if (!(e)) {                                        \
			fprintf(stderr, "%d: %s\n", __LINE__, #e); \
			exit(1);                                   \
		}                                                  \
	} while (0)

static int
unexpected_send(void *context, const uint8_t *bytes, size_t size)
{
	(void)context;
	(void)bytes;
	(void)size;
	fprintf(stderr, "Opening MIDI sent a message before playback\n");
	exit(1);
}

static int
unexpected_render(void *context, int16_t *frames, size_t count)
{
	(void)context;
	(void)frames;
	(void)count;
	fprintf(stderr, "Opening MIDI rendered samples before playback\n");
	exit(1);
}

static int
open_adapter(struct st_midi_sink *sink, enum st_midi_backend kind)
{
	CHECK(sink->kind == kind);
	sink->send = unexpected_send;
	if (kind != ST_MIDI_ALSA && kind != ST_MIDI_WINMM)
		sink->render = unexpected_render;
	return 0;
}

int
st_midi_alsa_open(struct st_midi_sink *sink)
{
	return open_adapter(sink, ST_MIDI_ALSA);
}

int
st_midi_winmm_open(struct st_midi_sink *sink)
{
	return open_adapter(sink, ST_MIDI_WINMM);
}

int
st_midi_apple_open(struct st_midi_sink *sink)
{
	return open_adapter(sink, ST_MIDI_APPLE);
}

int
st_midi_fluid_open(struct st_midi_sink *sink)
{
	return open_adapter(sink, ST_MIDI_FLUIDSYNTH);
}

int
st_midi_adl_open(struct st_midi_sink *sink)
{
	return open_adapter(sink, ST_MIDI_ADLMIDI);
}

static void
check_gain(enum st_midi_backend kind, float expected)
{
	struct st_midi_sink sink;
	CHECK(st_midi_sink_open(&sink, kind, NULL, NULL) == 0);
	CHECK(sink.pcm_gain_db == expected);
	st_midi_sink_close(&sink);
}

int
main(void)
{
	check_gain(ST_MIDI_ADLMIDI, 30.395f);
	check_gain(ST_MIDI_FLUIDSYNTH, 24.810f);
	check_gain(ST_MIDI_APPLE, 11.656f);
	check_gain(ST_MIDI_ALSA, 0);
	check_gain(ST_MIDI_WINMM, 0);
	return 0;
}
