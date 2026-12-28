/* Incremental Telnet framing shared by TCP and TLS sessions.
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "connection_stream.h"
#include "connection_websocket.h"
#include "st_codepage.h"
#include "st_connection_config.h"
#include "st_http.h"
#include "st_time.h"
#include "st_utf8.h"

enum {
	TN_SE   = 240,
	TN_SB   = 250,
	TN_WILL = 251,
	TN_WONT = 252,
	TN_DO   = 253,
	TN_DONT = 254,
	TN_IAC  = 255
};

enum {
	TN_BINARY      = 0,
	TN_ECHO        = 1,
	TN_SGA         = 3,
	TN_STATUS      = 5,
	TN_TYPE        = 24,
	TN_NAWS        = 31,
	TN_NEW_ENVIRON = 39
};

/* Allow an SSH identification line after introductory text. Telnet
 * options, escaped IAC and subnegotiation may span multiple reads. */
struct greeting {
	uint8_t line[255];
	size_t  length;

	enum {
		PROBE_TEXT,
		PROBE_COMMAND,
		PROBE_OPTION,
		PROBE_SUB,
		PROBE_SUB_IAC
	} state;

	uint8_t                 verb, local, remote;
	bool                    sent_will, sent_do;
	enum st_connection_type type;
};

static void
greeting_byte(struct greeting *g, uint8_t byte)
{
	switch (g->state) {
		case PROBE_TEXT:
			if (byte == TN_IAC) {
				g->state  = PROBE_COMMAND;
				g->length = sizeof(g->line);
				break;
			}
			if (g->type == ST_CONNECTION_TELNET)
				break;
			if (byte == '\n') {
				if (g->length && g->line[g->length - 1] == '\r')
					--g->length;
				if (g->length < sizeof(g->line)
				    && ((g->length > 8 && !memcmp(g->line, "SSH-2.0-", 8) && g->line[8] > ' ')
					|| (g->length > 9 && !memcmp(g->line, "SSH-1.99-", 9)
					    && g->line[9] > ' ')))
					g->type = ST_CONNECTION_SSH;
				g->length = 0;
			}
			else if (g->length < sizeof(g->line))
				g->line[g->length++] = byte;
			break;
		case PROBE_COMMAND:
			g->verb = byte;
			if (byte == TN_SB)
				g->state = PROBE_SUB;
			else if (byte >= TN_WILL && byte <= TN_DONT)
				g->state = PROBE_OPTION;
			else
				g->state = PROBE_TEXT;
			break;
		case PROBE_OPTION:
			/* A raw echo of our lone WILL is not evidence of Telnet.
			 * DO or DONT, or any other negotiation, is conclusive. */
			g->state = PROBE_TEXT;
			if (g->type == ST_CONNECTION_RAW && g->sent_will && g->verb == TN_WILL
			    && byte == TN_BINARY)
				break;
			g->type = ST_CONNECTION_TELNET;
			if (byte == TN_BINARY) {
				if (g->verb == TN_DO || g->verb == TN_DONT)
					g->local = g->verb;
				else
					g->remote = g->verb;
			}
			break;
		case PROBE_SUB:
			if (byte == TN_IAC)
				g->state = PROBE_SUB_IAC;
			break;
		case PROBE_SUB_IAC:
			if (byte == TN_SE)
				g->type = ST_CONNECTION_TELNET;
			g->state = byte == TN_SE ? PROBE_TEXT : PROBE_SUB;
			break;
	}
}

static int
probe_send(struct st_connection_stream *stream, struct st_websocket *ws, const uint8_t *data, size_t size)
{
	struct st_deadline deadline;
	int                status = st_deadline_start(&deadline, 2000);
	while (!status) {
		int64_t remaining;
		status = st_deadline_remaining_ms(&deadline, &remaining);
		if (status || !remaining)
			return status ? status : IO_ERROR_TIMED_OUT;
		if (st_connection_cancelled(&stream->hooks, ST_CONNECTION_SETUP_DISCOVERING))
			return IO_ERROR_CANCELLED;
		ssize_t n = ws ? st_websocket_write(ws, data, size, remaining < 100 ? remaining : 100)
		               : st_connection_stream_write(stream, data, size, remaining);
		if (n == IO_ERROR_WOULD_BLOCK || n == IO_ERROR_TIMED_OUT)
			continue;
		if (n <= 0)
			return n < 0 ? (int)n : IO_ERROR_IO;
		data += n;
		size -= (size_t)n;
		if (!size)
			return 0;
	}
	return status;
}

/* Leave a quiet stream untouched when TLS or an HTTP upgrade will follow.
 * Otherwise run the same BINARY exchange inside each transport. */
