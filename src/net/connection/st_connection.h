/* Stateful byte-stream connections used by SyncTERM. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_CONNECTION_H_
#define ST_CONNECTION_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "io_error.h"
#include "st_profile.h"
#include "syncterm_types.h"

typedef struct st_connection st_connection_t;
struct st_event;
/* Borrowed auto-reset event for the session owner. Input and disconnection
 * signal it. The owner must finish waiting before closing the connection. */
struct st_event *st_connection_activity(st_connection_t *connection);
struct st_sftp_provider;

/* Borrowed for the connection lifetime; querying never opens a channel. */
const struct st_sftp_provider *st_connection_sftp(st_connection_t *connection);
/* malloc-owned OpenSSH public-key line, or NULL. Never generates a key. */
char *st_connection_ssh_public_key(void);
bool  st_connection_auxiliary_alive(st_connection_t *connection);

enum st_connection_setup_phase {
	ST_CONNECTION_SETUP_NONE,
	ST_CONNECTION_SETUP_RESOLVING,
	ST_CONNECTION_SETUP_CONNECTING,
	ST_CONNECTION_SETUP_OPENING_DEVICE,
	ST_CONNECTION_SETUP_INITIALIZING_MODEM,
	ST_CONNECTION_SETUP_DIALING,
	ST_CONNECTION_SETUP_STARTING_SHELL,
	ST_CONNECTION_SETUP_NEGOTIATING,
	ST_CONNECTION_SETUP_AUTHENTICATING,
	ST_CONNECTION_SETUP_DISCOVERING,
};

enum st_connection_setup_action {
	ST_CONNECTION_SETUP_CONTINUE,
	ST_CONNECTION_SETUP_CANCEL,
};

enum st_connection_log_level {
	ST_CONNECTION_LOG_ERROR,
	ST_CONNECTION_LOG_WARNING,
	ST_CONNECTION_LOG_INFO,
	ST_CONNECTION_LOG_DEBUG,
};

struct st_screen_geometry {
	uint32_t columns;
	uint32_t rows;
	uint32_t pixel_width;
	uint32_t pixel_height;
};

/*
 * Optional POSIX shell environment values. The strings are values only, are
 * borrowed for the duration of connect, and may be NULL or empty to omit the
 * corresponding variable. Inherited TERMCAP and MM_CHARSET values are always
 * removed. Windows shell transports accept this argument but ignore it.
 */
struct st_connection_shell_environment {
	const char *termcap;
	const char *mm_charset;
};

typedef enum st_connection_setup_action (
    *st_connection_setup_fn)(void *context, enum st_connection_setup_phase phase);
typedef void (*st_connection_log_fn)(void *context, enum st_connection_log_level level, const char *source,
    const char *message);

struct st_connection_hooks {
	/* Receive-owner callback at a settled peer ECHO transition, in stream order. */
	void (*peer_echo)(void *context, bool enabled);
	void *peer_echo_context;
	st_connection_setup_fn setup;
	void                  *setup_context;
	st_connection_log_fn   log;
	void                  *log_context;
	/* Deliver all provider diagnostics when the callback filters at a live threshold. */
	bool                   live_log_level;
	/* Setup UI runs on the connecting thread. Prompt returns a malloc-owned
	 * string, or NULL on cancel. Choice returns an index or IO_ERROR_*. */
	int   (*prompt)(void *context, const char *title, const char *message, const char *initial,
	    size_t max_length, bool masked, char **result);
	int   (*choice)(void *context, const char *title, const char *message, const char *const *choices,
	    size_t count);
	void *ui_context;
	/* Optional Ed25519 or RSA client key path, borrowed during setup. */
	const char *ssh_key_file;
	/* Records first contact/migration or the user's explicit Update choice.
	 * Runs during setup or owner-thread process_requests, never on a worker. */
	int (*remember_hostkey)(void *context, const uint8_t fingerprint[32], bool explicit_update);
	/* UI callbacks run only on the owner thread. Help opens the retained
	 * protocol log with these details; status(NULL) clears progress. */
	void (*alert)(void *context, const char *title, const char *message);
	void (*help)(void *context, const char *title, const char *details);
	void (*status)(void *context, const char *message);
	int  (*remember_tls_version)(void *context, int version);
	/* Present only when this entry may persist trust. Returns a malloc-owned
	 * saved filename on success; failure must leave the old trust intact. */
	int (*trust_tls_certificate)(void *context, const char *pem, char **filename);
	/* Paired on the owner thread around audio startup or the modem hangup delay. */
	void (*owner_waiting)(bool waiting);
	/* Optional session audio, borrowed only during D-Modem setup. */
	struct st_audio_runtime *modem_audio;
};

struct st_connection_error {
	int                            code;
	enum st_connection_setup_phase phase;
	uint32_t                       native_error;
	bool                           has_native_error;
	char                           detail[1024];
	bool                           presented;
};

struct st_connection_detection {
	enum st_connection_type type;
	bool                    force_binary;
	bool                    ssh_cipher_known;
	bool                    ssh_allow_aes128_cbc;
	uint8_t                 ssh_fingerprint[32]; /* Test login only, valid when ssh_cipher_known. */
};

/* One-time directory checks. Each closes its own connection and leaves
 * outputs untouched on failure. Only a saved login offers the client
 * key. A manual test sends even a zero-length password. */
int st_connection_detect(const struct st_profile *profile, const struct st_connection_hooks *hooks,
    struct st_connection_detection *detection, struct st_connection_error *error);
