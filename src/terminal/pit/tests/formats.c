/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "pit_client.h"
#include "st_time.h"

/* Use the real deadline calculations with a simulated serial clock. */
static uint64_t now_ms;

int
st_time_monotonic_ms(uint64_t *result)
{
	*result = now_ms;
	return 0;
}

struct serial {
	const uint8_t *input;
	size_t         size, pos, written, delay_at;
	uint64_t       delay_ms, byte_ms;
	unsigned       retries;
	uint8_t        output[32];
};

static int
read_byte(void *context, uint8_t *value, uint64_t deadline, bool consume)
{
	struct serial *s = context;
	if (s->pos == s->delay_at && s->delay_ms) {
		now_ms += s->delay_ms;
		s->delay_ms = 0;
	}
	else
		now_ms += s->byte_ms;
	if (now_ms > deadline)
		return IO_ERROR_TIMED_OUT;
	if (s->pos == s->size)
		return IO_ERROR_NOT_CONNECTED;
	*value = s->input[s->pos];
	if (consume)
		++s->pos;
	return 0;
}

static int
write_bytes(void *context, const uint8_t *data, size_t size)
{
	struct serial *s = context;
	if (size > sizeof(s->output) - s->written)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	memcpy(s->output + s->written, data, size);
	s->written += size;
	return 0;
}

static void
record_retry(void *context, unsigned attempt)
{
	struct serial *s = context;
	s->retries       = attempt;
}

static bool
wire_test(void)
{
	/* Independent frame for FE, including PTERM's signed-octet checksum. */
	static const uint8_t  frame[]                  = {24, 1, 0, 254, 0xf1, 0xe1, 4};
	static const uint8_t  rejected_then_accepted[] = {21, 21, 6, 6};
	struct serial         s    = {.input = rejected_then_accepted, .size = sizeof(rejected_then_accepted)};
	const struct pit_wire wire = {.context = &s,
	    .read                              = read_byte,
	    .write                             = write_bytes,
	    .retry                             = record_retry,
	    .retry_context                     = &s};
	if (pit_send(&wire, frame + 3, 1) || s.retries != 1 || s.written != 2 * sizeof(frame)
	    || memcmp(s.output, frame, sizeof(frame)) || memcmp(s.output + sizeof(frame), frame, sizeof(frame)))
		return false;
	/* A non-TCP caller must still wait for the first ACK and retry only
	 * the request, without sending the advisory word or repeating ENQ. */
	static const uint8_t rejected[] = {21, 21, 21, 21, 21, 21};
	static const uint8_t request[] = {24, 1, 0, 5, 10, 30, 4};
	s = (struct serial) {.input = rejected, .size = sizeof(rejected)};
	struct pit_record record;
	enum pit_wire_version version;
	if (pit_activate(&wire, &version) != IO_ERROR_PROTOCOL || s.retries != 2 || s.output[0] != 5
	    || s.written != 1 + 3 * sizeof(request))
		return false;
	for (unsigned i = 0; i < 3; ++i)
		if (memcmp(s.output + 1 + i * sizeof(request), request, sizeof(request)))
			return false;
	static const uint8_t inbound[] = {
	    24, 1, 0, 254, 0, 0, 4,           /* corrupt */
	    24, 1, 0, 254, 0xf1, 0xe1, 4, 'B' /* good, with the next protocol byte attached */
	};
	static const uint8_t replies[] = {21, 21, 6, 6};
	s                              = (struct serial) {.input = inbound, .size = sizeof(inbound)};
	if (pit_receive(&wire, 1, &record) || record.size != 1 || record.bytes[0] != 254 || s.retries != 1
	    || s.pos != sizeof(inbound) - 1 || s.written != sizeof(replies)
	    || memcmp(s.output, replies, sizeof(replies)))
		return false;
	/* A timed pass can cross an outgoing player key just like a session event.
	 * Only consume the announcement while waiting for the local key's ACK. */
	static const uint8_t timed_pass[] = {5, 24, 1, 0, 254, 0xf1, 0xe1, 4};
	s = (struct serial) {.input = timed_pass, .size = sizeof(timed_pass)};
	if (pit_key(&wire, '8', PIT_KEY_EVENTS) != PIT_KEY_INTERRUPTED || s.pos != 1 || s.written != 8
	    || pit_receive(&wire, 1, &record) || record.bytes[0] != 254 || s.pos != s.size
	    || s.written != 10 || s.output[8] != 6 || s.output[9] != 6 || s.retries)
		return false;
	/* A direct turn can cross the optional 4.18 Fire direction. Leave
	 * the body for the typed receiver and acknowledge exactly once. */
	static const uint8_t turn[] = {24, 1, 0, 0, 15, 30, 4, 'Z'};
	s = (struct serial) {.input = turn, .size = sizeof(turn)};
	if (pit_key(&wire, '6', PIT_KEY_EVENTS_OR_TURN) != PIT_TURN_STARTED || s.pos != 1
	    || pit_receive_record(&wire, 1, &record, true) || record.bytes[0] != 0
	    || s.pos != sizeof(turn) - 1 || s.written != 10 || memcmp(s.output + 8, "\6\6", 2))
		return false;
	/* Legacy input keeps its ten-second deadline. */
	s = (struct serial){.input = frame, .size = sizeof(frame), .delay_ms = 10001};
	uint8_t byte;
	if (pit_read_raw(&wire, &byte) != IO_ERROR_TIMED_OUT || s.pos)
		return false;
	s = (struct serial) {.input = frame, .size = sizeof(frame) - 1};
	return pit_receive(&wire, 1, &record) == IO_ERROR_NOT_CONNECTED && !record.size && !s.written;
}