static int
probe_greeting(struct st_connection_stream *stream, struct st_websocket *ws, const struct st_profile *profile,
    bool defer, bool telnet_protocol, struct st_connection_detection *result)
{
	struct greeting    greeting = {.type = ST_CONNECTION_RAW};
	struct st_deadline deadline;
	bool               received = false;
	int                status = st_deadline_start(&deadline, ws || stream->tls ? 600 : 1500);
	while (!status) {
		if (st_connection_cancelled(&stream->hooks, ST_CONNECTION_SETUP_DISCOVERING))
			return IO_ERROR_CANCELLED;
		int64_t remaining;
		status = st_deadline_remaining_ms(&deadline, &remaining);
		if (status)
			return status;
		if (!remaining) {
			if (greeting.sent_will || (defer && !received))
				break;
			/* A raw echo of this single request is not a Telnet reply. */
			const uint8_t will[] = {TN_IAC, TN_WILL, TN_BINARY};
			status = probe_send(stream, ws, will, sizeof(will));
			if (!status)
				status = st_deadline_start(&deadline, 2000);
			greeting.sent_will = true;
			continue;
		}
		/* Preserve a split SSH version line and any binary handshake
		 * bytes coalesced with it for the SSH transport. */
		uint8_t buffer[sizeof(greeting.line) + 4096];
		size_t  prefix = greeting.length;
		memcpy(buffer, greeting.line, prefix);
		ssize_t n = ws ? st_websocket_read(ws, buffer + prefix, sizeof(buffer) - prefix,
		                     remaining < 100 ? remaining : 100)
		               : st_connection_stream_read(stream, buffer + prefix, sizeof(buffer) - prefix, remaining);
		if (n == IO_ERROR_WOULD_BLOCK || n == IO_ERROR_TIMED_OUT)
			continue;
		if (n <= 0) {
			if (greeting.sent_will && (n == 0 || n == IO_ERROR_CONNECTION_RESET))
				break;
			return n < 0 ? (int)n : IO_ERROR_CONNECTION_RESET;
		}
		size_t end = prefix + (size_t)n, line_start = 0;
		/* Some HTTP servers answer the first binary request with 400. */
		if (!ws && greeting.sent_will && end >= 5 && !memcmp(buffer, "HTTP/", 5))
			return 0;
		received = true;
		for (size_t i = prefix; i < end; ++i) {
			greeting_byte(&greeting, buffer[i]);
			if (greeting.type == ST_CONNECTION_SSH) {
				if (ws || stream->tls)
					return IO_ERROR_NOT_SUPPORTED;
				result->type = ST_CONNECTION_SSH;
				int cipher = st_connection_detect_ssh_cipher(stream, profile, buffer + line_start,
				    end - line_start, result);
				return cipher == IO_ERROR_CANCELLED ? cipher : 0;
			}
			if (buffer[i] == '\n')
				line_start = i + 1;
		}
		if (greeting.type == ST_CONNECTION_TELNET && !greeting.sent_do) {
			static const uint8_t binary[] = {TN_IAC, TN_WILL, TN_BINARY, TN_IAC, TN_DO, TN_BINARY};
			size_t               offset   = greeting.sent_will ? 3 : 0;
			status = probe_send(stream, ws, binary + offset, sizeof(binary) - offset);
			if (!status)
				status = st_deadline_start(&deadline, 2000);
			greeting.sent_will = greeting.sent_do = true;
		}
		if (greeting.local && greeting.remote)
			break;
	}
	if (status)
		return status;
	if (greeting.type == ST_CONNECTION_TELNET || telnet_protocol) {
		result->type = ws ? (stream->tls ? ST_CONNECTION_TELNET_WSS : ST_CONNECTION_TELNET_WS)
		                  : (stream->tls ? ST_CONNECTION_TELNET_TLS : ST_CONNECTION_TELNET);
		result->force_binary = greeting.local != TN_DO || greeting.remote != TN_WILL;
	}
	else if (received && !ws) {
		if (stream->tls)
			return IO_ERROR_NOT_SUPPORTED;
		result->type = ST_CONNECTION_RAW;
	}
	return 0;
}

static int
probe_tls(struct st_connection_stream *stream, const struct st_profile *profile)
{
	/* Verify the server using the entry's trust policy. A protocol check
	 * never supplies a client certificate, PSK, or the global identity. */
	struct st_tls_client_options tls = {
	    .server_name = profile->address,
	    .server_auth = profile->tls_trust_web_pki ? ST_TLS_SERVER_AUTH_WEB_PKI
	                   : profile->tls_trusted_certificate && *profile->tls_trusted_certificate
	                       ? ST_TLS_SERVER_AUTH_CERTIFICATE : ST_TLS_SERVER_AUTH_UNTRUSTED,
	    .trusted_certificate_file = profile->tls_trusted_certificate,
	    .handshake_timeout_ms = 2500,
	};
	return st_connection_stream_start_tls(stream, profile, &tls, NULL);
}

static int
probe_websocket(struct st_connection_stream *stream, const struct st_profile *profile,
    struct st_connection_detection *result, struct st_connection_error *error)
{
	struct st_websocket       *ws = NULL;
	struct st_websocket_probe  upgrade = {0};
	int status = st_websocket_open(&ws, stream, profile, &upgrade, NULL);
	if (status) {
		if (status == IO_ERROR_CANCELLED || status == IO_ERROR_OUT_OF_MEMORY
		    || status == IO_ERROR_INVALID_FORMAT)
			return status;
		/* A real HTTP response without a valid upgrade isn't Raw TCP. */
		if (upgrade.response)
			return st_connection_fail(error, IO_ERROR_PROTOCOL, ST_CONNECTION_SETUP_NEGOTIATING,
			    "WebSocket upgrade rejected. Check the path and query.");
		return 0;
	}
	status = probe_greeting(stream, ws, profile, false, upgrade.telnet, result);
	st_websocket_destroy(ws);
	if (!status && result->type == ST_CONNECTION_UNKNOWN)
		return st_connection_fail(error, IO_ERROR_NOT_SUPPORTED, ST_CONNECTION_SETUP_NEGOTIATING,
		    "WebSocket connected but the server did not negotiate Telnet.");
	return status;
}

