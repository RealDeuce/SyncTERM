/* Combined personal and system SyncTERM BBS directory. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_BBS_LIST_H_
#define ST_BBS_LIST_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "st_list_crypto.h"
#include "st_profile.h"
#include "st_webget.h"

#define ST_BBS_LIST_MAX_ENTRIES 100000U

typedef struct st_bbs_list st_bbs_list_t;
struct st_app_paths;
struct st_settings;

enum st_bbs_source {
	ST_BBS_SOURCE_PERSONAL,
	ST_BBS_SOURCE_SHARED,
	ST_BBS_SOURCE_WEB_SYSTEM,
	ST_BBS_SOURCE_WEB_NAMED,
};

bool st_bbs_name_equal(const char *left, const char *right);
bool st_bbs_name_valid(const char *name);
/* For names already normalized by the INI or Wren text boundary. */
bool st_bbs_name_valid_normalized(const char *name);

struct st_bbs_entry {
	const struct st_profile *profile;
	enum st_bbs_source       source;
	const char              *source_name;
	/* Borrowed canonical-caseless key, valid with this entry. */
	const char *name_key;
	size_t      name_key_size;
};

/* Returns the first lower-priority entry hidden by entry, when one exists. */
const struct st_bbs_entry *st_bbs_entry_shadowed(const struct st_bbs_entry *entry);

struct st_bbs_diagnostic {
	enum st_bbs_source source;
	const char        *source_name;
	const char        *section_name;
	int                status;
	struct ini_error_location location;
};

struct st_bbs_parse_error {
	const char               *path; /* Borrowed from the supplied paths or settings. */
	struct ini_error_location location;
};

struct st_bbs_mutation_result {
	/* Secondary cache maintenance result after a committed mutation. */
	int cache_status;
};

enum st_bbs_web_refresh_state {
	ST_BBS_WEB_REFRESH_PENDING,
	ST_BBS_WEB_REFRESH_ACTIVE,
	ST_BBS_WEB_REFRESH_COMPLETE,
	ST_BBS_WEB_REFRESH_FAILED,
};

struct st_bbs_web_refresh_item {
	const char                   *name;
	enum st_bbs_web_refresh_state state;
	enum st_webget_phase          phase;
	uint64_t                      received;
	uint64_t                      total;
	bool                          total_known;
	int                           status;
	enum st_webget_outcome        outcome;
};

struct st_bbs_web_batch;
/* Called on the caller's thread with an immutable snapshot. Return false to
 * cancel unfinished downloads. The snapshot is valid only during the call. */
typedef bool (
    *st_bbs_web_refresh_progress_fn)(const struct st_bbs_web_refresh_item *items, size_t count, void *context);

/* Password bytes are copied and cleared when the list is closed. */
int st_bbs_list_open(st_bbs_list_t **result, const struct st_app_paths *paths, const void *password,
    size_t password_size);
/* Opens a candidate list using settings and the password retained by current. */
int  st_bbs_list_open_replacement(st_bbs_list_t **result, const st_bbs_list_t *current,
    const struct st_app_paths *paths, const struct st_settings *settings);
/* Use the current list's password when no explicit password is supplied.
 * On a personal list parse failure, report its path and position. */
int  st_bbs_list_open_detailed(st_bbs_list_t **result, const struct st_app_paths *paths,
     const struct st_settings *settings, const st_bbs_list_t *current, const void *password, size_t password_size,
     struct st_bbs_parse_error *error);
void st_bbs_list_close(st_bbs_list_t *list);
int  st_bbs_list_reload(st_bbs_list_t *list);

/*
 * Returned entries, profiles, diagnostics, defaults, shadowed entries, and
 * crypto information are borrowed from list. A failed operation leaves them
 * and the generation unchanged. A successful operation which changes or
 * rebuilds the view invalidates them; a borrowed profile may be passed
 * directly as input to that operation. Access to one list object must be
 * serialized by its caller.
 */
