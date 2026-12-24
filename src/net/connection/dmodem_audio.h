/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_DMODEM_AUDIO_H_
#define ST_DMODEM_AUDIO_H_

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "st_audio_runtime.h"

/* The modem owns the producer callback until dmodem_embed_stop joins it,
 * even after the setup thread has destroyed the mixer stream at CONNECT. */
struct st_dmodem_audio {
	audio_stream_t *stream;
	atomic_bool     enabled;
	atomic_size_t   written, read;
	int32_t         samples[1024]; /* 128 ms of mono SIP audio */
	unsigned        phase;         /* mixer thread only */
};

void st_dmodem_audio_start(struct st_dmodem_audio *, st_audio_runtime_t *);
void st_dmodem_audio_stop(struct st_dmodem_audio *);
void st_dmodem_audio_push(void *, const int16_t *, const int16_t *, int32_t, int32_t, int);

#endif