int
st_connection_detect(const struct st_profile *profile, const struct st_connection_hooks *hooks,
    struct st_connection_detection *detection, struct st_connection_error *error)
{
	if (!profile || !profile->address[0] || !profile->port || !detection)
		return IO_ERROR_INVALID_ARGUMENT;
	struct st_connection_detection result = {0};
	/* Hints choose which client speaks first. Only a successful exchange
	 * identifies a service. Never reuse a stream after an incompatible probe. */
	enum st_connection_type order[] = {ST_CONNECTION_TELNET, ST_CONNECTION_TELNET_WSS,
	    ST_CONNECTION_TELNET_TLS, ST_CONNECTION_TELNET_WS};
	enum st_connection_type hint = (enum st_connection_type)profile->connection_type;
	if (hint != ST_CONNECTION_TELNET_WS && hint != ST_CONNECTION_TELNET_WSS && hint != ST_CONNECTION_TELNET_TLS) {
		if (profile->port == 443 || profile->port == 8443)
			hint = ST_CONNECTION_TELNET_WSS;
		else if (profile->port == 992)
			hint = ST_CONNECTION_TELNET_TLS;
		else if (profile->port == 80 || profile->port == 8080)
			hint = ST_CONNECTION_TELNET_WS;
	}
	for (size_t i = 1; i < sizeof(order) / sizeof(*order); ++i) {
		if (order[i] == hint) {
			memmove(order + 1, order, i * sizeof(*order));
			order[0] = hint;
			break;
		}
	}
	bool secure = false, tls_failed = !ST_CONNECTION_HAVE_TLS;
	for (size_t i = 0; i < sizeof(order) / sizeof(*order); ++i) {
		bool tls = order[i] == ST_CONNECTION_TELNET_TLS || order[i] == ST_CONNECTION_TELNET_WSS;
		bool ws  = order[i] == ST_CONNECTION_TELNET_WS || order[i] == ST_CONNECTION_TELNET_WSS;
		/* Never send a secure WebSocket target over a cleartext connection. */
		if (order[i] == ST_CONNECTION_TELNET_WS && profile->connection_type == ST_CONNECTION_TELNET_WSS
		    && profile->websocket_target[0])
			continue;
		if ((tls && tls_failed) || (!tls && secure))
			continue;
		struct st_connection_stream stream;
		int status = st_connection_stream_open(&stream, profile, false, NULL, hooks, error);
		if (status)
			return status;
		if (i == 0 || (!tls && !ws))
			status = probe_greeting(&stream, NULL, profile, tls || ws, false, &result);
		if (!status && result.type == ST_CONNECTION_UNKNOWN && tls) {
			status = probe_tls(&stream, profile);
			if (!status) {
				secure = true;
				status = probe_greeting(&stream, NULL, profile, ws, false, &result);
			}
			else if (status == IO_ERROR_PERMISSION_DENIED || stream.tls_peer_certificate) {
				/* Providers differ in the error code for an untrusted
				 * chain. Never retry in cleartext after seeing one. */
				status = st_connection_fail(error, IO_ERROR_PERMISSION_DENIED,
				    ST_CONNECTION_SETUP_NEGOTIATING, "TLS verification failed. Check the entry's TLS settings.");
			}
			else if (!secure && (status == IO_ERROR_PROTOCOL || status == IO_ERROR_TIMED_OUT
			                    || status == IO_ERROR_CONNECTION_RESET || status == IO_ERROR_NOT_CONNECTED
			                    || status == IO_ERROR_IO)) {
				tls_failed = true;
				st_connection_stream_close(&stream);
				continue;
			}
		}
		if (!status && result.type == ST_CONNECTION_UNKNOWN && ws)
			status = probe_websocket(&stream, profile, &result, error);
		st_connection_stream_close(&stream);
		if (status)
			return status;
		if (result.type != ST_CONNECTION_UNKNOWN)
			break;
	}
	if (result.type == ST_CONNECTION_UNKNOWN) {
		if (secure)
			return st_connection_fail(error, IO_ERROR_NOT_SUPPORTED, ST_CONNECTION_SETUP_NEGOTIATING,
			    "TLS connected but neither Telnet nor WebSocket was confirmed.");
		result.type = ST_CONNECTION_RAW;
	}
	*detection = result;
	return 0;
}

enum {
	TN_IS   = 0,
	TN_SEND = 1
};

enum {
	ENV_VAR     = 0,
	ENV_VALUE   = 1,
	ENV_ESC     = 2,
	ENV_USERVAR = 3
};

/* Leave room for framing and a doubled IAC at every position. */
#define TN_SUB_REPLY_MAX ((ST_CONNECTION_ATOMIC_SEND_MAX - 4) / 2)

/* Ordered control tags. A report carries two option masks in one queue slot. */
enum {
	CONTROL_START = 1,
	CONTROL_ECHO,
	CONTROL_STATUS,
	CONTROL_REPORT = 0x80
};

static const uint8_t options[] = {TN_BINARY, TN_ECHO, TN_SGA, TN_STATUS, TN_TYPE, TN_NAWS, TN_NEW_ENVIRON};
_Static_assert(sizeof(options) <= 7, "local option mask must fit below CONTROL_REPORT");
_Static_assert(2 + 4 * sizeof(options) <= TN_SUB_REPLY_MAX, "STATUS must fit subnegotiation");
_Static_assert(2 + ST_PROFILE_TERMINAL_NAME_MAX <= TN_SUB_REPLY_MAX, "Terminal type must fit subnegotiation");

enum q_state {
	Q_NO,
	Q_YES,
	Q_WANTNO,
	Q_WANTYES
};

struct q_option {
	enum q_state state;
	bool         opposite;
	bool         assumed; /* Initial BINARY override until the peer speaks for this direction. */
};

static bool
enabled(const struct q_option *option)
{
	return option->assumed || option->state == Q_YES || option->state == Q_WANTNO;
}

