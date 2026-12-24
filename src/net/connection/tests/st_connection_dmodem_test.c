/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "st_connection.h"
#include "st_settings.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#ifdef ST_HAVE_DMODEM
struct call_log {
	bool answered, connected, invalid;
	unsigned errors;
	char failure[1024];
};

static void
record_log(void *context, enum st_connection_log_level level, const char *source, const char *message)
{
	struct call_log *log = context;
	if (strcmp(source, "D-Modem"))
		return;
	if (strstr(message, "private-reason") || strstr(message, "sip:bbs@"))
		log->invalid = true;
	if (level == ST_CONNECTION_LOG_ERROR) {
		++log->errors;
		snprintf(log->failure, sizeof(log->failure), "%s", message);
	}
	if (!strcmp(message, "SIP call answered"))
		log->answered = level == ST_CONNECTION_LOG_INFO;
	if (!strcmp(message, "Connected"))
		log->connected = level == ST_CONNECTION_LOG_INFO;
}

static int
cancel_password(void *context, const char *title, const char *message, const char *initial,
    size_t limit, bool masked, char **result)
{
	(void)context;
	if (!masked || *initial || limit != ST_PROFILE_PASSWORD_MAX || !strstr(title, "SIP")
	    || !strstr(message, "alice@sip.example"))
		return IO_ERROR_INVALID_ARGUMENT;
	*result = NULL;
	return 0;
}

static enum st_connection_setup_action
cancel(void *context, enum st_connection_setup_phase phase)
{
	return phase == *(enum st_connection_setup_phase *)context ? ST_CONNECTION_SETUP_CANCEL
	                                                         : ST_CONNECTION_SETUP_CONTINUE;
}

#endif

int
main(int argc, char **argv)
{
	struct st_profile profile;
	struct st_connection_error error = {0};
	st_connection_t *conn = NULL;
	st_profile_init(&profile);
	profile.connection_type = ST_CONNECTION_DMODEM;
	st_settings_init(&st_settings);
#ifndef ST_HAVE_DMODEM
	(void)argc;
	(void)argv;
	CHECK(st_connection_connect_dmodem(&conn, &profile, NULL, &error) == IO_ERROR_NOT_SUPPORTED);
	CHECK(!conn && strstr(error.detail, "D-Modem"));
#else
	enum st_connection_setup_phase phase = ST_CONNECTION_SETUP_DIALING;
	struct st_connection_hooks hooks = {.setup = cancel, .setup_context = &phase};

	st_settings.sip_port = 5060;
	strcpy(st_settings.dmodem_init, "ATX3");
	strcpy(profile.address, "1234");
	CHECK(st_connection_connect_dmodem(&conn, &profile, &hooks, &error) == IO_ERROR_INVALID_ARGUMENT);
	strcpy(st_settings.sip_domain, "sip.example");
	strcpy(st_settings.sip_user, "alice");
	CHECK(st_connection_connect_dmodem(&conn, &profile, &hooks, &error) == IO_ERROR_PASSWORD_REQUIRED);
	hooks.prompt = cancel_password;
	CHECK(st_connection_connect_dmodem(&conn, &profile, &hooks, &error) == IO_ERROR_CANCELLED);
	CHECK(!conn && error.phase == ST_CONNECTION_SETUP_AUTHENTICATING);
	st_settings.sip_user[0] = st_settings.sip_domain[0] = 0;
	strcpy(profile.address, "sip:bbs@127.0.0.1\rATDT123");
	CHECK(st_connection_connect_dmodem(&conn, &profile, &hooks, &error) == IO_ERROR_INVALID_ARGUMENT);
	CHECK(!conn);
	if (argc != 3 && argc != 4) {
		st_profile_dispose(&profile);
		st_settings_dispose(&st_settings);
		return 0;
	}
	st_settings.sip_port = (uint16_t)atoi(argv[1]);
	snprintf(profile.address, sizeof(profile.address), "sip:bbs@127.0.0.1:%s", argv[2]);
	struct call_log log = {0};
	hooks.log = record_log;
	hooks.log_context = &log;
	if (argc == 3) {
		CHECK(st_connection_connect_dmodem(&conn, &profile, &hooks, &error) == IO_ERROR_CANCELLED);
		CHECK(!conn && error.phase == ST_CONNECTION_SETUP_DIALING && !log.errors);
	}
	hooks.setup = NULL;
	int status = st_connection_connect_dmodem(&conn, &profile, &hooks, &error);
	if (argc == 4) {
		fprintf(stderr, "D-Modem returned %d: %s\n", status, error.detail);
		CHECK(!conn && status == IO_ERROR_PROTOCOL && error.phase == ST_CONNECTION_SETUP_DIALING);
		CHECK(strstr(error.detail, "NO CARRIER") && strstr(error.detail, argv[3]));
		CHECK(!log.invalid && log.errors == 1 && !strcmp(log.failure, error.detail));
		CHECK(log.answered == !strcmp(argv[3], "answered") && !log.connected);
		st_profile_dispose(&profile);
		st_settings_dispose(&st_settings);
		return 0;
	}
	if (status)
		fprintf(stderr, "D-Modem returned %d: %s\n", status, error.detail);
	CHECK(!status && conn);
	CHECK(log.answered && log.connected && !log.errors && !log.invalid);
	uint64_t cost;
	CHECK(!st_connection_estimated_cost(conn, &cost));
	static const char message[] = "SyncTERM\r\nNO CARRIER\r\n\0\xff!";
	char data[sizeof(message)];
	size_t used = 0;
	while (used < sizeof(data)) {
		ssize_t n = st_connection_receive_raw(conn, data + used, sizeof(data) - used, 20000);
		CHECK(n > 0);
		used += (size_t)n;
	}
	CHECK(!memcmp(data, message, sizeof(message)));
	CHECK(st_connection_send_raw(conn, data, sizeof(data), 5000) == (ssize_t)sizeof(data));
	while (st_connection_is_connected(conn)) {
		ssize_t n = st_connection_receive_raw(conn, data, sizeof(data), 20000);
		CHECK(n != IO_ERROR_TIMED_OUT);
	}
	CHECK(!st_connection_close(conn));
#endif
	st_profile_dispose(&profile);
	st_settings_dispose(&st_settings);
	return 0;
}
