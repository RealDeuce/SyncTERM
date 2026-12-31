/* Session music and ambient playlist. The mutex owns FIFO, generation, controls and source
 * attachment. The worker owns ANSI/MIDI synthesis; an exclusive external
 * PCM source runs on the existing mixer consumer instead. Source callbacks
 * never acquire this mutex or call music/audio APIs. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "music_internal.h"
#include "st_audio_file.h"
#include "st_libc_random.h"
#include "st_threads.h"
#include "st_time.h"
#include "st_tracker.h"
#include "string_compat.h"

#define EXTERNAL_MIDI      (ST_MIDI_ALSA | ST_MIDI_WINMM)
#define REQUEST_LIMIT      128
#define NOTE_STORAGE_LIMIT (64U * 1024U * 1024U)
#define AHEAD_FRAMES       4096U
#define BLOCK_FRAMES       1024U
/* Keep several complete 512-frame device blocks ahead of the consumer.
 * A queue smaller than one device block inserts silence into held notes.
 * 2048 frames also covers 1024-frame callbacks plus worker wake-up jitter,
 * while bounding live synthesis lookahead to about 46 ms at 44.1 kHz. */
#define LIVE_FRAMES 2048U

/* The player mutex protects the list, cursor and shuffle pass. Only the
 * terminal edits names. The worker takes a copy before dropping the lock. */
struct track {
	char               *name;
	enum st_music_track type;
	bool                played, failed;
};

struct playlist {
	struct track items[ST_MUSIC_PLAYLIST_LIMIT];
	size_t       count, current, next;
	bool         enabled, shuffle;
	FILE        *(*open_file)(const char *, const char *);
	const char  *directory;
	st_music_t  *foreground;
};

static void
clear_playlist(struct playlist *list)
{
	if (!list)
		return;
	for (size_t i = 0; i < list->count; ++i)
		free(list->items[i].name);
	list->current = SIZE_MAX;
	list->next = list->count = 0;
	list->enabled            = false;
}

static void
select_track(struct playlist *list)
{
	list->current = SIZE_MAX;
	if (!list->enabled || !list->count)
		return;
	size_t candidates[ST_MUSIC_PLAYLIST_LIMIT];
	size_t n = 0;
	for (size_t i = 0; i < list->count; ++i) {
		size_t index = (list->next + i) % list->count;
		if (!list->items[index].failed && (!list->shuffle || !list->items[index].played))
			candidates[n++] = index;
	}
	if (!n && list->shuffle) {
		for (size_t i = 0; i < list->count; ++i) {
			list->items[i].played = false;
			if (!list->items[i].failed)
				candidates[n++] = i;
		}
	}
	if (!n)
		return;
	unsigned int random = 0;
	if (list->shuffle && n > 1)
		(void)st_libc_random_values(&random, 1, NULL);
	list->current                     = candidates[random % n];
	list->items[list->current].played = true;
	list->next                        = list->current + 1;
}

struct request {
	FILE                 *file;
	bool                  module;
	struct st_music_note *notes;
	uint8_t              *bytes;
	size_t                count;
	uint64_t              sequence;
	struct request       *next;
};

struct completion {
	uint64_t sequence, frame;
};

struct st_music {
	struct playlist    *playlist;
	st_audio_runtime_t *runtime;
	audio_stream_t    **pcm;
	st_mutex_t          mutex;
	st_condition_t      changed;
	st_thread_t         thread;
	bool                started, stopping, active, injected, was_file;
	bool                playing_pcm_file, reset_requested;
	int                 reset_result;
	bool                external, external_output, switching;
	void               *source_context; /* Borrowed until quiescent detach, protected by mutex. */
	uint64_t            generation, working_generation, accepted, completed;
	struct request     *head, *tail;
	size_t              requests, storage_bytes;
	struct st_midi_sink sink;
	uint32_t            attempted, policy;
	float               left, right, from_left, from_right, target_left, target_right;
	uint64_t            clock, ramp_start;
	size_t              ramp_frames, fade_frames;
	bool                controls_changed, fading;
	bool                gain_valid;
	float               applied_left, applied_right;
	uint64_t            fade_start, fade_cutoff;
	/* PCM completion markers allow later captures to render before an
	 * earlier capture drains, without completing its waiter prematurely. */
	struct completion markers[REQUEST_LIMIT];
	size_t            marker_first, marker_count;
	uint64_t          pcm_origin, rendered, progress;
};

static void
pause_worker(void)
{
	const struct timespec delay = {0, 2000000};
	(void)st_thread_sleep(&delay, NULL);
}

static bool
cancelled(void *context)
{
	st_music_t *m = context;
	st_mutex_lock(&m->mutex);
	bool result = m->stopping || m->generation != m->working_generation;
	st_mutex_unlock(&m->mutex);
	return result || st_audio_runtime_stopped(m->runtime);
}

static bool
validation_stopped(void *context)
{
	st_music_t *m = context;
	st_mutex_lock(&m->mutex);
	bool stop = m->stopping;
	st_mutex_unlock(&m->mutex);
	return stop || st_audio_runtime_stopped(m->runtime);
}

static int
pcm_locked(st_music_t *m)
{
	if (*m->pcm != NULL)
		return 0;
	audio_engine_t *engine;
	int             result = st_audio_runtime_acquire(m->runtime, &engine);
	if (result != 0)
		return result;
	return audio_stream_create(m->pcm, engine, m->left, m->right);
}

static int
source_volume_locked(st_music_t *m)
{
	if (*m->pcm == NULL)
		return 0;
	struct audio_stream_volume state;
	int                        status = audio_stream_get_volume_state(*m->pcm, &state);
	if (status != 0)
		return status;
	m->left = m->from_left = state.left_db;
	m->right = m->from_right = state.right_db;
	m->target_left           = state.target_left_db;
	m->target_right          = state.target_right_db;
	m->ramp_frames           = state.ramp_frames;
	m->ramp_start            = m->clock;
	m->controls_changed      = true;
	return 0;
}

static int
clear_source_locked(st_music_t *m)
{
	if (!m->external)
		return 0;
	/* Quiesce first: the context may be freed as soon as this call returns.
	 * The volume snapshot carries remaining controls to the next producer. */
	int status = *m->pcm == NULL ? 0 : audio_stream_set_source(*m->pcm, NULL, NULL);
	if (status != 0)
		return status;
	m->external = m->external_output = false;
	m->source_context                = NULL;
	return source_volume_locked(m);
}

/* Called while the MIDI sink is idle, under the player mutex. Backend constructors do not
 * invoke the cancellation callback. Failed methods are retried after policy
 * changes, rather than on every availability query or ANSI capture. */
static bool
select_methods_locked(st_music_t *m, uint32_t methods)
{
	if (m->injected)
		return m->sink.send != NULL;
	uint32_t mask = st_audio_runtime_midi_allowed(m->runtime);
	if (mask != m->policy) {
		m->policy    = mask;
		m->attempted = 0;
	}
	if (m->sink.send != NULL && (mask & m->sink.kind))
		return true;
	st_midi_sink_close(&m->sink);
	st_audio_runtime_release_midi(m->runtime, m);

	const enum st_midi_backend order[] = {ST_MIDI_WINMM, ST_MIDI_APPLE, ST_MIDI_ALSA, ST_MIDI_FLUIDSYNTH,
	    ST_MIDI_ADLMIDI};

	for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
		uint32_t bit = order[i];
		if (!(mask & methods & bit) || (m->attempted & bit))
			continue;
		bool external = (bit & EXTERNAL_MIDI) != 0;
		if (external
		    && (st_audio_runtime_is_pull(m->runtime) || !st_audio_runtime_audible(m->runtime)
			|| !st_audio_runtime_claim_midi(m->runtime, m)))
			continue;
		m->attempted |= bit;
		if (st_midi_sink_open(&m->sink, order[i], cancelled, m) == 0) {
			if (m->sink.render == NULL || pcm_locked(m) == 0)
				return true;
			st_midi_sink_close(&m->sink);
		}
		if (external)
			st_audio_runtime_release_midi(m->runtime, m);
	}
	return false;
}

