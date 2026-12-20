/* Fixed-format audio playback and synthesis. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_AUDIO_H_
#define ST_AUDIO_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "io_error.h"

#define AUDIO_SAMPLE_RATE 44100U
#define AUDIO_CHANNELS    2U
#define AUDIO_FRAME_SIZE  (AUDIO_CHANNELS * sizeof(int16_t))

enum audio_backend {
	AUDIO_BACKEND_NONE        = 0,
	AUDIO_BACKEND_WASAPI      = 1U << 0,
	AUDIO_BACKEND_ALSA        = 1U << 1,
	AUDIO_BACKEND_OSS         = 1U << 2,
	AUDIO_BACKEND_SDL         = 1U << 3,
	AUDIO_BACKEND_PORTAUDIO   = 1U << 4,
	AUDIO_BACKEND_PULSE_AUDIO = 1U << 5,
	AUDIO_BACKEND_CORE_AUDIO  = 1U << 6,
	AUDIO_BACKEND_PIPEWIRE    = 1U << 7,
};

#define AUDIO_BACKENDS_DEFAULT                                                                   \
	(AUDIO_BACKEND_WASAPI | AUDIO_BACKEND_ALSA | AUDIO_BACKEND_OSS | AUDIO_BACKEND_PORTAUDIO \
	    | AUDIO_BACKEND_PULSE_AUDIO | AUDIO_BACKEND_CORE_AUDIO | AUDIO_BACKEND_PIPEWIRE)

enum audio_wave_shape {
	AUDIO_WAVE_SINE,
	AUDIO_WAVE_SAWTOOTH,
	AUDIO_WAVE_SQUARE,
	AUDIO_WAVE_SINE_SAW,
	AUDIO_WAVE_SINE_HARM,
	AUDIO_WAVE_SINE_SAW_CHORD,
	AUDIO_WAVE_SINE_SAW_HARM,
};

struct audio_buffer_options {
	float  volume_left_db;
	float  volume_right_db;
	size_t fade_in_frames;
	size_t fade_out_frames;
	bool   crossfade;
	bool   loop;
};

#define AUDIO_BUFFER_OPTIONS_INIT {0.0f, 0.0f, 0, 0, false, false}

typedef struct audio_engine audio_engine_t;
typedef struct audio_stream audio_stream_t;

/*
 * All PCM is native-endian signed 16-bit stereo at AUDIO_SAMPLE_RATE.
 * Counts passed to the API are frame counts, not sample or byte counts.
 * Volumes are decibels in the inclusive range -192 dB through +96 dB;
 * zero-initialized options therefore mean unity gain and no envelope.
 *
 * A buffer's fade applies at mix time. A loop repeats until another buffer is
 * appended; crossfade makes that successor overlap the prior tail for its
 * fade-in length. Queued buffer and completed-crossfade boundaries do not add
 * silence within a device pull. Appending never waits for playback.
 */

/*
 * Returns compiled candidates whose required runtime library is currently
 * loadable. A device can still be unavailable when an engine attempts to
 * open it.
 */
uint32_t audio_available_backends(void);
/* Returns compiled candidates without probing runtime-loaded libraries. */
uint32_t audio_compiled_backends(void);

/*
 * Result is unchanged on failure. Only one engine may exist per process.
 * Backends allowed by the mask are tried in this order: CoreAudio, WASAPI,
 * PortAudio, PipeWire, SDL, PulseAudio, ALSA, then OSS. SDL support is an
 * explicit build-time opt-in because its host must obey SDL's main-thread
 * requirements.
 * Engine destruction stops callbacks/workers, discards queued audio, and
 * destroys any streams the caller has not already destroyed.
 */
int audio_engine_create(audio_engine_t **result, uint32_t allowed_backends);
/* Frontend-clocked PCM, with no physical device. Stop pulling before destroy. */
int audio_engine_create_pull(audio_engine_t **result);
int audio_engine_pull(audio_engine_t *engine, int16_t *frames, size_t frame_count);
/* Cancels pending drains before the engine's users are joined. */
void               audio_engine_stop(audio_engine_t *engine);
void               audio_engine_destroy(audio_engine_t *engine);
enum audio_backend audio_engine_backend(const audio_engine_t *engine);

int  audio_stream_create(audio_stream_t **result, audio_engine_t *engine, float volume_left_db,
    float volume_right_db);