struct telnet_transport {
	struct st_connection_stream stream;
	struct st_websocket        *websocket;
	st_connection_t            *connection;
	st_mutex_t                  mutex; /* options, geometry, and outgoing NVT CR state */
	struct q_option             local[256], remote[256];
	struct st_screen_geometry   geometry;
	char                        terminal[ST_PROFILE_TERMINAL_NAME_MAX + 1];
	char                        username[ST_PROFILE_USER_MAX + 1];
	const char                 *charset;
	uint8_t                     command, sub[256];
	size_t                      sub_size;

	enum {
		TN_DATA,
		TN_COMMAND,
		TN_OPTION,
		TN_SUB,
		TN_SUB_IAC
	} parser;

	bool want_peer_echo, defer_echo;
	bool sub_overflow, incoming_cr, outgoing_cr, deferred, no_binary;
	int  error;
};

static void
update_binary_mode(struct telnet_transport *t)
{
	atomic_store(&t->connection->binary_mode, enabled(&t->local[TN_BINARY]) && enabled(&t->remote[TN_BINARY]));
}

static void
log_command(struct telnet_transport *t, const char *direction, uint8_t cmd, uint8_t option)
{
	const char *name = option == TN_BINARY      ? "Binary Transmission"
	                   : option == TN_ECHO        ? "Echo"
	                   : option == TN_SGA         ? "Suppress Go Ahead"
	                   : option == TN_STATUS      ? "Status"
	                   : option == TN_TYPE        ? "Terminal Type"
	                   : option == TN_NAWS        ? "Negotiate About Window Size"
	                   : option == TN_NEW_ENVIRON ? "NEW-ENVIRON"
	                                              : NULL;
	char        unknown[32];
	if (name == NULL) {
		(void)snprintf(unknown, sizeof(unknown), "Unknown option %u", option);
		name = unknown;
	}
	st_connection_log(t->connection, ST_CONNECTION_LOG_INFO, "%s: %s %s", direction,
	    cmd == TN_WILL   ? "WILL"
	    : cmd == TN_WONT ? "WONT"
	    : cmd == TN_DO   ? "DO"
	                     : "DONT",
	    name);
}

static int
command(struct telnet_transport *t, uint8_t cmd, uint8_t option)
{
	const uint8_t packet[] = {TN_IAC, cmd, option};
	ssize_t       n        = st_connection_queue_output_atomic(t->connection, packet, 3, -1);
	if (n == 3)
		log_command(t, "TX", cmd, option);
	return n == 3 ? 0 : n < 0 ? (int)n : IO_ERROR_IO;
}

/* RFC 1143: each direction has its own negotiation state and one queued
 * opposite request. Requests do not become effective until acknowledged. */
static int
request(struct telnet_transport *t, bool local, uint8_t option, bool enable)
{
	struct q_option *q        = local ? &t->local[option] : &t->remote[option];
	uint8_t          positive = local ? TN_WILL : TN_DO;
	uint8_t          negative = local ? TN_WONT : TN_DONT;

	if (enable) {
		if (q->state == Q_NO) {
			q->state = Q_WANTYES;
			return command(t, positive, option);
		}
		if (q->state == Q_WANTNO)
			q->opposite = true;
		else if (q->state == Q_WANTYES)
			q->opposite = false;
	}
	else {
		q->assumed = false;
		if (q->state == Q_YES) {
			q->state = Q_WANTNO;
			return command(t, negative, option);
		}
		if (q->state == Q_WANTYES)
			q->opposite = true;
		else if (q->state == Q_WANTNO)
			q->opposite = false;
	}
	return 0;
}

static int
initial_state(struct telnet_transport *t)
{
	int status = request(t, true, TN_SGA, true);
	if (status == 0)
		status = request(t, false, TN_SGA, true);
	if (status == 0 && !t->no_binary)
		status = request(t, true, TN_BINARY, true);
	if (status == 0 && !t->no_binary)
		status = request(t, false, TN_BINARY, true);
	if (status == 0 && !t->defer_echo)
		status = request(t, false, TN_ECHO, t->want_peer_echo);
	t->deferred = false;
	return status;
}

static int
subnegotiation(struct telnet_transport *t, const uint8_t *bytes, size_t size)
{
	uint8_t packet[2 * TN_SUB_REPLY_MAX + 4];
	size_t  used = 0;
	ssize_t n;

	packet[used++] = TN_IAC;
	packet[used++] = TN_SB;
	for (size_t i = 0; i < size; ++i) {
		packet[used++] = bytes[i];
		if (bytes[i] == TN_IAC)
			packet[used++] = TN_IAC;
	}
	packet[used++] = TN_IAC;
	packet[used++] = TN_SE;
	n              = st_connection_queue_output_atomic(t->connection, packet, used, -1);
	return n == (ssize_t)used ? 0 : n < 0 ? (int)n : IO_ERROR_IO;
}

static int
window_size(struct telnet_transport *t)
{
	uint8_t bytes[] = {TN_NAWS, (uint8_t)(t->geometry.columns >> 8), (uint8_t)t->geometry.columns,
	    (uint8_t)(t->geometry.rows >> 8), (uint8_t)t->geometry.rows};
	if (!enabled(&t->local[TN_NAWS]))
		return 0;
	int status = subnegotiation(t, bytes, sizeof(bytes));
	if (status == 0)
		st_connection_log(t->connection, ST_CONNECTION_LOG_INFO, "TX: Window Size is %u x %u",
		    t->geometry.columns, t->geometry.rows);
	return status;
}

