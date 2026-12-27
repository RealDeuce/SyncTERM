/* WebSocket binary messages as a Telnet byte stream. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "connection_websocket.h"
#include "st_base64.h"
#include "st_connection_config.h"
#include "st_crypto.h"
#include "st_digest.h"
#include "st_http.h"
#include "st_time.h"
#include "st_utf8.h"
#include "string_util.h"
#if !ST_CONNECTION_HAVE_TLS
 #include "connection_websocket_sha1.h"
 #if ST_CONNECTION_HAVE_BCRYPT_RANDOM
  #include <windows.h>
  #include <bcrypt.h>
 #else
  #include <fcntl.h>
  #include <unistd.h>
 #endif
#endif

enum ws_opcode {
	WS_CONTINUATION = 0,
	WS_TEXT         = 1,
	WS_BINARY       = 2,
	WS_CLOSE        = 8,
	WS_PING         = 9,
	WS_PONG         = 10,
};

enum {
	WS_CONTROL_MAX       = 125,
	WS_SEND_CHUNK        = 4096,
	WS_FRAME_HEADER_MAX  = 10,
	WS_CLIENT_HEADER_MAX = 8,
	WS_MAX_MESSAGE       = 64 * 1024 * 1024,
	WS_UPGRADE_TIMEOUT   = 15000,
	WS_CONTROL_TIMEOUT   = 1000,
};

struct st_websocket {
	struct st_connection_stream *stream;
	struct st_http_reader        reader;

	/* Receiver owns framing and message state after the upgrade. */
	uint64_t       remaining, message_bytes;
	uint8_t        header[WS_FRAME_HEADER_MAX], control[WS_CONTROL_MAX];
	size_t         header_used, control_used;
	enum ws_opcode opcode;
	bool           fragmented, in_frame;

	/* Both workers may send. Keep a partial data frame intact until sent. */
	st_mutex_t send_mutex;
	uint8_t    frame[WS_CLIENT_HEADER_MAX + WS_SEND_CHUNK];
	size_t     frame_size, frame_sent, frame_payload;
	bool       closing;
};