void audio_stream_destroy(audio_stream_t *stream);
/* Continuous stereo producer in AUDIO_SAMPLE_RATE/AUDIO_CHANNELS format,
 * called on the existing mixer consumer thread. Return promptly without
 * calling audio APIs. A short filled-prefix return deactivates it.
 * Set/detach clears pending buffers and quiesces the previous callback.
 * Context is caller-owned; destroy the stream before freeing it. Never
 * activate while holding a lock the callback needs. Queued append is BUSY
 * while a source is attached; an active source without a finite fade is an
 * unterminated loop for drain/buffered_frames. Clear pauses it, keeping its
 * attachment. Explicit activation resets any fade and cancels its drains. */
int audio_stream_set_source(audio_stream_t *, size_t (*source)(void *, int16_t *, size_t), void *context);
/* Same lifecycle/counts as set_source, with signed32 stereo amplitudes in
 * S16 units. Channel gain and limiting follow summation; no S16 pre-clamp.
 * Output/queued buffers retain their existing S16 format. Either setter
 * replaces both source formats; NULL detaches the current source. */
int audio_stream_set_source32(audio_stream_t *, size_t (*source)(void *, int32_t *, size_t), void *context);
int audio_stream_source_active(audio_stream_t *, bool active);
/* Fade an active continuous source and pause it after frame_count frames,
 * without changing channel volume or detaching its caller-owned context.
 * Zero pauses immediately; NOT_SUPPORTED leaves non-source streams alone.
 * Finite fades participate in buffered_frames/drain and acknowledgment. */
int audio_stream_fade_source(audio_stream_t *, size_t frame_count);

int audio_stream_append(audio_stream_t *stream, const int16_t *frames, size_t frame_count,
    const struct audio_buffer_options *options);
/* Ownership transfers only when this function succeeds. */
int audio_stream_append_take(audio_stream_t *stream, int16_t *frames, size_t frame_count,
    const struct audio_buffer_options *options);
int audio_stream_append_u8_mono_22050(audio_stream_t *stream, const uint8_t *samples, size_t sample_count,
    const struct audio_buffer_options *options);
int audio_stream_clear(audio_stream_t *stream);
/* Discard the queue, optionally fading the head or active source first. */
int audio_stream_flush(audio_stream_t *stream, size_t fade_frames);
/*
 * Drain waits for the buffers/finite source fade present when it is called,
 * not later appends. Replacing a source fade cancels its existing drains.
 * Clear cancels a concurrent drain while those buffers are still queued or
 * awaiting mixer acknowledgment. Once they have been submitted and
 * acknowledged, clear cannot retract them and does not cancel the final
 * backend-latency wait. An unterminated loop returns IO_ERROR_BUSY instead of
 * waiting forever.
 */
int  audio_stream_drain(audio_stream_t *stream);
bool audio_stream_is_idle(audio_stream_t *stream);
/* Frames still queued or awaiting backend acknowledgement. An unterminated
 * loop reports SIZE_MAX. This does not include device-internal latency. */
size_t audio_stream_buffered_frames(audio_stream_t *stream);
/* Current backend-reported latency; zero for pull-only/no-latency backends. */
uint32_t audio_stream_latency_ms(audio_stream_t *stream);
int      audio_stream_set_volume(audio_stream_t *stream, float volume_left_db, float volume_right_db);
int      audio_stream_ramp_volume(audio_stream_t *stream, float volume_left_db, float volume_right_db,
    size_t frame_count);
int      audio_stream_get_volume(audio_stream_t *stream, float *volume_left_db, float *volume_right_db);

struct audio_stream_volume {
	float  left_db, right_db, target_left_db, target_right_db;
	size_t ramp_frames;
};

/* One coherent current/target/remaining snapshot for producer handoff.
 * Errors preserve the caller's result. */
int audio_stream_get_volume_state(audio_stream_t *, struct audio_stream_volume *);

/*
 * Copies the supplied frames and returns before playback completes. A
 * one-shot cannot use the loop option because it exposes no stream to stop.
 */
int audio_engine_play(audio_engine_t *engine, const int16_t *frames, size_t frame_count,
    const struct audio_buffer_options *options);
int audio_engine_play_u8_mono_22050(audio_engine_t *engine, const uint8_t *samples, size_t sample_count,
    const struct audio_buffer_options *options);

/* Nonnegative finite frequencies above Nyquist retain the reference
 * generator's aliased waveform. Unrepresentable phase ranges fail. */
int audio_generate_tone(int16_t *result, size_t frame_count, double frequency, enum audio_wave_shape shape,
    bool clean_edges);

/* Plays the historic SyncTERM beep synchronously, with speaker fallback. */
int audio_beep(audio_engine_t *engine, double frequency, uint32_t duration_ms);

/*
 * Stream operations are thread-safe. The caller must not race stream or
 * engine destruction with any operation using the object being destroyed.
 */

#endif
