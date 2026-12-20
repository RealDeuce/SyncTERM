/* Session music and ambient playlist playback. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_MUSIC_H_
#define ST_MUSIC_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "st_audio_runtime.h"

enum st_midi_backend {
	ST_MIDI_ALSA       = 1U << 0,
	ST_MIDI_FLUIDSYNTH = 1U << 1,
	ST_MIDI_ADLMIDI    = 1U << 2,
	ST_MIDI_WINMM      = 1U << 3,
	ST_MIDI_APPLE      = 1U << 4,
};

enum st_midi_linkage {
	ST_MIDI_NOT_BUILT,
	ST_MIDI_RUNTIME,
	ST_MIDI_STATIC,
	ST_MIDI_SYSTEM,
	ST_MIDI_SHARED
};

uint32_t             st_midi_compiled_backends(void);
enum st_midi_linkage st_midi_backend_linkage(enum st_midi_backend backend);

struct st_ansi_music_state {
	int  tempo, octave, length, shape;
	bool foreground;
};

struct st_music_note {
	/* ANSI note 0..83 (MIDI 36..119), or -1 for a rest. */
	int    pitch;
	size_t sound_frames, pause_frames;
};

void st_ansi_music_init(struct st_ansi_music_state *state);
/* Input is a completed, validated capture. Result is malloc-owned.
 * State is committed only on success; timing retains integer-ms rounding. */
int    st_ansi_music_parse(const char *text, bool prefix_modes, struct st_ansi_music_state *state,
    struct st_music_note **notes, size_t *count, bool *foreground);
double st_music_note_frequency(int pitch);

typedef struct st_music st_music_t;
/* Best-effort connection setup. The owner must finish the one-shot worker
 * before closing the runtime. Supply the terminal's empty PCM slot to keep
 * the prepared player, or NULL to discard it on a failed connection. */
struct st_music_startup;
struct st_music_startup *st_music_prepare(st_audio_runtime_t *runtime, bool midi);
st_music_t *st_music_finish_prepare(struct st_music_startup *startup, audio_stream_t **pcm_slot);

/* Queue/control calls are thread-safe. The owner must finish all callers
 * before destroying the player, as with the borrowed audio runtime. */
/* runtime and the PCM slot are borrowed through destruction. Only the player
 * accesses the slot while running. The player owns any stream in that slot;
 * tests may install a silent stream before the first operation. */
int  st_music_create(st_music_t **result, st_audio_runtime_t *runtime, audio_stream_t **pcm_slot);
void st_music_destroy(st_music_t *music);
bool st_music_available(st_music_t *music);
bool st_music_module_available(st_music_t *music);
/* Queue takes ownership only on success. FILE must be seekable and opened
 * through the caller's existing file authority. Queue never stores a path. */
int st_music_queue_file(st_music_t *music, FILE *file);
int st_music_queue_module(st_music_t *music, FILE *file);
int st_music_queue_notes(st_music_t *music, struct st_music_note *notes, size_t count);
/* Copies live MIDI wire bytes into the same bounded worker FIFO. Timing is
 * supplied by the caller; running status/partial messages persist across
 * writes. No start/reset/release messages are added at write boundaries.
 * Held voices keep sounding (and software sinks keep rendering) until wire
 * input stops them, a file/ANSI request takes over, or flush/destroy/error.
 * Busy remains true during this live session. Wait acknowledges earlier
 * writes at the destination/PCM position, without waiting for held voices.
 * A zero-length write is a no-op and does not select/open a destination. */
int st_music_queue_midi(st_music_t *music, const uint8_t *bytes, size_t count);
/* Continuous PCM for a terminal synth (e.g. BIG OPL), bypassing MIDI. Replaces
 * queued/active music, waits for its worker to relinquish PCM, then attaches
 * to the same owned channel0 stream. Callback format is stereo S32 in S16
 * amplitude units at AUDIO_SAMPLE_RATE; it runs on the mixer consumer and
 * must not call music/audio APIs. Short returns deactivate it.
 *
 * Context stays caller-owned. Serialize its attach/detach/destruction and
 * clear with the same context before freeing it. Clear waits for callback
 * quiescence and does not affect a later producer. Accepted ANSI/file/live
 * requests also quiesce/detach it; controls/finite fades use the same stream.
 * Replacement cancels older waits/requests even if PCM opening then fails.
 * Concurrent submissions during worker handoff return BUSY. No MIDI device
 * selection, decoding or additional worker is involved.
 * output=false selects a logical source without opening PCM; its owner
 * advances muted state. Busy/volume/flush still work, and inaudible volume
 * changes apply their target immediately. Reattach with output=true when
 * physical policy permits. selected reports ownership; active reports PCM. */
int st_music_set_pcm_source(st_music_t *, size_t (*source)(void *, int32_t *, size_t), void *context, bool output);
int st_music_clear_pcm_source(st_music_t *, void *context);
bool st_music_pcm_source_selected(st_music_t *, void *context);
bool st_music_pcm_source_active(st_music_t *, void *context);
/* Wait covers requests accepted before the call, not later requests.
 * Cancellation wakes waiters. Idle includes native output and PCM drain.
 * A continuous PCM attachment is acknowledged without waiting for held
 * voices; a finite source fade waits through backend acknowledgment. */
int  st_music_wait(st_music_t *music);
bool st_music_busy(st_music_t *music);
int  st_music_flush(st_music_t *music, size_t fade_frames);
/* Independent MIDI session boundary. Cancel pending/active music and PCM,
 * then reset the selected destination on its worker with GM System On,
 * all-sounds/controller reset and known channel defaults. Software reset
 * output is discarded to consume pending DSP/effect buffers; hardware PCM
 * already submitted is drained before returning. Preserve stream gain.
 * Returns NOT_SUPPORTED without a MIDI destination. Submissions during the
 * operation return BUSY. The owner must serialize reset with destruction. */
int st_music_reset_midi(st_music_t *music);
int st_music_volume(st_music_t *music, float left_db, float right_db, size_t ramp_frames);
int st_music_get_volume(st_music_t *music, float *left_db, float *right_db);
/* Borrowed test/diagnostic view. Do not race it with destruction or reset. */
audio_stream_t *st_music_pcm_stream(st_music_t *music);

/* A dedicated player can repeat a list of files. The terminal owns edits,
 * the cache opener and the optional foreground player through destruction.
 * Only the worker calls open_file. It closes each returned file. */
enum st_music_track { ST_MUSIC_PCM, ST_MUSIC_MIDI, ST_MUSIC_MODULE };
#define ST_MUSIC_PLAYLIST_LIMIT 128
int st_music_playlist_init(st_music_t *, FILE *(*open_file)(const char *, const char *),
    const char *directory, st_music_t *foreground);
int st_music_playlist_add(st_music_t *, enum st_music_track, const char *name);
int st_music_playlist_start(st_music_t *, bool shuffle);
void st_music_playlist_skip(st_music_t *, size_t fade_frames);
/* NULL removes the current track. Named removal prefers the playing copy. */
void st_music_playlist_remove(st_music_t *, const char *name, size_t fade_frames);
/* Borrowed until the owner edits or flushes the list. SIZE_MAX means idle. */
size_t st_music_playlist_tracks(st_music_t *, const char **names, size_t *current);
#endif
