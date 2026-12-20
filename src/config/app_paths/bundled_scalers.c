/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "embedded_scalers.h"
#include "filesystem.h"
#include "path.h"
#include "st_app_paths_internal.h"

struct asset {
	const char          *name;
	const unsigned char *data;
	size_t               size;
};

#define ASSET(name, symbol) {name, symbol, sizeof(symbol)}

static const struct {
	const char  *selection;
	struct asset preset, shader;
} presets[] = {
    {"CRT Hyllian Fast", ASSET("crt-hyllian-fast.slangp", crt_hyllian_fast_slangp),
        ASSET("crt-hyllian-fast.slang", crt_hyllian_fast_slang)},
    {"CRT Lottes", ASSET("crt-lottes.slangp", crt_lottes_slangp), ASSET("crt-lottes.slang", crt_lottes_slang)},
    {"LCD3x", ASSET("lcd3x.slangp", lcd3x_slangp), ASSET("lcd3x.slang", lcd3x_slang)},
    {"Green phosphor", ASSET("green.slangp", green_slangp), ASSET("color-mangler.slang", color_mangler_slang)},
    {"Amber phosphor", ASSET("amber.slangp", amber_slangp), ASSET("color-mangler.slang", color_mangler_slang)},
};

#undef ASSET

/* Avoid rewriting the preset on every slider adjustment. A cache clear,
 * partial write or upgrade must never leave an old shader in use. */
static int
cache_asset(char **path, const char *directory, const struct asset *asset)
{
	int status = path_join_alloc(path, directory, asset->name);
	if (status)
		return status;
	FILE *stream;
	if (!fs_open(&stream, *path, "rb")) {
		unsigned char buffer[1024];
		size_t        offset = 0;
		while (offset < asset->size) {
			size_t n = asset->size - offset;
			if (n > sizeof(buffer))
				n = sizeof(buffer);
			if (fread(buffer, 1, n, stream) != n || memcmp(buffer, asset->data + offset, n))
				break;
			offset += n;
		}
		bool match = offset == asset->size && fgetc(stream) == EOF && !ferror(stream);
		fclose(stream);
		if (match)
			return 0;
	}
	return fs_replace_file(*path, asset->data, asset->size);
}

int
st_app_bundled_scaler(char **result, const struct st_app_paths *paths, const char *selection)
{
	if (!paths->cache_directory)
		return IO_ERROR_INVALID_ARGUMENT;
	for (size_t i = 0; i < sizeof(presets) / sizeof(*presets); ++i) {
		if (strcmp(selection, presets[i].selection))
			continue;
		char *directory = NULL, *shader = NULL, *preset = NULL;
		int   status = path_join_alloc(&directory, paths->cache_directory, "bundled-scalers");
		if (!status)
			status = fs_create_directories(directory);
		if (!status)
			status = cache_asset(&shader, directory, &presets[i].shader);
		if (!status)
			status = cache_asset(&preset, directory, &presets[i].preset);
		free(directory);
		free(shader);
		if (status)
			free(preset);
		else
			*result = preset;
		return status;
	}
	return IO_ERROR_INVALID_ARGUMENT;
}