static int
negotiate(struct telnet_transport *t, uint8_t cmd, uint8_t option)
{
	bool             local    = cmd == TN_DO || cmd == TN_DONT;
	bool             positive = cmd == TN_DO || cmd == TN_WILL;
	struct q_option *q        = local ? &t->local[option] : &t->remote[option];
	bool supported   = memchr(options, option, sizeof(options)) != NULL
	                   && (local ? option != TN_ECHO : option != TN_NEW_ENVIRON);
	bool was_enabled = enabled(q);
	int  status      = 0;

	log_command(t, "RX", cmd, option);
	q->assumed = false;
	if (positive) {
		switch (q->state) {
			case Q_NO:
				if (supported)
					q->state = Q_YES;
				status = command(t,
				    local ? (supported ? TN_WILL : TN_WONT) : (supported ? TN_DO : TN_DONT),
				    option);
				break;
			case Q_YES:
				break;
			case Q_WANTNO:
				q->state    = q->opposite ? Q_YES : Q_NO;
				q->opposite = false;
				break;
			case Q_WANTYES:
				q->state = q->opposite ? Q_WANTNO : Q_YES;
				if (q->opposite)
					status = command(t, local ? TN_WONT : TN_DONT, option);
				q->opposite = false;
				break;
		}
	}
	else {
		switch (q->state) {
			case Q_NO:
				break;
			case Q_YES:
				q->state = Q_NO;
				status   = command(t, local ? TN_WONT : TN_DONT, option);
				break;
			case Q_WANTNO:
				q->state = q->opposite ? Q_WANTYES : Q_NO;
				if (q->opposite)
					status = command(t, local ? TN_WILL : TN_DO, option);
				q->opposite = false;
				break;
			case Q_WANTYES:
				q->state    = Q_NO;
				q->opposite = false;
				break;
		}
	}
	update_binary_mode(t);
	if (status == 0 && local && option == TN_NAWS && positive)
		status = window_size(t);
	if (!status && !local && option == TN_STATUS && !was_enabled && enabled(q)) {
		const uint8_t send[] = {TN_STATUS, TN_SEND};
		status = subnegotiation(t, send, sizeof(send));
		if (!status)
			st_connection_log(t->connection, ST_CONNECTION_LOG_INFO, "TX: STATUS SEND");
	}
	return status;
}

static int
queue_control(struct telnet_transport *t, uint8_t *prefix, size_t *length, uint8_t tag, uint8_t value)
{
	(void)st_mutex_unlock(&t->mutex);
	int status = st_connection_queue_control(t->connection, prefix, *length, tag, value);
	*length = 0;
	(void)st_mutex_lock(&t->mutex);
	return status;
}

static uint8_t
option_mask(const struct q_option *states)
{
	uint8_t mask = 0;
	for (size_t i = 0; i < sizeof(options); ++i)
		if (enabled(&states[options[i]]))
			mask |= (uint8_t)(1U << i);
	return mask;
}

/* RFC 859 omits default options. The owner processes local STATUS and peer
 * ECHO in payload order. All other states were captured when SEND arrived. */
static int
send_status(struct telnet_transport *t, uint8_t local, uint8_t remote)
{
	if (!enabled(&t->local[TN_STATUS]))
		return 0;
	uint8_t bytes[2 + 4 * sizeof(options)] = {TN_STATUS, TN_IS};
	size_t  used = 2;
	for (size_t i = 0; i < sizeof(options); ++i) {
		uint8_t option = options[i];
		if (option == TN_STATUS || (local & (1U << i))) {
			bytes[used++] = TN_WILL;
			bytes[used++] = option;
		}
		if (option == TN_ECHO ? enabled(&t->remote[TN_ECHO]) : (remote & (1U << i)) != 0) {
			bytes[used++] = TN_DO;
			bytes[used++] = option;
		}
	}
	int status = subnegotiation(t, bytes, used);
	if (!status)
		st_connection_log(t->connection, ST_CONNECTION_LOG_INFO, "TX: STATUS IS");
	return status;
}

/* Peer reports are diagnostic only. Skip nested subnegotiations, where
 * SE terminates a block and doubled SE represents a literal byte. */
static void
peer_status(struct telnet_transport *t)
{
	for (size_t i = 2; i < t->sub_size;) {
		uint8_t cmd = t->sub[i++];
		if (i == t->sub_size)
			return;
		uint8_t option = t->sub[i++];
		if (option == TN_SE && (i == t->sub_size || t->sub[i++] != TN_SE))
			return;
		if (cmd == TN_WILL || cmd == TN_DO)
			log_command(t, "RX: STATUS IS", cmd, option);
		else if (cmd == TN_SB) {
			while (i < t->sub_size) {
				if (t->sub[i++] != TN_SE)
					continue;
				if (i == t->sub_size || t->sub[i] != TN_SE)
					break;
				++i;
			}
		}
		else
			return;
	}
}

/* Profile text is UTF-8. Omit a name that cannot be sent intact in the
 * session's encoding. A partial name could select a different account. */
static void
set_environment(struct telnet_transport *t, const struct st_profile *profile)
{
	int encoding = st_profile_effective_encoding(profile);
	t->charset = st_profile_encoding_name(encoding);
	const char *name = profile->username;
	const char *end = memchr(name, '\0', sizeof(profile->username));
	if (!end)
		return;
	size_t length = (size_t)(end - name);
	if (encoding == ST_PROFILE_ENCODING_UTF8) {
		memcpy(t->username, name, length + 1);
		return;
	}
	size_t used = 0;
	while (length) {
		uint32_t scalar;
		size_t consumed;
		uint8_t byte;
		if (st_utf8_decode_one(&scalar, &consumed, name, length) != 0
		    || !st_codepage_from_unicode(&byte, (enum st_codepage)encoding, scalar) || !byte) {
			t->username[0] = '\0';
			return;
		}
		t->username[used++] = (char)byte;
		name += consumed;
		length -= consumed;
	}
	t->username[used] = '\0';
}

