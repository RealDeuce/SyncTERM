/* SPDX-License-Identifier: BSD-2-Clause */
#include <math.h>
#include <stdint.h>

#include "st_time.h"
#include "turbo_internal.h"

/* At 11520 Hz input and 44100 Hz output, one source sample spans
 * 245 ticks and one mixer frame spans 64 ticks on the same clock. */
enum { PCM_SOURCE_PERIOD = 245, PCM_FRAME_PERIOD = 64 };

/* Elliptic low-pass after interpolation. Coefficients from SciPy iirdesign
 * (wp=5000, ws=6000, gpass=0.25, gstop=40, fs=44100, output="sos").
 * Each section's numerator is scaled to unity DC gain and b2 equals b0. */
static const struct {
	double b0, b1, a1, a2;
} pcm_lpf[TURBO_PCM_FILTER_SECTIONS] = {
	{0.0620844944111168,  0.0270415673413914, -1.36265736339239, 0.513867919556016},
	{0.416671600983428,  -0.469482209821956,  -1.41265992998241, 0.776520922127309},
	{0.757295993221115,  -1.02657128229587,   -1.45886676798864, 0.946887472134991},
};

static void
flush(struct turbo_sound *s)
{
	if (s->stream && s->buffered)
		(void)audio_stream_append(s->stream, s->samples, s->buffered, NULL);
	s->buffered = 0;
}

void
turbo_audio_close(struct st_turbo56k *t)
{
	struct turbo_sound *s = &t->sound;
	if (s->stream)
		audio_stream_destroy(s->stream);
	s->stream = NULL;
	st_sid_destroy(s->sid);
	s->sid      = NULL;
	s->buffered = 0;
	s->next_ack = 0;
}

void
turbo_audio_start(struct st_turbo56k *t, bool sid)
{
	struct turbo_sound *s = &t->sound;
	turbo_audio_close(t);
	audio_engine_t *engine;
	if (t->config.audio && !st_audio_runtime_acquire(t->config.audio, &engine))
		(void)audio_stream_create(&s->stream, engine, 0, 0);
	s->cancelled = false;
	/* The first nibble supplies the left endpoint for frame zero. */
	s->pcm_phase = PCM_SOURCE_PERIOD;
	s->frames    = 0;
	if (sid) {
		if (s->stream)
			s->sid = st_sid_create();
		s->next_ack = 50;
		s->start_valid = !s->stream && !st_time_monotonic_ms(&s->start_ms);
	}
	t->phase = sid ? TURBO_SID_SIZE : TURBO_PCM;
}

bool
st_turbo56k_paused(struct st_turbo56k *t)
{
	return t && t->sound.stream && audio_stream_buffered_frames(t->sound.stream) > 44100;
}

void
st_turbo56k_poll(struct st_turbo56k *t)
{
	if (!t || !t->sound.next_ack)
		return;
	struct turbo_sound *s      = &t->sound;
	uint64_t            played = s->frames;
	if (s->stream) {
		size_t samples = audio_stream_buffered_frames(s->stream);
		size_t queued = samples / 882 + (samples % 882 != 0);
		played -= queued > played ? played : queued;
	}
	else {
		uint64_t now;
		if (st_time_monotonic_ms(&now))
			return;
		if (!s->start_valid) {
			s->start_ms = now;
			s->start_valid = true;
			return;
		}
		if (now < s->start_ms)
			return;
		uint64_t elapsed = (now - s->start_ms) / 20;
		if (played > elapsed)
			played = elapsed;
	}
	if (played >= s->next_ack) {
		turbo_reply(t, 1);
		s->next_ack += 100;
	}
}

bool
st_turbo56k_stop_audio(struct st_turbo56k *t)
{
	if (!t || (t->phase != TURBO_PCM && t->phase != TURBO_SID_SIZE && t->phase != TURBO_SID_DATA))
		return false;
	if (!t->sound.cancelled) {
		turbo_audio_close(t);
		turbo_reply(t, 255);
		t->sound.cancelled = true;
	}
	return true;
}

