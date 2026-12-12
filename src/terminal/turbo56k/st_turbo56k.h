/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_TURBO56K_H
#define ST_TURBO56K_H

#include "st_cterm.h"

struct st_turbo56k;

struct st_turbo56k_config {
	st_cterm_t         *text;
	st_console_t       *console;
	st_audio_runtime_t *audio;
	void                (*reply)(void *, const uint8_t *, size_t);
	void               *context;
	int                 (*pick_save)(void *, const char *, char **, bool *);
	void                (*alert)(void *, const char *, const char *);
	void               *ui_context;
};

int            st_turbo56k_create(struct st_turbo56k **, const struct st_turbo56k_config *);
void           st_turbo56k_destroy(struct st_turbo56k *);
void           st_turbo56k_finish(struct st_turbo56k *);
int            st_turbo56k_reset(struct st_turbo56k *);
/* Length of the next protocol-only run. Text returns zero. */
size_t st_turbo56k_binary_span(const struct st_turbo56k *, const uint8_t *, size_t);
int            st_turbo56k_feed(struct st_turbo56k *, const uint8_t *, size_t);
bool           st_turbo56k_paused(struct st_turbo56k *);
void           st_turbo56k_poll(struct st_turbo56k *);
bool           st_turbo56k_stop_audio(struct st_turbo56k *);
const uint8_t *st_turbo56k_load(const struct st_turbo56k *, uint16_t *, size_t *);
#endif
