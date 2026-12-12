/* PAL MOS 6581 driving the session mixer's 44100 Hz stereo input. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <math.h>
#include <stdlib.h>

#include "st_sid.h"

/* The upstream filter uses the customary math.h extension in strict C17. */
#ifndef M_PI
 #define M_PI 3.14159265358979323846
#endif
#define CHIPS_IMPL
#include "m6581.h"

struct st_sid {
	m6581_t chip;
};

struct st_sid *
st_sid_create(void)
{
	struct st_sid *sid = malloc(sizeof(*sid));
	if (sid)
		m6581_init(&sid->chip, &(m6581_desc_t) {.tick_hz = 985248, .sound_hz = 44100, .magnitude = 1});
	return sid;
}

void
st_sid_destroy(struct st_sid *sid)
{
	free(sid);
}

void
st_sid_render(struct st_sid *sid, const struct st_sid_write *writes, size_t count, int16_t *stereo, size_t frames)
{
	/* Register bus cycles also advance the sample clock. */
	for (size_t i = 0; i < frames;) {
		uint64_t pins = 0;
		if (count) {
			if (writes->reg < 25)
				pins = M6581_CS | writes->reg | ((uint64_t)writes->value << 16);
			++writes;
			--count;
		}
		if (!(m6581_tick(&sid->chip, pins) & M6581_SAMPLE))
			continue;
		float   sample = sid->chip.sample;
		int16_t value  = sample >= 1 ? INT16_MAX : sample <= -1 ? INT16_MIN : (int16_t)(sample * 32767);
		stereo[2 * i] = stereo[2 * i + 1] = value;
		++i;
	}
}
