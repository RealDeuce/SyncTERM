/* Deterministic short writes, including a control reply during a data frame. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include "connection_websocket.h"

#define CHECK(expression)                                                                \
	do {                                                                             \
		if (!(expression)) {                                                     \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
			return 1;                                                        \
		}                                                                        \
	} while (0)

struct test_stream {
	struct st_connection_stream stream;
	char                        request[1024];
	size_t                      request_size;
	uint8_t                     received[512], sent[512];
	size_t                      receive_size, receive_position, sent_size;
	size_t                      write_calls;
	bool                        upgraded, shutdown;
};

static bool
reply(struct test_stream *fixture)
{
	static const char header[] = "Sec-WebSocket-Key: ";
	const char       *key      = strstr(fixture->request, header);
	char              accepted[29];
	if (key == NULL || !st_websocket_accept_key(accepted, key + sizeof(header) - 1))
		return false;
	int length = snprintf((char *)fixture->received, sizeof(fixture->received),
	    "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
	    "Upgrade: websocket\r\nSec-WebSocket-Accept: %s\r\n\r\n",
	    accepted);
	if (length < 0 || (size_t)length >= sizeof(fixture->received))
		return false;
	fixture->receive_size = (size_t)length;
	fixture->upgraded     = true;
	return true;
}

ssize_t
st_connection_stream_read(struct st_connection_stream *stream, void *data, size_t size, int64_t timeout)
{
	struct test_stream *fixture = (struct test_stream *)stream;
	(void)timeout;
	if (!fixture->upgraded && !reply(fixture))
		return IO_ERROR_PROTOCOL;
	size_t available = fixture->receive_size - fixture->receive_position;
	if (available == 0)
		return IO_ERROR_WOULD_BLOCK;
	if (available > size)
		available = size;
	memcpy(data, fixture->received + fixture->receive_position, available);
	fixture->receive_position += available;
	return (ssize_t)available;
}

ssize_t
st_connection_stream_write(struct st_connection_stream *stream, const void *data, size_t size, int64_t timeout)
{
	struct test_stream *fixture = (struct test_stream *)stream;
	(void)timeout;
	if (++fixture->write_calls % 2 == 0)
		return IO_ERROR_WOULD_BLOCK;
	size_t count = size < 3 ? size : 3;

	if (!fixture->upgraded) {
		if (count >= sizeof(fixture->request) - fixture->request_size)
			return IO_ERROR_MESSAGE_TOO_LARGE;
		memcpy(fixture->request + fixture->request_size, data, count);
		fixture->request_size += count;
	}
	else {
		if (count > sizeof(fixture->sent) - fixture->sent_size)
			return IO_ERROR_MESSAGE_TOO_LARGE;
		memcpy(fixture->sent + fixture->sent_size, data, count);
		fixture->sent_size += count;
	}
	return (ssize_t)count;
}

int
st_connection_stream_flush(struct st_connection_stream *stream, const struct st_deadline *deadline)
{
	(void)stream;
	(void)deadline;
	return 0;
}

void
st_connection_stream_interrupt(struct st_connection_stream *stream)
{
	struct test_stream *fixture = (struct test_stream *)stream;
	fixture->shutdown           = true;
}

int
st_connection_fail(struct st_connection_error *error, int code, enum st_connection_setup_phase phase,
    const char *detail)
{
	(void)error;
	(void)phase;
	(void)detail;
	return code;
}

bool
st_connection_cancelled(const struct st_connection_hooks *hooks, enum st_connection_setup_phase phase)
{
	(void)hooks;
	(void)phase;
	return false;
}

static void
queue_frames(struct test_stream *fixture, const void *frames, size_t length)
{
	memcpy(fixture->received, frames, length);
	fixture->receive_size     = length;
	fixture->receive_position = 0;
}

static bool
frame_is(const struct test_stream *fixture, size_t offset, uint8_t opcode, const uint8_t *data, size_t length)
{
	const uint8_t *frame = fixture->sent + offset;
	if (offset + 6 + length > fixture->sent_size || frame[0] != (uint8_t)(0x80 | opcode)
	    || frame[1] != (uint8_t)(0x80 | length))
		return false;
	for (size_t i = 0; i < length; ++i) {
		if ((uint8_t)(frame[6 + i] ^ frame[2 + i % 4]) != data[i])
			return false;
	}
	return true;
}

static int
malformed_frame(const uint8_t *frame, size_t length, uint8_t code)
{
	struct test_stream   fixture = {0};
	struct st_profile    profile;
	struct st_websocket *ws;
	uint8_t              data;
	uint8_t              close[] = {3, code};

	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_TELNET_WS;
	strcpy(profile.address, "localhost");
	CHECK(st_websocket_open(&ws, &fixture.stream, &profile, NULL, NULL) == 0);
	queue_frames(&fixture, frame, length);
	CHECK(st_websocket_read(ws, &data, 1, 100) == IO_ERROR_PROTOCOL);
	CHECK(frame_is(&fixture, 0, 8, close, sizeof(close)));
	st_websocket_destroy(ws);
	st_profile_dispose(&profile);
	return 0;
}

int
main(void)
{
	struct test_stream   fixture = {0};
	struct st_profile    profile;
	struct st_websocket *ws;
	char                 accepted[29];
	static const uint8_t send[]    = {'a', 255, 0, 254, 'b'};
	static const uint8_t receive[] = {0x89, 3, 'o', 0, 'k', 0x82, 1, 255};
	static const uint8_t close[]   = {0x03, 0xe8};
	uint8_t              data;

	CHECK(st_websocket_accept_key(accepted, "dGhlIHNhbXBsZSBub25jZQ=="));
	CHECK(strcmp(accepted, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0);

	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_TELNET_WS;
	profile.port            = 80;
	strcpy(profile.address, "::1");
	strcpy(profile.websocket_target, "/path?k=one&k=%2F");
	CHECK(st_websocket_open(&ws, &fixture.stream, &profile, NULL, NULL) == 0);
	CHECK(strncmp(fixture.request, "GET /path?k=one&k=%2F HTTP/1.1\r\nHost: [::1]\r\n",
		  strlen("GET /path?k=one&k=%2F HTTP/1.1\r\nHost: [::1]\r\n"))
	      == 0);
	fixture.write_calls = 0;
	CHECK(st_websocket_write(ws, send, sizeof(send), 100) == IO_ERROR_WOULD_BLOCK);
	CHECK(fixture.sent_size == 3);
	queue_frames(&fixture, receive, sizeof(receive));
	CHECK(st_websocket_read(ws, &data, 1, 100) == 1 && data == 255);
	CHECK(st_websocket_write(ws, send, sizeof(send), 100) == (ssize_t)sizeof(send));
	CHECK(fixture.sent_size == 6 + sizeof(send) + 9);
	CHECK(frame_is(&fixture, 0, 2, send, sizeof(send)));
	CHECK(frame_is(&fixture, 6 + sizeof(send), 10, receive + 2, 3));

	fixture.write_calls = 0;
	st_websocket_interrupt(ws);
	CHECK(fixture.shutdown);
	CHECK(frame_is(&fixture, 6 + sizeof(send) + 9, 8, close, sizeof(close)));
	st_websocket_destroy(ws);
	st_profile_dispose(&profile);

	static const uint8_t text[]         = {0x81, 1, 't'};
	static const uint8_t masked[]       = {0x82, 0x80};
	static const uint8_t continuation[] = {0x80, 0};
	static const uint8_t bad_utf8[]     = {0x88, 3, 3, 0xe8, 0xff};
	CHECK(malformed_frame(text, sizeof(text), 0xeb) == 0);
	CHECK(malformed_frame(masked, sizeof(masked), 0xea) == 0);
	CHECK(malformed_frame(continuation, sizeof(continuation), 0xea) == 0);
	CHECK(malformed_frame(bad_utf8, sizeof(bad_utf8), 0xef) == 0);
	return 0;
}
