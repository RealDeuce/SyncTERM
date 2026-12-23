/* The PIT! serial record protocol.
 * Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "pit_resources.h"
#include "pit_wire.h"
#include "st_time.h"

enum {
	ENQ     = 5,
	ACK     = 6,
	NAK     = 21,
	ESCAPE  = 16,
	START   = 24,
	RAW     = 0x8000,
	END     = 4,
	TIMEOUT = 10000,
	PACKET_TIMEOUT = 30000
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

static uint32_t
packet_crc(const uint8_t *data, size_t size)
{
	uint32_t crc = UINT32_MAX;
	while (size--) {
		crc ^= *data++;
		for (unsigned i = 0; i < 8; ++i)
			crc = (crc >> 1) ^ ((crc & 1) ? UINT32_C(0xedb88320) : 0);
	}
	return ~crc;
}

static bool
valid_packet(const uint8_t *data, size_t size)
{
	/* Sequence, at least one length word, then CRC-32/ISO-HDLC. */
	if (size < 7 || data[0] > 1)
		return false;
	size_t end = size - 4;
	for (size_t pos = 1; pos < end;) {
		if (end - pos < 2)
			return false;
		size_t length = pit_word(data + pos) & 0x7fff;
		pos += 2;
		if (length > PIT_MAX_RECORD || length > end - pos)
			return false;
		pos += length;
	}
	return packet_crc(data, end) == pit_dword(data + end);
}

enum pit_input_kind
pit_pending(const struct pit_wire *wire)
{
	const struct pit_packet *p = wire->packet;
	if (!p || p->pos == p->end)
		return PIT_EMPTY;
	return p->raw_left ? PIT_RAW : PIT_TYPED;
}

/* Leave typed length words in place, including zero. Empty raw entries
 * contribute no bytes to the keyboard stream. */
static void
next_entry(struct pit_packet *p)
{
	while (p->pos < p->end) {
		unsigned word = pit_word(p->data + p->pos);
		if (!(word & RAW))
			break;
		p->pos += 2;
		p->raw_left = word & 0x7fff;
		if (p->raw_left)
			break;
	}
}

/* Allow the door's ten-second retransmission to arrive after a lost
 * START or a stalled 421 packet. ACKs and legacy reads keep their own timer. */
static int
receive_deadline(const struct pit_wire *wire, struct st_deadline *until)
{
	return st_deadline_start(until, wire->packet ? PACKET_TIMEOUT : TIMEOUT);
}

static int
read_octet(const struct pit_wire *wire, uint8_t *byte)
{
	struct st_deadline until;
	int status = receive_deadline(wire, &until);
	return status ? status : wire->read(wire->context, byte, until.end_ms, true);
}

/* START has been consumed. Reuse the buffer only after the last logical
 * entry has been consumed. Never publish a prefix on error or a retry. */
static int
packet_body(const struct pit_wire *wire)
{
	struct pit_packet *p = wire->packet;
	if (pit_pending(wire) != PIT_EMPTY)
		return IO_ERROR_PROTOCOL;
	size_t size = 0;
	bool escaped = false, invalid = false;
	for (;;) {
		uint8_t byte;
		/* The timeout measures inactivity, not total transmission time. */
		int status = read_octet(wire, &byte);
		if (status)
			return status;
		if (byte == START) {
			size = 0;
			invalid = escaped = false;
			continue;
		}
		if (byte == END)
			break;
		if (invalid)
			continue;
		if (escaped) {
			escaped = false;
			byte ^= 0x20;
			if (byte != START && byte != END && byte != ESCAPE) {
				invalid = true;
				continue;
			}
		}
		else if (byte == ESCAPE) {
			escaped = true;
			continue;
		}
		if (size == p->capacity) {
			if (p->capacity > SIZE_MAX / 2)
				return IO_ERROR_OUT_OF_MEMORY;
			size_t capacity = p->capacity ? p->capacity * 2 : 16384;
			uint8_t *data = realloc(p->data, capacity);
			if (!data)
				return IO_ERROR_OUT_OF_MEMORY;
			p->data = data;
			p->capacity = capacity;
		}
		p->data[size++] = byte;
	}

	/* Until packet zero arrives, the door can still be waiting for the
	 * legacy acceptance ACK. This body is too short to be a packet. */
	static const uint8_t acceptance[] = {1, 0, 'Y', 0x56, 0x1e};
	if (!p->accepted && !invalid && !escaped && size == sizeof(acceptance)
	    && !memcmp(p->data, acceptance, size))
		return reply(wire, ACK);
	uint8_t nak = p->expected ? 0x19 : NAK;
	if (invalid || escaped || !valid_packet(p->data, size))
		return reply(wire, nak);
	uint8_t sequence = p->data[0];
	uint32_t crc = pit_dword(p->data + size - 4);
	if (sequence != p->expected && (!p->accepted || crc != p->last_crc))
		return reply(wire, nak);
	int status = reply(wire, sequence ? 0x16 : ACK);
	if (status || sequence != p->expected)
		return status;
	p->expected ^= 1;
	p->accepted = true;
	p->last_crc = crc;
	p->pos = 1;
	p->end = size - 4;
	next_entry(p);
	return 0;
}