static bool
select_locked(st_music_t *m)
{
	return select_methods_locked(m, st_midi_compiled_backends());
}

static void
discard(struct request *r)
{
	if (r->file != NULL)
		fclose(r->file);
	free(r->notes);
	free(r->bytes);
	free(r);
}

static size_t
request_storage(const struct request *r)
{
	return r->bytes != NULL ? r->count : r->count * sizeof(*r->notes);
}

static void
drop_pending(st_music_t *m)
{
	while (m->head != NULL) {
		struct request *r = m->head;
		m->head           = r->next;
		m->storage_bytes -= request_storage(r);
		--m->requests;
		discard(r);
	}
	m->tail = NULL;
}

static void
complete_markers(st_music_t *m, uint64_t clock, bool all)
{
	while (m->marker_count != 0) {
		struct completion *c = &m->markers[m->marker_first];
		if (!all && c->frame > clock)
			break;
		m->completed = c->sequence;
		--m->requests;
		m->marker_first = (m->marker_first + 1) % REQUEST_LIMIT;
		--m->marker_count;
		st_condition_broadcast(&m->changed);
	}
}

/* Clock is rendered PCM minus outstanding frames for internal playback, and
 * elapsed monotonic frames for native output. No wall clock paces synthesis. */
static int
controls(st_music_t *m, uint64_t clock)
{
	st_mutex_lock(&m->mutex);
	m->clock = clock;
	complete_markers(m, clock, false);
	bool changed        = m->controls_changed;
	m->controls_changed = false;
	if (m->ramp_frames != 0) {
		uint64_t elapsed  = clock - m->ramp_start;
		double   fraction = elapsed >= m->ramp_frames ? 1.0 : (double)elapsed / m->ramp_frames;
		m->left           = (float)(m->from_left + fraction * (m->target_left - m->from_left));
		m->right          = (float)(m->from_right + fraction * (m->target_right - m->from_right));
		if (fraction == 1.0)
			m->ramp_frames = 0;
	}
	bool  fade_done = m->fading && clock - m->fade_start >= m->fade_frames;
	float left = m->left, right = m->right;
	if (m->fading) {
		double fraction = fade_done ? 1.0 : (double)(clock - m->fade_start) / m->fade_frames;
		left            = (float)(left + fraction * (-192.0 - left));
		right           = (float)(right + fraction * (-192.0 - right));
	}
	if (changed && *m->pcm != NULL) {
		(void)audio_stream_set_volume(*m->pcm, left, right);
		uint64_t elapsed   = m->fading ? clock - m->fade_start : clock - m->ramp_start;
		size_t   length    = m->fading ? m->fade_frames : m->ramp_frames;
		size_t   remaining = elapsed >= length ? 0 : length - (size_t)elapsed;
		(void)audio_stream_ramp_volume(*m->pcm, m->fading ? -192 : m->target_left,
		    m->fading ? -192 : m->target_right, remaining);
	}
	bool stop = m->stopping || m->generation != m->working_generation || fade_done;
	st_mutex_unlock(&m->mutex);
	if (stop || st_audio_runtime_stopped(m->runtime))
		return IO_ERROR_CANCELLED;
	if (!m->sink.render && !st_audio_runtime_audible(m->runtime))
		left = right = -192;
	if (!m->playing_pcm_file && m->sink.send != NULL
	    && (!m->gain_valid || left != m->applied_left || right != m->applied_right)) {
		int result = st_midi_sink_gain(&m->sink, left, right);
		if (result != 0)
			return result;
		m->gain_valid    = true;
		m->applied_left  = left;
		m->applied_right = right;
	}
	return 0;
}

struct playback {
	st_music_t *music;
	uint64_t    start_ns, rendered, origin, progress, base, duration;
	bool        pcm;
	struct st_tracker *decoder;
};

static uint64_t
ns_frames(uint64_t ns)
{
	return ns / 1000000000U * AUDIO_SAMPLE_RATE + ns % 1000000000U * AUDIO_SAMPLE_RATE / 1000000000U;
}

static int
midi_time(struct st_midi_sink *sink, uint64_t *now)
{
	return sink->now_ns ? sink->now_ns(sink->state, now) : st_time_monotonic_ns(now);
}

static int
update(struct playback *p)
{
	uint64_t clock;
	if (p->pcm) {
		size_t pending = audio_stream_buffered_frames(*p->music->pcm);
		clock          = p->rendered > pending ? p->rendered - pending : 0;
	}
	else {
		uint64_t now;
		if (midi_time(&p->music->sink, &now) != 0)
			return IO_ERROR_IO;
		clock = ns_frames(now - p->start_ns);
	}
	if (clock < p->progress)
		clock = p->progress;
	p->progress = clock;
	return controls(p->music, p->origin + clock);
}

/* Native MIDI messages take effect on arrival. Keep checking controls during
 * long rests, but never request a wait past the next absolute event time. */
static int
wait_external(struct playback *p, uint64_t target_ns)
{
	struct st_midi_sink *sink = &p->music->sink;
	for (;;) {
		int result = update(p);
		if (result != 0)
			return result;
		/* Applying a gain change can itself involve sending MIDI messages. */
		uint64_t now;
		if (midi_time(sink, &now) != 0)
			return IO_ERROR_IO;
		uint64_t elapsed = now - p->start_ns;
		if (elapsed >= target_ns)
			return 0;
		uint64_t remaining = target_ns - elapsed;
		long ns = remaining < 2000000 ? (long)remaining : 2000000;
		if (sink->wait_ns == NULL || !sink->wait_ns(sink->state, ns)) {
			const struct timespec delay = {0, ns};
			(void)st_thread_sleep(&delay, NULL);
		}
	}
}

/* Advance to an absolute frame in the request. Classic tones use the same
 * bounded PCM path; chunking does not restart their phase or edge envelope. */
