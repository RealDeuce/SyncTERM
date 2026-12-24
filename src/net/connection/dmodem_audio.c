/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include "dmodem_audio.h"

#include <string.h>

enum { SIP_SAMPLE_RATE = 8000 };

/* The single producer and consumer publish completed blocks to each other.
 * Drop excess monitor audio rather than waiting on the modem thread. */
void
st_dmodem_audio_push(void *context, const int16_t *rx, const int16_t *tx, int32_t count,
    int32_t rate, int level)
{
	struct st_dmodem_audio *speaker = context;
	if (rate != SIP_SAMPLE_RATE || level <= 0 || count <= 0 || !atomic_load(&speaker->enabled))
		return;
	const size_t capacity = sizeof(speaker->samples) / sizeof(*speaker->samples);
	size_t written = atomic_load_explicit(&speaker->written, memory_order_relaxed);
	size_t read = atomic_load_explicit(&speaker->read, memory_order_acquire);
	size_t available = capacity - (written - read);
	for (size_t i = 0; i < (size_t)count && i < available; ++i)
		speaker->samples[written++ % capacity] = (int32_t)rx[i] + tx[i];
	atomic_store_explicit(&speaker->written, written, memory_order_release);
}

/* Linear interpolation from 8 kHz to the mixer rate. Carry the fractional
 * input position across pulls, holding the last sample at packet gaps. */
static size_t
render(void *context, int32_t *stereo, size_t frames)
{
	struct st_dmodem_audio *speaker = context;
	const size_t capacity = sizeof(speaker->samples) / sizeof(*speaker->samples);
	size_t read = atomic_load_explicit(&speaker->read, memory_order_relaxed);
	size_t written = atomic_load_explicit(&speaker->written, memory_order_acquire);
	size_t i = 0;
	for (; i < frames && read != written; ++i) {
		int32_t a = speaker->samples[read % capacity];
		int32_t b = read + 1 == written ? a : speaker->samples[(read + 1) % capacity];
		int32_t sample = a + (int32_t)((int64_t)(b - a) * speaker->phase / AUDIO_SAMPLE_RATE);
		stereo[2 * i] = stereo[2 * i + 1] = sample;
		speaker->phase += SIP_SAMPLE_RATE;
		if (speaker->phase >= AUDIO_SAMPLE_RATE) {
			speaker->phase -= AUDIO_SAMPLE_RATE;
			++read;
		}
	}
	atomic_store_explicit(&speaker->read, read, memory_order_release);
	/* A short return would deactivate the stream between SIP packets. */
	memset(stereo + 2 * i, 0, (frames - i) * 2 * sizeof(*stereo));
	return frames;
}

void
st_dmodem_audio_start(struct st_dmodem_audio *speaker, st_audio_runtime_t *runtime)
{
	audio_engine_t *engine;
	if (st_audio_runtime_acquire(runtime, &engine) ||
	    audio_stream_create(&speaker->stream, engine, -15.0f, -15.0f))
		return;
	atomic_init(&speaker->written, 0);
	atomic_init(&speaker->read, 0);
	if (audio_stream_set_source32(speaker->stream, render, speaker) ||
	    audio_stream_source_active(speaker->stream, true)) {
		st_dmodem_audio_stop(speaker);
		return;
	}
	atomic_store(&speaker->enabled, true);
}

void
st_dmodem_audio_stop(struct st_dmodem_audio *speaker)
{
	atomic_store(&speaker->enabled, false);
	audio_stream_destroy(speaker->stream);
	speaker->stream = NULL;
}
