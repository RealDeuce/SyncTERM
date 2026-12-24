/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include "connection_internal.h"

#ifdef ST_HAVE_DMODEM
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <dmodem_embed.h>

#ifndef DMODEM_EMBED_HAS_AUDIO
#error "D-Modem lacks embedded audio. Refresh the pinned sources with FETCHCONTENT_FULLY_DISCONNECTED=OFF."
#endif

#include "dmodem_audio.h"
#include "socket.h"
#include "st_crypto.h"
#include "st_password.h"
#include "st_settings.h"
#include "st_time.h"
#include "string_util.h"
#include "voipms.h"

enum {
	SIP_NO_STATUS = -1,
	SIP_REALM_MISMATCH = -2,
	SIP_REMOTE_HANGUP = -3,
	SIP_ANSWERED = 200,
};

struct dmodem_transport {
	struct st_connection_hooks hooks;
	struct st_voipms_call     *billing;
	struct st_dmodem_audio     speaker;
	dmodem_embed              *modem;
	socket_handle_t            socket;
	atomic_bool                lost_carrier; /* Only the first worker to notice reports it. */
	atomic_int                 sip_status;   /* SIP thread to setup and both workers. */
};

/* Only accept structured events for a numbered call. Never forward a raw
 * log line: SIP headers, URIs and remote reason phrases may be private. */
static const char *
sip_call_event(const char *line)
{
	static const char prefix[] = "sip: call ";
	if (strncmp(line, prefix, sizeof(prefix) - 1))
		return NULL;
	line += sizeof(prefix) - 1;
	size_t digits = strspn(line, "0123456789");
	return digits && !strncmp(line + digits, ": ", 2) ? line + digits + 2 : NULL;
}

static void
modem_log(void *context, const char *line)
{
	struct dmodem_transport *transport = context;
	const char *event = sip_call_event(line);
	uint64_t now;

	if (event && !strcmp(event, "CONFIRMED")) {
		atomic_store(&transport->sip_status, SIP_ANSWERED);
		if (transport->billing && !st_time_monotonic_ms(&now))
			st_voipms_answered(transport->billing, now);
		return;
	}
	if ((event && !strncmp(event, "DISCONNECTED (", sizeof("DISCONNECTED (") - 1)) ||
	    !strcmp(line, "dmodem0: result: NO CARRIER")) {
		if (event && !strcmp(event, "DISCONNECTED (BYE)")) {
			int answered = SIP_ANSWERED;
			atomic_compare_exchange_strong(&transport->sip_status, &answered, SIP_REMOTE_HANGUP);
		}
		if (transport->billing && !st_time_monotonic_ms(&now))
			st_voipms_ended(transport->billing, now);
		return;
	}

	/* These control messages precede the modem result. Keep only the
	 * numeric outcome, never a remote reason phrase, URI or realm. */
	static const char failed[] = "dmodemd: SIP: FAILED ";
	static const char realm[] = "sip: SIP: credentials asked for realm ";
	if (!strncmp(line, realm, sizeof(realm) - 1))
		atomic_store(&transport->sip_status, SIP_REALM_MISMATCH);
	else if (!strncmp(line, failed, sizeof(failed) - 1)) {
		const char *s = line + sizeof(failed) - 1;
		int code = SIP_NO_STATUS;
		if (strlen(s) == 3 && s[0] >= '3' && s[0] <= '6' && strspn(s, "0123456789") == 3)
			code = (s[0] - '0') * 100 + (s[1] - '0') * 10 + s[2] - '0';
		int unset = 0;
		atomic_compare_exchange_strong(&transport->sip_status, &unset, code);
	}
}

/* The DTE socket stays open after hangup and may contain modem results.
 * Check carrier out of band before delivering bytes to either endpoint. */
