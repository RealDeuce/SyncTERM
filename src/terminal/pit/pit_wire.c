/* The PIT! serial record protocol.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <string.h>

#include "io_error.h"
#include "pit_resources.h"
#include "pit_wire.h"
#include "st_time.h"

enum {
	ENQ     = 5,
	ACK     = 6,
	NAK     = 21,
	START   = 24,
	END     = 4,
	TIMEOUT = 10000
};

static uint16_t
checksum(const uint8_t *data, size_t size)
{
	uint16_t crc = 0xffff;
	while (size--) {
		uint8_t byte = *data++;
		for (unsigned i = 0; i < 8; ++i)
			crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
		/* PTERM sign-extends the payload byte before XORing it in. */
		crc ^= byte < 128 ? byte : 0xff00u | byte;
	}
	return (uint16_t)~crc;
}

static int
reply(const struct pit_wire *wire, uint8_t byte)
{
	const uint8_t pair[] = {byte, byte};
	return wire->write(wire->context, pair, sizeof(pair));
}

static int
read_reply(const struct pit_wire *wire, enum pit_key_mode mode)
{
	struct st_deadline until;
	int                clock_status = st_deadline_start(&until, TIMEOUT);
	if (clock_status)
		return clock_status;
	uint64_t deadline = until.end_ms;
	for (;;) {
		uint8_t first, second;
		int     status = wire->read(wire->context, &first, deadline, true);
		if (status)
			return status;
		if (mode == PIT_KEY_EVENTS_OR_TURN && first == START)
			return PIT_TURN_STARTED;
		if (mode != PIT_KEY_PLAIN && first == ENQ)
			return PIT_KEY_INTERRUPTED;
		if (first != ACK && first != NAK)
			continue;
		status = wire->read(wire->context, &second, deadline, true);
		if (status)
			return status;
		if (mode == PIT_KEY_EVENTS_OR_TURN && second == START)
			return PIT_TURN_STARTED;
		if (mode != PIT_KEY_PLAIN && second == ENQ)
			return PIT_KEY_INTERRUPTED;
		if (second == first)
			return first == ACK ? 0 : IO_ERROR_PROTOCOL;
	}
}

static int
write_record(const struct pit_wire *wire, const uint8_t *data, size_t size)
{
	if (size > PIT_MAX_RECORD)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	uint16_t crc                       = checksum(data, size);
	uint8_t  frame[PIT_MAX_RECORD + 6] = {START, (uint8_t)size, (uint8_t)(size >> 8)};
	if (size)
		memcpy(frame + 3, data, size);
	frame[3 + size] = (uint8_t)crc;
	frame[4 + size] = (uint8_t)(crc >> 8);
	frame[5 + size] = END;
	return wire->write(wire->context, frame, size + 6);
}

static int
send_record(const struct pit_wire *wire, const uint8_t *data, size_t size, enum pit_key_mode mode,
    unsigned prior)
{
	for (unsigned attempt = 0; attempt < 3; ++attempt) {
		if (attempt && wire->retry)
			wire->retry(wire->retry_context, attempt);
		int status = write_record(wire, data, size);
		if (status)
			return status;
		/* A NAK for an earlier record cannot be repaired once its
		 * successor is on the wire. Only retry the final record. */
		for (unsigned i = 0; !attempt && i < prior; ++i) {
			status = read_reply(wire, PIT_KEY_PLAIN);
			if (status)
				return status;
		}
		status = read_reply(wire, mode);
		if (prior && status == IO_ERROR_TIMED_OUT)
			return status;
		if (status != IO_ERROR_TIMED_OUT && status != IO_ERROR_PROTOCOL)
			return status;
	}
	return IO_ERROR_PROTOCOL;
}

int
pit_send(const struct pit_wire *wire, const uint8_t *data, size_t size)
{
	return send_record(wire, data, size, PIT_KEY_PLAIN, 0);
}

int
pit_key(const struct pit_wire *wire, uint8_t key, enum pit_key_mode mode)
{
	const uint8_t enq    = ENQ;
	int           status = wire->write(wire->context, &enq, 1);
	return status ? status : send_record(wire, &key, 1, mode, 0);
}

static int
find_byte(const struct pit_wire *wire, uint8_t marker)
{
	struct st_deadline until;
	int                clock_status = st_deadline_start(&until, TIMEOUT);
	if (clock_status)
		return clock_status;
	uint64_t deadline = until.end_ms;
	uint8_t  byte;
	do {
		int status = wire->read(wire->context, &byte, deadline, true);
		if (status)
			return status;
	} while (byte != marker);
	return 0;
}

