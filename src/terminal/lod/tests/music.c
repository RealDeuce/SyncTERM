/* Load a one-note GDM into the pull mixer and verify that stopping releases it. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lod_music.h"

static void
word(uint8_t *dst, unsigned value)
{
	dst[0] = (uint8_t)value;
	dst[1] = (uint8_t)(value >> 8);
}

static bool
write_tone(FILE *file)
{
	enum {
		order   = 157,
		sample  = order + 1,
		pattern = sample + 62,
		data    = pattern + 69
	};

	uint8_t module[data + 64] = {0};
	memcpy(module, "GDM\xfe", 4);
	memcpy(module + 68, "\r\n\x1aGMFS", 7);
	module[75] = 1;  /* file format 1.00 */
	memset(module + 81, 255, 32);
	module[81]  = 8; /* one center-panned channel */
	module[113] = 64;
	module[114] = 6;
	module[115] = 125;
	word(module + 116, 1); /* original MOD format */
	word(module + 118, order);
	word(module + 123, pattern);
	word(module + 128, sample);
	word(module + 132, data);
	word(module + sample + 45, 64);
	word(module + sample + 53, 64);
	module[sample + 57] = 5; /* loop and default volume */
	word(module + sample + 58, 8363);
	module[sample + 60] = 64;
	module[sample + 61] = 255;
	word(module + pattern, 69);
	module[pattern + 2] = 0x20; /* note and instrument on channel zero */
	module[pattern + 3] = 0x41;
	module[pattern + 4] = 1;
	memset(module + data, 224, 32);
	memset(module + data + 32, 32, 32);
	return fwrite(module, 1, sizeof(module), file) == sizeof(module);
}

static bool
stock_tracks(st_audio_runtime_t *audio, const struct lod_assets *assets)
{
	static const char *const names[] = {"ACCURSED", "COLDWIND", "CPU", "DEATH", "EEEE", "ETERNAL",
	    "FATE", "FIRE", "KILL-INC", "MYSTERY2", "TALAMASC", "WITCHING"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
		struct st_tracker *song = lod_music_play(assets, audio, names[i]);
		bool sounded = false;
		for (unsigned block = 0; song && !sounded && block < 128; ++block) {
			int16_t pcm[2048];
			if (st_audio_runtime_pull(audio, pcm, 1024))
				break;
			for (unsigned j = 0; j < 2048; ++j)
				sounded |= pcm[j] > 32 || pcm[j] < -32;
		}
		st_tracker_destroy(song);
		if (!sounded) {
			fprintf(stderr, "No PCM from built-in %s\n", names[i]);
			return false;
		}
	}
	return lod_music_play(assets, audio, "UNKNOWN") == NULL;
}

int
main(int argc, char **argv)
{
	if (!st_tracker_available())
		return 77;
	if (argc != 3)
		return 1;
	struct lod_assets assets = {.directory = argv[1]};
	st_audio_runtime_t *audio = NULL;
	if (st_audio_runtime_create_pull(&audio))
		return 1;
	bool stock = stock_tracks(audio, &assets);
	/* The one-channel override must win over the four-channel embedded FIRE. */
	FILE *file = fopen(argv[2], "wb");
	if (!file)
		return 1;
	bool written = write_tone(file);
	if (fclose(file) || !written)
		return 1;
	struct st_tracker *song = lod_music_play(&assets, audio, "FIRE");
	int16_t pcm[2048];
	bool    sounded = false;
	if (song && !st_audio_runtime_pull(audio, pcm, 1024)) {
		for (unsigned i = 0; i < 2048; ++i)
			sounded |= pcm[i] != 0;
	}
	if (!song || !sounded)
		fprintf(stderr, "GDM player %s, first PCM block %s\n", song ? "opened" : "unavailable",
		    sounded ? "audible" : "silent");
	uint8_t levels[ST_TRACKER_METER_CHANNELS] = {0};
	bool    metered                           = st_tracker_levels(song, levels) == 1 && levels[0] > 0;
	if (!metered)
		fprintf(stderr, "No GDM level on the active channel\n");
	st_tracker_destroy(song);
	bool stopped = !st_audio_runtime_pull(audio, pcm, 1024);
	for (unsigned i = 0; stopped && i < 2048; ++i)
		stopped = !pcm[i];
	if (!stopped)
		fprintf(stderr, "Audio remained after stopping GDM\n");
	/* A truncated override still leaves the stock soundtrack available. */
	file = fopen(argv[2], "wb");
	if (!file || fclose(file))
		return 1;
	song = lod_music_play(&assets, audio, "FIRE");
	bool fallback = st_tracker_levels(song, levels) == 4;
	st_tracker_destroy(song);
	if (remove(argv[2]))
		return 1;
	st_audio_runtime_destroy(audio);
	return sounded && metered && stopped && stock && fallback ? 0 : 1;
}
