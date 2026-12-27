/* A separate-process SSH server keeps DeuceSSH's global callbacks isolated.
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <deucessh-algorithms.h>
#include <deucessh-auth.h>
#include <deucessh-conn.h>
#include <deucessh.h>

#include "socket.h"
#include "st_base64.h"
#include "st_threads.h"

#define CHECK(e)                                                               \
	do {                                                                   \
		if (!(e)) {                                                    \
			fprintf(stderr, "SSH fixture %d: %s\n", __LINE__, #e); \
			return 1;                                              \
		}                                                              \
	} while (0)
static int         descriptor = -1;
int                st_connection_sftp_fixture(dssh_session session, dssh_channel shell, const char *mode);
static const char *mode;
static const char *authorized_line;
static unsigned    auth_round, password_attempts;
static bool        key_offered, methods_requested;

static int
io(uint8_t *data, size_t size, dssh_session session, bool sending)
{
	for (size_t used = 0; used < size;) {
		struct pollfd p = {.fd = descriptor, .events = sending ? POLLOUT : POLLIN};
		ssize_t       n;
		if (dssh_session_is_terminated(session))
			return DSSH_ERROR_TERMINATED;
		int status = poll(&p, 1, 100);
		if (status < 0)
			return DSSH_ERROR_TERMINATED;
		if (status == 0)
			continue;
		n = sending ? send(descriptor, data + used, size - used, 0)
		            : recv(descriptor, data + used, size - used, 0);
		if (n <= 0)
			return DSSH_ERROR_TERMINATED;
		used += (size_t)n;
	}
	return 0;
}

static int
tx(uint8_t *data, size_t size, dssh_session session, void *context)
{
	(void)context;
	return io(data, size, session, true);
}

static int
rx(uint8_t *data, size_t size, dssh_session session, void *context)
{
	(void)context;
	return io(data, size, session, false);
}

static void
terminate(dssh_session session, void *context)
{
	(void)session;
	(void)context;
	(void)shutdown(descriptor, SHUT_RDWR);
}

static int
auth_none(const uint8_t *user, size_t size, void *context)
{
	methods_requested = true;
	(void)user;
	(void)size;
	(void)context;
	return strcmp(mode, "none") == 0 ? DSSH_AUTH_SUCCESS : DSSH_AUTH_FAILURE;
}

static int
auth_password(const uint8_t *user, size_t user_size, const uint8_t *password, size_t password_size,
    struct dssh_bytes_result *change, void *context)
{
	(void)change;
	if (!strncmp(mode, "cipher-", 7))
		++password_attempts;
	if (!strcmp(mode, "keyboard-window") || !strcmp(mode, "window-key")
	    || (!strcmp(mode, "window-fallback") && !key_offered)
	    || (!strcmp(mode, "window-password") && (!methods_requested || key_offered)))
		return DSSH_AUTH_DISCONNECT;
	if (strcmp(mode, "window") == 0)
		return !key_offered && user_size == 5 && !memcmp(user, "Guest", 5) && password_size == 0
		    ? DSSH_AUTH_SUCCESS : DSSH_AUTH_DISCONNECT;
	if (strcmp(mode, "retry") == 0 && ++password_attempts <= 2)
		return DSSH_AUTH_FAILURE;
	if (strcmp(mode, "partial") == 0 && user_size == 5 && memcmp(user, "guest", 5) == 0 && password_size == 6
	    && memcmp(password, "secret", 6) == 0) {
		struct dssh_auth_server_cbs *auth = context;
		auth->methods_str                 = "keyboard-interactive";
		return ++password_attempts == 1 ? DSSH_AUTH_PARTIAL : DSSH_AUTH_DISCONNECT;
	}
	return user_size == 5 && memcmp(user, "guest", 5) == 0 && password_size == 6
	               && memcmp(password, "secret", 6) == 0
		   ? DSSH_AUTH_SUCCESS
		   : DSSH_AUTH_FAILURE;
}

static int
auth_publickey(const uint8_t *user, size_t user_size, const char *algorithm, const uint8_t *blob, size_t blob_size,
    bool signed_request, void *context)
{
	/* Require an unsigned offer before the signed request. A refused
	 * offer must go straight to the newly advertised password method. */
	if (signed_request != key_offered)
		return DSSH_AUTH_DISCONNECT;
	key_offered = true;
	if (strcmp(mode, "publickey-reject") == 0) {
		struct dssh_auth_server_cbs *auth = context;
		auth->methods_str                 = "password";
		return signed_request ? DSSH_AUTH_DISCONNECT : DSSH_AUTH_FAILURE;
	}
	bool rsa = strcmp(mode, "publickey-rsa") == 0;
	const char *prefix = rsa ? "ssh-rsa " : "ssh-ed25519 ";
	size_t offset = strlen(prefix);
	char   encoded[512];
	size_t length;
	if (authorized_line == NULL || user_size != 5 || memcmp(user, "guest", 5) != 0
	    || strcmp(algorithm, rsa ? "rsa-sha2-256" : "ssh-ed25519") != 0
	    || strncmp(authorized_line, prefix, offset) != 0
	    || !st_base64_encoded_size(blob_size, &length) || length + 1 > sizeof(encoded)
	    || !st_base64_encode(encoded, sizeof(encoded), blob, blob_size))
		return DSSH_AUTH_FAILURE;
	return strncmp(authorized_line + offset, encoded, length) == 0
	        && authorized_line[offset + length] == (rsa || !strcmp(mode, "window-key") ? '\0' : ' ')
		   ? DSSH_AUTH_SUCCESS
		   : DSSH_AUTH_FAILURE;
}