static bool
packet_test(void)
{
	/* The two examples from pterm-protocol.md, then a zero-length
	 * record, empty raw entry, raw delimiters and an ASCIIZ record. */
	static const uint8_t input[] =
	    "\x18\x00\x03\x00\x10\x24\x10\x30\x10\x38\xa8\xf9\xc5\xa8\x04"
	    "\x18\x01\x01\x80\x05\x01\x00\x06\x01\x00\x0f\x02\x00\x00\x00\xc1\xb4\x31\x27\x04"
	    "\x18\x00\x00\x00\x00\x80\x02\x80\x10\x38\x05\x10\x24\x00\x61\x62\x63\x00\x69\x16\x7c\x22\x04"
	    "\x1b[0m";
	struct serial s = {.input = input, .size = sizeof(input) - 1};
	struct pit_packet packet = {0};
	const struct pit_wire wire = {.context = &s, .read = read_byte, .write = write_bytes, .packet = &packet};
	struct pit_record r;
	uint8_t byte;
	bool present;
	bool ok = !pit_receive(&wire, 3, &r) && !memcmp(r.bytes, "\x04\x10\x18", 3)
	    && !pit_read_packet(&wire) && s.written == 4 && pit_pending(&wire) == PIT_RAW
	    && !pit_read_raw(&wire, &byte) && byte == 5 && pit_pending(&wire) == PIT_TYPED
	    && !pit_receive(&wire, 1, &r) && r.bytes[0] == 6
	    && !pit_receive(&wire, 1, &r) && r.bytes[0] == 15
	    && !pit_receive(&wire, 2, &r) && !r.bytes[0] && !r.bytes[1]
	    && !pit_receive(&wire, 0, &r) && !r.size
	    && !pit_read_raw(&wire, &byte) && byte == 24
	    && !pit_read_raw(&wire, &byte) && byte == 5
	    && !pit_receive(&wire, 0, &r) && r.size == 4 && !memcmp(r.bytes, "abc", 4)
	    && !pit_record_follows(&wire, &present) && !present && s.pos == s.size - 4
	    && s.written == 6 && !memcmp(s.output, "\x06\x06\x16\x16\x06\x06", 6);

	/* A valid packet with a wrong game length gets an ACK, never a
	 * transport retry. This packet has an escaped CRC byte. */
	free(packet.data);
	packet = (struct pit_packet){0};
	static const uint8_t wrong[] = "\x18\x00\x02\x00\x06\x00\x10\x30\x98\x71\x3a\x04";
	s = (struct serial){.input = wrong, .size = sizeof(wrong) - 1};
	ok = ok && pit_receive(&wire, 1, &r) == IO_ERROR_PROTOCOL && !r.size && s.pos == s.size
	    && s.written == 2 && !memcmp(s.output, "\6\6", 2);
	/* The lost ACK for a packet can cost the door our key as well.
	 * Wait for a separate key ACK, then reannounce if it never arrives. */
	static const uint8_t repeat[] = "\x18\x00\x02\x00\x06\x00\x10\x30\x98\x71\x3a\x04\x06\x06";
	ok = ok && !pit_receive(&wire, 2, &r);
	s = (struct serial){.input = repeat, .size = sizeof(repeat) - 1,
	    .delay_at = sizeof(repeat) - 3, .delay_ms = 10001};
	ok = ok && !pit_key(&wire, 'Y', PIT_KEY_EVENTS) && s.written == 18
	    && !memcmp(s.output, "\5\x18\1\0Y\x56\x1e\4\6\6", 10)
	    && !memcmp(s.output, s.output + 10, 8);

	/* A stalled packet body is not a timeout on the key itself. */
	s = (struct serial){.input = repeat, .size = sizeof(repeat) - 1, .delay_at = 2, .delay_ms = 30001};
	ok = ok && pit_key(&wire, 'Y', PIT_KEY_EVENTS) == IO_ERROR_TIMED_OUT && s.written == 8;
	free(packet.data);

	/* Lose only START. The remaining bytes take 21 seconds, then the
	 * door retries after ten seconds plus 150 ms of link latency. */
	uint8_t lost_start[2 * (sizeof(wrong) - 1) - 1];
	size_t tail = sizeof(wrong) - 2;
	memcpy(lost_start, wrong + 1, tail);
	memcpy(lost_start + tail, wrong, sizeof(wrong) - 1);
	packet = (struct pit_packet){0};
	s = (struct serial){.input = lost_start, .size = sizeof(lost_start),
	    .delay_at = tail, .delay_ms = 10150, .byte_ms = 2100};
	ok = ok && !pit_receive(&wire, 2, &r) && r.size == 2 && !memcmp(r.bytes, "\6\0", 2)
	    && s.pos == s.size && s.written == 2 && !memcmp(s.output, "\6\6", 2);
	free(packet.data);
	return ok;
}

