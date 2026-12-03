/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_TERM_PIT_H
#define ST_TERM_PIT_H
#include "array_list.h"
#include "st_term.h"
int st_term_pit_run(st_term_session_t *, const struct st_term_config *, const bool *stop_requested);
audio_stream_t *st_term_pit_play_effect(array_list_t *channels, audio_engine_t *engine, unsigned index);
void st_term_pit_free_effects(array_list_t *channels);
#endif