static int
advance(struct playback *p, uint64_t target, int pitch, uint64_t tone_start, const int16_t *tone)
{
	st_music_t *m = p->music;
	if (target > UINT64_MAX - p->base || tone_start > UINT64_MAX - p->base)
		return IO_ERROR_OUT_OF_RANGE;
	target += p->base;
	tone_start += p->base;
	if (!p->pcm) {
		/* ANSI note durations are expressed in frames. */
		uint64_t seconds = target / AUDIO_SAMPLE_RATE;
		uint64_t fraction = (target % AUDIO_SAMPLE_RATE * 1000000000U + AUDIO_SAMPLE_RATE - 1)
		                    / AUDIO_SAMPLE_RATE;
		return wait_external(p, seconds * 1000000000U + fraction);
	}
	for (;;) {
		int result = update(p);
		if (result != 0)
			return result;
		if (p->rendered >= target)
			return 0;
		size_t pending = audio_stream_buffered_frames(*m->pcm);
		if (pending >= AHEAD_FRAMES) {
			pause_worker();
			continue;
		}
		size_t count = BLOCK_FRAMES;
		if (count > target - p->rendered)
			count = (size_t)(target - p->rendered);
		if (count > AHEAD_FRAMES - pending)
			count = AHEAD_FRAMES - pending;
		int16_t *frames = calloc(count, AUDIO_FRAME_SIZE);
		if (frames == NULL)
			return IO_ERROR_OUT_OF_MEMORY;
		if (p->decoder != NULL) {
			count = st_tracker_read(p->decoder, frames, count);
			if (count == 0) {
				free(frames);
				return 0;
			}
		}
		else if (!m->playing_pcm_file && m->sink.render != NULL)
			result = m->sink.render(m->sink.state, frames, count);
		else if (pitch >= 0 && tone != NULL)
			memcpy(frames, tone + (size_t)(p->rendered - tone_start) * AUDIO_CHANNELS,
			    count * AUDIO_FRAME_SIZE);
		st_mutex_lock(&m->mutex);
		if (m->stopping || m->generation != m->working_generation)
			result = IO_ERROR_CANCELLED;
		struct audio_buffer_options options = AUDIO_BUFFER_OPTIONS_INIT;
		if (!m->playing_pcm_file && m->sink.render != NULL)
			options.volume_left_db = options.volume_right_db = m->sink.pcm_gain_db;
		if (result == 0)
			result = audio_stream_append_take(*m->pcm, frames, count, &options);
		st_mutex_unlock(&m->mutex);
		if (result != 0) {
			free(frames);
			return result;
		}
		p->rendered += count;
	}
}

static int
advance_file(struct playback *p, uint64_t time_ns)
{
	return p->pcm ? advance(p, ns_frames(time_ns), -1, 0, NULL) : wait_external(p, time_ns);
}

static int
play(struct playback *p, struct request *r)
{
	st_music_t *m      = p->music;
	int         result = 0;
	if (r->module) {
		p->decoder = st_tracker_open(r->file);
		if (p->decoder == NULL)
			return IO_ERROR_INVALID_ARGUMENT;
		/* The decoder supplies the end of song. Use the normal channel's
		 * bounded PCM queue, consumption clock, gain and cancellation. */
		result = advance(p, UINT64_MAX - p->base, -1, 0, NULL);
		st_tracker_destroy(p->decoder);
		p->decoder = NULL;
	}
	else if (r->file != NULL) {
		struct st_midi_file *file;
		result = st_midi_file_open(&file, r->file, cancelled, m);
		if (result != 0)
			return result;
		result      = st_midi_sink_start(&m->sink);
		m->was_file = true;
		/* Validation, device reset and initial gain are outside file time. */
		if (result == 0 && !p->pcm)
			result = controls(m, p->origin + p->progress);
		if (result == 0 && !p->pcm)
			result = midi_time(&m->sink, &p->start_ns);
		struct st_midi_event event;
		int                  next = 0;
		while (result == 0 && (next = st_midi_file_next(file, &event)) == 0) {
			result = advance_file(p, event.time_ns);
			if (result == 0)
				result = st_midi_sink_send(&m->sink, event.bytes, event.size);
		}
		if (result == 0 && next < 0)
			result = next;
		if (result == 0) {
			p->duration = ns_frames(event.time_ns);
			result      = advance_file(p, event.time_ns);
		}
		st_midi_file_close(file);
		if (result == 0)
			st_midi_sink_release(&m->sink, false);
		st_midi_sink_release(&m->sink, true);
	}
	else {
		if (m->was_file && m->sink.send != NULL)
			result = st_midi_sink_start(&m->sink);
		m->was_file = false;
		if (result == 0 && m->sink.send != NULL)
			result = st_midi_sink_ansi(&m->sink);
		if (result == 0 && !p->pcm)
			result = midi_time(&m->sink, &p->start_ns);
		uint64_t at = 0;
		for (size_t i = 0; result == 0 && i < r->count; ++i) {
			struct st_music_note *n         = &r->notes[i];
			uint8_t               message[] = {0x90, (uint8_t)(n->pitch + 36), 100};
			if (m->sink.send != NULL && n->pitch >= 0 && n->sound_frames != 0)
				result = st_midi_sink_send(&m->sink, message, sizeof(message));
			int16_t *tone = NULL;
			if (result == 0 && m->sink.send == NULL && n->pitch >= 0 && n->sound_frames != 0) {
				tone   = malloc(n->sound_frames * AUDIO_FRAME_SIZE);
				result = tone == NULL ? IO_ERROR_OUT_OF_MEMORY
				                      : audio_generate_tone(tone, n->sound_frames,
							    st_music_note_frequency(n->pitch),
							    AUDIO_WAVE_SINE_SAW_HARM, true);
			}
			if (result == 0)
				result = advance(p, at + n->sound_frames, n->pitch, at, tone);
			free(tone);
			message[0] = 0x80;
			message[2] = 0;
			if (m->sink.send != NULL && n->pitch >= 0 && n->sound_frames != 0)
				(void)st_midi_sink_send(&m->sink, message, sizeof(message));
			at += n->sound_frames;
			if (result == 0)
				result = advance(p, at + n->pause_frames, -1, 0, 0);
			at += n->pause_frames;
		}
	}
	return result;
}

/* Return early when another request can render on the same PCM backend.
 * Otherwise retain logical busy through backend acknowledgement/latency.
 * Enter and return with the mutex held so a flush cannot replace the next
 * request between the routing decision and the worker taking ownership. */
static int
drain_pcm(struct playback *p, bool *continuing)
{
	st_music_t *m = p->music;
	*continuing   = false;
	st_mutex_unlock(&m->mutex);
	for (;;) {
		int result = update(p);
		st_mutex_lock(&m->mutex);
		if (result != 0)
			return result;
		bool next = m->head != NULL && m->playing_pcm_file == m->head->module
		            && !m->fading && !m->stopping && m->generation == m->working_generation;
		if (next && !m->playing_pcm_file)
			next = (m->injected || m->policy == st_audio_runtime_midi_allowed(m->runtime))
			       && (m->head->file == NULL || m->sink.send != NULL);
		if (next) {
			*continuing = true;
			return 0;
		}
		st_mutex_unlock(&m->mutex);
		if (audio_stream_buffered_frames(*m->pcm) == 0) {
			result = audio_stream_drain(*m->pcm);
			if (result == 0)
				result = update(p);
			st_mutex_lock(&m->mutex);
			return result;
		}
		pause_worker();
	}
}

/* A live stream retains decoder state and held voices between writes. Only
 * this worker calls the sink. A software sink keeps rendering while idle;
 * native sinks keep sounding themselves. The caller supplies byte timing.
 * Enter and leave with the player mutex held. */
