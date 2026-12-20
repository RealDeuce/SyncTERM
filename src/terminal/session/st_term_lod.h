/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_TERM_LOD_H
#define ST_TERM_LOD_H
#include "st_term.h"
struct lod_session;
bool st_term_lod_audio(struct lod_session *, bool flush);
int st_term_lod_run(st_term_session_t *, const struct st_term_config *, bool *door_closed, struct lod_session **active);
#endif