static bool
random_bytes(uint8_t *data, size_t length)
{
#if ST_CONNECTION_HAVE_TLS
	return st_crypto_random(data, length) == ST_CRYPTO_OK;
#elif ST_CONNECTION_HAVE_BCRYPT_RANDOM
	/* Callers request a 16-byte handshake nonce or a four-byte frame mask. */
	return length <= 16
	       && BCRYPT_SUCCESS(BCryptGenRandom(NULL, data, (ULONG)length, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#elif ST_CONNECTION_HAVE_GETENTROPY
	return getentropy(data, length) == 0;
#else
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return false;
	ssize_t count = read(fd, data, length);
	(void)close(fd);
	return count >= 0 && (size_t)count == length;
#endif
}

bool
st_websocket_accept_key(char result[29], const char key[25])
{
	static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
	char              input[24 + sizeof(guid) - 1];
	uint8_t           digest[20];

	memcpy(input, key, 24);
	memcpy(input + 24, guid, sizeof(guid) - 1);
#if ST_CONNECTION_HAVE_TLS
	if (st_digest(ST_DIGEST_SHA1, input, sizeof(input), digest, sizeof(digest)) != ST_CRYPTO_OK)
		return false;
#else
	st_websocket_sha1(input, digest);
#endif
	return st_base64_encode(result, 29, digest, sizeof(digest));
}

struct upgrade {
	struct st_connection_stream *stream;
	struct st_deadline           deadline;
	char                         accept[29];
	bool                         connection, upgrade, accepted, subprotocol;
};

static int
upgrade_budget(struct upgrade *state, int64_t *timeout)
{
	if (st_connection_cancelled(&state->stream->hooks, ST_CONNECTION_SETUP_NEGOTIATING))
		return IO_ERROR_CANCELLED;
	int status = st_deadline_remaining_ms(&state->deadline, timeout);
	return status != 0 ? status : *timeout == 0 ? IO_ERROR_TIMED_OUT : 0;
}

static int
receive_upgrade(void *context, void *data, size_t size, size_t *received)
{
	struct upgrade *state = context;

	for (;;) {
		int64_t timeout;
		int     status = upgrade_budget(state, &timeout);
		if (status != 0)
			return status;
		ssize_t n = st_connection_stream_read(state->stream, data, size, timeout);
		if (n == IO_ERROR_WOULD_BLOCK || n == IO_ERROR_TIMED_OUT)
			continue;
		if (n < 0)
			return (int)n;
		*received = (size_t)n;
		return 0;
	}
}

static int
send_upgrade(struct upgrade *state, const char *request)
{
	size_t size = strlen(request);
	for (size_t sent = 0; sent < size;) {
		int64_t timeout;
		int     status = upgrade_budget(state, &timeout);
		if (status != 0)
			return status;
		ssize_t n = st_connection_stream_write(state->stream, request + sent, size - sent, timeout);
		if (n == IO_ERROR_WOULD_BLOCK || n == IO_ERROR_TIMED_OUT)
			continue;
		if (n <= 0)
			return n == 0 ? IO_ERROR_CONNECTION_RESET : (int)n;
		sent += (size_t)n;
	}
	return 0;
}

static bool
contains_token(const char *value, const char *token)
{
	size_t length = strlen(token);
	while (*value != '\0') {
		const char *end  = value + strcspn(value, ",");
		const char *last = end;
		while (value < last && (*value == ' ' || *value == '\t'))
			value++;
		while (last > value && (last[-1] == ' ' || last[-1] == '\t'))
			last--;
		if ((size_t)(last - value) == length && ascii_case_ncompare(value, token, length) == 0)
			return true;
		value = *end == ',' ? end + 1 : end;
	}
	return false;
}

static int
upgrade_header(void *context, const char *name, char *value)
{
	struct upgrade *state = context;

	if (ascii_case_compare(name, "Connection") == 0)
		state->connection |= contains_token(value, "Upgrade");
	else if (ascii_case_compare(name, "Upgrade") == 0) {
		if (state->upgrade || ascii_case_compare(value, "websocket") != 0)
			return IO_ERROR_PROTOCOL;
		state->upgrade = true;
	}
	else if (ascii_case_compare(name, "Sec-WebSocket-Accept") == 0) {
		if (state->accepted || strcmp(value, state->accept) != 0)
			return IO_ERROR_PROTOCOL;
		state->accepted = true;
	}
	else if (ascii_case_compare(name, "Sec-WebSocket-Protocol") == 0) {
		if (state->subprotocol || strcmp(value, "telnet") != 0)
			return IO_ERROR_PROTOCOL;
		state->subprotocol = true;
	}
	else if (ascii_case_compare(name, "Sec-WebSocket-Extensions") == 0)
		return IO_ERROR_PROTOCOL;
	return 0;
}

static int
upgrade_websocket(struct st_websocket *ws, const struct st_profile *profile, int *response,
    struct st_websocket_probe *probe)
{
	struct upgrade state = {.stream = ws->stream};
	uint8_t        nonce[16];
	char           key[25], target[sizeof(profile->websocket_target)];
	char          *host = NULL, *request = NULL;
	uint16_t default_port = st_connection_default_port(ws->stream->tls ? ST_CONNECTION_TELNET_WSS
	                                                                   : ST_CONNECTION_TELNET_WS);
	int      status;

	if (!st_http_copy_websocket_target(target, sizeof(target), profile->websocket_target))
		return IO_ERROR_INVALID_FORMAT;
	status = st_http_host_header(&host, profile->address, profile->port == 0 ? default_port : profile->port,
	    default_port);
	if (status != 0)
		return status;
	if (!random_bytes(nonce, sizeof(nonce)) || !st_base64_encode(key, sizeof(key), nonce, sizeof(nonce))
	    || !st_websocket_accept_key(state.accept, key)) {
		free(host);
		return IO_ERROR_IO;
	}
	const struct st_http_header headers[] = {
	    {"User-Agent",             "SyncTERM" },
	    {"Upgrade",                "websocket"},
	    {"Connection",             "Upgrade"  },
	    {"Sec-WebSocket-Version",  "13"       },
	    {"Sec-WebSocket-Key",      key        },
	    {"Sec-WebSocket-Protocol", "telnet"   },
	};
	status = st_http_make_get(&request, target[0] == '\0' ? "/" : target, host, headers,
	    sizeof(headers) / sizeof(headers[0]));
	free(host);
	if (status == 0)
		status = st_deadline_start(&state.deadline, probe ? 2500 : WS_UPGRADE_TIMEOUT);
	if (status == 0)
		status = send_upgrade(&state, request);
	free(request);
	if (status != 0)
		return status;
	ws->reader.receive = receive_upgrade;
	ws->reader.context = &state;
	status             = st_http_read_response(&ws->reader, true, response, upgrade_header, &state);
	ws->reader.receive = NULL;
	ws->reader.context = NULL;
	if (probe) {
		probe->response = *response;
		probe->telnet   = state.subprotocol;
	}
	if (status != 0)
		return status;
	return *response == 101 && state.connection && state.upgrade && state.accepted ? 0 : IO_ERROR_PROTOCOL;
}

int
st_websocket_open(struct st_websocket **result, struct st_connection_stream *stream,
    const struct st_profile *profile, struct st_websocket_probe *probe, struct st_connection_error *error)
{
	struct st_websocket *ws       = calloc(1, sizeof(*ws));
	int                  response = 0;

	if (ws == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&ws->send_mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(ws);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	ws->stream = stream;
	int status = upgrade_websocket(ws, profile, &response, probe);
	if (status != 0) {
		char detail[128] = "WebSocket upgrade failed";
		if (response != 0 && response != 101)
			(void)snprintf(detail, sizeof(detail), "WebSocket upgrade rejected (HTTP %d)", response);
		else if (status == IO_ERROR_CANCELLED)
			(void)snprintf(detail, sizeof(detail), "WebSocket upgrade cancelled");
		else if (status == IO_ERROR_TIMED_OUT)
			(void)snprintf(detail, sizeof(detail), "WebSocket upgrade timed out");
		st_websocket_destroy(ws);
		return st_connection_fail(error, status, ST_CONNECTION_SETUP_NEGOTIATING, detail);
	}
	*result = ws;
	return 0;
}

static size_t
make_frame(uint8_t *out, enum ws_opcode opcode, const void *data, size_t size)
{
	const uint8_t *bytes = data;
	uint8_t        mask[4];
	size_t         used = 0;

	if (!random_bytes(mask, sizeof(mask)))
		return 0;
	out[used++] = (uint8_t)(0x80 | opcode);
	if (size <= WS_CONTROL_MAX)
		out[used++] = (uint8_t)(0x80 | size);
	else {
		out[used++] = 0xfe;
		out[used++] = (uint8_t)(size >> 8);
		out[used++] = (uint8_t)size;
	}
	memcpy(out + used, mask, sizeof(mask));
	used += sizeof(mask);
	for (size_t i = 0; i < size; ++i)
		out[used + i] = bytes[i] ^ mask[i % sizeof(mask)];
	return used + size;
}

/* The caller holds send_mutex. A resumable result retains the frame offset. */
static int
write_frame(struct st_websocket *ws, const uint8_t *frame, size_t size, size_t *sent, int64_t timeout)
{
	if (*sent == size)
		return 0;
	ssize_t n = st_connection_stream_write(ws->stream, frame + *sent, size - *sent, timeout);
	if (n <= 0)
		return n == 0 ? IO_ERROR_CONNECTION_RESET : (int)n;
	*sent += (size_t)n;
	return *sent == size ? 0 : IO_ERROR_WOULD_BLOCK;
}

ssize_t
st_websocket_write(struct st_websocket *ws, const void *data, size_t size, int64_t timeout_ms)
{
	ssize_t status;
	(void)st_mutex_lock(&ws->send_mutex);
	if (ws->closing) {
		status = IO_ERROR_WOULD_BLOCK;
		goto out;
	}
	if (ws->frame_size == 0) {
		ws->frame_payload = size < WS_SEND_CHUNK ? size : WS_SEND_CHUNK;
		ws->frame_size    = make_frame(ws->frame, WS_BINARY, data, ws->frame_payload);
		ws->frame_sent    = 0;
		if (ws->frame_size == 0) {
			status = IO_ERROR_IO;
			goto out;
		}
	}
	status = write_frame(ws, ws->frame, ws->frame_size, &ws->frame_sent, timeout_ms);
	if (status == 0) {
		status         = (ssize_t)ws->frame_payload;
		ws->frame_size = 0;
	}
out:
	(void)st_mutex_unlock(&ws->send_mutex);
	return status;
}

static int
write_control_bytes(struct st_websocket *ws, const uint8_t *frame, size_t size, size_t *sent,
    const struct st_deadline *deadline)
{
	int status;
	do {
		int64_t timeout;
		status = st_deadline_remaining_ms(deadline, &timeout);
		if (status != 0 || timeout == 0)
			return status != 0 ? status : IO_ERROR_TIMED_OUT;
		status = write_frame(ws, frame, size, sent, timeout);
	} while (status == IO_ERROR_TIMED_OUT || status == IO_ERROR_WOULD_BLOCK);
	return status;
}

static int
send_control(struct st_websocket *ws, enum ws_opcode opcode, const void *data, size_t size)
{
	uint8_t            frame[6 + WS_CONTROL_MAX];
	struct st_deadline deadline;
	int                status = st_deadline_start(&deadline, WS_CONTROL_TIMEOUT);

	if (status != 0)
		return status;
	(void)st_mutex_lock(&ws->send_mutex);
	if (ws->closing) {
		(void)st_mutex_unlock(&ws->send_mutex);
		return 0;
	}
	if (opcode == WS_CLOSE)
		ws->closing = true;

	/* A partially transmitted data frame must finish before a control frame. */
	if (ws->frame_size != 0)
		status = write_control_bytes(ws, ws->frame, ws->frame_size, &ws->frame_sent, &deadline);
	if (status == 0) {
		size_t length = make_frame(frame, opcode, data, size);
		size_t sent   = 0;
		status = length == 0 ? IO_ERROR_IO : write_control_bytes(ws, frame, length, &sent, &deadline);
	}
	if (status == 0 && opcode == WS_CLOSE)
		status = st_connection_stream_flush(ws->stream, &deadline);
	if (status != 0)
		ws->closing = true;
	(void)st_mutex_unlock(&ws->send_mutex);
	return status;
}

static ssize_t
read_wire(struct st_websocket *ws, void *data, size_t size, const struct st_deadline *deadline)
{
	if (ws->reader.begin < ws->reader.end) {
		size_t available = ws->reader.end - ws->reader.begin;
		if (size > available)
			size = available;
		memcpy(data, ws->reader.buffer + ws->reader.begin, size);
		ws->reader.begin += size;
		return (ssize_t)size;
	}
	int64_t timeout;
	int     status = st_deadline_remaining_ms(deadline, &timeout);
	if (status != 0)
		return status;
	return st_connection_stream_read(ws->stream, data, size, timeout);
}

static int
fail_frame(struct st_websocket *ws, uint16_t code)
{
	uint8_t data[] = {(uint8_t)(code >> 8), (uint8_t)code};
	(void)send_control(ws, WS_CLOSE, data, sizeof(data));
	return IO_ERROR_PROTOCOL;
}

static int
read_header(struct st_websocket *ws, const struct st_deadline *deadline)
{
	while (ws->header_used < 2) {
		ssize_t n = read_wire(ws, ws->header + ws->header_used, 2 - ws->header_used, deadline);
		if (n <= 0)
			return n == 0 ? IO_ERROR_CONNECTION_RESET : (int)n;
		ws->header_used += (size_t)n;
	}
	uint8_t        first = ws->header[0], second = ws->header[1];
	size_t         code   = second & 0x7f;
	bool           final  = (first & 0x80) != 0;
	enum ws_opcode opcode = (enum ws_opcode)(first & 0x0f);

	if ((first & 0x70) != 0 || (second & 0x80) != 0)
		return fail_frame(ws, 1002);
	if (opcode == WS_CLOSE || opcode == WS_PING || opcode == WS_PONG) {
		if (!final || code > WS_CONTROL_MAX)
			return fail_frame(ws, 1002);
	}
	else if (opcode == WS_CONTINUATION || opcode == WS_BINARY || opcode == WS_TEXT) {
		if ((opcode == WS_CONTINUATION) != ws->fragmented)
			return fail_frame(ws, 1002);
		if (opcode == WS_TEXT)
			return fail_frame(ws, 1003);
	}
	else
		return fail_frame(ws, 1002);

	size_t length_bytes = code == 126 ? 2 : code == 127 ? 8 : 0;
	while (ws->header_used < 2 + length_bytes) {
		ssize_t n =
		    read_wire(ws, ws->header + ws->header_used, 2 + length_bytes - ws->header_used, deadline);
		if (n <= 0)
			return n == 0 ? IO_ERROR_CONNECTION_RESET : (int)n;
		ws->header_used += (size_t)n;
	}
	uint64_t length = length_bytes == 0 ? code : 0;
	for (size_t i = 0; i < length_bytes; ++i)
		length = (length << 8) | ws->header[2 + i];
	if ((code == 126 && length < 126) || (code == 127 && (length <= UINT16_MAX || length > INT64_MAX)))
		return fail_frame(ws, 1002);
	if (opcode == WS_BINARY || opcode == WS_CONTINUATION) {
		if (opcode == WS_BINARY)
			ws->message_bytes = 0;
		if (length > WS_MAX_MESSAGE - ws->message_bytes)
			return fail_frame(ws, 1009);
		ws->message_bytes += length;
		ws->fragmented = !final;
	}
	ws->opcode       = opcode;
	ws->remaining    = length;
	ws->control_used = 0;
	ws->header_used  = 0;
	ws->in_frame     = true;
	return 0;
}

static int
check_close(struct st_websocket *ws)
{
	if (ws->control_used == 1)
		return fail_frame(ws, 1002);
	if (ws->control_used >= 2) {
		unsigned code = (unsigned)ws->control[0] << 8 | ws->control[1];
		if (code < 1000 || code >= 5000 || (code >= 1016 && code < 3000) || code == 1004 || code == 1005
		    || code == 1006 || code == 1015)
			return fail_frame(ws, 1002);
		for (size_t i = 2; i < ws->control_used;) {
			size_t   consumed;
			uint32_t scalar;
			if (st_utf8_decode_one(&scalar, &consumed, ws->control + i, ws->control_used - i) != 0)
				return fail_frame(ws, 1007);
			i += consumed;
		}
	}
	return send_control(ws, WS_CLOSE, ws->control, ws->control_used);
}

ssize_t
st_websocket_read(struct st_websocket *ws, void *data, size_t size, int64_t timeout_ms)
{
	struct st_deadline deadline;
	int                status = st_deadline_start(&deadline, timeout_ms);
	if (status != 0)
		return status;
	/* Limit work per call even when the peer streams empty messages or pongs. */
	for (unsigned frames = 0; frames < 32; ++frames) {
		if (!ws->in_frame) {
			status = read_header(ws, &deadline);
			if (status != 0)
				return status;
		}
		if (ws->opcode == WS_BINARY || ws->opcode == WS_CONTINUATION) {
			if (ws->remaining != 0) {
				size_t  amount = ws->remaining < size ? (size_t)ws->remaining : size;
				ssize_t n      = read_wire(ws, data, amount, &deadline);
				if (n <= 0)
					return n == 0 ? IO_ERROR_CONNECTION_RESET : n;
				ws->remaining -= (size_t)n;
				ws->in_frame = ws->remaining != 0;
				return n;
			}
		}
		else {
			while (ws->remaining != 0) {
				ssize_t n = read_wire(ws, ws->control + ws->control_used, (size_t)ws->remaining,
				    &deadline);
				if (n <= 0)
					return n == 0 ? IO_ERROR_CONNECTION_RESET : n;
				ws->remaining -= (size_t)n;
				ws->control_used += (size_t)n;
			}
			if (ws->opcode == WS_CLOSE) {
				status = check_close(ws);
				return status == IO_ERROR_TIMED_OUT ? IO_ERROR_CONNECTION_RESET : status;
			}
			if (ws->opcode == WS_PING) {
				status = send_control(ws, WS_PONG, ws->control, ws->control_used);
				if (status != 0)
					return status == IO_ERROR_TIMED_OUT ? IO_ERROR_CONNECTION_RESET : status;
			}
		}
		ws->in_frame = false;
	}
	return IO_ERROR_WOULD_BLOCK;
}

void
st_websocket_interrupt(struct st_websocket *ws)
{
	/* Local disconnect must wake the workers even if they are blocked on I/O. */
	if (st_mutex_trylock(&ws->send_mutex) == ST_THREAD_SUCCESS) {
		if (!ws->closing && (ws->frame_size == 0 || ws->frame_sent == ws->frame_size)) {
			uint8_t            frame[8], normal[] = {0x03, 0xe8};
			size_t             length = make_frame(frame, WS_CLOSE, normal, sizeof(normal)), sent = 0;
			struct st_deadline deadline;
			ws->closing = true;
			if (length != 0 && st_deadline_start(&deadline, 100) == 0
			    && write_control_bytes(ws, frame, length, &sent, &deadline) == 0)
				(void)st_connection_stream_flush(ws->stream, &deadline);
		}
		(void)st_mutex_unlock(&ws->send_mutex);
	}
	st_connection_stream_interrupt(ws->stream);
}

void
st_websocket_destroy(struct st_websocket *ws)
{
	if (ws != NULL) {
		st_mutex_destroy(&ws->send_mutex);
		free(ws);
	}
}