static bool
modem_online(struct dmodem_transport *transport)
{
	bool bye = atomic_load(&transport->sip_status) == SIP_REMOTE_HANGUP;
	if (!bye && dmodem_embed_carrier(transport->modem))
		return true;
	if (!atomic_exchange(&transport->lost_carrier, true))
		st_connection_log_hooks(&transport->hooks, "D-Modem", ST_CONNECTION_LOG_INFO,
		    "%s", bye ? "Remote hung up (SIP BYE)" : "Modem carrier lost");
	return false;
}

static ssize_t
modem_read(void *context, void *data, size_t size, int64_t timeout)
{
	struct dmodem_transport *transport = context;
	unsigned events;
	int status = socket_wait(transport->socket, SOCKET_WAIT_READABLE, timeout, &events);
	if (!modem_online(transport))
		return 0;
	if (status)
		return status;
	return socket_receive(transport->socket, data, size, SOCKET_RECEIVE_NONE);
}

static ssize_t
modem_write(void *context, const void *data, size_t size, int64_t timeout)
{
	struct dmodem_transport *transport = context;
	unsigned events;
	int status = socket_wait(transport->socket, SOCKET_WAIT_WRITABLE, timeout, &events);
	if (!modem_online(transport))
		return 0;
	if (status)
		return status;
	return socket_send(transport->socket, data, size);
}

static void
modem_interrupt(void *context)
{
	struct dmodem_transport *transport = context;
	(void)socket_shutdown(transport->socket, SOCKET_SHUTDOWN_BOTH);
}

static void
modem_destroy(void *context)
{
	struct dmodem_transport *transport = context;
	/* Both connection workers have stopped. Join the embedded thread before
	 * closing our descriptor and freeing the callback's context. */
	if (transport->modem) {
		dmodem_embed_stop(transport->modem);
		if (socket_handle_is_valid(transport->socket))
			socket_close(transport->socket);
		dmodem_embed_free(transport->modem);
	}
	st_voipms_stop(transport->billing);
	free(transport);
}

static const struct st_connection_transport_ops operations = {
	.read = modem_read,
	.write = modem_write,
	.interrupt = modem_interrupt,
	.destroy = modem_destroy,
};

static int
account_password(const struct st_connection_hooks *hooks, struct st_secret_result *secret, bool api)
{
	const char *user = api ? st_settings.voipms_email : st_settings.sip_user;
	const char *ref = api ? st_settings.voipms_password_ref : st_settings.sip_password_ref;
	if (!*user)
		return 0;
	if (*ref) {
		struct st_secret_job *job = NULL;
		int status = api ? st_secret_start_voipms(&job, ST_SECRET_READ, user, ref, "")
		                 : st_secret_start_sip(&job, ST_SECRET_READ, st_settings.sip_domain, user, ref, "");
		if (status)
			return status;
		while (!st_secret_ready(job)) {
			if (st_connection_cancelled(hooks, ST_CONNECTION_SETUP_AUTHENTICATING)) {
				st_secret_finish(&job, NULL);
				return IO_ERROR_CANCELLED;
			}
			const struct timespec pause = {0, 20000000};
			(void)st_thread_sleep(&pause, NULL);
		}
		st_secret_finish(&job, secret);
		return secret->status;
	}
	if (!hooks || !hooks->prompt)
		return IO_ERROR_PASSWORD_REQUIRED;
	char *password = NULL;
	char message[sizeof(st_settings.voipms_email) + 32];
	if (api)
		snprintf(message, sizeof(message), "API password for %s", user);
	else
		snprintf(message, sizeof(message), "Password for %s@%s", user, st_settings.sip_domain);
	int status = hooks->prompt(hooks->ui_context, api ? "VoIP.ms API" : "SIP Account", message, "",
	    ST_PROFILE_PASSWORD_MAX, true, &password);
	if (!status && !password)
		return IO_ERROR_CANCELLED;
	if (password) {
		size_t size = strlen(password);
		if (size >= sizeof(secret->password))
			status = IO_ERROR_OUT_OF_RANGE;
		if (!status)
			memcpy(secret->password, password, size + 1);
		st_crypto_clear(password, size);
		free(password);
	}
	return status;
}

/* Each result ends with CR LF. Read exactly through the LF so that the
 * first byte following CONNECT belongs to the input worker. */
