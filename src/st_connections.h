/* Application connection list and foreground ownership. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_CONNECTIONS_H_
#define ST_CONNECTIONS_H_
#include "st_audio_runtime.h"
#include "st_connection.h"
#include "st_profile.h"
#include "st_wren_host.h"

typedef struct st_connections st_connections_t;

enum st_connection_view_state {
	ST_VIEW_CONNECTING,
	ST_VIEW_ONLINE,
	ST_VIEW_PROMPT,
	ST_VIEW_DISCONNECTED,
	ST_VIEW_FAILED,
};

struct st_connections_config {
	struct st_wren_host_config    directory;
	const struct st_console_font *font;
	int             (*run)(st_wren_host_t *, struct st_profile *, struct st_wren_host_config *, bool *quit);
	st_wren_host_t *directory_host;
	bool  direct;
};

int st_connections_create(st_connections_t **, const struct st_connections_config *);
/* Returns true when the directory should accept another selection. */
bool st_connections_directory(st_connections_t *);
int  st_connections_open(st_connections_t *, const struct st_profile *);
int  st_connections_destroy(st_connections_t *);
void st_connections_show(void);
bool st_connections_other_changed(void);
bool st_connections_cancel_directory(void);
bool st_connections_stopping(void);
bool st_connections_background(void);
void st_connections_transport(st_connection_t *);
void st_connections_state(enum st_connection_view_state);
void st_connections_prompt(bool);
void st_connections_notice(void);
#endif