static void
release_static(void *context)
{
	(void)context;
}

static int
auth_keyboard(const uint8_t *user, size_t user_size, uint32_t count, const uint8_t **responses,
    const size_t *sizes, struct dssh_auth_challenge *out, void *context)
{
	(void)user;
	(void)user_size;
	(void)context;
	static const struct dssh_auth_prompt prompts[] = {
	    {{(const uint8_t *)"Password: ", 10}, false},
	    {{(const uint8_t *)"OTP: ", 5},       false},
	};
	bool multi = strncmp(mode, "keyboard-multi", 14) == 0;
	if (strcmp(mode, "keyboard-zero") == 0 && auth_round++ != 0)
		return count == 0 ? DSSH_AUTH_SUCCESS : DSSH_AUTH_FAILURE;
	if (count != 0) {
		const char *expected =
		    strcmp(mode, "keyboard-otp") == 0 || strcmp(mode, "partial") == 0 || auth_round != 0
		        ? "654321"
		        : "secret";
		if (count != (multi ? 2u : 1u) || sizes[0] != 6 || memcmp(responses[0], expected, 6) != 0
		    || (multi && (sizes[1] != 6 || memcmp(responses[1], "654321", 6) != 0)))
			return DSSH_AUTH_FAILURE;
		if (strcmp(mode, "keyboard-repeat") != 0 || auth_round++ != 0)
			return DSSH_AUTH_SUCCESS;
	}
	out->name          = (struct dssh_bytes) {(const uint8_t *)"Fixture", 7};
	out->instruction   = (struct dssh_bytes) {(const uint8_t *)"Authentication", 14};
	out->prompts       = prompts + (strcmp(mode, "keyboard-otp") == 0 || strcmp(mode, "partial") == 0);
	out->count         = strcmp(mode, "keyboard-zero") == 0 ? 0 : multi ? 2 : 1;
	out->lease.release = release_static;
	return DSSH_AUTH_KBI_PROMPT;
}

static int
pty(dssh_channel ch, const struct dssh_chan_params *p, void *context)
{
	bool utf8 = false, flow = false;
	(void)ch;
	(void)context;
	if (strcmp(mode, "log-ui") == 0)
		return p->cols == 80 && p->rows == 24 ? 0 : -1;
	if (p->cols != 80 || p->rows != 24 || p->term == NULL || strcmp(p->term, "ansi") != 0)
		return -1;
	for (size_t i = 0; i < p->mode_count; ++i) {
		if (p->modes[i].opcode == 42 && p->modes[i].value == 1)
			utf8 = true;
		if (p->modes[i].opcode == 38 && p->modes[i].value == 0)
			flow = true;
	}
	return utf8 && flow ? 0 : -1;
}

static int
environment(dssh_channel ch, const struct dssh_chan_params *p, void *context)
{
	(void)ch;
	(void)p;
	(void)context;
	return 0;
}