int
pit_receive_record(const struct pit_wire *wire, size_t expected, struct pit_record *rec, bool started)
{
	rec->size = 0;
	for (unsigned failures = 0; failures < 3; ++failures) {
		if (failures && wire->retry)
			wire->retry(wire->retry_context, failures);
		uint8_t lo = 0, hi = 0, tail[3];
		int     status = started ? 0 : find_byte(wire, START);
		started        = false;
		struct st_deadline until;
		int                clock_status = st_deadline_start(&until, TIMEOUT);
		if (clock_status)
			return clock_status;
		uint64_t deadline = until.end_ms;
		if (!status)
			status = wire->read(wire->context, &lo, deadline, true);
		if (!status)
			status = wire->read(wire->context, &hi, deadline, true);
		size_t size = lo | ((unsigned)hi << 8);
		if ((!status || status == IO_ERROR_TIMED_OUT)
		    && (size > PIT_MAX_RECORD || (expected && size != expected))) {
			/* PTERM charges a length mismatch twice against its retry budget. */
			++failures;
			status = find_byte(wire, END);
		}
		else {
			for (size_t i = 0; !status && i < size; ++i)
				status = wire->read(wire->context, &rec->bytes[i], deadline, true);
			for (size_t i = 0; !status && i < sizeof(tail); ++i)
				status = wire->read(wire->context, &tail[i], deadline, true);
			if (!status && tail[2] == END
			    && checksum(rec->bytes, size) == (tail[0] | ((unsigned)tail[1] << 8))) {
				status = reply(wire, ACK);
				if (!status)
					rec->size = size;
				return status;
			}
		}
		if (status && status != IO_ERROR_TIMED_OUT)
			return status;
		status = reply(wire, NAK);
		if (status)
			return status;
	}
	return IO_ERROR_PROTOCOL;
}

/* Both 4.18 ambush endings have a definite next byte: START for the
 * released door's decision, or ESC for the current door's ANSI reset. */
int
pit_record_follows(const struct pit_wire *wire, bool *present)
{
	struct st_deadline until;
	int status = st_deadline_start(&until, TIMEOUT);
	if (status)
		return status;
	uint8_t byte;
	status = wire->read(wire->context, &byte, until.end_ms, false);
	*present = !status && byte == START;
	return status;
}

int
pit_receive(const struct pit_wire *wire, size_t expected, struct pit_record *rec)
{
	return pit_receive_record(wire, expected, rec, false);
}

int
pit_activate(const struct pit_wire *wire, enum pit_wire_version *version)
{
	static const uint8_t one[] = {1, 0}, id[] = {'P', 0};
	struct pit_record rec;
	/* Only the three opening records are independent. The version
	 * depends on the door's response, and a crossed event can cancel a key. */
	const uint8_t enq = ENQ;
	int (*send_opening)(const struct pit_wire *, const uint8_t *, size_t)
	    = wire->window_activation ? write_record : pit_send;
	int status = wire->write(wire->context, &enq, 1);
	if (!status)
		status = send_opening(wire, &enq, 1);
	if (!status)
		status = send_opening(wire, one, sizeof(one));
	if (!status)
		status = send_record(wire, id, sizeof(id), PIT_KEY_PLAIN, wire->window_activation ? 2 : 0);
	if (!status)
		status = pit_receive(wire, 1, &rec);
	if (status)
		return status;
	if (rec.bytes[0] == 'N')
		return PIT_ACTIVATION_REJECTED;
	status = pit_receive(wire, 1, &rec);
	if (status)
		return status;

	/* Only a framed N advances to the next offer. pit_send handles
	 * transport retries of the same version before we read the answer. */
	bool negotiate = rec.bytes[0] == 'X';
	enum pit_wire_version offer = negotiate ? PIT_WIRE_LATIN : PIT_WIRE_BASE;
	for (;;) {
		uint8_t word[2];
		pit_set_word(word, offer);
		status = pit_send(wire, word, sizeof(word));
		if (!status)
			status = pit_receive(wire, 1, &rec);
		if (status)
			return status;
		if (rec.bytes[0] != 'N') {
			/* Legacy PTERM accepts any final status except N. */
			if (negotiate && rec.bytes[0] != 'Y')
				return IO_ERROR_PROTOCOL;
			*version = offer;
			return 0;
		}
		if (offer == PIT_WIRE_BASE)
			return PIT_ACTIVATION_REJECTED;
		offer = PIT_WIRE_BASE;
	}
}