static void
live(st_music_t *m)
{
	bool continuing       = m->active;
	m->active             = true;
	m->working_generation = m->generation;
	bool midi             = continuing ? m->sink.send != NULL : select_locked(m);
	int  result           = midi ? 0 : IO_ERROR_NOT_SUPPORTED;
	bool pcm              = midi && m->sink.render != NULL;
	if (result == 0 && pcm)
		result = pcm_locked(m);
	if (!continuing) {
		m->rendered = m->progress = 0;
		m->pcm_origin             = m->clock;
	}
	struct playback p = {.music = m,
	    .pcm                    = pcm,
	    .origin                 = pcm ? m->pcm_origin : m->clock,
	    .rendered               = m->rendered,
	    .progress               = m->progress};
	if (!continuing) {
		m->controls_changed = true;
		m->gain_valid       = false;
	}
	uint64_t sequence = m->completed;
	st_mutex_unlock(&m->mutex);
	if (result == 0 && !pcm && midi_time(&m->sink, &p.start_ns) != 0)
		result = IO_ERROR_IO;
	/* Restore an ANSI-specific synthesizer mode without injecting a reset or
	 * releasing the wire stream. Later ANSI captures need their normal reset. */
	if (result == 0 && m->sink.set_ansi != NULL)
		result = m->sink.set_ansi(m->sink.state, false);
	m->was_file = true;
	while (result == 0) {
		result = update(&p);
		st_mutex_lock(&m->mutex);
		if (!m->injected && m->policy != st_audio_runtime_midi_allowed(m->runtime))
			result = IO_ERROR_CANCELLED;
		struct request *r = m->head;
		if (result != 0) {
			st_mutex_unlock(&m->mutex);
			break;
		}
		if (r != NULL && r->bytes == NULL) {
			if (r->module) {
				st_mutex_unlock(&m->mutex);
				st_midi_sink_release(&m->sink, true);
				st_mutex_lock(&m->mutex);
				/* Flush may have replaced the head while releasing voices. */
				r = m->head;
				if (r == NULL || r->bytes != NULL || m->stopping
				    || m->generation != m->working_generation) {
					st_mutex_unlock(&m->mutex);
					continue;
				}
			}
			m->rendered = p.rendered;
			m->progress = p.progress;
			/* A native MIDI clock cannot carry over into PCM playback. */
			m->active = pcm || !r->module;
			return;
		}
		if (r != NULL) {
			m->head = r->next;
			if (m->head == NULL)
				m->tail = NULL;
			st_mutex_unlock(&m->mutex);
			result = st_midi_decode_stream(&m->sink, r->bytes, r->count, m->sink.send, m->sink.state);
			st_mutex_lock(&m->mutex);
			m->storage_bytes -= request_storage(r);
			sequence = r->sequence;
			if (result == 0 && pcm) {
				uint64_t latency =
				    ((uint64_t)audio_stream_latency_ms(*m->pcm) * AUDIO_SAMPLE_RATE + 999) / 1000;
				struct completion *c =
				    &m->markers[(m->marker_first + m->marker_count) % REQUEST_LIMIT];
				*c = (struct completion) {sequence, p.origin + p.rendered + latency};
				++m->marker_count;
				complete_markers(m, p.origin + p.progress, false);
			}
			else {
				--m->requests;
				if (result == 0)
					m->completed = sequence;
			}
			discard(r);
			st_condition_broadcast(&m->changed);
			st_mutex_unlock(&m->mutex);
			continue;
		}
		st_mutex_unlock(&m->mutex);
		if (pcm) {
			size_t pending = audio_stream_buffered_frames(*m->pcm);
			if (pending < LIVE_FRAMES) {
				/* advance only fills the vacant live window; it never waits
				 * for the consumer with incoming MIDI bytes queued. */
				p.base = 0;
				if (p.rendered > UINT64_MAX - (LIVE_FRAMES - pending))
					result = IO_ERROR_OUT_OF_RANGE;
				else
					result = advance(&p, p.rendered + LIVE_FRAMES - pending, -1, 0, NULL);
				continue;
			}
		}
		struct timespec deadline;
		if (st_time_utc_deadline_after_ms(&deadline, pcm ? 2 : 20) != 0) {
			result = IO_ERROR_IO;
			break;
		}
		st_mutex_lock(&m->mutex);
		/* The outer loop rechecks queued bytes, controls and cancellation
		 * after every wake. Runtime/policy changes need no player signal. */
		if (m->head == NULL && !m->controls_changed && !m->stopping
		    && m->generation == m->working_generation) {
			int waited = st_condition_timedwait(&m->changed, &m->mutex, &deadline);
			if (waited != ST_THREAD_SUCCESS && waited != ST_THREAD_TIMED_OUT)
				result = IO_ERROR_IO;
		}
		st_mutex_unlock(&m->mutex);
	}
	st_mutex_lock(&m->mutex);
	if (m->generation != m->working_generation || m->stopping)
		result = IO_ERROR_CANCELLED;
	m->rendered = p.rendered;
	m->progress = p.progress;
	/* A failed destination cannot retain a meaningful partial wire message.
	 * Cancel its queued prefix; a flushed generation leaves newer writes
	 * alone. Subsequent writes can select a fresh sink. */
	while (m->generation == m->working_generation && m->head != NULL && m->head->bytes != NULL) {
		struct request *r = m->head;
		m->head           = r->next;
		if (m->head == NULL)
			m->tail = NULL;
		m->storage_bytes -= request_storage(r);
		--m->requests;
		sequence = r->sequence;
		discard(r);
	}
	st_mutex_unlock(&m->mutex);
	st_midi_sink_release(&m->sink, true);
	st_mutex_lock(&m->mutex);
	if (*m->pcm != NULL)
		(void)audio_stream_clear(*m->pcm);
	complete_markers(m, 0, true);
	if (m->completed < sequence)
		m->completed = sequence;
	if (m->fading) {
		m->fading           = false;
		m->controls_changed = true;
		if (m->completed < m->fade_cutoff)
			m->completed = m->fade_cutoff;
		if (*m->pcm != NULL)
			(void)audio_stream_set_volume(*m->pcm, m->left, m->right);
	}
	m->active = false;
	st_condition_broadcast(&m->changed);
}

/* The foreground player can have a native port open from connection setup.
 * Only yield a completely idle reservation. Native output remains exclusive. */
static void
release_port(st_music_t *m)
{
	if (!m->injected && (m->sink.kind & EXTERNAL_MIDI)) {
		m->attempted &= ~(uint32_t)m->sink.kind;
		st_midi_sink_close(&m->sink);
		st_audio_runtime_release_midi(m->runtime, m);
	}
}

static void
yield_idle_port(st_music_t *foreground)
{
	if (!foreground)
		return;
	st_mutex_lock(&foreground->mutex);
	if (!foreground->active && !foreground->head && !foreground->switching && !foreground->reset_requested)
		release_port(foreground);
	st_mutex_unlock(&foreground->mutex);
}

static int
pcm_block(void *context, const int16_t *frames, size_t count)
{
	struct playback *p = context;
	return advance(p, p->rendered + count, 0, p->rendered, frames);
}

/* One complete track per turn. Drain before choosing a successor so that
 * edits, mode switches and skips always address the audible track. Enter
 * and return holding the player mutex. */
