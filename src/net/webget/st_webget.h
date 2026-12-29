/* SyncTERM's synchronous conditional-cache downloader. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef ST_WEBGET_H_
#define ST_WEBGET_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "st_tls.h"

#define ST_WEBGET_DEFAULT_MAX_SIZE (16U * 1024U * 1024U)

enum st_webget_phase {
	ST_WEBGET_RESOLVING,
	ST_WEBGET_CONNECTING,
	ST_WEBGET_TLS,
	ST_WEBGET_REQUESTING,
	ST_WEBGET_HEADERS,
	ST_WEBGET_BODY,
	ST_WEBGET_VALIDATING,
	ST_WEBGET_INSTALLING,
};

struct st_webget_progress {
	enum st_webget_phase phase;
	uint64_t             received;
	uint64_t             total;
	bool                 total_known;
};

typedef bool (*st_webget_progress_fn)(const struct st_webget_progress *progress, void *context);
typedef int  (*st_webget_validate_fn)(const char *path, void *context);

struct st_webget_request {
	const char                         *url;
	const char                         *cache_directory;
	const char                         *cache_key;
	const char                         *output_name;
	int64_t                             connect_timeout_ms;
	int64_t                             io_timeout_ms;
	size_t                              maximum_size;
	st_webget_progress_fn               progress;
	void                               *progress_context;
	st_webget_validate_fn               validate;
	void                               *validate_context;
	const struct st_tls_client_options *tls_options;
	unsigned int maximum_redirects; /* zero keeps direct-only behavior */
	bool revalidate;                /* bypass freshness, retain validators */
	/* Borrowed until the matching SOCKET_HANDLE_INVALID notification before
	 * close. A cancelling caller may shut down the socket to wake blocked I/O. */
	void (*socket_changed)(socket_handle_t socket, void *progress_context);
};

enum st_webget_outcome {
	ST_WEBGET_DOWNLOADED,
	ST_WEBGET_NOT_MODIFIED,
	ST_WEBGET_FRESH_CACHE,
};

struct st_webget_result {
	enum st_webget_outcome outcome;
	uint64_t               size;
};

/*
 * Request pointers and callback contexts are borrowed for the duration of the
 * call. Cache metadata is bound to the exact URL string. Metadata created by
 * older versions, or for a different URL, is revalidated without conditional
 * headers; an existing output remains untouched unless replacement succeeds.
 */
int st_webget(struct st_webget_result *result, const struct st_webget_request *request);

/* Direct HTTPS GET with Web PKI verification. No redirects or disk cache.
 * The caller supplies an encoded query and a buffer for the terminated text. */
int st_webget_query(const struct st_webget_request *request, const char *query, char *body, size_t capacity);

#endif
