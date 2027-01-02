/* Minimal connected-session loop for the modern CTerm component. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_TERM_H_
#define ST_TERM_H_

#include <stddef.h>
#include <stdint.h>

#include "st_audio_runtime.h"
#include "st_connection.h"
#include "st_cterm.h"
#include "st_font_catalog.h"
#include "st_musicomm.h"
#include "st_profile.h"
#include "st_rip_host.h"
#include "st_session_history.h"
#include "st_skypix.h"
#include "st_transfer.h"

struct st_screen_mode_descriptor;
typedef struct st_term_session st_term_session_t;
/* Owner-thread keep-alive for side-band work after terminal EOF. */
void st_term_session_set_auxiliary_active(st_term_session_t *session, bool active);
/* Local controller hooks and the Online Menu subscribe independently of remote reports. */
void st_term_session_set_controller_hook(st_term_session_t *session, bool active);
void st_term_session_set_controller_menu(st_term_session_t *session, bool active);
bool st_term_session_local_start(const st_term_session_t *session);

/* Serialized owner-only read. A false result means there is no transfer. */
bool st_term_session_inspect_transfer(st_term_session_t *session, struct st_transfer_inspection *state,
    bool *reserved);
bool st_term_session_background_download(const st_term_session_t *session);
bool st_term_session_transfer_active(const st_term_session_t *session);
/* Protocol-number bits and ST_RIP_TRANSFER_CISQUICKB for IFS. Set after the transfer bridge is ready. */
void st_term_session_set_rip3_transfer_protocols(st_term_session_t *session, uint32_t protocols);
int  st_term_session_rip3_receive_asset(st_term_session_t *session, const char *directory, const char *cache_root,
    const char *name, unsigned file_type);

const uint8_t *st_term_session_turbo_load(const st_term_session_t *, uint16_t *, size_t *);

enum st_term_disposition {
	ST_TERM_RETURN_TO_PICKER,
	ST_TERM_EXIT_APPLICATION,
};

#define ST_TERM_WIRE_REPLACEMENT_CAPACITY 256

typedef int (*st_term_wire_filter_t)(void *context, uint8_t byte, bool *consumed, uint8_t *replacement,
    size_t capacity, size_t *replacement_size);

struct st_term_event_result {
	bool consumed;
	/* A modal hook may read further mouse events before returning. */
	uint32_t mouse_buttons;
};

