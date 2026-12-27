/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */
#include <sys/types.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "st_connection.h"
#include "st_sftp.h"
#include "st_threads.h"
#include "string_compat.h"

#define CHECK(e)                                                              \
	do {                                                                  \
		if (!(e)) {                                                   \
			fprintf(stderr, "SSH client %d: %s\n", __LINE__, #e); \
			return 1;                                             \
		}                                                             \
	} while (0)

/* Disposable cryptlib keyset generated with the 1.9 ssh_key label and
 * cryptAddPrivateKey. Expected text from its public SPKI via ssh-keygen -i. */
static const char original_rsa[] =
    "ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAAAwQC/vDJa6iq1Y2T1m2Ua15S3E7T6ujWt/zcDx027fQhx"
    "x3wUtW979wvE88lDGlK4ci906l1YuP2N2F+5yzaJlpe2jJ4hpIeA9HDwXBeJPNT79GqKBzpMJOnepSYS"
    "gQid3YYCPFJgLaE3lZcHXuqZDFQiizGUTqHUjoEU7qisr/I/VjACqUN1PGnbWzCmCHBnAbg4fKCUO6f9"
    "/09lrHroAkmN1tAW0Lcp6xy/VUiCQ7FEm0Ldk9MnVGYDjTt1WF4QwJ8=";
static const char *identity_path;

struct ui_state {
	int                selection, choices, saves, alerts, prompts, errors;
	unsigned           test;
	bool               invalid;
	struct st_profile *profile;
};

struct log_capture {
	atomic_uint errors, warnings, debug, handshakes, authentications, demux_starts;
	atomic_bool invalid;
};

static void
capture_log(void *context, enum st_connection_log_level level, const char *source, const char *message)
{
	struct log_capture *log = context;
	if (source == NULL || strcmp(source, "SSH") != 0)
		return;
	if (message == NULL || strstr(message, "secret") != NULL || strstr(message, "654321") != NULL) {
		atomic_store(&log->invalid, true);
		return;
	}
	if (level == ST_CONNECTION_LOG_ERROR)
		atomic_fetch_add(&log->errors, 1);
	else if (level == ST_CONNECTION_LOG_WARNING)
		atomic_fetch_add(&log->warnings, 1);
	else if (level == ST_CONNECTION_LOG_DEBUG)
		atomic_fetch_add(&log->debug, 1);
	else
		atomic_store(&log->invalid, true);
	if (strstr(message, "Handshake complete:") != NULL)
		atomic_fetch_add(&log->handshakes, 1);
	if (strstr(message, "Authentication completed with ") != NULL)
		atomic_fetch_add(&log->authentications, 1);
	if (strstr(message, "Connection demultiplexer started") != NULL)
		atomic_fetch_add(&log->demux_starts, 1);
}

static void
alert(void *context, const char *title, const char *message)
{
	struct ui_state *ui = context;
	++ui->alerts;
	if ((strcmp(title, "SSH Keyboard-Interactive") != 0 || strcmp(message, "Authentication") != 0)
	    && (strcmp(title, "SSH Banner") != 0 || strcmp(message, "Fixture banner") != 0))
		ui->invalid = true;
}

static int
prompt(void *context, const char *title, const char *message, const char *initial, size_t limit, bool masked,
    char **result)
{
	struct ui_state *ui = context;
	(void)initial;
	(void)limit;
	++ui->prompts;
	if (!masked)
		ui->invalid = true;
	if (ui->test == 9 || ui->test == 10 || (ui->test >= 23 && ui->test <= 25)) {
		const char *expected = ui->test == 10 || ((ui->test == 24 || ui->test == 25) && ui->prompts == 1)
		                           ? "Password: "
		                           : "OTP: ";
		if (strcmp(title, "SSH Keyboard-Interactive") != 0 || strcmp(message, expected) != 0)
			ui->invalid = true;
		if (ui->test == 25 && ui->prompts == 2)
			return IO_ERROR_CANCELLED;
		*result = strdup((ui->test == 24 || ui->test == 25) && ui->prompts == 1 ? "secret" : "654321");
	}
	else if (ui->test == 14) {
		if (strcmp(title, "SSH Password") != 0
		    || strcmp(message, ui->prompts == 1 ? "Enter password." : "Incorrect password. Try again.")
		           != 0)
			ui->invalid = true;
		*result = strdup(ui->prompts == 1 ? "wrong" : "secret");
	}
	else
		return IO_ERROR_PASSWORD_REQUIRED;
	return *result == NULL ? IO_ERROR_OUT_OF_MEMORY : 0;
}

static pid_t fixture_child;

static void
cleanup_fixture(void)
{
	if (fixture_child > 0) {
		(void)kill(fixture_child, SIGTERM);
		(void)waitpid(fixture_child, NULL, 0);
	}
}

static int
choice(void *context, const char *title, const char *message, const char *const *choices, size_t count)
{
	struct ui_state *ui = context;
	(void)message;
	if (strcmp(title, "SSH error") == 0) {
		++ui->errors;
		return 0;
	}
	++ui->choices;
	if (ui->test == 12 || ui->test == 13) {
		CHECK(strstr(title, "Weak host key") != NULL && count == 2 && strcmp(choices[0], "Disconnect") == 0
		      && strcmp(choices[1], "Accept") == 0);
		return ui->test == 12 ? 1 : 0;
	}
	CHECK(strcmp(title, "Fingerprint Changed") == 0 && count == 3 && strcmp(choices[0], "Disconnect") == 0
	      && strcmp(choices[1], "Update") == 0 && strcmp(choices[2], "Ignore") == 0);
	return ui->selection;
}

static int
save_key(void *context, const uint8_t key[32], bool explicit_update)
{
	struct ui_state *ui = context;
	CHECK(explicit_update == (ui->test == 4));
	++ui->saves;
	memcpy(ui->profile->ssh_fingerprint, key, 32);
	ui->profile->ssh_fingerprint_size = 32;
	return 0;
}

static int
read_text(st_connection_t *connection, const char *expected)
{
	char   buffer[16];
	size_t size = strlen(expected), used = 0;
	while (used < size) {
		CHECK(st_connection_process_requests(connection) == 0);
		ssize_t n = st_connection_receive(connection, buffer + used, size - used, 5000);
		CHECK(n > 0);
		used += (size_t)n;
	}
	CHECK(memcmp(buffer, expected, size) == 0);
	return 0;
}

static int
read_bulk(st_connection_t *connection)
{
	uint8_t      bytes[4096];
	const size_t size = 6 * 1024 * 1024;
	/* Let SSH fill its receive buffer, then keep the application slower
	 * than the peer so window replenishment must account for queued data. */
	const struct timespec initial_delay = {0, 100000000};
	const struct timespec delay         = {0, 1000000};
	(void)st_thread_sleep(&initial_delay, NULL);
	for (size_t used = 0; used < size;) {
		CHECK(st_connection_process_requests(connection) == 0);
		ssize_t n = st_connection_receive(connection, bytes, sizeof(bytes), 5000);
		CHECK(n > 0 && (size_t)n <= size - used);
		for (size_t i = 0; i < (size_t)n; ++i) {
			size_t offset = used + i;
			CHECK(bytes[i] == (uint8_t)(offset ^ (offset >> 8) ^ (offset >> 16)));
		}
		used += (size_t)n;
		(void)st_thread_sleep(&delay, NULL);
	}
	return 0;
}

static int
write_bulk(st_connection_t *connection)
{
	uint8_t      bytes[16384];
	const size_t size = 6 * 1024 * 1024;
	for (size_t used = 0; used < size; used += sizeof(bytes)) {
		for (size_t i = 0; i < sizeof(bytes); ++i) {
			size_t offset = used + i;
			bytes[i] = (uint8_t)(0xa5 ^ offset ^ (offset >> 8) ^ (offset >> 16));
		}
		for (size_t sent = 0; sent < sizeof(bytes);) {
			ssize_t n = st_connection_send(connection, bytes + sent, sizeof(bytes) - sent, 5000);
			CHECK(n > 0 && (size_t)n <= sizeof(bytes) - sent);
			sent += (size_t)n;
		}
	}
	return 0;
}

static int
await_sftp(st_connection_t *connection, const struct st_sftp_provider *p, struct st_sftp_response *response)
{
	for (unsigned i = 0; i < 200; ++i) {
		CHECK(st_connection_process_requests(connection) == 0);
		int n = p->poll(p->context, response, 25);
		CHECK(n >= 0);
		if (n == 1)
			return 0;
	}
	CHECK(false);
	return 1;
}

static int
sftp_rpc(st_connection_t *connection, const struct st_sftp_provider *p, struct st_sftp_request request,
    struct st_sftp_response *response)
{
	uint64_t id;
	CHECK(p->submit(p->context, &request, &id) == 0);
	CHECK(await_sftp(connection, p, response) == 0);
	CHECK(response->request_id == id);
	return 0;
}

static int
exercise_sftp(st_connection_t *connection, unsigned test)
{
	const struct st_sftp_provider *p = st_connection_sftp(connection);
	struct st_sftp_response        r;
	uint64_t                       first, second, handle;
	CHECK(p != NULL && !p->available(p->context));
	CHECK(p->public_directory(p->context) == NULL && !p->long_name_extension(p->context));
	/* The server rejects any subsystem request during this idle window. */
	CHECK(read_text(connection, "idle") == 0);
	char *key = st_connection_ssh_public_key();
	CHECK(key != NULL && strncmp(key, "ssh-ed25519 ", 12) == 0);
	free(key);
	struct st_sftp_request q = {.operation = ST_SFTP_START};
	CHECK(p->submit(p->context, &q, &first) == 0);
	if (test == 20) {
		CHECK(read_text(connection, "init") == 0);
		p->cancel_all(p->context);
		CHECK(!p->available(p->context));
		return 0;
	}
	if (test != 19)
		CHECK(p->submit(p->context, &q, &second) == 0);
	CHECK(await_sftp(connection, p, &r) == 0 && r.request_id == first);
	if (test == 19) {
		CHECK(r.kind == ST_SFTP_RESULT_ERROR && !p->available(p->context));
		CHECK(p->submit(p->context, &q, &second) == IO_ERROR_NOT_CONNECTED);
		CHECK(read_text(connection, "usable") == 0);
		CHECK(st_connection_send(connection, "q", 1, 1000) == 1);
		return 0;
	}
	CHECK(r.kind == ST_SFTP_RESULT_STARTED);
	CHECK(await_sftp(connection, p, &r) == 0 && r.request_id == second && r.kind == ST_SFTP_RESULT_STARTED);
	CHECK(p->available(p->context) && p->long_name_extension(p->context));
	CHECK(strcmp(p->public_directory(p->context), "/public") == 0);
	if (test == 21) {
		CHECK(sftp_rpc(connection, p,
			  (struct st_sftp_request) {.operation = ST_SFTP_OPEN, .path = "/remote.bin", .flags = 1},
			  &r)
		          == 0
		      && r.kind == ST_SFTP_RESULT_HANDLE);
		handle = r.handle;
		CHECK(sftp_rpc(connection, p,
			  (struct st_sftp_request) {.operation = ST_SFTP_READ, .handle = handle, .size = 32}, &r)
		      == 0);
		CHECK(r.kind == ST_SFTP_RESULT_ERROR && r.transient);
		return 0;
	}
	CHECK(sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_REALPATH, .path = "."}, &r)
	      == 0);
	CHECK(r.kind == ST_SFTP_RESULT_STRING && r.size == 1 && memcmp(r.data, "/", 1) == 0);
	CHECK(sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_OPENDIR, .path = "/"}, &r)
	      == 0);
	CHECK(r.kind == ST_SFTP_RESULT_HANDLE);
	handle = r.handle;
	CHECK(
	    sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_READDIR, .handle = handle}, &r)
	    == 0);
	CHECK(r.kind == ST_SFTP_RESULT_ENTRIES && r.entry_count == 1);
	CHECK(strcmp(r.entries[0].name, "remote.bin") == 0
	      && strcmp(r.entries[0].long_name, "Friendly fixture") == 0);
	CHECK(
	    r.entries[0].hash_size == 20 && r.entries[0].has_long_description && r.entries[0].stat.size == 90000);
	CHECK(
	    sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_READDIR, .handle = handle}, &r)
	        == 0
	    && r.kind == ST_SFTP_RESULT_EOF);
	CHECK(sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_CLOSE, .handle = handle}, &r)
	          == 0
	      && r.kind == ST_SFTP_RESULT_OK);
	CHECK(
	    sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_READDIR, .handle = handle}, &r)
	        == 0
	    && r.kind == ST_SFTP_RESULT_ERROR);
	CHECK(sftp_rpc(connection, p,
		  (struct st_sftp_request) {.operation = ST_SFTP_DESCRIPTIONS, .path = "/remote.bin"}, &r)
	      == 0);
	CHECK(r.kind == ST_SFTP_RESULT_STRING && r.size == 16 && memcmp(r.data, "Long description", 16) == 0);
	CHECK(
	    sftp_rpc(connection, p,
		(struct st_sftp_request) {.operation = ST_SFTP_OPEN, .path = "/new.bin", .flags = 1 | 2 | 8 | 16},
		&r)
	        == 0
	    && r.kind == ST_SFTP_RESULT_HANDLE);
	handle                = r.handle;
	const uint8_t bytes[] = {0, 255, 127, 'x'};
	CHECK(sftp_rpc(connection, p,
		  (struct st_sftp_request) {.operation = ST_SFTP_WRITE,
		      .handle                          = handle,
		      .data                            = bytes,
		      .size                            = sizeof(bytes)},
		  &r)
	          == 0
	      && r.kind == ST_SFTP_RESULT_OK);
	CHECK(sftp_rpc(connection, p,
		  (struct st_sftp_request) {.operation = ST_SFTP_READ, .handle = handle, .size = 32}, &r)
	      == 0);
	CHECK(r.kind == ST_SFTP_RESULT_BYTES && r.size == sizeof(bytes)
	      && memcmp(r.data, bytes, sizeof(bytes)) == 0);
	CHECK(sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_CLOSE, .handle = handle}, &r)
	      == 0);
	CHECK(sftp_rpc(connection, p,
		  (struct st_sftp_request) {.operation = ST_SFTP_SET_MTIME,
		      .path                            = "/new.bin",
		      .modified_time                   = 123456},
		  &r)
	          == 0
	      && r.kind == ST_SFTP_RESULT_OK);
	CHECK(sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_STAT, .path = "/new.bin"}, &r)
	          == 0
	      && r.stat.modified_time == 123456 && r.stat.size == 4);
	CHECK(sftp_rpc(connection, p,
		  (struct st_sftp_request) {.operation = ST_SFTP_RENAME,
		      .path                            = "/new.bin",
		      .second_path                     = "/renamed.bin"},
		  &r)
	          == 0
	      && r.kind == ST_SFTP_RESULT_OK);
	CHECK(sftp_rpc(connection, p,
		  (struct st_sftp_request) {.operation = ST_SFTP_REMOVE, .path = "/renamed.bin"}, &r)
	          == 0
	      && r.kind == ST_SFTP_RESULT_OK);
	CHECK(sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_STAT, .path = "/renamed.bin"},
		  &r)
	          == 0
	      && r.kind == ST_SFTP_RESULT_ERROR && r.error_code == 0 && r.server_status == 2);
	CHECK(
	    sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_MKDIR, .path = "/dir"}, &r) == 0
	    && r.kind == ST_SFTP_RESULT_OK);
	CHECK(
	    sftp_rpc(connection, p, (struct st_sftp_request) {.operation = ST_SFTP_RMDIR, .path = "/dir"}, &r) == 0
	    && r.kind == ST_SFTP_RESULT_OK);
	if (test == 18) {
		for (unsigned i = 0; i < 100 && st_connection_is_connected(connection); ++i) {
			const struct timespec delay = {.tv_nsec = 10000000};
			(void)st_thread_sleep(&delay, NULL);
		}
		CHECK(!st_connection_is_connected(connection) && st_connection_auxiliary_alive(connection));
	}
	return 0;
}

