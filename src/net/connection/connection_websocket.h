/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_CONNECTION_WEBSOCKET_H_
#define ST_CONNECTION_WEBSOCKET_H_

#include "connection_stream.h"

struct st_websocket;

struct st_websocket_probe {
	int  response;
	bool telnet;
};

bool st_websocket_accept_key(char result[29], const char key[25]);

int     st_websocket_open(struct st_websocket **result, struct st_connection_stream *stream,
	const struct st_profile *profile, struct st_websocket_probe *probe, struct st_connection_error *error);
ssize_t st_websocket_read(struct st_websocket *ws, void *data, size_t size, int64_t timeout_ms);
ssize_t st_websocket_write(struct st_websocket *ws, const void *data, size_t size, int64_t timeout_ms);
void    st_websocket_interrupt(struct st_websocket *ws);
void    st_websocket_destroy(struct st_websocket *ws);

#endif