static void
pcm_frame(struct turbo_sound *s, int16_t value)
{
	double x = value;
	for (unsigned i = 0; i < TURBO_PCM_FILTER_SECTIONS; ++i) {
		double y = pcm_lpf[i].b0 * x + s->pcm_filter[i].z1;
		s->pcm_filter[i].z1 = pcm_lpf[i].b1 * x - pcm_lpf[i].a1 * y + s->pcm_filter[i].z2;
		s->pcm_filter[i].z2 = pcm_lpf[i].b0 * x - pcm_lpf[i].a2 * y;
		x = y;
	}
	if (x > INT16_MAX)
		value = INT16_MAX;
	else if (x < INT16_MIN)
		value = INT16_MIN;
	else
		value = (int16_t)lround(x);
	s->samples[2 * s->buffered] = s->samples[2 * s->buffered + 1] = value;
	if (++s->buffered == 1024)
		flush(s);
}

static void
sample(struct turbo_sound *s, int nibble)
{
	int16_t value = (int16_t)((2 * nibble - 15) * 2048);
	if (s->pcm_phase == PCM_SOURCE_PERIOD) {
		/* Start at the steady state for the first sample level. */
		for (unsigned i = 0; i < TURBO_PCM_FILTER_SECTIONS; ++i) {
			s->pcm_filter[i].z1 = (1.0 - pcm_lpf[i].b0) * value;
			s->pcm_filter[i].z2 = (pcm_lpf[i].b0 - pcm_lpf[i].a2) * value;
		}
	}
	while (s->pcm_phase < PCM_SOURCE_PERIOD) {
		int weighted = (PCM_SOURCE_PERIOD - s->pcm_phase) * s->pcm_previous + s->pcm_phase * value;
		pcm_frame(s, (int16_t)(weighted / PCM_SOURCE_PERIOD));
		s->pcm_phase += PCM_FRAME_PERIOD;
	}
	s->pcm_phase -= PCM_SOURCE_PERIOD;
	s->pcm_previous = value;
}

static void
sid_frame(struct turbo_sound *s)
{
	if (!s->sid || s->length < 4)
		return;
	uint32_t mask = 0;
	for (unsigned i = 0; i < 4; ++i)
		mask = (mask << 8) | s->packet[i];
	unsigned needed = 4;
	for (unsigned r = 0; r < 25; ++r)
		needed += (mask >> r) & 1;
	if (needed != s->length)
		return;
	/* Each voice can request a gate and two envelope writes before the
	 * ordinary 25-register update. */
	struct st_sid_write writes[3 * 3 + 25];
	size_t              count = 0;
	for (unsigned voice = 0; voice < 3; ++voice) {
		if (mask & (UINT32_C(1) << (29 + voice)))
			writes[count++] = (struct st_sid_write) {(uint8_t)(7 * voice + 4), 0};
		if (mask & (UINT32_C(1) << (26 + voice))) {
			writes[count++] = (struct st_sid_write) {(uint8_t)(7 * voice + 5), 0};
			writes[count++] = (struct st_sid_write) {(uint8_t)(7 * voice + 6), 0};
		}
	}
	unsigned pos = 4;
	for (unsigned r = 0; r < 25; ++r)
		if ((mask >> r) & 1)
			writes[count++] = (struct st_sid_write) {s->order[r], s->packet[pos++]};
	st_sid_render(s->sid, writes, count, s->samples, 882);
	s->buffered = 882;
	flush(s);
}

void
turbo_audio_byte(struct st_turbo56k *t, uint8_t byte)
{
	struct turbo_sound *s = &t->sound;
	if (t->phase == TURBO_SID_DATA) {
		s->packet[s->used++] = byte;
		if (s->used == s->length) {
			sid_frame(s);
			++s->frames;
			t->phase = TURBO_SID_SIZE;
		}
	}
	else if (!byte) {
		if (t->phase == TURBO_PCM && s->stream) {
			/* Hold the last sample for the remaining whole output frames. */
			while (s->pcm_phase + PCM_FRAME_PERIOD <= PCM_SOURCE_PERIOD) {
				pcm_frame(s, s->pcm_previous);
				s->pcm_phase += PCM_FRAME_PERIOD;
			}
		}
		flush(s);
		s->next_ack = 0;
		t->phase    = t->phase == TURBO_PCM ? TURBO_COMMAND : TURBO_TEXT;
	}
	else if (t->phase == TURBO_PCM) {
		if (s->stream) {
			sample(s, byte & 15);
			sample(s, byte >> 4);
		}
	}
	else if (byte != 255) {
		s->length = byte;
		s->used   = 0;
		t->phase  = TURBO_SID_DATA;
	}
}