struct st_term_config {
	bool initial_local_echo;
	enum st_connection_type connection_type;
	struct st_controllers *controllers;
	/* Borrowed for the session lifetime. */
	st_console_t            *console;
	st_connection_t         *connection;
	st_font_catalog_t       *fonts;
	st_audio_runtime_t      *audio;
	st_hyperlink_registry_t *hyperlinks;
	st_session_history_t    *history;
	enum st_screen_mode      screen_mode;
	/* Remote wire encoding. RIP sessions translate to/from UTF-8 at this
	 * boundary; CTerm and its RIP parser always receive UTF-8. */
	enum st_cterm_encoding      encoding;
	enum st_graphics_mode graphics_mode;
	unsigned disabled_door_detection;
	const char                 *rip_directory;
	const char                 *ddofx_directory;
	const char                 *lod_directory;
	int                         lod_font_height;
	const char                 *mk_directory;
	/* Read-only fallback for RIP resources. Named directories stay under rip_directory. */
	const char *rip_data_directory;
	int (*dos_client)(void *, st_term_session_t *, const char *, const char *, unsigned);
	void *dos_context;
	unsigned dos_baud;
	bool allow_ddofx_exec;
	void        (*graphics_alert)(void *context, const char *title, const char *message);
	int (*graphics_edit_text)(void *context, const char *name, const char *initial, size_t limit,
	    char **result, size_t *length);
	int (*graphics_pick_save_path)(void *context, const char *name, char **path, bool *overwrite);
	void *graphics_ui_context;
	void (*follow_link)(void *context, const char *uri, bool user_activated);
	void *link_context;
	const char *amiga_font_directory;
	/* Default strike is borrowed through destruction; NULL selects Pearl 8. */
	const st_amiga_font_t              *amiga_font;
	uint32_t                            skypix_width, skypix_height;
	st_skypix_transfer_callback_t       skypix_transfer;
	void                               *skypix_transfer_context;
	const char                         *apc_directory;
	const char                         *application_version;
	enum st_codepage                    codepage;
	uint8_t                             font_selector;
	void (*screen_mode_changed)(void *, const struct st_screen_mode_descriptor *);
	void *screen_mode_context;
	bool                                hide_status;
	/* Pass the entry's LF Expand setting through to CTerm. */
	bool            expand_lf;
	uint8_t commodore_background; /* PETSCII background palette index, 0..15. */
	bool proterm_destructive_backspace;
	bool            force_lcf;
	bool            yellow_is_yellow;
	const uint32_t *palette;
	size_t          palette_size;
	/* MQTT accepts user input but not automatic terminal replies. */
	bool suppress_responses;
	/* BPS receive pacing for non-serial sessions; zero disables it. */
	bool                           throttle_supported;
	uint32_t                       initial_throttle_bps;
	st_cterm_rip_prompt_callback_t rip_prompt;
	void                          *rip_prompt_context;
	/* RIPv3 macro editor. Device axes use -1 for centering. NULL requests
	 * the ordinary dialog placement. */
	int (*rip_variable_prompt)(void *context, const char *question, const char *initial, size_t max_length,
	    const char *input_mode, bool masked, bool required, const int32_t position[2], char **result);
	/* RIPv3 1D editor with an optional confirmation policy control. Shares
	 * rip_prompt_context and the prompt's result/cancellation convention. */
	int (*rip_define)(void *context, const char *question, const char *initial, size_t max_length,
	    bool count_bytes, bool reject_blank, bool *require_confirmation, char **result);
	st_cterm_rip_choice_callback_t   rip_choice;
	void                            *rip_choice_context;
	st_cterm_rip_transfer_callback_t rip_transfer;
	void                            *rip_transfer_context;
	/* Called before built-in event handling. The hook sets result->consumed. */
	int (
	    *event_hook)(void *context, const struct st_console_event *event, struct st_term_event_result *result);
	void *event_hook_context;
	/* Service cooperative shortcut handlers and report whether the UI owns input. */
	int (*door_ui_pump)(void *event_hook_context, bool *claimed);
	/* Exact received bytes, before RIP/CTerm parsing. Replacement bytes are
	 * reclassified by CTerm in order, without revisiting this filter. */
	st_term_wire_filter_t wire_filter;
	/* Observe a complete PETSCII batch intro after the 16th TAB reaches CTerm. */
	int (*punter_batch_intro)(void *context); /* Uses wire_filter_context. */
	/* Optional fast path when no wire hooks are registered. */
	bool  (*wire_filter_active)(void *context);
	void *wire_filter_context;
	/* Semantic input after CTerm's shared UTF-8 decoder or codepage map.
	 * Replacements bypass both the wire hook and RIP parser. */
	st_cterm_input_filter_t input_filter;
	bool                    (*input_filter_active)(void *context);
	void                   *input_filter_context;
	/* Original received bytes before wire hooks, RIP conversion, and decoding.
	 * Both capture callbacks use capture_active and capture_context. */
	int (*wire_capture)(void *context, const uint8_t *bytes, size_t size);
	/* Decoded text after semantic hooks, with protocol bytes tagged. */
	st_cterm_capture_t      capture;
	bool                    (*capture_active)(void *context);
	void                   *capture_context;
	int                     cterm_log_level;
	st_cterm_log_callback_t cterm_diagnostic;
	void                   *cterm_diagnostic_context;
	/* Optional owner-thread threshold borrowed for the session. Overrides cterm_log_level. */
	const int              *live_cterm_log_level;
};

/* Begin before connecting. Finish before serving input, passing NULL for
 * the terminal on any setup failure. The screen mode must be resolved. */