static void
play_track(st_music_t *m)
{
	struct playlist *list = m->playlist;
	struct track     item = list->items[list->current];
	char            *name = strdup(item.name);
	m->active             = true;
	m->working_generation = m->generation;
	m->playing_pcm_file   = item.type != ST_MUSIC_MIDI;
	m->gain_valid         = false;
	m->controls_changed   = true;
	struct playback p     = {.music = m, .origin = m->clock};
	st_mutex_unlock(&m->mutex);
	FILE *file = name ? list->open_file(list->directory, name) : NULL;
	free(name);
	if (file && item.type == ST_MUSIC_MIDI)
		yield_idle_port(list->foreground);
	st_mutex_lock(&m->mutex);
	int status = file ? 0 : IO_ERROR_NOT_FOUND;
	if (m->stopping || m->working_generation != m->generation || st_audio_runtime_stopped(m->runtime))
		status = IO_ERROR_CANCELLED;
	if (!status && !m->playing_pcm_file && !select_locked(m))
		status = IO_ERROR_NOT_SUPPORTED;
	p.pcm = m->playing_pcm_file || m->sink.render != NULL;
	if (!status && p.pcm)
		status = pcm_locked(m);
	st_mutex_unlock(&m->mutex);
	if (!status) {
		if (item.type == ST_MUSIC_PCM)
			status = st_audio_file_decode_blocks(file, pcm_block, &p);
		else {
			struct request r = {.file = file, .module = item.type == ST_MUSIC_MODULE};
			status           = play(&p, &r);
		}
	}
	if (file)
		fclose(file);
	st_mutex_lock(&m->mutex);
	if (!status && p.pcm) {
		bool more;
		status = drain_pcm(&p, &more);
	}
	if (status && *m->pcm)
		(void)audio_stream_clear(*m->pcm);
	if (item.type == ST_MUSIC_MIDI)
		release_port(m);
	/* Do not spin on an empty song, a missing file or an unavailable
	 * decoder. Explicit mode selection retries skipped entries. */
	if (list->current != SIZE_MAX && m->generation == m->working_generation && !m->fading
	    && (status || (!p.rendered && !p.duration)))
		list->items[list->current].failed = true;
	if (m->fading) {
		m->fading = false;
		if (*m->pcm)
			(void)audio_stream_set_volume(*m->pcm, m->left, m->right);
	}
	m->active = m->playing_pcm_file = false;
	if (st_audio_runtime_stopped(m->runtime) || m->stopping)
		list->enabled = false;
	select_track(list);
	st_condition_broadcast(&m->changed);
}

static bool
track_ready(const st_music_t *m)
{
	return m->playlist && m->playlist->current != SIZE_MAX;
}

static int
worker(void *context)
{
	st_music_t *m = context;
	st_mutex_lock(&m->mutex);
	for (;;) {
		while (m->head == NULL && !track_ready(m) && !m->stopping && !m->reset_requested)
			st_condition_wait(&m->changed, &m->mutex);
		if (m->stopping)
			break;
		if (track_ready(m)) {
			play_track(m);
			continue;
		}
		if (m->reset_requested) {
			m->active             = true;
			m->working_generation = m->generation;
			bool midi             = select_locked(m);
			st_mutex_unlock(&m->mutex);
			int status = midi ? st_midi_sink_reset(&m->sink) : IO_ERROR_NOT_SUPPORTED;
			st_mutex_lock(&m->mutex);
			if (m->generation != m->working_generation || m->stopping
			    || st_audio_runtime_stopped(m->runtime))
				status = IO_ERROR_CANCELLED;
			m->was_file   = true;
			m->gain_valid = false;
			m->active = m->reset_requested = false;
			m->reset_result                = status;
			st_condition_broadcast(&m->changed);
			continue;
		}
		if (m->head->bytes != NULL) {
			live(m);
			continue;
		}
		struct request *r = m->head;
		m->head           = r->next;
		if (m->head == NULL)
			m->tail = NULL;
		bool continuing       = m->active;
		m->active             = true;
		m->working_generation = m->generation;
		m->playing_pcm_file  = r->module;
		bool midi             = !r->module && (continuing ? m->sink.send != NULL : select_locked(m));
		int  result           = r->file != NULL && !r->module && !midi ? IO_ERROR_NOT_SUPPORTED : 0;
		bool pcm              = !midi || m->sink.render != NULL;
		if (result == 0 && pcm)
			result = pcm_locked(m);
		if (!continuing) {
			m->rendered = m->progress = 0;
			m->pcm_origin             = m->clock;
		}
		struct playback p = {.music = m,
		    .pcm                    = pcm,
		    .origin                 = pcm ? m->pcm_origin : m->clock,
		    .base                   = pcm ? m->rendered : 0,
		    .rendered               = m->rendered,
		    .progress               = m->progress};
		if (!continuing) {
			m->controls_changed = true;
			m->gain_valid       = false;
		}
		st_mutex_unlock(&m->mutex);
		if (result == 0)
			result = play(&p, r);
		st_mutex_lock(&m->mutex);
		m->storage_bytes -= request_storage(r);
		uint64_t sequence = r->sequence;
		if (result == 0 && pcm) {
			uint64_t latency =
			    ((uint64_t)audio_stream_latency_ms(*m->pcm) * AUDIO_SAMPLE_RATE + 999) / 1000;
			struct completion *c = &m->markers[(m->marker_first + m->marker_count) % REQUEST_LIMIT];
			*c                   = (struct completion) {sequence, p.origin + p.rendered + latency};
			++m->marker_count;
		}
		else
			--m->requests;
		discard(r);
		bool more = false;
		if (result == 0 && pcm)
			result = drain_pcm(&p, &more);
		m->rendered = p.rendered;
		m->progress = p.progress;
		if (m->generation != m->working_generation || m->stopping)
			result = IO_ERROR_CANCELLED;
		if (result == 0 && pcm && more)
			continue;
		if (result != 0 && !m->playing_pcm_file) {
			st_mutex_unlock(&m->mutex);
			st_midi_sink_release(&m->sink, true);
			st_mutex_lock(&m->mutex);
		}
		if (result != 0 && *m->pcm != NULL)
			(void)audio_stream_clear(*m->pcm);
		complete_markers(m, 0, true);
		m->active = m->playing_pcm_file = false;
		if (m->completed < sequence)
			m->completed = sequence;
		if (m->fading) {
			m->fading           = false;
			m->controls_changed = true;
			if (m->completed < m->fade_cutoff)
				m->completed = m->fade_cutoff;
			if (*m->pcm != NULL)
				(void)audio_stream_set_volume(*m->pcm, m->left, m->right);
		}
		if (m->head == NULL)
			m->completed = m->accepted;
		st_condition_broadcast(&m->changed);
	}
	st_mutex_unlock(&m->mutex);
	st_midi_sink_release(&m->sink, true);
	return 0;
}