static int
run(const char *fixture, unsigned test, int log_level)
{
	int                pipefd[2], child_status;
	pid_t              child;
	char               port[16];
	size_t             used = 0;
	struct st_profile  profile;
	struct log_capture log;
	atomic_init(&log.errors, 0);
	atomic_init(&log.warnings, 0);
	atomic_init(&log.debug, 0);
	atomic_init(&log.handshakes, 0);
	atomic_init(&log.authentications, 0);
	atomic_init(&log.demux_starts, 0);
	atomic_init(&log.invalid, false);
	struct ui_state ui = {.selection = test == 3 ? 2 : test == 4 ? 1 : 0, .profile = &profile, .test = test};
	struct st_connection_hooks hooks = {
	    .ssh_key_file     = identity_path,
	    .choice           = choice,
	    .remember_hostkey = save_key,
	    .ui_context       = &ui,
	    .alert            = alert,
	    .prompt           = prompt,
	    .log              = capture_log,
	    .log_context      = &log,
	};
	const struct st_screen_geometry screen = {80, 25, 640, 400}, resized = {120, 40, 960, 640};
	struct st_connection_error      error      = {0};
	st_connection_t                *connection = NULL;
	static const uint8_t            keys[]     = {'x', 3, 255, '\r', '\n'};
	char                           *authorized = test == 42 ? st_connection_ssh_public_key() : NULL;
	CHECK(test != 42 || authorized != NULL);
	CHECK(pipe(pipefd) == 0);
	child = fork();
	CHECK(child >= 0);
	if (child == 0) {
		close(pipefd[0]);
		(void)dup2(pipefd[1], STDOUT_FILENO);
		close(pipefd[1]);
		execl(fixture, fixture,
		    test == 1                                ? "none"
		    : test == 2                              ? "keyboard"
		    : test == 8                              ? "rekey"
		    : test == 9                              ? "keyboard-otp"
		    : test == 10                             ? "keyboard-repeat"
		    : test == 11                             ? "banner"
		    : test == 12 || test == 13 || test == 15 ? "weak"
		    : test == 14                             ? "retry"
		    : test == 16                             ? "bad-handshake"
		    : test == 17                             ? "sftp"
		    : test == 18                             ? "sftp-shell-close"
		    : test == 19                             ? "sftp-unsupported"
		    : test == 20                             ? "sftp-no-version"
		    : test == 21                             ? "sftp-drop"
		    : test == 22                             ? "bulk"
		    : test == 23                             ? "partial"
		    : test == 24                             ? "keyboard-multi"
		    : test == 25                             ? "keyboard-multi-cancel"
		    : test == 26                             ? "keyboard-zero"
		    : test == 27                             ? "publickey-reject"
		    : test == 28                             ? "gcm"
		    : test == 31                             ? "window"
		    : test == 33                             ? "keyboard-window"
		    : test == 34                             ? "window-password"
		    : test == 36                             ? "keyboard-multi"
		    : test == 37                             ? "publickey"
		    : test == 38                             ? "partial"
		    : test == 39 || test == 41               ? "cipher-cbc"
		    : test == 40                             ? "cipher-both"
		    : test == 42                             ? "window-key"
		    : test == 43                             ? "window-fallback"
		    : test == 30                             ? "publickey-rsa"
		    : test == 29                             ? "gcm-openssh"
		                                             : "password",
		    test == 30 ? original_rsa : authorized, (char *)NULL);
		_exit(127);
	}
	free(authorized);
	fixture_child = child;
	close(pipefd[1]);
	for (;;) {
		struct pollfd p = {.fd = pipefd[0], .events = POLLIN};
		CHECK(used + 1 < sizeof(port) && poll(&p, 1, 15000) > 0);
		CHECK(read(pipefd[0], port + used, 1) == 1);
		if (port[used++] == '\n')
			break;
	}
	close(pipefd[0]);
	port[used] = '\0';
	st_profile_init(&profile);
	profile.connection_type = test == 1 || test == 7 ? ST_CONNECTION_SSH_NO_AUTH : ST_CONNECTION_SSH;
	profile.encoding        = ST_PROFILE_ENCODING_UTF8;
	strcpy(profile.address, "127.0.0.1");
	strcpy(profile.username, "guest");
	strcpy(profile.terminal_name, "ansi");
	strcpy(profile.password, test == 6 || test == 14 ? "wrong" : "secret");
	profile.hide_popups        = test == 15;
	profile.protocol_log_level = log_level;
	profile.port               = (uint16_t)strtoul(port, NULL, 10);
	if ((test >= 3 && test <= 5) || test == 35 || test == 41) {
		memset(profile.ssh_fingerprint, 0xa5, 32);
		profile.ssh_fingerprint_size = 32;
	}
	if (test >= 39 && test <= 41) {
		struct st_connection_detection detection;
		profile.ssh_allow_aes128_cbc = test == 40;
		CHECK(st_connection_detect(&profile, &hooks, &detection, NULL) == 0);
		CHECK(detection.type == ST_CONNECTION_SSH && !detection.force_binary);
		CHECK(detection.ssh_cipher_known == (test != 41));
		CHECK(detection.ssh_allow_aes128_cbc == (test == 39));
		const uint8_t empty[32] = {0};
		CHECK((memcmp(detection.ssh_fingerprint, empty, sizeof(empty)) != 0) == (test != 41));
		CHECK(!ui.prompts && !ui.choices && !ui.saves);
		CHECK(waitpid(child, &child_status, 0) == child && WIFEXITED(child_status)
		      && WEXITSTATUS(child_status) == 0);
		fixture_child = 0;
		st_profile_dispose(&profile);
		return 0;
	}
	if (test >= 31) {
		bool early = true;
		if (test == 31 || test == 32) {
			strcpy(profile.username, "Guest");
			profile.password[0] = '\0';
		}
		if (test == 42)
			profile.password[0] = '\0';
		hooks.choice = NULL;
		int status   = st_connection_probe_ssh(&profile, &hooks, test >= 42, &early, &error);
		if (test == 31 || test == 33 || test == 34 || test >= 42)
			CHECK(status == 0 && !early);
		else {
			CHECK(status == (test >= 36 ? IO_ERROR_NOT_SUPPORTED : IO_ERROR_PERMISSION_DENIED) && early);
			CHECK(error.phase == (test == 35 ? ST_CONNECTION_SETUP_NEGOTIATING
			                                 : ST_CONNECTION_SETUP_AUTHENTICATING));
			CHECK(strstr(error.detail, test == 35 ? "host key" : "authentication") != NULL);
		}
		CHECK(!ui.prompts && !ui.choices);
		CHECK(waitpid(child, &child_status, 0) == child && WIFEXITED(child_status)
		      && WEXITSTATUS(child_status) == 0);
		fixture_child = 0;
		st_profile_dispose(&profile);
		return 0;
	}
	int status = st_connection_connect_ssh(&connection, &profile, &screen, &hooks, &error);
	if (test == 25)
		CHECK(status == IO_ERROR_CANCELLED && connection == NULL);
	else if ((test >= 5 && test <= 7) || test == 13 || test == 15 || test == 16)
		CHECK(status < 0 && connection == NULL);
	else {
		if (status != 0)
			fprintf(stderr, "connect %u: %d %s\n", test, status, error.detail);
		CHECK(status == 0 && connection != NULL);
		if (log_level == ST_PROFILE_LOG_DEBUG) {
			CHECK(atomic_load(&log.handshakes) > 0);
			CHECK(atomic_load(&log.authentications) > 0);
			CHECK(atomic_load(&log.demux_starts) > 0);
		}
		CHECK(read_text(connection, "hello") == 0);
		if (test == 22) {
			CHECK(read_bulk(connection) == 0);
			CHECK(write_bulk(connection) == 0);
		}
		if (test >= 17 && test <= 21) {
			CHECK(exercise_sftp(connection, test) == 0);
		}
		else {
			CHECK(st_connection_update_terminal_size(connection, &resized) == 0);
			CHECK(st_connection_send(connection, keys, sizeof(keys), 5000) == (ssize_t)sizeof(keys));
			CHECK(read_text(connection, "bye") == 0);
		}
		CHECK(st_connection_close(connection) == 0);
	}
	pid_t waited = waitpid(child, &child_status, 0);
	if (waited != child || !WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0)
		fprintf(stderr, "SSH fixture %u: waitpid=%ld child=%ld status=0x%x\n", test, (long)waited,
		    (long)child, waited == child ? child_status : 0);
	CHECK(waited == child && WIFEXITED(child_status) && WEXITSTATUS(child_status) == 0);
	fixture_child = 0;
	CHECK(!ui.invalid);
	CHECK(ui.choices == ((test >= 3 && test <= 5) || test == 12 || test == 13 ? 1 : 0));
	CHECK(ui.saves == (test == 3 || test == 5 || test == 13 || test == 15 || test == 16 ? 0 : 1));
	CHECK(ui.prompts
	      == (test == 9 || test == 10 || test == 23    ? 1
	          : test == 14 || test == 24 || test == 25 ? 2
	          : test == 6                              ? 1
	                                                   : 0));
	bool expect_alert = test == 2 || test == 9 || test == 11 || (test >= 23 && test <= 26);
	CHECK(ui.alerts == (test == 10 ? 2 : expect_alert ? 1 : 0));
	CHECK(ui.errors == (test == 6 || test == 7 || test == 16 ? 1 : 0));
	CHECK(!atomic_load(&log.invalid));
	if (log_level < ST_PROFILE_LOG_DEBUG)
		CHECK(atomic_load(&log.debug) == 0);
	if (log_level <= ST_PROFILE_LOG_ERROR)
		CHECK(atomic_load(&log.warnings) == 0);
	else if (test == 14)
		CHECK(atomic_load(&log.warnings) > 0);
	if (test == 6 && log_level >= ST_PROFILE_LOG_WARNING)
		CHECK(atomic_load(&log.warnings) > 0);
	if (test == 16)
		CHECK(atomic_load(&log.errors) > 0);
	st_profile_dispose(&profile);
	return 0;
}