struct st_music_startup *st_term_prepare_audio(st_audio_runtime_t *, enum st_screen_mode, enum st_graphics_mode);
void st_term_finish_audio(struct st_music_startup **, st_cterm_t *terminal);

int st_term_connect_profile(st_connection_t **result, const struct st_profile *profile, st_console_t *console,
    const struct st_connection_hooks *hooks, struct st_connection_error *error);
bool st_term_profile_local_echo(const struct st_profile *profile);
/* A settled Telnet agreement changes the live mode and its reset value. */
void st_term_session_peer_echo(st_term_session_t *session, bool remote_enabled);
/* Display admitted keyboard/paste payload in the session's wire encoding. */
int st_term_session_echo_input(st_term_session_t *session, const uint8_t *bytes, size_t size);
/* The profile's explicit encoding determines the wire boundary. */
enum st_cterm_encoding      st_term_profile_encoding(const struct st_profile *profile);
enum st_graphics_mode st_term_profile_graphics_mode(const struct st_profile *profile);
/* BIG accepts CGA/EGA/80x30 initial modes, otherwise its EGA default. */
enum st_screen_mode st_term_profile_screen_mode(const struct st_profile *);
int                 st_term_session_create(st_term_session_t **result, const struct st_term_config *config);
void                st_term_session_destroy(st_term_session_t **session);
enum st_graphics_mode st_term_session_graphics_mode(const st_term_session_t *session);
/* Bit per engine that can be toggled locally. Disable the active engine
 * with ST_GRAPHICS_NONE before enabling another. */
unsigned st_term_session_graphics_choices(st_term_session_t *session);
int st_term_session_set_graphics_mode(st_term_session_t *session, enum st_graphics_mode mode);
/* Borrowed active parser. Reacquire after each pump or local graphics
 * change. Bracket local writes below. */
st_cterm_t *st_term_session_cterm(st_term_session_t *session);
/* Borrowed until the next pump. History is recorded in the physical display grid. */
st_cterm_t *st_term_session_history_terminal(st_term_session_t *session);
/* The RIPv3 indicator lives outside ANSI display state and screen contents. */
struct st_rip154;
struct st_rip154 *st_term_session_rip154(st_term_session_t *session);
struct cterm_igs;
struct cterm_igs *st_term_session_igs(st_term_session_t *session);
struct cterm_skypix;
struct cterm_skypix *st_term_session_skypix(st_term_session_t *session);
/* Load a completed native ILBM brush; NULL/zero cancels a pending request. */
int st_term_session_skypix_receive(st_term_session_t *session, const void *bytes, size_t size);
/* Owner-thread raw type-3 load. Borrows bytes during the call, copies only
 * the declared signed PCM, and retains the previous sample on failure.
 * Maximum declared PCM length is 4 MiB; trailing bytes are ignored.
 * Returns BUSY during playback; reset/destruction releases the owned copy. */
int st_term_session_skypix_load_sample(st_term_session_t *session, const void *bytes, size_t size);

struct cterm_big;
struct cterm_big *st_term_session_big(st_term_session_t *session);
bool              st_term_session_device_paused(st_term_session_t *session);
int               st_term_session_poll_display(st_term_session_t *session);
int               st_term_session_finish_display(st_term_session_t *session);
int               st_term_session_reset_display(st_term_session_t *session);

bool st_term_session_has_status_overlay(const st_term_session_t *session);
bool st_term_session_status_visible(const st_term_session_t *session);

/* Borrowed positioned text grid for local selection on the session display.
 * False means the display is not the session's, or its entry grid is current.
 * Reacquire after any pump; the owner must keep the session alive during use. */
struct st_term_text_view {
	st_console_t *console;
	uint64_t      x, y;
	uint32_t      cell_width, cell_height;
	struct st_console_rect source_cells;
};

bool st_term_session_text_view(st_term_session_t *session, st_console_t *display, struct st_term_text_view *view);
/* Bracket local operations on that borrowed parser (such as script writes).
 * RIP3 imports/presents its virtual TTY surface; other modes are no-ops.
 * These are local renderer services, not incoming protocol processing. */