int st_connection_probe_ssh(const struct st_profile *profile, const struct st_connection_hooks *hooks,
    bool use_saved_login, bool *early_data, struct st_connection_error *error);

/*
 * Result is unchanged on failure. Profile, shell environment, and the hooks
 * structure may be released on return. Hook contexts remain owned by the
 * caller and must stay valid through close; the log hook may be called by
 * either worker thread.
 * For RLogin and shell, current_screen is the complete current screen when
 * the profile selects CURRENT; the initial terminal height excludes the
 * status row for profiles that reserve one. Other modes obtain their complete
 * screen dimensions from the profile. Custom inherits Program Settings when
 * the profile has no geometry override.
 * On POSIX, a nonempty shell profile address is interpreted by /bin/sh -c;
 * an empty address directly executes the nonempty SHELL path, or /bin/sh when
 * SHELL is absent or empty.
 */
int st_connection_connect_raw(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
/* RLogin starts raw after the server acknowledgement. Server urgent 0x20
 * selects cooked local XON/XOFF handling; 0x10 restores raw immediately. */
int st_connection_connect_rlogin(st_connection_t **result, const struct st_profile *profile,
    const struct st_screen_geometry *current_screen, const struct st_connection_hooks *hooks,
    struct st_connection_error *error);
int st_connection_connect_serial(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
int st_connection_connect_telnet(st_connection_t **result, const struct st_profile *profile,
    const struct st_screen_geometry *current_screen, const struct st_connection_hooks *hooks,
    struct st_connection_error *error);
int st_connection_connect_ssh(st_connection_t **result, const struct st_profile *profile,
    const struct st_screen_geometry *current_screen, const struct st_connection_hooks *hooks,
    struct st_connection_error *error);
int st_connection_connect_ghost(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
int st_connection_connect_mqtt(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
int st_connection_connect_dmodem(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
int st_connection_connect_modem(st_connection_t **result, const struct st_profile *profile,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
int st_connection_connect_shell(st_connection_t **result, const struct st_profile *profile,
    const struct st_screen_geometry              *current_screen,
    const struct st_connection_shell_environment *shell_environment, const struct st_connection_hooks *hooks,
    struct st_connection_error *error);

/*
 * Timeouts are milliseconds: zero polls, -1 waits forever, and values below
 * -1 are invalid. Poll exhaustion is WOULD_BLOCK and a positive timeout
 * expires with TIMED_OUT. Positive short counts are valid.
 */
ssize_t st_connection_send(st_connection_t *connection, const void *data, size_t size, int64_t timeout_ms);
/* Opaque payload bytes retain CR/LF/NUL and still receive transport framing. */
ssize_t st_connection_send_bytes(st_connection_t *connection, const void *data, size_t size, int64_t timeout_ms);
ssize_t st_connection_send_raw(st_connection_t *connection, const void *data, size_t size, int64_t timeout_ms);

enum st_connection_send_kind {
	ST_CONNECTION_SEND_TEXT,
	ST_CONNECTION_SEND_BYTES,
	ST_CONNECTION_SEND_WIRE,
};

/* Poll an indivisible input unit. Returns its full input size or an error,
 * never a positive short count. WIRE bypasses transport payload framing;
 * BYTES preserves the payload and TEXT applies transport text conventions. */
#define ST_CONNECTION_ATOMIC_SEND_MAX 4096U
ssize_t st_connection_try_send_atomic(st_connection_t *connection, const void *data, size_t size,
    enum st_connection_send_kind kind);

/* Cooked RLogin XOFF holds ordinary receive delivery, not raw reads
 * or peeks. pending_raw still counts held bytes. XON, raw mode, or teardown
 * releases the hold; teardown permits draining queued data and final EOF. */
ssize_t st_connection_receive(st_connection_t *connection, void *data, size_t size, int64_t timeout_ms);
/* Transport-decoded input, bypassing local terminal delivery pause. */
ssize_t st_connection_receive_raw(st_connection_t *connection, void *data, size_t size, int64_t timeout_ms);
ssize_t st_connection_peek_raw(st_connection_t *connection, void *data, size_t size);
/* True when ordinary receive can process input (payload or Telnet negotiation). */
bool   st_connection_input_ready(st_connection_t *connection);
/* Service leading Telnet commands while payload delivery is suspended. The
 * receive owner must finish any previously read payload before calling. */
int st_connection_service_input_controls(st_connection_t *connection);
size_t st_connection_pending_raw(st_connection_t *connection);
size_t st_connection_queued(st_connection_t *connection);
bool   st_connection_is_connected(st_connection_t *connection);
/* Runs pending protocol UI on the owner/UI thread, never a worker thread.
 * Terminal loops call this even when no input bytes are available. */
int      st_connection_process_requests(st_connection_t *connection);
uint64_t st_connection_elapsed_ms(st_connection_t *connection);
/* Available only for a rated VoIP.ms call, in millionths of a US dollar. */
bool     st_connection_estimated_cost(st_connection_t *connection, uint64_t *micro_usd);
int      st_connection_request_peer_echo(st_connection_t *connection, bool enable);
int      st_connection_set_binary_mode(st_connection_t *connection, bool enabled);
bool     st_connection_binary_mode(st_connection_t *connection);
/* Geometry here is the usable terminal area after any status-row change. */
int st_connection_update_terminal_size(st_connection_t *connection, const struct st_screen_geometry *geometry);

/*
 * Stops and joins both workers, releases the transport, and frees connection.
 * The owner must prevent close from racing any other public operation.
 */
int st_connection_close(st_connection_t *connection);

#endif