size_t                            st_bbs_list_count(const st_bbs_list_t *list);
const struct st_bbs_entry        *st_bbs_list_at(const st_bbs_list_t *list, size_t index);
const struct st_bbs_entry        *st_bbs_list_find(const st_bbs_list_t *list, const char *name);
const struct st_profile          *st_bbs_list_defaults(const st_bbs_list_t *list);
uint64_t                          st_bbs_list_generation(const st_bbs_list_t *list);
const struct st_list_crypto_info *st_bbs_list_crypto_info(const st_bbs_list_t *list);

size_t                          st_bbs_list_diagnostic_count(const st_bbs_list_t *list);
const struct st_bbs_diagnostic *st_bbs_list_diagnostic_at(const st_bbs_list_t *list, size_t index);

/* Compare a successful store read with the specific field again under the list lock. */
struct st_bbs_password_removal {
	const struct st_profile *profile;
	const char              *verified;
	bool                     system;
};
int st_bbs_list_clear_passwords(st_bbs_list_t *list, const struct st_bbs_password_removal *items, size_t count);
int st_bbs_list_check_passwords(st_bbs_list_t *list);

int st_bbs_list_add(st_bbs_list_t *list, const struct st_profile *profile, struct st_bbs_mutation_result *result);
/*
 * Successful persistence/rebuild returns zero even if subsequent cache
 * maintenance fails. Pass result to receive that secondary status.
 */
int st_bbs_list_update(st_bbs_list_t *list, const char *old_name, const struct st_profile *profile,
    struct st_bbs_mutation_result *result);
int st_bbs_list_remove(st_bbs_list_t *list, const char *name, struct st_bbs_mutation_result *result);
int st_bbs_list_set_defaults(st_bbs_list_t *list, const struct st_profile *defaults);
/* Increment the latest on-disk counter under the list lock, preserving other
 * fields. Missing system entries are copied to personal; deleted personal
 * entries are not recreated. Outputs change only on success. */
int st_bbs_list_record_connection(st_bbs_list_t *list, const struct st_profile *profile, time_t connected,
    uint32_t *calls);

/*
 * A successful mutation publishes its complete new in-memory view and advances
 * the generation exactly once. The candidate view is allocated before the
 * personal-list file is opened for writing. A write error may leave that file
 * partially modified, but does not publish the candidate view or generation.
 */

/* Explicitly rewrites plain/v1/v2 storage using current v2 encryption. */
int st_bbs_list_rewrite_encryption(st_bbs_list_t *list, const struct st_list_crypto_options *options,
    const void *password, size_t password_size);
/* Rewrites with the password already held by an opened encrypted list. */
int st_bbs_list_rewrite_encryption_current_password(st_bbs_list_t *list,
    const struct st_list_crypto_options                           *options);

/* Refreshes the URL-backed system and named lists configured in settings. */
int st_bbs_list_refresh_web(st_bbs_list_t *list, st_webget_progress_fn progress, void *progress_context);
/* Both batch operations accept a caller-owned, initially NULL list of
 * cancelled batches. Later refreshes reap completed workers. Finish the
 * list at shutdown. Passing NULL instead joins all workers before return.
 * Refreshing one named list also rebuilds the combined view on success. */
int st_bbs_list_refresh_web_at(st_bbs_list_t *list, size_t index, st_bbs_web_refresh_progress_fn progress,
    void *progress_context, struct st_bbs_web_batch **cancelled);
/* Refreshes configured cache files without opening the personal directory. */
int st_bbs_web_cache_refresh(const struct st_app_paths *paths, st_bbs_web_refresh_progress_fn progress,
    void *progress_context, struct st_bbs_web_batch **cancelled);
void st_bbs_web_finish(struct st_bbs_web_batch **cancelled);