static uint32_t
hash_byte(uint32_t hash, uint8_t byte)
{
	return (hash ^ byte) * UINT32_C(16777619);
}

static bool
arena_image(void)
{
	struct pit_screen *s = calloc(1, sizeof(*s));
	if (!s)
		return false;
	s->menu    = 36;
	int status = pit_scene(s, pit_PIT_GLF, 64);
	if (!status)
		status = pit_scene(s, pit_PIT_GLF, 65);
	if (!status)
		status = pit_image(s, 1, 614, 50, pit_entry(pit_PITPCX_NDF, "OPEN06.PCC"), 0);
	pit_sprite(s, 300, 50, pit_PITICN_NDF, 67, 3);
	uint32_t hash = UINT32_C(2166136261);
	for (unsigned y = 0; y < 101; ++y)
		for (unsigned x = 0; x < PIT_WIDTH; ++x)
			hash = hash_byte(hash, s->pixels[1][y][x]);
	free(s);
	/* Original PTERM arena-wall-06-pterm.png, one of each doubled
	 * scanline through logical row 100, converted to EGA indices. */
	return !status && hash == UINT32_C(0xc54cdf1c);
}

static bool
option_hits(void)
{
	struct pit_screen *s = calloc(1, sizeof(*s));
	if (!s)
		return false;
	bool ok = !pit_scene(s, pit_PIT_GLF, 94) && pit_mouse_key(s, 322, 154) == 'Q'
	          && pit_mouse_key(s, 0, 0) == '\r';
	pit_option_choices(s, false);
	ok = ok && pit_mouse_key(s, 65, 154) == 'Y' && pit_mouse_key(s, 572, 164) == 'N'
	     && !pit_mouse_key(s, 316, 160) && !pit_mouse_key(s, 0, 0);
	pit_option_choices(s, true);
	ok = ok && pit_mouse_key(s, 229, 164) == 'E' && pit_mouse_key(s, 236, 154) == 'R'
	     && pit_mouse_key(s, 407, 154) == 'N' && !pit_mouse_key(s, 322, 165)
	     && !pit_scene(s, pit_PIT_GLF, 94) && pit_mouse_key(s, 572, 164) == 'Q';
	ok = ok && !pit_scene(s, pit_PIT_GLF, 9) && pit_mouse_key(s, 275, 42) == 'Y';
	pit_signup_menu_choices(s);
	ok = ok && !pit_mouse_key(s, 275, 42) && !pit_mouse_key(s, 275, 60)
	     && pit_mouse_key(s, 275, 61) == 'E' && pit_mouse_key(s, 378, 71) == 'E'
	     && !pit_mouse_key(s, 379, 61) && pit_mouse_key(s, 386, 61) == 'R'
	     && pit_mouse_key(s, 489, 71) == 'R' && !pit_mouse_key(s, 496, 71)
	     && pit_mouse_key(s, 497, 61) == 'N' && pit_mouse_key(s, 602, 71) == 'N'
	     && !pit_mouse_key(s, 603, 71) && !pit_mouse_key(s, 602, 72);
	free(s);
	return ok;
}