enum retry_action { RETRY_NONE, RETRY_FRAME, RETRY_KEY };

static int
read_reply(const struct pit_wire *wire, enum pit_key_mode mode, enum retry_action *retry)
{
	*retry = RETRY_NONE;
	bool crossed = false;
	struct st_deadline until;
	int status = st_deadline_start(&until, TIMEOUT);
	if (status)
		return status;
	uint8_t previous = 0;
	for (;;) {
		uint8_t byte;
		status = wire->read(wire->context, &byte, until.end_ms, true);
		if (status == IO_ERROR_TIMED_OUT)
			*retry = crossed ? RETRY_KEY : RETRY_FRAME;
		if (status)
			return status;
		if (wire->packet && byte == START) {
			status = packet_body(wire);
			if (status)
				return status;
			if (pit_pending(wire) != PIT_EMPTY)
				return PIT_PACKET_READY;
			previous = 0;
			/* A duplicate may have crossed a key the door discarded
			 * while waiting for its packet ACK. Give a separate key ACK
			 * time to arrive before reannouncing the key. */
			crossed = true;
			status = st_deadline_start(&until, TIMEOUT);
			if (status)
				return status;
			continue;
		}
		if (!wire->packet && mode == PIT_KEY_EVENTS_OR_TURN && byte == START)
			return PIT_TURN_STARTED;
		if (!wire->packet && mode != PIT_KEY_PLAIN && byte == ENQ)
			return PIT_KEY_INTERRUPTED;
		if (previous && byte == previous) {
			if (byte == ACK)
				return 0;
			*retry = RETRY_FRAME;
			return IO_ERROR_PROTOCOL;
		}
		previous = !previous && (byte == ACK || byte == NAK) ? byte : 0;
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
	enum retry_action retry = RETRY_NONE;
	for (unsigned attempt = 0; attempt < 3; ++attempt) {
		if (attempt && wire->retry)
			wire->retry(wire->retry_context, attempt);
		if (retry == RETRY_KEY) {
			const uint8_t enq = ENQ;
			int status = wire->write(wire->context, &enq, 1);
			if (status)
				return status;
		}
		int status = write_record(wire, data, size);
		if (status)
			return status;
		/* A NAK for an earlier record cannot be repaired once its
		 * successor is on the wire. Only retry the final record. */
		for (unsigned i = 0; !attempt && i < prior; ++i) {
			status = read_reply(wire, PIT_KEY_PLAIN, &retry);
			if (status)
				return status;
		}
		status = read_reply(wire, mode, &retry);
		if (retry == RETRY_NONE || (prior && status == IO_ERROR_TIMED_OUT))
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
pit_read_packet(const struct pit_wire *wire)
{
	/* After a lost START the rest of a large packet can still be in
	 * transit. Count progress while scanning as well as inside the body. */
	uint8_t byte;
	do {
		int status = read_octet(wire, &byte);
		if (status)
			return status;
	} while (byte != START);
	return packet_body(wire);
}

int
pit_read_raw(const struct pit_wire *wire, uint8_t *byte)
{
	struct pit_packet *p = wire->packet;
	if (!p)
		return read_octet(wire, byte);
	if (!p->raw_left)
		return IO_ERROR_PROTOCOL;
	*byte = p->data[p->pos++];
	if (!--p->raw_left)
		next_entry(p);
	return 0;
}

static int
packet_record(const struct pit_wire *wire, size_t expected, struct pit_record *rec)
{
	struct pit_packet *p = wire->packet;
	while (pit_pending(wire) != PIT_TYPED) {
		/* Like the legacy frame scanner, skip unframed music between
		 * combat records. Raw data never supplies a record delimiter. */
		if (p->raw_left) {
			p->pos += p->raw_left;
			p->raw_left = 0;
			next_entry(p);
			continue;
		}
		int status = pit_read_packet(wire);
		if (status)
			return status;
	}
	size_t size = pit_word(p->data + p->pos);
	if (expected && size != expected)
		return IO_ERROR_PROTOCOL;
	memcpy(rec->bytes, p->data + p->pos + 2, size);
	rec->size = size;
	p->pos += 2 + size;
	next_entry(p);
	return 0;
}

int
pit_receive_record(const struct pit_wire *wire, size_t expected, struct pit_record *rec, bool started)
{
	rec->size = 0;
	if (wire->packet)
		return packet_record(wire, expected, rec);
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
	while (pit_pending(wire) == PIT_EMPTY) {
		struct st_deadline until;
		int status = receive_deadline(wire, &until);
		if (status)
			return status;
		uint8_t byte;
		status = wire->read(wire->context, &byte, until.end_ms, false);
		if (status)
			return status;
		*present = byte == START;
		if (!wire->packet || !*present)
			return 0;
		status = pit_read_packet(wire);
		if (status)
			return status;
	}
	*present = pit_pending(wire) == PIT_TYPED;
	return 0;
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
	enum pit_wire_version offer = negotiate ? PIT_WIRE_421 : PIT_WIRE_BASE;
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