static int
shell(dssh_channel ch, const struct dssh_chan_params *p, struct dssh_chan_accept_result *result, void *context)
{
	(void)ch;
	(void)p;
	(void)result;
	(void)context;
	return 0;
}

static int
send_text(dssh_channel channel, const char *text)
{
	size_t size = strlen(text), used = 0;
	while (used < size) {
		CHECK((dssh_chan_poll(channel, DSSH_POLL_WRITE, 10000) & DSSH_POLL_WRITE) != 0);
		int64_t n = dssh_chan_write(channel, 0, (const uint8_t *)text + used, size - used);
		CHECK(n > 0);
		used += (size_t)n;
	}
	return 0;
}

static int
send_bulk(dssh_channel channel)
{
	uint8_t      bytes[16384];
	const size_t size = 6 * 1024 * 1024;
	for (size_t used = 0; used < size;) {
		for (size_t i = 0; i < sizeof(bytes); ++i) {
			size_t offset = used + i;
			bytes[i]      = (uint8_t)(offset ^ (offset >> 8) ^ (offset >> 16));
		}
		size_t sent = 0;
		while (sent < sizeof(bytes)) {
			CHECK((dssh_chan_poll(channel, DSSH_POLL_WRITE, 10000) & DSSH_POLL_WRITE) != 0);
			int64_t n = dssh_chan_write(channel, 0, bytes + sent, sizeof(bytes) - sent);
			CHECK(n > 0);
			sent += (size_t)n;
		}
		used += sizeof(bytes);
	}
	return 0;
}

static int
receive_bulk(dssh_channel channel)
{
	uint8_t      bytes[4096];
	const size_t size = 6 * 1024 * 1024;
	const struct timespec initial_delay = {0, 100000000};
	const struct timespec delay = {0, 1000000};
	/* Give the client time to fill its send queue and exhaust peer credit. */
	(void)st_thread_sleep(&initial_delay, NULL);
	for (size_t used = 0; used < size;) {
		int events = dssh_chan_poll(channel, DSSH_POLL_READ, 10000);
		CHECK(events > 0 && (events & DSSH_POLL_READ) != 0);
		size_t remaining = size - used;
		size_t capacity = remaining < sizeof(bytes) ? remaining : sizeof(bytes);
		int64_t n = dssh_chan_read(channel, 0, bytes, capacity);
		CHECK(n > 0 && (size_t)n <= capacity);
		for (size_t i = 0; i < (size_t)n; ++i) {
			size_t offset = used + i;
			CHECK(bytes[i] == (uint8_t)(0xa5 ^ offset ^ (offset >> 8) ^ (offset >> 16)));
		}
		used += (size_t)n;
		(void)st_thread_sleep(&delay, NULL);
	}
	return 0;
}

