// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mk_assets.h"

int
main(int argc, char **argv)
{
	if (argc != 4)
		return 1;
	size_t   frames;
	int16_t *pcm;
	if (!strcmp(argv[1], "--stock"))
		pcm = mk_sound_load(argv[2], 44100, &frames);
	else if (!strcmp(argv[1], "--sample")) {
		uint8_t data[32];
		FILE   *sample = fopen(argv[2], "rb");
		if (!sample)
			return 1;
		size_t n  = fread(data, 1, sizeof(data), sample);
		bool   ok = !ferror(sample) && feof(sample);
		fclose(sample);
		if (!ok)
			return 1;
		pcm = mk_sound_decode(data, n, 44100, &frames);
	}
	else
		return 1;
	if (!pcm)
		return 2;
	FILE *output = fopen(argv[3], "wb");
	if (!output) {
		free(pcm);
		return 3;
	}
	/* Explicit little-endian stereo for a portable reference comparison. */
	for (size_t i = 0; i < frames * 2; ++i)
		if (fputc((uint16_t)pcm[i] & 255, output) == EOF || fputc((uint16_t)pcm[i] >> 8, output) == EOF) {
			fclose(output);
			free(pcm);
			return 3;
		}
	free(pcm);
	return fclose(output) ? 3 : 0;
}