int
main(int argc, char **argv)
{
	(void)signal(SIGPIPE, SIG_IGN);
	CHECK(atexit(cleanup_fixture) == 0);
	CHECK(argc == 2 || argc == 3 || argc == 5);
	if (argc == 5 && (!strcmp(argv[2], "new") || !strcmp(argv[2], "reload"))) {
		bool create = !strcmp(argv[2], "new");
		identity_path = argv[4];
		if (create)
			(void)remove(identity_path);
		CHECK(run(argv[1], 0, ST_PROFILE_LOG_DEBUG) == 0);
		char *key = st_connection_ssh_public_key();
		CHECK(key && !strncmp(key, "ssh-ed25519 ", 12));
		struct stat st;
		CHECK(stat(identity_path, &st) == 0 && (st.st_mode & 0777) == 0600);
		if (create) {
			/* The global DeuceSSH registry freezes on first use. */
			execl(argv[0], argv[0], argv[1], "reload", key, identity_path, (char *)NULL);
			CHECK(false);
		}
		CHECK(!strcmp(key, argv[3]));
		free(key);
		CHECK(remove(identity_path) == 0);
		return 0;
	}
	if (argc == 5) {
		unsigned char input[2048], after[2048];
		FILE *file = fopen(argv[3], "rb");
		CHECK(file != NULL);
		size_t size = fread(input, 1, sizeof(input), file);
		CHECK(feof(file) && size == 1283 && fclose(file) == 0);
		bool damaged = !strcmp(argv[2], "damaged");
		if (damaged)
			input[957] ^= 1; /* First byte of the MAC. */
		identity_path = argv[4];
		file = fopen(identity_path, "wb");
		CHECK(file != NULL && fwrite(input, 1, size, file) == size && fclose(file) == 0);
		CHECK(run(argv[1], damaged ? 0 : 30, ST_PROFILE_LOG_DEBUG) == 0);
		char *key = st_connection_ssh_public_key();
		CHECK(damaged ? key == NULL : (key != NULL && !strcmp(key, original_rsa)));
		free(key);
		file = fopen(identity_path, "rb");
		CHECK(file != NULL && fread(after, 1, sizeof(after), file) == size && fclose(file) == 0);
		CHECK(!memcmp(input, after, size));
		CHECK(remove(identity_path) == 0);
		return 0;
	}
	if (argc == 3 && !strcmp(argv[2], "window")) {
		for (unsigned test = 31; test <= 43; ++test) {
			fprintf(stderr, "SSH probe fixture %u\n", test);
			CHECK(run(argv[1], test, ST_PROFILE_LOG_DEBUG) == 0);
		}
		return 0;
	}
	if (argc == 3) {
		CHECK(strcmp(argv[2], "bulk") == 0);
		return run(argv[1], 22, ST_PROFILE_LOG_DEBUG);
	}
	for (unsigned test = 0; test < 30; ++test) {
		if (test == 22)
			continue; /* Dedicated bulk-transfer CTest. */
		fprintf(stderr, "SSH fixture %u\n", test);
		CHECK(run(argv[1], test, ST_PROFILE_LOG_DEBUG) == 0);
	}
	const int quieter_levels[] = {ST_PROFILE_LOG_ERROR, ST_PROFILE_LOG_WARNING, ST_PROFILE_LOG_NOTICE,
	    ST_PROFILE_LOG_INFO};
	for (size_t i = 0; i < sizeof(quieter_levels) / sizeof(quieter_levels[0]); ++i) {
		fprintf(stderr, "SSH logging threshold %d\n", quieter_levels[i]);
		CHECK(run(argv[1], 14, quieter_levels[i]) == 0);
		CHECK(run(argv[1], 6, quieter_levels[i]) == 0);
		CHECK(run(argv[1], 16, quieter_levels[i]) == 0);
	}
	return 0;
}