enum st_bbs_sort_field {
	ST_BBS_SORT_NONE               = 0,
	ST_BBS_SORT_NAME               = 1,
	ST_BBS_SORT_ADDED              = 2,
	ST_BBS_SORT_LAST_CONNECTED     = 3,
	ST_BBS_SORT_CALLS              = 4,
	ST_BBS_SORT_SOURCE             = 5,
	ST_BBS_SORT_ADDRESS            = 6,
	ST_BBS_SORT_PORT               = 7,
	ST_BBS_SORT_USERNAME           = 8,
	ST_BBS_SORT_PASSWORD           = 9,
	ST_BBS_SORT_SYSTEM_PASSWORD    = 10,
	ST_BBS_SORT_CONNECTION_TYPE    = 11,
	ST_BBS_SORT_SCREEN_MODE        = 12,
	ST_BBS_SORT_STATUS_HIDDEN      = 13,
	ST_BBS_SORT_DOWNLOAD_DIRECTORY = 14,
	ST_BBS_SORT_UPLOAD_DIRECTORY   = 15,
	ST_BBS_SORT_LOG_PATH           = 16,
	ST_BBS_SORT_TRANSFER_LOG_LEVEL = 17,
	ST_BBS_SORT_BPS_RATE           = 18,
	ST_BBS_SORT_MUSIC              = 19,
	ST_BBS_SORT_ADDRESS_FAMILY     = 20,
	ST_BBS_SORT_FONT               = 21,
	ST_BBS_SORT_HIDE_POPUPS        = 22,
	ST_BBS_SORT_GRAPHICS           = 23,
	ST_BBS_SORT_FLOW_CONTROL       = 24,
	ST_BBS_SORT_COMMENT            = 25,
	ST_BBS_SORT_FORCE_LCF          = 26,
	ST_BBS_SORT_YELLOW_IS_YELLOW   = 27,
	ST_BBS_SORT_TERMINAL_TYPE      = 28,
	ST_BBS_SORT_EXPLICIT           = 29,
	/* 30 is accepted as the historical shifted explicit-field alias. */
	ST_BBS_SORT_LF_EXPAND = 31,
	ST_BBS_SORT_ENCODING  = 32,
};

int         st_bbs_sort_field_normalize(int field);
const char *st_bbs_sort_field_name(int field);
bool        st_bbs_sort_field_reversed(int field);
/* fields must contain values accepted by st_bbs_sort_field_normalize(). */
int st_bbs_compare_profiles(const struct st_profile *left, enum st_bbs_source left_source,
    const struct st_profile *right, enum st_bbs_source right_source, const int *fields, size_t field_count);

struct st_bbs_sort_record {
	const struct st_profile *profile;
	enum st_bbs_source       source;
	void                    *value;
};

/*
 * Sorts count records by normalized fields, preserving each opaque value with
 * its profile and source. Every profile must be non-NULL. The records are
 * unchanged if preparing the sort fails; returns zero or a negative I/O error.
 */
int st_bbs_sort_records(struct st_bbs_sort_record *records, size_t count, const int *fields, size_t field_count);
int st_bbs_list_sort(st_bbs_list_t *list, const int *fields, size_t field_count);

/*
 * Removes recognized cache directories which do not match a current combined
 * entry. Unrecognized directory names are left untouched.
 */
int st_bbs_list_sweep_orphan_caches(st_bbs_list_t *list);

#define ST_BBS_CACHE_NAME_FILE "syncterm-cache-name.txt"

/*
 * Resolves and allocates the confined cache directory for a BBS profile name,
 * creating it and its name file if needed. Digest collisions use numbered
 * suffixes. Existing unmarked cache directories acquire a name on first use.
 */
int st_bbs_list_cache_path(char **result, const st_bbs_list_t *list, const char *name);
/* Allocates the same path without requiring the picker list to stay open. */
int st_bbs_cache_path_for_name(char **result, const char *cache_directory, const char *name);

/*
 * Returns the per-installation picker key, creating it in an encrypted
 * personal list when necessary. A plain personal list reports available as
 * false without modifying the list.
 */
int st_bbs_list_picker_key(st_bbs_list_t *list, uint8_t key[32], bool *available);

#endif
