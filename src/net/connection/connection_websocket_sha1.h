/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_CONNECTION_WEBSOCKET_SHA1_H_
#define ST_CONNECTION_WEBSOCKET_SHA1_H_

#include <stdint.h>

void st_websocket_sha1(const char input[60], uint8_t result[20]);

#endif