static int
command(struct dmodem_transport *transport, const struct st_connection_hooks *hooks,
    enum st_connection_setup_phase phase, const char *text, const char **detail)
{
	bool dialing = phase == ST_CONNECTION_SETUP_DIALING;
	struct st_deadline deadline;
	int status = st_deadline_start(&deadline, dialing ? 90000 : 10000);
	if (status)
		return status;
	char line[ST_SETTINGS_VALUE_MAX + 1];
	size_t length = 0, sent = 0, size = strlen(text);
	for (;;) {
		if (st_connection_cancelled(hooks, phase))
			return IO_ERROR_CANCELLED;
		if (dialing && atomic_load(&transport->sip_status) == SIP_REMOTE_HANGUP) {
			*detail = "NO CARRIER";
			return IO_ERROR_PROTOCOL;
		}
		int64_t left;
		status = st_deadline_remaining_ms(&deadline, &left);
		if (status || !left)
			return status ? status : IO_ERROR_TIMED_OUT;
		bool writing = sent < size;
		unsigned events;
		status = socket_wait(transport->socket, writing ? SOCKET_WAIT_WRITABLE : SOCKET_WAIT_READABLE,
		    left < 100 ? left : 100, &events);
		if (status == IO_ERROR_TIMED_OUT || status == IO_ERROR_INTERRUPTED)
			continue;
		if (status)
			return status;
		char byte;
		ssize_t n = writing ? socket_send(transport->socket, text + sent, size - sent)
		                    : socket_receive(transport->socket, &byte, 1, SOCKET_RECEIVE_NONE);
		if (n == IO_ERROR_WOULD_BLOCK || n == IO_ERROR_INTERRUPTED)
			continue;
		if (n <= 0)
			return n ? (int)n : IO_ERROR_NOT_CONNECTED;
		if (writing) {
			sent += (size_t)n;
			continue;
		}
		if (byte == '\r')
			continue;
		if (byte != '\n') {
			if (length == sizeof(line) - 1)
				return IO_ERROR_MESSAGE_TOO_LARGE;
			line[length++] = byte;
			continue;
		}
		line[length] = 0;
		length = 0;
		if ((!dialing && !strcmp(line, "OK")) ||
		    (dialing && !strncmp(line, "CONNECT", 7) && (!line[7] || line[7] == ' ')))
			return 0;
		static const char *const failures[] = {
			"ERROR", "NO CARRIER", "NO DIALTONE", "NO DIAL TONE", "BUSY", "NO ANSWER", "BLACKLISTED"
		};
		for (size_t i = 0; i < sizeof(failures) / sizeof(*failures); ++i) {
			if (!strcmp(line, failures[i])) {
				*detail = failures[i];
				return IO_ERROR_PROTOCOL;
			}
		}
	}
}

static const char *
sip_reason(int code)
{
	switch (code) {
		case 401: return "Unauthorized";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 407: return "Proxy Authentication Required";
		case 408: return "Request Timeout";
		case 480: return "Temporarily Unavailable";
		case 484: return "Address Incomplete";
		case 486: return "Busy Here";
		case 488: return "Not Acceptable Here";
		case 500: return "Server Internal Error";
		case 503: return "Service Unavailable";
		case 603: return "Decline";
		default: return "";
	}
}

static bool
single_line(const char *text)
{
	for (; *text; ++text)
		if ((unsigned char)*text < ' ' || *text == 127)
			return false;
	return true;
}
#endif

bool
st_connection_estimated_cost(st_connection_t *connection, uint64_t *micro_usd)
{
#ifdef ST_HAVE_DMODEM
	uint64_t now;
	if (connection && connection->operations == &operations && !st_time_monotonic_ms(&now)) {
		struct dmodem_transport *transport = connection->transport;
		return st_voipms_cost(transport->billing, now, micro_usd);
	}
#else
	(void)connection;
	(void)micro_usd;
#endif
	return false;
}

