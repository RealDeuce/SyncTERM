/* Internal fixed-format software audio mixer. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_AUDIO_MIXER_H_
#define ST_AUDIO_MIXER_H_

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct audio_mixer        audio_mixer_t;
typedef struct audio_mixer_stream audio_mixer_stream_t;

struct audio_mixer_buffer_options {
	float  volume_left_db;
	float  volume_right_db;
	size_t fade_in_frames;
	size_t fade_out_frames;
	bool   crossfade;
	bool   loop;
};

int  audio_mixer_create(audio_mixer_t **result);
void audio_mixer_destroy(audio_mixer_t *mixer);

int audio_mixer_stream_create(audio_mixer_stream_t **result, audio_mixer_t *mixer, float volume_left_db,
    float volume_right_db);

/* Session streams share the device clock. The group outlives its streams.
 * stopped is protected by the mixer mutex. */
struct audio_mixer_group {
	const atomic_bool *audible;
	bool               stopped;
};

int  audio_mixer_stream_create_grouped(audio_mixer_stream_t **, audio_mixer_t *, float, float,
    struct audio_mixer_group *);
void audio_mixer_stop_group(audio_mixer_t *, struct audio_mixer_group *, int status);
void audio_mixer_stream_destroy(audio_mixer_stream_t *stream);
/* Live sources run under mixer/stream locks on the existing consumer thread.
 * They must return promptly without calling mixer APIs. Return a filled
 * prefix in the mixer's fixed format (44100 Hz stereo); a short return
 * deactivates the source. Attaching/detaching discards pending buffers and
 * waits for any prior callback to finish; context remains caller-owned.
 * Activate only after releasing any lock the source callback acquires. */
int audio_mixer_stream_set_source(audio_mixer_stream_t *, size_t (*source)(void *, int16_t *, size_t),
    void *context);
/* S32 amplitudes in S16 units, carried wide through gain/summation. Either
 * setter replaces both formats; lifecycle/activation are shared. */
int audio_mixer_stream_set_source32(audio_mixer_stream_t *, size_t (*source)(void *, int32_t *, size_t),
    void *context);
int audio_mixer_stream_source_active(audio_mixer_stream_t *, bool active);
/* Fade an active source through the normal overlay envelope, then pause it.
 * Zero pauses immediately; NOT_SUPPORTED leaves non-source streams alone. */
int audio_mixer_stream_fade_source(audio_mixer_stream_t *, size_t frames);

int    audio_mixer_stream_append(audio_mixer_stream_t *stream, const int16_t *frames, size_t frame_count,
    const struct audio_mixer_buffer_options *options);
int    audio_mixer_stream_append_take(audio_mixer_stream_t *stream, int16_t *frames, size_t frame_count,
    const struct audio_mixer_buffer_options *options);
int    audio_mixer_stream_clear(audio_mixer_stream_t *stream);
int    audio_mixer_stream_flush(audio_mixer_stream_t *stream, size_t fade_frames);
int    audio_mixer_stream_drain(audio_mixer_stream_t *stream);
bool   audio_mixer_stream_is_idle(audio_mixer_stream_t *stream);
size_t audio_mixer_stream_buffered_frames(audio_mixer_stream_t *stream);
int    audio_mixer_stream_set_volume(audio_mixer_stream_t *stream, float volume_left_db, float volume_right_db);
int    audio_mixer_stream_ramp_volume(audio_mixer_stream_t *stream, float volume_left_db, float volume_right_db,
    size_t frame_count);
int    audio_mixer_stream_get_volume(audio_mixer_stream_t *stream, float *volume_left_db, float *volume_right_db);
int    audio_mixer_stream_get_volume_state(audio_mixer_stream_t *, float *left, float *right, float *target_left,
    float *target_right, size_t *remaining);

/* Fills every requested frame and returns the non-silent prefix length. */
size_t audio_mixer_pull(audio_mixer_t *mixer, int16_t *output, size_t frame_count);
/* Blocking backends acknowledge only after the device accepts the frames. */
size_t audio_mixer_pull_pending(audio_mixer_t *mixer, int16_t *output, size_t frame_count, uint64_t *ticket);
void   audio_mixer_acknowledge(audio_mixer_t *mixer, uint64_t ticket);

/* Used by blocking output backends. */
int  audio_mixer_wait_for_data(audio_mixer_t *mixer);
void audio_mixer_stop(audio_mixer_t *mixer, int status);

#endif
