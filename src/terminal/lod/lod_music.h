/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_LOD_MUSIC_H
#define ST_LOD_MUSIC_H
#include "lod_assets.h"
#include "st_tracker.h"

/* The door supplies a validated, uppercase DOS basename. */
struct st_tracker *lod_music_play(const struct lod_assets *, st_audio_runtime_t *, const char *name);
#endif
