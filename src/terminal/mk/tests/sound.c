// SPDX-License-Identifier: BSD-2-Clause
#include <stdio.h>
#include <stdlib.h>

#include "mk_assets.h"

int
main(int argc, char **argv)
{
	if (argc != 4)
		return 1;
	size_t   frames;
	int16_t *pcm = mk_sound_load(argv[1], argv[2], 44100, &frames);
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