int
st_connection_connect_dmodem(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error)
{
#ifndef ST_HAVE_DMODEM
	(void)result;
	(void)profile;
	(void)hooks;
	return st_connection_fail(error, IO_ERROR_NOT_SUPPORTED, ST_CONNECTION_SETUP_NONE,
	    "This build does not include D-Modem support.");
#else
	enum st_connection_setup_phase phase = ST_CONNECTION_SETUP_INITIALIZING_MODEM;
	if (!result || !profile || profile->connection_type != ST_CONNECTION_DMODEM ||
	    !*profile->address || !single_line(profile->address))
		return st_connection_fail(error, IO_ERROR_INVALID_ARGUMENT, phase, "Invalid D-Modem destination.");
	const char *init_string = *profile->dmodem_init ? profile->dmodem_init : st_settings.dmodem_init;
	if (!single_line(init_string))
		return st_connection_fail(error, IO_ERROR_INVALID_ARGUMENT, phase, "Invalid D-Modem init string.");
	bool has_scheme = ascii_case_starts_with(profile->address, "sip:")
	                  || ascii_case_starts_with(profile->address, "sips:");
	bool bare_uri = !has_scheme && strchr(profile->address, '@') != NULL;
	if (!single_line(st_settings.sip_domain) || !single_line(st_settings.sip_user)
	    || !!*st_settings.sip_domain != !!*st_settings.sip_user
	    || (!*st_settings.sip_user && !has_scheme && !bare_uri))
		return st_connection_fail(error, IO_ERROR_INVALID_ARGUMENT, phase,
		    "Set the SIP domain and username in Program Settings or dial a SIP URI anonymously.");
	if (st_connection_cancelled(hooks, phase))
		return st_connection_fail(error, IO_ERROR_CANCELLED, phase, "Connection cancelled.");
	struct dmodem_transport *transport = calloc(1, sizeof(*transport));
	if (!transport)
		return st_connection_fail(error, IO_ERROR_OUT_OF_MEMORY, phase, "Cannot allocate D-Modem.");
	transport->socket = SOCKET_HANDLE_INVALID;
	atomic_init(&transport->lost_carrier, false);
	atomic_init(&transport->sip_status, 0);
	atomic_init(&transport->speaker.enabled, false);
	bool play_sound = st_settings.dmodem_sound && hooks && hooks->modem_audio;

	struct st_secret_result secret = {0};
	const char *detail = "Cannot read the SIP password. Check the SIP account in Program Settings.";
	phase = ST_CONNECTION_SETUP_AUTHENTICATING;
	int status = account_password(hooks, &secret, false);
	char diagnostic[256];
	struct st_voipms_destination dest;
	bool voipms = st_voipms_prepare_destination(st_settings.sip_domain, profile, st_settings.voipms_value, &dest);
	const char *address = voipms && *dest.dial ? dest.dial : profile->address;
	if (!status && voipms && *st_settings.voipms_email) {
		struct st_secret_result api = {0};
		if (!account_password(hooks, &api, true))
			transport->billing = st_voipms_start(dest.number, st_settings.voipms_email, api.password,
			    dest.value_route, st_webget_query);
		st_secret_result_dispose(&api);
	}
	if (!status) {
		phase = ST_CONNECTION_SETUP_INITIALIZING_MODEM;
		dmodem_embed_config cfg;
		dmodem_embed_config_init(&cfg);
		cfg.sip_user = st_settings.sip_user;
		cfg.sip_domain = st_settings.sip_domain;
		cfg.sip_password = secret.password;
		cfg.sip_port = st_settings.sip_port;
		cfg.sip_listen = 0;
		cfg.log_level = 1;
		/* CONFIRMED and DISCONNECTED are level 3, full SIP traces are level 4. */
		cfg.sip_log_level = 3;
		transport->modem = dmodem_embed_new();
		detail = "Cannot start D-Modem. Only one D-Modem call can be active.";
		status = IO_ERROR_IO;
		if (transport->modem) {
			dmodem_embed_on_log(transport->modem, modem_log, transport);
			if (play_sound)
				dmodem_embed_on_audio(transport->modem, st_dmodem_audio_push, &transport->speaker);
			int fd = dmodem_embed_start(transport->modem, &cfg);
			if (fd >= 0) {
				transport->socket = (socket_handle_t)fd;
				status = 0;
			}
		}
	}
	st_secret_result_dispose(&secret);
	if (!status) {
		detail = "D-Modem initialization failed. Check the local SIP port and initialization string.";
		char init[sizeof(st_settings.dmodem_init) + 1];
		snprintf(init, sizeof(init), "%s\r", *init_string ? init_string : "ATX3");
		status = command(transport, hooks, phase, init, &detail);
	}
	if (!status) {
		/* D-Modem includes the T of ATDT in a SIP user. Supply the scheme
		 * for user@host so names starting with L or S1 cannot trigger
		 * Hayes redial or stored-number commands. */
		char dial[ST_PROFILE_ADDRESS_MAX + sizeof("ATDsip:\r")];
		snprintf(dial, sizeof(dial), "ATD%s%s\r", bare_uri ? "sip:" : "", address);
		phase = ST_CONNECTION_SETUP_DIALING;
		detail = "D-Modem could not establish a connection.";
		if (play_sound) {
			if (hooks->owner_waiting)
				hooks->owner_waiting(true);
			st_dmodem_audio_start(&transport->speaker, hooks->modem_audio);
			if (hooks->owner_waiting)
				hooks->owner_waiting(false);
		}
		st_connection_log_hooks(hooks, "D-Modem", ST_CONNECTION_LOG_INFO, "Dialing over SIP");
		status = command(transport, hooks, phase, dial, &detail);
		if (play_sound)
			st_dmodem_audio_stop(&transport->speaker);
		int sip = atomic_load(&transport->sip_status);
		if (sip == SIP_ANSWERED || sip == SIP_REMOTE_HANGUP)
			st_connection_log_hooks(hooks, "D-Modem", ST_CONNECTION_LOG_INFO, "SIP call answered");
		if (status && status != IO_ERROR_CANCELLED && sip) {
			if (sip == SIP_REMOTE_HANGUP) {
				st_connection_log_hooks(hooks, "D-Modem", ST_CONNECTION_LOG_INFO, "Remote hung up (SIP BYE)");
				snprintf(diagnostic, sizeof(diagnostic),
				    "%s (SIP call answered, remote hung up before CONNECT)", detail);
			}
			else if (sip == SIP_ANSWERED && !strcmp(detail, "NO ANSWER"))
				snprintf(diagnostic, sizeof(diagnostic), "SIP call answered, no modem response (%s)", detail);
			else if (sip == SIP_ANSWERED)
				snprintf(diagnostic, sizeof(diagnostic), "%s (SIP call answered)", detail);
			else if (sip == SIP_REALM_MISMATCH)
				snprintf(diagnostic, sizeof(diagnostic), "%s (SIP authentication realm mismatch)", detail);
			else if (sip == SIP_NO_STATUS)
				snprintf(diagnostic, sizeof(diagnostic), "%s (SIP call failed without a response code)", detail);
			else {
				const char *reason = sip_reason(sip);
				snprintf(diagnostic, sizeof(diagnostic), "%s (SIP %d%s%s)", detail, sip,
				    *reason ? " " : "", reason);
			}
			detail = diagnostic;
		}
	}
	if (status) {
		modem_destroy(transport);
		if (status == IO_ERROR_CANCELLED)
			detail = "Connection cancelled.";
		else
			st_connection_log_hooks(hooks, "D-Modem", ST_CONNECTION_LOG_ERROR, "%s", detail);
		return st_connection_fail(error, status, phase, detail);
	}
	if (hooks)
		transport->hooks = *hooks;
	st_connection_log_hooks(hooks, "D-Modem", ST_CONNECTION_LOG_INFO, "Connected");
	return st_connection_start(result, transport, &operations, "D-Modem", hooks, NULL, error);
#endif
}
