/* SPDX-License-Identifier: BSD-2-Clause */
#include <string.h>

#include "lod_music.h"
#include "lod_stock.h"

struct st_tracker *
lod_music_play(const struct lod_assets *assets, st_audio_runtime_t *audio, const char *name)
{
	static const struct {
		const char *name;
		const struct lod_resource *module;
	} stock[] = {
		{"ACCURSED", &lod_ACCURSED_GDM}, {"COLDWIND", &lod_COLDWIND_GDM}, {"CPU", &lod_CPU_GDM},
		{"DEATH", &lod_DEATH_GDM}, {"EEEE", &lod_EEEE_GDM}, {"ETERNAL", &lod_ETERNAL_GDM},
		{"FATE", &lod_FATE_GDM}, {"FIRE", &lod_FIRE_GDM}, {"KILL-INC", &lod_KILL_INC_GDM},
		{"MYSTERY2", &lod_MYSTERY2_GDM}, {"TALAMASC", &lod_TALAMASC_GDM}, {"WITCHING", &lod_WITCHING_GDM}
	};
	char filename[13];
	snprintf(filename, sizeof(filename), "%s.GDM", name);
	FILE *file = lod_asset_open(assets, filename);
	if (file) {
		struct st_tracker *song = st_tracker_play_gdm(audio, file, 64);
		fclose(file);
		if (song)
			return song;
	}
	for (size_t i = 0; i < sizeof(stock) / sizeof(stock[0]); ++i)
		if (!strcmp(name, stock[i].name))
			return st_tracker_play_gdm_memory(audio, stock[i].module->bytes, stock[i].module->size, 64);
	return NULL;
}
