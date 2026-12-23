/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_WIRE_H
#define ST_PIT_WIRE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PIT_MAX_RECORD 512

/* The host retains read-ahead. Reads return one byte, optionally consuming it, and service
 * local cancellation up to an absolute monotonic deadline in milliseconds. */
struct pit_wire {
	void *context;
	int   (*read)(void *, uint8_t *, uint64_t deadline, bool consume);
	int   (*write)(void *, const uint8_t *, size_t);
	void  (*retry)(void *, unsigned);
	void *retry_context;
	bool  window_activation;
};

struct pit_record {
	uint8_t bytes[PIT_MAX_RECORD];
	size_t  size;
};

int pit_send(const struct pit_wire *, const uint8_t *, size_t);
/* With PIT_KEY_EVENTS or PIT_KEY_EVENTS_OR_TURN, a crossed door ENQ takes the turn. Its key frame
 * remains unread and the unacknowledged local key must not be applied. */
enum pit_key_mode { PIT_KEY_PLAIN, PIT_KEY_EVENTS, PIT_KEY_EVENTS_OR_TURN };
enum { PIT_KEY_INTERRUPTED = 1, PIT_TURN_STARTED, PIT_ACTIVATION_REJECTED };
int pit_key(const struct pit_wire *, uint8_t, enum pit_key_mode);
int pit_receive_record(const struct pit_wire *, size_t, struct pit_record *, bool started);
int pit_record_follows(const struct pit_wire *, bool *present);
int pit_receive(const struct pit_wire *, size_t expected, struct pit_record *);
enum pit_wire_version { PIT_WIRE_BASE = 415, PIT_WIRE_LATIN = 421 };
int pit_activate(const struct pit_wire *, enum pit_wire_version *);

#endif