/* RFC 1572. Keep names in wire form so an undefined name can be returned
 * verbatim, including quoted delimiters. Telnet IAC quoting is separate. */
static bool
append_variable(uint8_t *bytes, size_t *used, uint8_t type, const uint8_t *name, size_t length, const char *value)
{
	if (1 + length > TN_SUB_REPLY_MAX - *used)
		return false;
	bytes[(*used)++] = type;
	memcpy(bytes + *used, name, length);
	*used += length;
	if (!value)
		return true;
	if (1 + 2 * strlen(value) > TN_SUB_REPLY_MAX - *used)
		return false;
	bytes[(*used)++] = ENV_VALUE;
	for (; *value; ++value) {
		uint8_t byte = (uint8_t)*value;
		if (byte <= ENV_USERVAR)
			bytes[(*used)++] = ENV_ESC;
		bytes[(*used)++] = byte;
	}
	return true;
}

static int
send_environment(struct telnet_transport *t)
{
	char columns[11], lines[11];
	(void)snprintf(columns, sizeof(columns), "%" PRIu32, t->geometry.columns);
	(void)snprintf(lines, sizeof(lines), "%" PRIu32, t->geometry.rows);
	/* Only advertise session data. Never look up names in the process environment. */
	const struct {
		uint8_t type;
		const char *name, *value;
	} variables[] = {
	    {ENV_VAR, "USER", t->username[0] ? t->username : NULL},
	    {ENV_USERVAR, "TERM", t->terminal},
	    {ENV_USERVAR, "COLUMNS", columns},
	    {ENV_USERVAR, "LINES", lines},
	    {ENV_USERVAR, "CHARSET", t->charset},
	    {ENV_USERVAR, "TERM_PROGRAM", "SyncTERM"},
	    {ENV_USERVAR, "CLIENT_NAME", "SyncTERM"},
	    {ENV_USERVAR, "TERMINAL_TYPE", t->terminal},
	};
	static const uint8_t defaults[] = {ENV_VAR, ENV_USERVAR};
	const uint8_t *request = t->sub + 2;
	size_t size = t->sub_size - 2;
	if (!size) {
		request = defaults;
		size = sizeof(defaults);
	}
	uint8_t bytes[TN_SUB_REPLY_MAX] = {TN_NEW_ENVIRON, TN_IS};
	size_t used = 2;
	for (size_t i = 0; i < size;) {
		uint8_t type = request[i++];
		if (type != ENV_VAR && type != ENV_USERVAR)
			return 0;
		size_t start = i;
		while (i < size && request[i] != ENV_VAR && request[i] != ENV_USERVAR) {
			if (request[i] == ENV_VALUE)
				return 0;
			if (request[i] == ENV_ESC && ++i == size)
				return 0;
			++i;
		}
		size_t length = i - start;
		const char *value = NULL;
		for (size_t j = 0; j < sizeof(variables) / sizeof(*variables); ++j) {
			const char *name = variables[j].name;
			if (!length) {
				if (type == variables[j].type && variables[j].value
				    && !append_variable(bytes, &used, type, (const uint8_t *)name, strlen(name),
				        variables[j].value))
					return 0;
			}
			/* Some servers use VAR for all explicitly named requests. */
			else if ((type == variables[j].type || type == ENV_VAR)
			    && length == strlen(name) && !memcmp(request + start, name, length)) {
				value = variables[j].value;
				break;
			}
		}
		if (length && !append_variable(bytes, &used, type, request + start, length, value))
			return 0;
	}
	return subnegotiation(t, bytes, used);
}

static int
finish_sub(struct telnet_transport *t, uint8_t *output, size_t *used)
{
	uint8_t bytes[ST_PROFILE_TERMINAL_NAME_MAX + 2];
	size_t  length;
	int     status = 0;

	if (t->sub_overflow || t->sub_size < 2)
		return 0;
	if (t->sub[0] == TN_NEW_ENVIRON && t->sub[1] == TN_SEND && enabled(&t->local[TN_NEW_ENVIRON]))
		return send_environment(t);
	if (t->sub[0] == TN_STATUS) {
		if (t->sub[1] == TN_IS && enabled(&t->remote[TN_STATUS]))
			peer_status(t);
		if (t->sub[1] != TN_SEND || t->sub_size != 2)
			return 0;
		uint8_t local = option_mask(t->local), remote = option_mask(t->remote);
		if (t->connection->hooks.peer_echo)
			return queue_control(t, output, used, CONTROL_REPORT | local, remote);
		return send_status(t, local, remote);
	}
	if (t->sub_size == 2 && t->sub[0] == TN_TYPE && t->sub[1] == TN_SEND) {
		length   = strlen(t->terminal);
		bytes[0] = TN_TYPE;
		bytes[1] = TN_IS;
		memcpy(bytes + 2, t->terminal, length);
		status = subnegotiation(t, bytes, length + 2);
		if (status == 0)
			st_connection_log(t->connection, ST_CONNECTION_LOG_INFO, "TX: Terminal Type is %s",
			    t->terminal);
		if (status == 0)
			status = request(t, true, TN_NAWS, true);
	}
	return status;
}

/* The owner processes ECHO and local STATUS in payload order, including
 * SRM parsed between peer commands. */