int  st_term_session_begin_local_text(st_term_session_t *session);
int  st_term_session_end_local_text(st_term_session_t *session);
bool st_term_session_font_selector(const st_term_session_t *session, uint16_t identifier, uint8_t *selector);
void st_term_session_request_end(st_term_session_t *session, bool exit_app);
/* True only when the pump ended on a drained remote connection, not a local
 * hangup/exit request. Available until destruction. */
bool st_term_session_remote_closed(const st_term_session_t *session);
/* After closing the connection, freeze completed history, then make room for
 * the notice without resizing. Destruction does not capture subsequent UI. */
int  st_term_session_prepare_disconnect(st_term_session_t *session);
void st_term_session_set_suspended(st_term_session_t *session, bool suspended);
/* Owner-thread modal editor bridge. Only an original RIP3 physical press's
 * release/cancel is retained; dialog input is never replayed as new guest input. */
void st_term_session_observe_prompt_input(st_term_session_t *session, const struct st_console_event *event);
/* Owner-only handoff. The session remains the sole transport reader and
 * feeds protocol input while a modal UI suspends ordinary terminal display. */
int                    st_term_session_start_musicomm(st_term_session_t *session);
enum st_musicomm_state st_term_session_musicomm_state(const st_term_session_t *session);
void                   st_term_session_configure_download(st_term_session_t *, struct st_transfer_config *);
int st_term_session_begin_transfer(st_term_session_t *session, st_transfer_t *transfer);
int st_term_session_end_transfer(st_term_session_t *session);
int st_term_session_reserve_transfer(st_term_session_t *session, bool reserved);
/* A RIP block-mode command ends with CR; its optional LF is framing. */
int            st_term_session_reserve_rip_transfer(st_term_session_t *session);
void           st_term_session_cancel_rip_transfer(st_term_session_t *session);
const uint8_t *st_term_session_prestel_frame(st_term_session_t *session, size_t *size);
/* Reconcile buttons after a local gesture consumed its own console events. */
int st_term_session_sync_mouse_buttons(st_term_session_t *session, uint32_t buttons);
/* Effective protocol, including the separate RIP3 mouse-field owner. */
int st_term_session_mouse_mode(st_term_session_t *session);
/* RIP3's native pointer preference for restoring link-hover presentation.
 * False for other protocols; this does not enable input or move a pointer. */
bool     st_term_session_pointer_shape(const st_term_session_t *session, enum st_console_pointer_shape *result);
void     st_term_session_set_mouse_disabled(st_term_session_t *session, bool disabled);
uint32_t st_term_session_throttle_speed(const st_term_session_t *session);
void     st_term_session_set_throttle_speed(st_term_session_t *session, uint32_t bps);
bool st_term_session_thieves_guild(const st_term_session_t *session);
int st_term_session_set_thieves_guild(st_term_session_t *session, bool enable);
int      st_term_session_ooii_mode(const st_term_session_t *session);
void     st_term_session_set_ooii_mode(st_term_session_t *session, int mode);

/*
 * Runs until disconnect or a local command. The caller owns and closes the
 * connection. Alt-H and Ctrl-Q return to the picker; Alt-X and CLOSE exit.
 */
int st_term_session_run(st_term_session_t *session, enum st_term_disposition *disposition);
/* Report a local failure without ending the session. Operation is a static string. */
void st_term_session_warn(st_term_session_t *session, const char *operation, int status);
/* Dispatch ready work without an idle wait. Only transport failures end a
 * valid service call with an error. The application services scripts and
 * status next, then waits until activity or its nearest deadline. */
int st_term_session_service(st_term_session_t *session, enum st_term_disposition *disposition, bool *finished);
/* UINT32_MAX permits an indefinite wait if no owner deadline is active. */
int st_term_session_wait(st_term_session_t *session, uint32_t timeout_ms);
int st_term_session_pump(st_term_session_t *session, enum st_term_disposition *disposition, bool *finished);

