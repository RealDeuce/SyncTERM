/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PIT_WIRE_H
#define ST_PIT_WIRE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PIT_MAX_RECORD 512

/* One session owns the decoded 421 packet. Only [pos, end) is committed
 * input. A raw entry can span several calls to the keyboard handler. */
struct pit_packet {
	uint8_t *data;
	size_t   capacity, pos, end, raw_left;
	uint32_t last_crc;
	uint8_t  expected;
	bool     accepted;
};

/* The host retains read-ahead. Reads return one byte, optionally consuming it, and service
 * local cancellation up to an absolute monotonic deadline in milliseconds. */
struct pit_wire {
	void *context;
	int   (*read)(void *, uint8_t *, uint64_t deadline, bool consume);
	int   (*write)(void *, const uint8_t *, size_t);
	void  (*retry)(void *, unsigned);
	void *retry_context;
	bool  window_activation;
	struct pit_packet *packet; /* Set only after the final activation ACK for 421. */
};

struct pit_record {
	uint8_t bytes[PIT_MAX_RECORD];
	size_t  size;
};

int pit_send(const struct pit_wire *, const uint8_t *, size_t);
/* With PIT_KEY_EVENTS or PIT_KEY_EVENTS_OR_TURN, a crossed door ENQ takes the turn. Its key frame
 * remains unread and the unacknowledged local key must not be applied.
 * PIT_PACKET_READY leaves a 421 packet queued for the active prompt to
 * decide whether a crossing key still needs delivery. */
enum pit_key_mode { PIT_KEY_PLAIN, PIT_KEY_EVENTS, PIT_KEY_EVENTS_OR_TURN };
enum { PIT_KEY_INTERRUPTED = 1, PIT_TURN_STARTED, PIT_ACTIVATION_REJECTED, PIT_PACKET_READY };
enum pit_input_kind { PIT_EMPTY, PIT_RAW, PIT_TYPED };
enum pit_input_kind pit_pending(const struct pit_wire *);
int pit_read_packet(const struct pit_wire *);
int pit_read_raw(const struct pit_wire *, uint8_t *);
int pit_key(const struct pit_wire *, uint8_t, enum pit_key_mode);
int pit_receive_record(const struct pit_wire *, size_t, struct pit_record *, bool started);
int pit_record_follows(const struct pit_wire *, bool *present);
int pit_receive(const struct pit_wire *, size_t expected, struct pit_record *);
enum pit_wire_version { PIT_WIRE_BASE = 415, PIT_WIRE_421 = 421 };
int pit_activate(const struct pit_wire *, enum pit_wire_version *);

#endif