static int
telnet_control(void *state, uint8_t tag, uint8_t value)
{
	struct telnet_transport *t = state;
	(void)st_mutex_lock(&t->mutex);
	enum q_state before = t->remote[TN_ECHO].state;
	int status;
	if (tag == CONTROL_START) {
		t->defer_echo = false;
		status = request(t, false, TN_ECHO, t->want_peer_echo);
	}
	else if (tag == CONTROL_ECHO)
		status = negotiate(t, value, TN_ECHO);
	else if (tag == CONTROL_STATUS)
		status = negotiate(t, value, TN_STATUS);
	else
		status = send_status(t, (uint8_t)(tag & ~CONTROL_REPORT), value);
	enum q_state after = t->remote[TN_ECHO].state;
	(void)st_mutex_unlock(&t->mutex);
	/* EOF can reach the worker before the owner drains the final payload.
	 * A closed reply channel must still let the terminal read that tail. */
	if (status == IO_ERROR_NOT_CONNECTED && !st_connection_is_connected(t->connection))
		status = 0;
	if (!status && tag == CONTROL_ECHO && before != after && (after == Q_YES || after == Q_NO))
		t->connection->hooks.peer_echo(t->connection->hooks.peer_echo_context, after == Q_YES);
	return status;
}

static int
telnet_request_echo(void *state, bool enable)
{
	struct telnet_transport *t = state;
	(void)st_mutex_lock(&t->mutex);
	t->want_peer_echo = enable;
	int status = t->deferred || t->defer_echo ? 0 : request(t, false, TN_ECHO, enable);
	(void)st_mutex_unlock(&t->mutex);
	return status;
}

static ssize_t
telnet_read(void *state, void *data, size_t size, int64_t timeout_ms)
{
	struct telnet_transport *t = state;
	uint8_t                  raw[4096], *output = data;
	size_t                   used = 0;
	ssize_t                  count;
	int                      status = 0;

	if (t->error != 0)
		return t->error;
	size_t capacity = size < sizeof(raw) ? size : sizeof(raw);
	count           = t->websocket != NULL ? st_websocket_read(t->websocket, raw, capacity, timeout_ms)
	                                       : st_connection_stream_read(&t->stream, raw, capacity, timeout_ms);
	if (count <= 0)
		return count;
	(void)st_mutex_lock(&t->mutex);
	for (ssize_t i = 0; i < count && status == 0; ++i) {
		uint8_t byte = raw[i];
		switch (t->parser) {
			case TN_DATA:
				if (byte == TN_IAC)
					t->parser = TN_COMMAND;
				else {
					if (!(t->incoming_cr && byte == 0 && !enabled(&t->remote[TN_BINARY])))
						output[used++] = byte;
					t->incoming_cr = byte == '\r';
				}
				break;
			case TN_COMMAND:
				if (t->deferred && byte != TN_IAC) {
					status = initial_state(t);
					if (!status && t->defer_echo)
						status = queue_control(t, output, &used, CONTROL_START, 0);
				}
				if (byte == TN_IAC) {
					output[used++] = byte;
					t->incoming_cr = false;
					t->parser      = TN_DATA;
				}
				else if (byte >= TN_WILL && byte <= TN_DONT) {
					t->command = byte;
					t->parser  = TN_OPTION;
				}
				else if (byte == TN_SB) {
					t->sub_size     = 0;
					t->sub_overflow = false;
					t->parser       = TN_SUB;
				}
				else
					t->parser = TN_DATA;
				break;
			case TN_OPTION:
				if (byte == TN_ECHO && (t->command == TN_WILL || t->command == TN_WONT)
				    && t->connection->hooks.peer_echo)
					status = queue_control(t, output, &used, CONTROL_ECHO, t->command);
				else if (byte == TN_STATUS && (t->command == TN_DO || t->command == TN_DONT)
				    && t->connection->hooks.peer_echo)
					status = queue_control(t, output, &used, CONTROL_STATUS, t->command);
				else
					status = negotiate(t, t->command, byte);
				t->parser = TN_DATA;
				break;
			case TN_SUB:
				if (byte == TN_IAC)
					t->parser = TN_SUB_IAC;
				else if (t->sub_size < sizeof(t->sub))
					t->sub[t->sub_size++] = byte;
				else
					t->sub_overflow = true;
				break;
			case TN_SUB_IAC:
				if (byte == TN_SE) {
					status    = finish_sub(t, output, &used);
					t->parser = TN_DATA;
				}
				else {
					if (byte == TN_IAC && t->sub_size < sizeof(t->sub))
						t->sub[t->sub_size++] = byte;
					else
						t->sub_overflow = true;
					t->parser = TN_SUB;
				}
				break;
		}
	}
	(void)st_mutex_unlock(&t->mutex);
	return status != 0 ? status : used != 0 ? (ssize_t)used : IO_ERROR_WOULD_BLOCK;
}

static ssize_t
telnet_send(st_connection_t *connection, const void *data, size_t size, int64_t timeout_ms, bool atomic_write,
    enum st_connection_send_kind kind)
{
	struct telnet_transport *t     = connection->transport;
	const uint8_t           *bytes = data;
	uint8_t                  output[8192];
	size_t                   consumed = size < 4096 ? size : 4096, used = 0;
	bool                     cr;
	ssize_t                  sent;

	if (atomic_write && size > ST_CONNECTION_ATOMIC_SEND_MAX)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	(void)st_mutex_lock(&t->mutex);
	cr = kind == ST_CONNECTION_SEND_TEXT && t->outgoing_cr;
	for (size_t i = 0; i < consumed; ++i) {
		uint8_t byte = bytes[i];
		if (cr && byte == '\n') {
			cr = false;
			continue;
		}
		cr             = false;
		output[used++] = byte;
		if (byte == TN_IAC)
			output[used++] = byte;
		if (byte == '\r' && !enabled(&t->local[TN_BINARY])) {
			output[used++] = kind == ST_CONNECTION_SEND_TEXT ? '\n' : '\0';
			cr             = kind == ST_CONNECTION_SEND_TEXT;
		}
	}
	sent = st_connection_queue_output_atomic(connection, output, used, timeout_ms);
	if (sent == (ssize_t)used) {
		t->outgoing_cr = cr;
		sent           = (ssize_t)consumed;
	}
	(void)st_mutex_unlock(&t->mutex);
	return sent;
}