/* Forward one native keyboard event through terminal keyboard policy and
 * wire encoding. Does not dispatch script hooks or local session commands.
 * handled reports whether the terminal accepted the key (including local
 * terminal actions or queuing behind a graphics callback). Output errors are
 * returned separately. Mouse/window events are invalid. The event's text, modifiers, and physical edge are
 * preserved; CODEPAGE_BYTE is resolved using the session wire encoding. */
int st_term_session_send_key(st_term_session_t *session, const struct st_console_event *event, bool *handled);
/* Graphics protocol keyboard lock for local shortcuts that submit terminal data. */
bool st_term_session_keyboard_locked(const st_term_session_t *session);

/*
 * Sends finite Unicode text. UTF-8 is sent unchanged after validation/NFC.
 * A legacy session encodes each grapheme once. An unmappable grapheme beeps
 * locally and is omitted while representable neighbours continue.
 */
int st_term_session_send_text(st_term_session_t *session, const char *utf8, size_t size);

/* Strict, finite conversion for owned scripted sends. Validates and NFC
 * normalizes the whole input before returning allocated wire bytes. Any
 * malformed/unmappable text fails without output or a local beep. The caller
 * frees bytes. On error result is unchanged. utf8 selects scalar boundaries
 * when submitting atomic output units; codepage output uses single bytes. */
struct st_term_encoded_text {
	uint8_t *bytes;
	size_t   size;
	size_t   storage_size;
	bool     utf8;
};

int st_term_session_encode_text(st_term_session_t *session, const char *utf8, size_t size,
    struct st_term_encoded_text *result);
/* Allocates clipboard text with legacy newline and bracketed-paste rules. */
int st_term_prepare_paste(char **result, size_t *result_size, const char *utf8, size_t size, bool bracketed);

/* RIP wire-byte boundary: preserve ASCII protocol bytes, transcode high
 * codepage bytes to UTF-8. result_size excludes any terminator (none is
 * written). The input and output buffers must not overlap. */
int st_term_rip_wire_to_utf8(char *result, size_t capacity, size_t *result_size, const uint8_t *wire, size_t size,
    enum st_codepage codepage);

/* Install a native door's bitmap page and matching 8x8 menu fonts. As with
 * st_console_replace_page, installed tells the caller when to restore it. */
int st_term_session_open_door_page(st_term_session_t *, const struct st_console_config *original,
    uint32_t width, uint32_t height, bool *installed);

/* Offer local input to connected UI before a native door translates the key.
 * A modal owns subsequent events through dismissal. CANCELLED ends the door. */
int st_term_session_door_event(st_term_session_t *, const struct st_console_event *, bool *consumed);
int st_term_session_run_pit(st_term_session_t *session);
bool st_term_session_pit_active(const st_term_session_t *session);
void st_term_session_stop_pit(st_term_session_t *session);

/* Synchronous local launch with COM1 on the active session. */
int st_term_session_run_dos(st_term_session_t *session, const char *path, const char *arguments);

/* Exclusive terminal-channel byte access, after transport decoding. The owner
 * is an opaque identity, used only on the terminal thread. Read-ahead and
 * returned transfer input precede the connection queue. Peek never captures. */
int     st_term_session_claim_wire(st_term_session_t *session, const void *owner);
bool    st_term_session_release_wire(st_term_session_t *session, const void *owner);
bool    st_term_session_wire_owned(st_term_session_t *session);
int     st_term_session_wire_available(st_term_session_t *session, const void *owner, size_t *size);
/* Feed one buffered span. The callback reports the prefix it consumed so a
 * door can release the channel with ordinary BBS bytes still pending. */
ssize_t st_term_session_feed_wire(st_term_session_t *, void *owner,
    int (*feed)(void *, const uint8_t *, size_t, size_t *consumed));
ssize_t st_term_session_read_wire(st_term_session_t *session, const void *owner, void *bytes, size_t size,
    bool consume);

#endif