static int
glf_display(void *context, const struct pit_screen *s)
{
	unsigned *count = context;
	static const unsigned pages[] = {2, 1, 2};
	static const uint8_t colours[] = {4, 9, 7};
	if (*count >= 3 || s->visible != pages[*count] || s->pixels[s->visible][0][0] != colours[*count])
		return IO_ERROR_PROTOCOL;
	++*count;
	return 0;
}

static bool
glf_flips(void)
{
	/* One scene plus its end offset. Drawing into page 2 a second time
	 * distinguishes presenting each opcode from presenting the final page. */
	static const uint8_t glf[] = {
	    2, 0, 6, 0, 14, 0, 0, 0, 0, 0, 29, 0, 0, 0,
	    5, 2, 4, 7, 2, 5, 1, 9, 7, 1, 5, 2, 7, 7, 2
	};
	struct pit_screen *s = calloc(1, sizeof(*s));
	if (!s)
		return false;
	unsigned count = 0;
	s->display_context = &count;
	s->display = glf_display;
	bool ok = !pit_scene(s, (struct pit_data){glf, sizeof(glf)}, 0) && count == 3;
	free(s);
	return ok;
}

static bool
voices(void)
{
	uint32_t hash = UINT32_C(2166136261);
	for (unsigned id = 0; id < 66; ++id) {
		size_t   count;
		unsigned rate;
		int16_t *pcm = pit_decode_voice(id, &count, &rate);
		if (!pcm)
			return false;
		uint32_t header[] = {rate, (uint32_t)count};
		for (unsigned i = 0; i < 2; ++i)
			for (unsigned shift = 0; shift < 32; shift += 8)
				hash = hash_byte(hash, (uint8_t)(header[i] >> shift));
		for (size_t i = 0; i < count; ++i) {
			hash = hash_byte(hash, (uint8_t)pcm[i]);
			hash = hash_byte(hash, (uint8_t)((uint16_t)pcm[i] >> 8));
		}
		free(pcm);
	}
	/* FNV-1a over all original PITVOC entries in archive order using the
	 * DOSBox-X scaleMap_ADPCM4 and adjustMap_ADPCM4 tables. Include the
	 * little-endian rate and frame count, then the reference sample and
	 * decoded mono samples at 128 PCM units per unsigned 8-bit step. */
	if (hash != UINT32_C(0x0fe95f34)) {
		fprintf(stderr, "PIT voice digest %08x\n", (unsigned)hash);
		return false;
	}
	return true;
}

int
main(void)
{
	return wire_test() && packet_test() && arena_image() && option_hits() && glf_flips() && voices() ? EXIT_SUCCESS : EXIT_FAILURE;
}