int
main(int argc, char **argv)
{
	int                         listener, status;
	struct sockaddr_in          address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t                   length  = sizeof(address);
	dssh_session                session;
	dssh_channel                channel;
	struct dssh_auth_server_cbs auth = {
	    .none_cb                 = auth_none,
	    .password_cb             = auth_password,
	    .publickey_cb            = auth_publickey,
	    .keyboard_interactive_cb = auth_keyboard,
	};
	auth.cbdata                                        = &auth;
	const struct dssh_chan_accept_cbs accept_callbacks = {
	    .pty_req = pty,
	    .env     = environment,
	    .shell   = shell,
	};
	bool                 resized = false;
	uint8_t              received[5];
	size_t               used       = 0;
	static const uint8_t expected[] = {'x', 3, 255, '\r', '\n'};
	CHECK(argc == 2 || argc == 3);
	mode = argv[1];
	if (argc == 3)
		authorized_line = argv[2];
	(void)signal(SIGPIPE, SIG_IGN);
	bool openssh = strcmp(mode, "gcm-openssh") == 0;
	bool gcm     = openssh || strcmp(mode, "gcm") == 0;
	CHECK((openssh ? dssh_register_sntrup761x25519_sha512() : dssh_register_curve25519_sha256()) == 0);
	if (gcm)
		CHECK(dssh_register_aead_aes_256_gcm() == 0);
	bool weak = strncmp(mode, "weak", 4) == 0;
	CHECK((weak ? dssh_register_rsa_sha2_256() : dssh_register_ssh_ed25519()) == 0);
	if (strcmp(mode, "publickey-rsa") == 0)
		CHECK(dssh_register_rsa_sha2_256() == 0);
	bool cipher_probe = !strncmp(mode, "cipher-", 7);
	if (cipher_probe)
		CHECK(dssh_register_aes128_cbc() == 0);
	if (strcmp(mode, "cipher-cbc") != 0)
		CHECK(dssh_register_aes256_ctr() == 0);
	CHECK(dssh_register_hmac_sha2_256() == 0);
	CHECK(dssh_register_none_comp() == 0);
	CHECK((weak ? dssh_rsa_sha2_256_generate_key(1024) : dssh_ed25519_generate_key()) == 0);
	CHECK(dssh_transport_set_callbacks(tx, rx, NULL, NULL) == 0);
	listener = socket(AF_INET, SOCK_STREAM, 0);
	CHECK(listener >= 0 && bind(listener, (struct sockaddr *)&address, sizeof(address)) == 0
	      && listen(listener, 1) == 0 && getsockname(listener, (struct sockaddr *)&address, &length) == 0);
	printf("%u\n", (unsigned)ntohs(address.sin_port));
	fflush(stdout);
	descriptor = accept(listener, NULL, NULL);
	CHECK(descriptor >= 0);
	/* Preserve the channel-level reply fragments without waiting for TCP's
	 * delayed ACK timer between each small SSH packet. */
	CHECK(socket_set_no_delay(descriptor, true) == 0);
	close(listener);
	if (strcmp(mode, "bad-handshake") == 0) {
		static const char invalid[] = "SSH-1.5-fixture\r\n";
		CHECK(send(descriptor, invalid, sizeof(invalid) - 1, 0) == (ssize_t)sizeof(invalid) - 1);
		close(descriptor);
		return 0;
	}
	session = dssh_session_init(false, 0);
	CHECK(session != NULL);
	CHECK(dssh_session_set_timeout(session, 10000) == 0);
	if (strcmp(mode, "rekey") == 0)
		CHECK(dssh_session_set_rekey_seconds(session, 1) == 0);
	if (gcm) {
		/* Require the compatibility KEX name and leave CTR available to test client preference. */
		const char *kex = openssh ? "sntrup761x25519-sha512@openssh.com" : "curve25519-sha256@libssh.org";
		CHECK(dssh_session_set_kex_filter(session, &kex, 1) == 0);
		if (openssh) {
			const char *ciphers[] = {"aes256-gcm@openssh.com", "aes256-ctr"};
			CHECK(dssh_session_set_enc_filter(session, ciphers, 2) == 0);
		}
	}
	CHECK(dssh_session_set_terminate_cb(session, terminate, NULL) == 0);
	CHECK(dssh_transport_handshake(session) == 0);
	if (gcm) {
		const char               *expected_cipher = openssh ? "aes256-gcm@openssh.com" : "AEAD_AES_256_GCM";
		const char               *expected_mac    = openssh ? "<implicit>" : "AEAD_AES_256_GCM";
		const enum dssh_direction directions[]    = {DSSH_CLIENT_TO_SERVER, DSSH_SERVER_TO_CLIENT};
		for (size_t i = 0; i < sizeof(directions) / sizeof(directions[0]); ++i) {
			const char *cipher = dssh_transport_get_enc_name(session, directions[i]);
			const char *mac    = dssh_transport_get_mac_name(session, directions[i]);
			CHECK(cipher != NULL && strcmp(cipher, expected_cipher) == 0);
			CHECK(mac != NULL && strcmp(mac, expected_mac) == 0);
		}
	}
	if (strcmp(mode, "banner") == 0)
		CHECK(dssh_auth_set_banner(session, "Fixture banner", "en") == 0);
	auth.methods_str = !strncmp(mode, "window", 6) ? "publickey,password"
	                   : strncmp(mode, "publickey", 9) == 0  ? "publickey"
	                   : strncmp(mode, "keyboard", 8) == 0 ? "keyboard-interactive"
	                                                       : "password";
	status           = dssh_auth_server(session, &auth, NULL, NULL);
	if (cipher_probe)
		CHECK(!methods_requested && !key_offered && !password_attempts && status != 0);
	if (status != 0) {
		dssh_session_cleanup(session);
		close(descriptor);
		return 0; /* client-side rejection cases */
	}
	if (strcmp(mode, "publickey-reject") == 0)
		CHECK(key_offered);
	CHECK(dssh_session_start(session) == 0);
	channel = dssh_chan_accept(session, &accept_callbacks, 10000);
	CHECK(channel != NULL);
	CHECK(send_text(channel, "hello") == 0);
	if (!strncmp(mode, "window", 6) || !strcmp(mode, "keyboard-window")) {
		/* The queued greeting must never acquire receive credit. */
		struct timespec delay = {2, 0};
		(void)st_thread_sleep(&delay, NULL);
		CHECK(!dssh_session_is_terminated(session));
		CHECK(!(dssh_chan_poll(channel, DSSH_POLL_DRAINED, 0) & DSSH_POLL_DRAINED));
		for (int i = 0; i < 50 && !dssh_session_is_terminated(session); ++i) {
			const struct timespec tick = {0, 100000000};
			(void)st_thread_sleep(&tick, NULL);
		}
		CHECK(dssh_session_is_terminated(session));
		dssh_session_cleanup(session);
		close(descriptor);
		return 0;
	}
	if (strcmp(mode, "bulk") == 0) {
		CHECK(send_bulk(channel) == 0);
		CHECK(receive_bulk(channel) == 0);
	}
	if (authorized_line != NULL && strcmp(mode, "publickey-rsa") != 0) {
		uint8_t done;
		CHECK((dssh_chan_poll(channel, DSSH_POLL_READ, 10000) & DSSH_POLL_READ) != 0);
		CHECK(dssh_chan_read(channel, 0, &done, 1) == 1 && done == 'q');
		CHECK(send_text(channel, "ok") == 0);
		/* Let the channel drain its reply before stopping the session. */
		CHECK(dssh_chan_close(channel, 0) == 0);
		dssh_session_cleanup(session);
		close(descriptor);
		return 0;
	}
	if (strncmp(mode, "sftp", 4) == 0) {
		status = st_connection_sftp_fixture(session, channel, mode);
		dssh_session_cleanup(session);
		close(descriptor);
		return status;
	}
	if (strcmp(mode, "log-ui") == 0) {
		/* Let the application finish constructing its terminal before the
		 * peer closes. The UI driver acknowledges the rendered greeting. */
		uint8_t acknowledged;
		CHECK((dssh_chan_poll(channel, DSSH_POLL_READ, 10000) & DSSH_POLL_READ) != 0);
		CHECK(dssh_chan_read(channel, 0, &acknowledged, 1) == 1);
		CHECK(dssh_chan_close(channel, 0) == 0);
		dssh_session_cleanup(session);
		close(descriptor);
		return 0;
	}
	if (strcmp(mode, "rekey") == 0) {
		const struct timespec delay = {1, 200000000};
		(void)st_thread_sleep(&delay, NULL);
	}
	for (unsigned attempts = 0; attempts < 100 && (used < sizeof(received) || !resized); ++attempts) {
		int events = dssh_chan_poll(channel, DSSH_POLL_READ | DSSH_POLL_EVENT, 100);
		CHECK(events >= 0);
		if ((events & DSSH_POLL_EVENT) != 0) {
			struct dssh_chan_event event;
			while (dssh_chan_read_event(channel, &event) == 0)
				if (event.type == DSSH_EVENT_WINDOW_CHANGE && event.window_change.cols == 120
				    && event.window_change.rows == 40)
					resized = true;
		}
		if ((events & DSSH_POLL_READ) != 0 && used < sizeof(received)) {
			int64_t n = dssh_chan_read(channel, 0, received + used, sizeof(received) - used);
			CHECK(n > 0);
			used += (size_t)n;
		}
	}
	CHECK(resized && used == sizeof(received) && memcmp(received, expected, used) == 0);
	CHECK(send_text(channel, "bye") == 0);
	CHECK(dssh_chan_close(channel, 0) == 0);
	dssh_session_cleanup(session);
	close(descriptor);
	return 0;
}
