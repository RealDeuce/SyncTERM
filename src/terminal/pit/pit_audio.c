/* Creative Voice type 1, Sound Blaster 4-bit ADPCM as used by PITVOC.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "pit_client.h"

int16_t *
pit_decode_voice(unsigned id, size_t *count, unsigned *rate)
{
	struct pit_data file = pit_entry_index(pit_PITVOC_NDF, id);
	if (file.size < 34 || memcmp(file.data, "Creative Voice File\x1a", 20))
		return NULL;
	const uint8_t *v = file.data;
	if (pit_word(v + 20) != 26 || v[26] != 1 || v[31] != 1)
		return NULL;
	size_t length = pit_word(v + 27) + ((size_t)v[29] << 16);
	if (length < 3 || length > file.size - 31 || v[30 + length] != 0)
		return NULL;
	size_t   samples = 1 + 2 * (length - 3);
	int16_t *pcm     = malloc(samples * sizeof(*pcm));
	if (!pcm)
		return NULL;
	/* The reference byte is the first output sample. The packed
	 * deltas start with a centered predictor and minimum step. */
	int predictor = 0, shift = 0;
	pcm[0] = (int16_t)(((int)v[32] - 128) * 128);
	for (size_t i = 1; i < samples; ++i) {
		unsigned packed    = v[33 + (i - 1) / 2];
		unsigned nibble    = i % 2 ? packed >> 4 : packed & 15;
		int      magnitude = (int)(nibble & 7);
		int      delta     = magnitude << (7 + shift);
		predictor += (nibble & 8) ? -delta : delta;
		if (predictor > 16256)
			predictor = 16256;
		if (predictor < -16384)
			predictor = -16384;
		pcm[i] = (int16_t)predictor;
		if (magnitude >= 5 && shift < 3)
			++shift;
		else if (!magnitude && shift)
			--shift;
	}
	*count = samples;
	*rate  = 1000000u / (256u - v[30]);
	return pcm;
}
