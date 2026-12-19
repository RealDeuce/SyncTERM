/* Connection-time playback setup with device-free PCM and MIDI backends. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "audio_internal.h"
#include "cterm.h"
#include "music_internal.h"
#include "st_term.h"
#include "st_threads.h"

#define CHECK(e)                                                   \
	do {                                                       \
		if (!(e)) {                                        \
			fprintf(stderr, "%d: %s\n", __LINE__, #e); \
			exit(1);                                   \
		}                                                  \
	} while (0)

static st_thread_t owner;
static unsigned    opens, closes, midi_opens, midi_closes;
static bool        fail_pcm, fail_midi;

static int
open_device(void **result, const struct audio_backend_callbacks *callbacks)
{
	CHECK(!st_thread_equal(owner, st_thread_current()));
	++opens;
	if (fail_pcm)
		return IO_ERROR_IO;
	*result = callbacks->context;
	return 0;
}

static void
close_device(void *context)
{
	CHECK(context);
	++closes;
}

static const struct audio_backend_descriptor device = {
    .backend = AUDIO_BACKEND_OSS,
    .open    = open_device,
    .close   = close_device,
};

const struct audio_backend_descriptor *const audio_backends[]    = {&device};
const size_t                                 audio_backend_count = 1;

static int
send_message(void *context, const uint8_t *bytes, size_t size)
{
	(void)context;
	(void)bytes;
	(void)size;
	abort();
}

static int
render(void *context, int16_t *frames, size_t count)
{
	(void)context;
	(void)frames;
	(void)count;
	abort();
}

static void
close_midi(void *context)
{
	CHECK(context);
	++midi_closes;
}

static int
open_midi(struct st_midi_sink *sink)
{
	CHECK(!st_thread_equal(owner, st_thread_current()));
	++midi_opens;
	if (fail_midi)
		return IO_ERROR_IO;
	sink->state = sink;
	sink->send  = send_message;
	sink->close = close_midi;
	if (sink->kind != ST_MIDI_WINMM && sink->kind != ST_MIDI_ALSA)
		sink->render = render;
	return 0;
}

int
st_midi_alsa_open(struct st_midi_sink *sink)
{
	return open_midi(sink);
}

int
st_midi_winmm_open(struct st_midi_sink *sink)
{
	return open_midi(sink);
}

int
st_midi_apple_open(struct st_midi_sink *sink)
{
	return open_midi(sink);
}

int
st_midi_fluid_open(struct st_midi_sink *sink)
{
	return open_midi(sink);
}

int
st_midi_adl_open(struct st_midi_sink *sink)
{
	return open_midi(sink);
}

static void
exercise(enum st_screen_mode mode, enum st_graphics_mode graphics, bool pcm, uint32_t midi, bool supports_midi,
    bool connected)
{
	st_audio_runtime_t *runtime;
	CHECK(!st_audio_runtime_create(&runtime, pcm ? AUDIO_BACKEND_OSS : 0));
	st_audio_runtime_set_midi_allowed(runtime, midi);
	opens = closes = midi_opens = midi_closes = 0;

	struct st_music_startup *startup  = st_term_prepare_audio(runtime, mode, graphics);
	struct cterminal         terminal = {0};
	terminal.screen.audio             = runtime;
	st_term_finish_audio(&startup, connected ? &terminal : NULL);
	CHECK(!startup && opens == (unsigned)pcm);
	bool external  = (midi & (ST_MIDI_WINMM | ST_MIDI_ALSA)) != 0;
	bool attempted = supports_midi && midi && (external || (pcm && !fail_pcm));
	CHECK(midi_opens == (unsigned)attempted);
	if (connected && pcm && !fail_pcm) {
		audio_engine_t *engine;
		CHECK(!st_audio_runtime_acquire(runtime, &engine) && opens == 1);
	}
	if (connected && attempted) {
		st_music_t *player = st_cterm_music_player(&terminal, false);
		CHECK(player && !st_music_busy(player));
		CHECK(st_music_available(player) == !fail_midi && midi_opens == 1);
		CHECK((terminal.music_stream != NULL) == (!external && !fail_midi));
		CHECK(terminal.music_stream == st_music_pcm_stream(player));
	}
	else
		CHECK(!terminal.music_player && !terminal.music_stream);
	st_audio_runtime_close_device(runtime);
	st_music_destroy(terminal.music_player);
	CHECK(!terminal.music_stream);
	st_audio_runtime_destroy(runtime);
	CHECK(closes == (unsigned)(pcm && !fail_pcm));
	CHECK(midi_closes == (unsigned)(attempted && !fail_midi));
}

static void
shared_output(bool pull)
{
	st_audio_runtime_t *output, *first, *second;
	if (pull)
		CHECK(!st_audio_runtime_create_pull(&output));
	else
		CHECK(!st_audio_runtime_create(&output, AUDIO_BACKEND_OSS));
	st_audio_runtime_set_midi_allowed(output, ST_MIDI_ALSA | ST_MIDI_WINMM);
	CHECK(!st_audio_runtime_create_session(&first, output));
	CHECK(!st_audio_runtime_create_session(&second, output));
	opens = closes = midi_opens = midi_closes = 0;

	struct cterminal terminal = {0};
	terminal.screen.audio     = first;
	/* Neither a background session nor a frontend may claim a native port. */
	st_audio_runtime_set_audible(first, pull);
	struct st_music_startup *startup =
	    st_term_prepare_audio(first, ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE);
	st_term_finish_audio(&startup, &terminal);
	CHECK(!terminal.music_player && !midi_opens && opens == (unsigned)!pull);
	audio_engine_t *probe;
	CHECK(audio_engine_create_pull(&probe) == IO_ERROR_BUSY);
	st_audio_runtime_set_audible(second, true);
	terminal.screen.audio = second;
	startup               = st_term_prepare_audio(second, ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE);
	st_audio_runtime_stop(second);
	st_term_finish_audio(&startup, &terminal);
	CHECK(!terminal.music_player && !terminal.music_stream && midi_closes == midi_opens);
	if (pull)
		CHECK(!midi_opens);
	st_audio_runtime_destroy(second);
	CHECK(!closes);
	st_audio_runtime_destroy(first);
	CHECK(closes == (unsigned)!pull);
	st_audio_runtime_destroy(output);
}

int
main(void)
{
	owner = st_thread_current();
	shared_output(false);
	shared_output(true);
	uint32_t mask = st_midi_compiled_backends();
	exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, true, 0, true, true);
	exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, false, 0, true, true);
	for (uint32_t bit = 1; bit; bit <<= 1) {
		if (!(mask & bit))
			continue;
		exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, true, bit, true, true);
		exercise(ST_SCREEN_MODE_ATARIST_80X25, ST_GRAPHICS_IGS_221, true, bit, true, true);
		exercise(ST_SCREEN_MODE_ATARI, ST_GRAPHICS_SKYPIX_31, true, bit, true, true);
		exercise(ST_SCREEN_MODE_ATARIST_80X25, ST_GRAPHICS_NONE, true, bit, false, true);
		exercise(ST_SCREEN_MODE_C64, ST_GRAPHICS_TURBO56K, true, bit, false, true);
		exercise(ST_SCREEN_MODE_ATARI, ST_GRAPHICS_NONE, true, bit, false, true);
		exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, false, bit, true, true);
		exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, true, bit, true, false);
		fail_pcm = true;
		exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, true, bit, true, true);
		fail_pcm  = false;
		fail_midi = true;
		exercise(ST_SCREEN_MODE_EGA_80X25, ST_GRAPHICS_NONE, true, bit, true, true);
		fail_midi = false;
	}
	return 0;
}