static void
telnet_bind(void *state, st_connection_t *connection)
{
	struct telnet_transport *t = state;
	t->connection              = connection;
	t->stream.activity         = st_connection_activity(connection);
	update_binary_mode(t);
	if (!t->deferred)
		t->error = initial_state(t);
}

static ssize_t
telnet_write(void *state, const void *data, size_t size, int64_t timeout_ms)
{
	struct telnet_transport *t = state;
	return t->websocket != NULL ? st_websocket_write(t->websocket, data, size, timeout_ms)
	                            : st_connection_stream_write(&t->stream, data, size, timeout_ms);
}

static void
telnet_interrupt(void *state)
{
	struct telnet_transport *t = state;
	if (t->websocket != NULL)
		st_websocket_interrupt(t->websocket);
	else
		st_connection_stream_interrupt(&t->stream);
}

static void
telnet_destroy(void *state)
{
	struct telnet_transport *t = state;
	st_websocket_destroy(t->websocket);
	st_connection_stream_close(&t->stream);
	st_mutex_destroy(&t->mutex);
	free(t);
}

static int
telnet_resize(void *state, const struct st_screen_geometry *geometry)
{
	struct telnet_transport *t = state;
	int                      status;
	if (geometry->columns > UINT16_MAX || geometry->rows > UINT16_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	(void)st_mutex_lock(&t->mutex);
	t->geometry = *geometry;
	status      = window_size(t);
	(void)st_mutex_unlock(&t->mutex);
	return status;
}

static int
telnet_binary(void *state, bool enabled)
{
	struct telnet_transport *t = state;
	int                      status;
	(void)st_mutex_lock(&t->mutex);
	status = request(t, true, TN_BINARY, enabled);
	if (status == 0)
		status = request(t, false, TN_BINARY, enabled);
	update_binary_mode(t);
	(void)st_mutex_unlock(&t->mutex);
	return status;
}

static int
telnet_process_requests(void *state)
{
	struct telnet_transport *t = state;
	return st_connection_stream_process_requests(&t->stream);
}

static const struct st_connection_transport_ops operations = {
    .bind                 = telnet_bind,
    .read                 = telnet_read,
    .write                = telnet_write,
    .interrupt            = telnet_interrupt,
    .destroy              = telnet_destroy,
    .update_terminal_size = telnet_resize,
    .set_binary_mode      = telnet_binary,
    .request_peer_echo    = telnet_request_echo,
    .consume_control      = telnet_control,
    .process_requests     = telnet_process_requests,
};

int
st_connection_connect_telnet(st_connection_t **result, const struct st_profile *profile,
    const struct st_screen_geometry *current, const struct st_connection_hooks *hooks,
    struct st_connection_error *error)
{
	struct telnet_transport *t;
	int                      status;
	if (result == NULL || profile == NULL || profile->address[0] == '\0'
	    || (profile->connection_type != ST_CONNECTION_TELNET
		&& profile->connection_type != ST_CONNECTION_TELNET_TLS
		&& profile->connection_type != ST_CONNECTION_TELNET_WS
		&& profile->connection_type != ST_CONNECTION_TELNET_WSS))
		return st_connection_fail(error, IO_ERROR_INVALID_ARGUMENT, ST_CONNECTION_SETUP_NONE,
		    "invalid Telnet profile");
	bool websocket = profile->connection_type == ST_CONNECTION_TELNET_WS
	                 || profile->connection_type == ST_CONNECTION_TELNET_WSS;
	bool encrypted = profile->connection_type == ST_CONNECTION_TELNET_TLS
	                 || profile->connection_type == ST_CONNECTION_TELNET_WSS;
	if (websocket && (!st_http_websocket_host_valid(profile->address)
	                  || !st_http_websocket_target_valid(profile->websocket_target)))
		return st_connection_fail(error, IO_ERROR_INVALID_FORMAT, ST_CONNECTION_SETUP_NONE,
		    "invalid WebSocket host or target");
	t = calloc(1, sizeof(*t));
	if (t == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&t->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(t);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	t->deferred  = profile->defer_telnet_negotiation;
	t->no_binary = profile->telnet_no_binary;
	/* Keep the wire negotiation independent so a peer's DO or WILL
	 * still receives a reply when startup requests are suppressed. */
	t->local[TN_BINARY].assumed  = profile->telnet_force_binary;
	t->remote[TN_BINARY].assumed = profile->telnet_force_binary;
	t->want_peer_echo = !profile->local_echo;
	t->defer_echo = t->deferred && hooks && hooks->peer_echo;
	strcpy(t->terminal, st_connection_terminal_name(profile));
	set_environment(t, profile);
	status = st_connection_profile_geometry(profile, current, &t->geometry);
	if (status == 0)
		status = st_connection_stream_open(&t->stream, profile, encrypted, NULL, hooks, error);
	if (status == 0 && websocket)
		status = st_websocket_open(&t->websocket, &t->stream, profile, NULL, error);
	if (status != 0) {
		telnet_destroy(t);
		return status;
	}
	const char *source =
	    websocket ? (encrypted ? "Telnet/WSS" : "Telnet/WS") : (encrypted ? "Telnet/TLS" : "Telnet");
	return st_connection_start(result, t, &operations, source, hooks, telnet_send, error);
}
