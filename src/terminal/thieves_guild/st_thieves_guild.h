/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_THIEVES_GUILD_H
#define ST_THIEVES_GUILD_H
#include "st_cterm.h"

struct st_thieves_guild;

struct st_tg_device {
	const struct st_cterm_config *config;
	st_cterm_t                   *terminal;
	void                         *context;
	int                           (*pass)(void *, const uint8_t *, size_t, size_t *);
	int                           (*reply)(void *, const uint8_t *, size_t);
};

int      st_tg_create(struct st_thieves_guild **, const struct st_tg_device *);
int      st_tg_leave_page(struct st_thieves_guild *);
void     st_tg_set_terminal(struct st_thieves_guild *, st_cterm_t *);
int      st_tg_close(struct st_thieves_guild **);
int      st_tg_feed(struct st_thieves_guild *, const uint8_t *, size_t, size_t *);
uint32_t st_tg_wait_ms(const struct st_thieves_guild *);
bool     st_tg_graphics(const struct st_thieves_guild *);
bool st_tg_audio(struct st_thieves_guild *tg, bool flush);
bool     st_tg_waiting(const struct st_thieves_guild *);
int      st_tg_poll(struct st_thieves_guild *);
#endif