int
st_music_create(st_music_t **result, st_audio_runtime_t *runtime, audio_stream_t **pcm)
{
	if (result == NULL || runtime == NULL || pcm == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_music_t *m = calloc(1, sizeof(*m));
	if (m == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&m->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(m);
		return IO_ERROR_IO;
	}
	if (st_condition_init(&m->changed) != ST_THREAD_SUCCESS) {
		st_mutex_destroy(&m->mutex);
		free(m);
		return IO_ERROR_IO;
	}
	m->runtime = runtime;
	m->pcm     = pcm;
	m->left = m->right = m->target_left = m->target_right = -12;
	*result                                               = m;
	return 0;
}

struct st_music_startup {
	st_thread_t         thread;
	st_audio_runtime_t *runtime;
	bool                pcm_enabled;
	uint32_t            methods;
	audio_stream_t     *pcm;
	st_music_t         *player;
};

static int
prepare_output(void *context)
{
	struct st_music_startup *startup = context;
	st_audio_runtime_t      *runtime = startup->runtime;
	audio_engine_t          *engine;

	/* External MIDI is independent of PCM. Avoid loading a software synth
	 * (and retrying the device open) if there is nowhere to render it. */
	if (startup->pcm_enabled && st_audio_runtime_acquire(runtime, &engine))
		startup->methods &= EXTERNAL_MIDI;
	if (startup->methods && !st_audio_runtime_stopped(runtime)
	    && !st_music_create(&startup->player, runtime, &startup->pcm)) {
		st_mutex_lock(&startup->player->mutex);
		(void)select_methods_locked(startup->player, startup->methods);
		st_mutex_unlock(&startup->player->mutex);
	}
	return 0;
}

struct st_music_startup *
st_music_prepare(st_audio_runtime_t *runtime, bool midi)
{
	bool     pull    = st_audio_runtime_is_pull(runtime);
	bool     pcm     = pull || (st_audio_runtime_allowed(runtime) & audio_compiled_backends());
	uint32_t methods = midi ? st_audio_runtime_midi_allowed(runtime) & st_midi_compiled_backends() : 0;
	if (pull || !st_audio_runtime_audible(runtime))
		methods &= ~EXTERNAL_MIDI;
	if (!pcm)
		methods &= EXTERNAL_MIDI;
	if ((!pcm && !methods) || st_audio_runtime_stopped(runtime))
		return NULL;
	struct st_music_startup *startup = calloc(1, sizeof(*startup));
	if (!startup)
		return NULL;
	startup->runtime     = runtime;
	startup->pcm_enabled = pcm;
	startup->methods     = methods;
	if (st_thread_create(&startup->thread, prepare_output, startup) != ST_THREAD_SUCCESS) {
		free(startup);
		return NULL;
	}
	return startup;
}

st_music_t *
st_music_finish_prepare(struct st_music_startup *startup, audio_stream_t **pcm_slot)
{
	if (!startup)
		return NULL;
	(void)st_thread_join(startup->thread, NULL);
	st_music_t *player = startup->player;
	if (player && pcm_slot && !st_audio_runtime_stopped(startup->runtime)) {
		/* No playback worker or callers yet. Keep the player and sink at
		 * stable addresses, moving only the borrowed stream slot. */
		*pcm_slot   = startup->pcm;
		player->pcm = pcm_slot;
	}
	else {
		st_music_destroy(player);
		player = NULL;
	}
	free(startup);
	return player;
}

int
st_music_create_with_sink(st_music_t **result, st_audio_runtime_t *runtime, audio_stream_t **pcm,
    const struct st_midi_sink *sink)
{
	int status = st_music_create(result, runtime, pcm);
	if (status == 0) {
		(*result)->sink                = *sink;
		(*result)->injected            = true;
		(*result)->sink.cancelled      = cancelled;
		(*result)->sink.cancel_context = *result;
		memset((*result)->sink.volume, 100, sizeof((*result)->sink.volume));
		memset((*result)->sink.pan, 64, sizeof((*result)->sink.pan));
	}
	return status;
}

void
st_music_destroy(st_music_t *m)
{
	if (m == NULL)
		return;
	st_mutex_lock(&m->mutex);
	m->stopping = true;
	++m->generation;
	drop_pending(m);
	(void)clear_source_locked(m);
	if (*m->pcm != NULL)
		(void)audio_stream_clear(*m->pcm);
	st_condition_broadcast(&m->changed);
	st_mutex_unlock(&m->mutex);
	if (m->started)
		(void)st_thread_join(m->thread, NULL);
	clear_playlist(m->playlist);
	free(m->playlist);
	st_midi_sink_close(&m->sink);
	st_audio_runtime_release_midi(m->runtime, m);
	audio_stream_destroy(*m->pcm);
	*m->pcm = NULL;
	st_condition_destroy(&m->changed);
	st_mutex_destroy(&m->mutex);
	free(m);
}

bool
st_music_available(st_music_t *m)
{
	if (m == NULL || st_audio_runtime_stopped(m->runtime))
		return false;
	st_mutex_lock(&m->mutex);
	bool result = m->active && !m->playing_pcm_file ? m->sink.send != NULL : select_locked(m);
	st_mutex_unlock(&m->mutex);
	return result;
}

static int
enqueue(st_music_t *m, struct request *r)
{
	st_mutex_lock(&m->mutex);
	int result = 0;
	if (m->stopping || st_audio_runtime_stopped(m->runtime))
		result = IO_ERROR_CANCELLED;
	else if (m->switching)
		result = IO_ERROR_BUSY;
	else if (m->requests == REQUEST_LIMIT || request_storage(r) > NOTE_STORAGE_LIMIT - m->storage_bytes
	         || m->accepted == UINT64_MAX)
		result = IO_ERROR_BUSY;
	else if (!m->started) {
		if (st_thread_create(&m->thread, worker, m) != ST_THREAD_SUCCESS)
			result = IO_ERROR_IO;
		else
			m->started = true;
	}
	if (result == 0)
		result = clear_source_locked(m);
	if (result == 0) {
		r->sequence = ++m->accepted;
		++m->requests;
		m->storage_bytes += request_storage(r);
		if (m->tail == NULL)
			m->head = r;
		else
			m->tail->next = r;
		m->tail = r;
		st_condition_signal(&m->changed);
	}
	st_mutex_unlock(&m->mutex);
	return result;
}

bool
st_music_module_available(st_music_t *m)
{
	if (m == NULL || st_audio_runtime_stopped(m->runtime)
	    || (!st_audio_runtime_is_pull(m->runtime) && !st_audio_runtime_allowed(m->runtime))
	    || !st_tracker_available())
		return false;
	st_mutex_lock(&m->mutex);
	bool available = !m->stopping && pcm_locked(m) == 0;
	st_mutex_unlock(&m->mutex);
	return available;
}

static int
queue_file(st_music_t *m, FILE *file, bool module)
{
	if (m == NULL || file == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	int status = m->stopping || st_audio_runtime_stopped(m->runtime) ? IO_ERROR_CANCELLED
	             : m->requests == REQUEST_LIMIT                      ? IO_ERROR_BUSY
	                                                                 : 0;
	st_mutex_unlock(&m->mutex);
	if (status != 0)
		return status;
	/* Keep just the open file in the FIFO. Only validation and active
	 * playback need a decoder. Invalid input cannot replace earlier music. */
	if (module) {
		if (!st_music_module_available(m))
			return IO_ERROR_NOT_SUPPORTED;
		struct st_tracker *parsed = st_tracker_open(file);
		if (parsed == NULL)
			return IO_ERROR_INVALID_ARGUMENT;
		st_tracker_destroy(parsed);
		if (fseek(file, 0, SEEK_SET) != 0)
			return IO_ERROR_IO;
	}
	else {
		if (!st_music_available(m))
			return IO_ERROR_NOT_SUPPORTED;
		struct st_midi_file *parsed;
		status = st_midi_file_open(&parsed, file, validation_stopped, m);
		if (status != 0)
			return status;
		st_midi_file_close(parsed);
	}
	struct request *r = calloc(1, sizeof(*r));
	if (r == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	r->file   = file;
	r->module = module;
	status    = enqueue(m, r);
	if (status != 0)
		free(r);
	return status;
}

int
st_music_queue_file(st_music_t *m, FILE *file)
{
	return queue_file(m, file, false);
}

int
st_music_queue_module(st_music_t *m, FILE *file)
{
	return queue_file(m, file, true);
}

int
st_music_queue_notes(st_music_t *m, struct st_music_note *notes, size_t count)
{
	if (m == NULL || (count != 0 && notes == NULL))
		return IO_ERROR_INVALID_ARGUMENT;
	if (count > NOTE_STORAGE_LIMIT / sizeof(*notes))
		return IO_ERROR_MESSAGE_TOO_LARGE;
	for (size_t i = 0; i < count; ++i) {
		if (notes[i].pitch < -1 || notes[i].pitch > 83 || notes[i].sound_frames > AUDIO_SAMPLE_RATE * 60U
		    || notes[i].pause_frames > AUDIO_SAMPLE_RATE * 60U)
			return IO_ERROR_OUT_OF_RANGE;
	}
	struct request *r = calloc(1, sizeof(*r));
	if (r == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	r->notes   = notes;
	r->count   = count;
	int status = enqueue(m, r);
	if (status != 0)
		free(r);
	return status;
}

int
st_music_queue_midi(st_music_t *m, const uint8_t *bytes, size_t count)
{
	if (m == NULL || (count != 0 && bytes == NULL))
		return IO_ERROR_INVALID_ARGUMENT;
	if (count > NOTE_STORAGE_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	if (count == 0)
		return 0;
	if (!st_music_available(m))
		return st_audio_runtime_stopped(m->runtime) ? IO_ERROR_CANCELLED : IO_ERROR_NOT_SUPPORTED;
	struct request *r = calloc(1, sizeof(*r));
	if (r == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	r->bytes = malloc(count);
	if (r->bytes == NULL) {
		free(r);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	memcpy(r->bytes, bytes, count);
	r->count   = count;
	int status = enqueue(m, r);
	if (status != 0)
		discard(r);
	return status;
}

int
st_music_set_pcm_source(st_music_t *m, size_t (*source)(void *, int32_t *, size_t), void *context, bool output)
{
	if (m == NULL || source == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	int status = m->stopping || st_audio_runtime_stopped(m->runtime) ? IO_ERROR_CANCELLED
	             : m->switching                                      ? IO_ERROR_BUSY
	                                                                 : 0;
	if (status != 0) {
		st_mutex_unlock(&m->mutex);
		return status;
	}
	m->switching = true;
	status       = clear_source_locked(m);
	if (status == 0) {
		++m->generation;
		drop_pending(m);
		if (*m->pcm != NULL)
			(void)audio_stream_clear(*m->pcm);
		st_condition_broadcast(&m->changed);
		/* Predicate: the old ANSI/MIDI worker no longer owns the PCM slot.
		 * switching rejects new submissions while this wait releases mutex. */
		while (m->active) {
			if (st_condition_wait(&m->changed, &m->mutex) != ST_THREAD_SUCCESS) {
				status = IO_ERROR_IO;
				break;
			}
		}
		if (status == 0)
			m->completed = m->accepted;
		if (status == 0 && (m->stopping || st_audio_runtime_stopped(m->runtime)))
			status = IO_ERROR_CANCELLED;
		if (status == 0 && output)
			status = pcm_locked(m);
		if (status == 0)
			status = source_volume_locked(m);
		if (status == 0 && output)
			status = audio_stream_set_source32(*m->pcm, source, context);
		if (status == 0 && output)
			status = audio_stream_source_active(*m->pcm, true);
		if (status == 0) {
			m->external        = true;
			m->external_output = output;
			m->source_context  = context;
		}
		else if (*m->pcm != NULL)
			(void)audio_stream_set_source(*m->pcm, NULL, NULL);
	}
	m->switching = false;
	st_condition_broadcast(&m->changed);
	st_mutex_unlock(&m->mutex);
	return status;
}

int
st_music_clear_pcm_source(st_music_t *m, void *context)
{
	if (m == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	int status = 0;
	if (m->external && m->source_context == context) {
		status = clear_source_locked(m);
		++m->generation;
		st_condition_broadcast(&m->changed);
	}
	st_mutex_unlock(&m->mutex);
	return status;
}

bool
st_music_pcm_source_active(st_music_t *m, void *context)
{
	if (m == NULL)
		return false;
	st_mutex_lock(&m->mutex);
	bool active =
	    m->external && m->external_output && m->source_context == context && !audio_stream_is_idle(*m->pcm);
	st_mutex_unlock(&m->mutex);
	return active;
}

bool
st_music_pcm_source_selected(st_music_t *m, void *context)
{
	if (m == NULL)
		return false;
	st_mutex_lock(&m->mutex);
	bool selected = m->external && m->source_context == context;
	st_mutex_unlock(&m->mutex);
	return selected;
}

int
st_music_wait(st_music_t *m)
{
	if (m == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	uint64_t target = m->accepted, generation = m->generation;
	if (m->external) {
		if (!m->external_output) {
			st_mutex_unlock(&m->mutex);
			return 0;
		}
		audio_stream_t *stream = *m->pcm;
		st_mutex_unlock(&m->mutex);
		/* The slot remains owned until destroy; its caller must finish all
		 * waiters first. Detach/replacement cancels this stream drain. */
		int status = audio_stream_drain(stream);
		st_mutex_lock(&m->mutex);
		if (m->generation != generation || m->stopping)
			status = IO_ERROR_CANCELLED;
		else if (status == IO_ERROR_BUSY)
			status = 0; /* Acknowledge held voices. */
		st_mutex_unlock(&m->mutex);
		return status;
	}
	while (m->completed < target && generation == m->generation && !m->stopping)
		st_condition_wait(&m->changed, &m->mutex);
	int result = generation != m->generation || m->stopping ? IO_ERROR_CANCELLED : 0;
	st_mutex_unlock(&m->mutex);
	return result;
}

bool
st_music_busy(st_music_t *m)
{
	if (m == NULL)
		return false;
	st_mutex_lock(&m->mutex);
	bool busy = m->active || track_ready(m) || m->head != NULL
	            || (m->external && (!m->external_output || audio_stream_buffered_frames(*m->pcm) != 0));
	st_mutex_unlock(&m->mutex);
	return busy;
}

static void
stop_locked(st_music_t *m, size_t fade_frames)
{
	uint64_t cutoff = m->accepted;
	if (fade_frames != 0 && m->active) {
		m->fading           = true;
		m->fade_frames      = fade_frames;
		m->fade_start       = m->clock;
		m->fade_cutoff      = cutoff;
		m->controls_changed = true;
		st_condition_signal(&m->changed);
		if (*m->pcm != NULL && (m->playing_pcm_file || m->sink.send == NULL || m->sink.render != NULL)) {
			(void)audio_stream_ramp_volume(*m->pcm, -192, -192, fade_frames);
			m->controls_changed = false;
		}
	}
	else {
		++m->generation;
		if (*m->pcm != NULL)
			(void)audio_stream_clear(*m->pcm);
		st_condition_broadcast(&m->changed);
		while (m->active && m->working_generation != m->generation)
			st_condition_wait(&m->changed, &m->mutex);
		if (m->completed < cutoff)
			m->completed = cutoff;
	}
}

int
st_music_flush(st_music_t *m, size_t fade_frames)
{
	if (m == NULL)
		return 0;
	st_mutex_lock(&m->mutex);
	clear_playlist(m->playlist);
	drop_pending(m);
	if (m->external) {
		int status = fade_frames == 0 || !m->external_output
		                 ? IO_ERROR_NOT_SUPPORTED
		                 : audio_stream_fade_source(*m->pcm, fade_frames);
		if (status != 0) {
			status = clear_source_locked(m);
			++m->generation;
		}
		st_condition_broadcast(&m->changed);
		st_mutex_unlock(&m->mutex);
		return status;
	}
	stop_locked(m, fade_frames);
	st_mutex_unlock(&m->mutex);
	return 0;
}

int
st_music_playlist_init(st_music_t *m, FILE *(*open_file)(const char *, const char *), const char *directory,
    st_music_t *foreground)
{
	if (!m || m == foreground || !open_file || !directory || m->started || m->playlist)
		return IO_ERROR_INVALID_ARGUMENT;
	struct playlist *list = calloc(1, sizeof(*list));
	if (!list)
		return IO_ERROR_OUT_OF_MEMORY;
	list->current    = SIZE_MAX;
	list->open_file  = open_file;
	list->directory  = directory;
	list->foreground = foreground;
	m->playlist      = list;
	return 0;
}

int
st_music_playlist_add(st_music_t *m, enum st_music_track type, const char *name)
{
	if (!m || !m->playlist || !name || !*name)
		return IO_ERROR_INVALID_ARGUMENT;
	struct playlist *list = m->playlist;
	st_mutex_lock(&m->mutex);
	int status = IO_ERROR_BUSY;
	if (list->count < ST_MUSIC_PLAYLIST_LIMIT) {
		char *copy = strdup(name);
		if (copy) {
			list->items[list->count++] = (struct track) {.name = copy, .type = type};
			if (!m->active && !track_ready(m))
				select_track(list);
			st_condition_signal(&m->changed);
			status = 0;
		}
		else
			status = IO_ERROR_OUT_OF_MEMORY;
	}
	st_mutex_unlock(&m->mutex);
	return status;
}

int
st_music_playlist_start(st_music_t *m, bool shuffle)
{
	if (!m || !m->playlist)
		return IO_ERROR_INVALID_ARGUMENT;
	struct playlist *list = m->playlist;
	st_mutex_lock(&m->mutex);
	if (!m->started && st_thread_create(&m->thread, worker, m) != ST_THREAD_SUCCESS) {
		st_mutex_unlock(&m->mutex);
		return IO_ERROR_IO;
	}
	m->started = true;
	for (size_t i = 0; i < list->count; ++i) {
		list->items[i].failed = false;
		if (!list->enabled || shuffle != list->shuffle)
			list->items[i].played = i == list->current;
	}
	list->shuffle = shuffle;
	list->enabled = true;
	if (!m->active && !track_ready(m))
		select_track(list);
	st_condition_signal(&m->changed);
	st_mutex_unlock(&m->mutex);
	return 0;
}

size_t
st_music_playlist_tracks(st_music_t *m, const char **names, size_t *current)
{
	*current = SIZE_MAX;
	if (!m || !m->playlist)
		return 0;
	st_mutex_lock(&m->mutex);
	size_t count = m->playlist->count;
	for (size_t i = 0; i < count; ++i)
		names[i] = m->playlist->items[i].name;
	*current = m->playlist->current;
	st_mutex_unlock(&m->mutex);
	return count;
}

static void
skip_locked(st_music_t *m, size_t fade_frames)
{
	if (m->active)
		stop_locked(m, fade_frames);
	else
		select_track(m->playlist);
}

void
st_music_playlist_skip(st_music_t *m, size_t fade_frames)
{
	if (!m || !m->playlist)
		return;
	st_mutex_lock(&m->mutex);
	if (track_ready(m))
		skip_locked(m, fade_frames);
	st_mutex_unlock(&m->mutex);
}

void
st_music_playlist_remove(st_music_t *m, const char *name, size_t fade_frames)
{
	if (!m || !m->playlist)
		return;
	struct playlist *list = m->playlist;
	st_mutex_lock(&m->mutex);
	size_t index = list->current;
	if (name && (index == SIZE_MAX || strcmp(name, list->items[index].name))) {
		for (index = 0; index < list->count; ++index)
			if (!strcmp(name, list->items[index].name))
				break;
	}
	if (index < list->count) {
		free(list->items[index].name);
		--list->count;
		memmove(list->items + index, list->items + index + 1,
		    (list->count - index) * sizeof(*list->items));
		if (index < list->next)
			--list->next;
		if (index == list->current) {
			list->current = SIZE_MAX;
			skip_locked(m, fade_frames);
		}
		else if (list->current != SIZE_MAX && index < list->current)
			--list->current;
	}
	st_mutex_unlock(&m->mutex);
}

int
st_music_reset_midi(st_music_t *m)
{
	if (m == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	int status = m->stopping ? IO_ERROR_CANCELLED : m->switching ? IO_ERROR_BUSY : 0;
	if (status != 0) {
		st_mutex_unlock(&m->mutex);
		return status;
	}
	m->switching = true;
	status       = clear_source_locked(m);
	if (status == 0) {
		++m->generation;
		drop_pending(m);
		if (*m->pcm != NULL)
			(void)audio_stream_clear(*m->pcm);
		st_condition_broadcast(&m->changed);
		/* The worker relinquishes all earlier sink/PCM operations before
		 * accepting the reset. switching excludes new FIFO/source owners. */
		while (m->active)
			st_condition_wait(&m->changed, &m->mutex);
		m->completed = m->accepted;
		if (st_audio_runtime_stopped(m->runtime))
			status = IO_ERROR_CANCELLED;
		if (status == 0 && !m->started) {
			if (st_thread_create(&m->thread, worker, m) != ST_THREAD_SUCCESS)
				status = IO_ERROR_IO;
			else
				m->started = true;
		}
		if (status == 0) {
			m->reset_requested = true;
			st_condition_broadcast(&m->changed);
			while (m->reset_requested)
				st_condition_wait(&m->changed, &m->mutex);
			status = m->reset_result;
		}
	}
	audio_stream_t *stream     = *m->pcm;
	uint64_t        generation = m->generation;
	st_mutex_unlock(&m->mutex);
	/* No producer remains, so drain acknowledges only PCM already handed
	 * to the backend. The reset's private DSP output was never queued. */
	if (status == 0 && stream != NULL)
		status = audio_stream_drain(stream);
	st_mutex_lock(&m->mutex);
	if (m->generation != generation || m->stopping)
		status = IO_ERROR_CANCELLED;
	m->switching = false;
	st_condition_broadcast(&m->changed);
	st_mutex_unlock(&m->mutex);
	return status;
}

int
st_music_volume(st_music_t *m, float left, float right, size_t ramp)
{
	if (m == NULL || !isfinite(left) || !isfinite(right) || left < -192 || right < -192 || left > 96
	    || right > 96)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	if (m->external) {
		if (!m->external_output) {
			m->left = m->from_left = m->target_left = left;
			m->right = m->from_right = m->target_right = right;
			m->ramp_frames                             = 0;
			m->controls_changed                        = true;
			int status = *m->pcm == NULL ? 0 : audio_stream_set_volume(*m->pcm, left, right);
			st_mutex_unlock(&m->mutex);
			return status;
		}
		int status =
		    audio_stream_ramp_volume(*m->pcm, left, right, audio_stream_is_idle(*m->pcm) ? 0 : ramp);
		if (status == 0)
			status = source_volume_locked(m);
		st_mutex_unlock(&m->mutex);
		return status;
	}
	m->from_left    = m->left;
	m->from_right   = m->right;
	m->target_left  = left;
	m->target_right = right;
	m->ramp_start   = m->clock;
	m->ramp_frames  = m->active ? ramp : 0;
	if (m->ramp_frames == 0) {
		m->left  = left;
		m->right = right;
	}
	m->controls_changed = true;
	st_condition_signal(&m->changed);
	if (*m->pcm != NULL && (m->playing_pcm_file || m->sink.send == NULL || m->sink.render != NULL)) {
		(void)audio_stream_ramp_volume(*m->pcm, left, right, m->ramp_frames);
		m->controls_changed = false;
	}
	st_mutex_unlock(&m->mutex);
	return 0;
}

int
st_music_get_volume(st_music_t *m, float *left, float *right)
{
	if (m == NULL || left == NULL || right == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	st_mutex_lock(&m->mutex);
	int status = m->external && m->external_output ? source_volume_locked(m) : 0;
	if (status == 0) {
		*left  = m->left;
		*right = m->right;
	}
	st_mutex_unlock(&m->mutex);
	return status;
}

audio_stream_t *
st_music_pcm_stream(st_music_t *m)
{
	if (m == NULL)
		return NULL;
	st_mutex_lock(&m->mutex);
	audio_stream_t *stream = *m->pcm;
	st_mutex_unlock(&m->mutex);
	return stream;
}
