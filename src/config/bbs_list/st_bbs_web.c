/* Web-backed BBS directory refresh. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "filesystem.h"
#include "ini.h"
#include "io_error.h"
#include "path.h"
#include "st_app_paths.h"
#include "st_bbs_list_internal.h"
#include "st_settings.h"
#include "st_threads.h"
#include "st_time.h"
#include "string_compat.h"

static int
validate_list(const char *path, void *context)
{
	ini_document_t *document = NULL;
	FILE           *stream;
	int             status;
	(void)context;

	status = fs_open(&stream, path, "rb");
	if (status < 0)
		return status;
	status = ini_document_read(&document, stream);
	(void)fclose(stream);
	if (status == 0 && ini_document_section_count(document) > ST_BBS_LIST_MAX_ENTRIES)
		status = IO_ERROR_OUT_OF_RANGE;
	ini_document_free(&document);
	return status;
}

static char *
output_name(const char *name)
{
	size_t length = strlen(name);
	char  *result = malloc(length + sizeof(".lst"));

	if (result != NULL) {
		memcpy(result, name, length);
		memcpy(result + length, ".lst", sizeof(".lst"));
	}
	return result;
}

static int
fetch_one(struct st_webget_result *result, const char *cache_directory, const char *name, const char *url,
    st_webget_progress_fn progress, void *progress_context, void (*socket_changed)(socket_handle_t, void *))
{
	struct st_webget_result ignored;
	char                   *output;
	int                     status;

	if (!path_untrusted_component_valid(name))
		return IO_ERROR_INVALID_ARGUMENT;
	if (result == NULL)
		result = &ignored;
	output = output_name(name);
	if (output == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	{
		const struct st_webget_request request = {
		    .url                = url,
		    .cache_directory    = cache_directory,
		    .cache_key          = name,
		    .output_name        = output,
		    .connect_timeout_ms = 30000,
		    .io_timeout_ms      = 5000,
		    .maximum_size       = ST_WEBGET_DEFAULT_MAX_SIZE,
		    .progress           = progress,
		    .progress_context   = progress_context,
		    .validate           = validate_list,
		    .socket_changed     = socket_changed,
		};
		status = st_webget(result, &request);
	}
	free(output);
	return status;
}

struct refresh_worker {
	struct st_bbs_web_refresh_item public;
	char                          *url;
	struct st_bbs_web_batch       *batch;
	st_thread_t                    thread;
	socket_handle_t                socket;
	bool                           started;
};

struct st_bbs_web_batch {
	struct st_bbs_web_batch *next;
	struct refresh_worker   *workers;
	size_t                   count;
	char                    *cache_directory;
	/* Protects progress, borrowed sockets, cancellation and completion.
	 * Each finished worker wakes the caller waiting for complete == count. */
	st_mutex_t               mutex;
	st_condition_t           changed;
	size_t                   complete;
	bool                     cancelled;
};

static void
worker_socket(socket_handle_t socket, void *context)
{
	struct refresh_worker   *worker = context;
	struct st_bbs_web_batch *batch  = worker->batch;

	(void)st_mutex_lock(&batch->mutex);
	worker->socket = socket;
	(void)st_mutex_unlock(&batch->mutex);
}

static bool
worker_progress(const struct st_webget_progress *progress, void *context)
{
	struct refresh_worker   *worker = context;
	struct st_bbs_web_batch *batch  = worker->batch;

	if (st_mutex_lock(&batch->mutex) != ST_THREAD_SUCCESS)
		return false;
	if (batch->cancelled) {
		(void)st_mutex_unlock(&batch->mutex);
		return false;
	}
	worker->public.state       = ST_BBS_WEB_REFRESH_ACTIVE;
	worker->public.phase       = progress->phase;
	worker->public.received    = progress->received;
	worker->public.total       = progress->total;
	worker->public.total_known = progress->total_known;
	(void)st_mutex_unlock(&batch->mutex);
	return true;
}

static int
refresh_worker(void *context)
{
	struct refresh_worker   *worker = context;
	struct st_bbs_web_batch *batch  = worker->batch;
	struct st_webget_result  result = {0};
	int status = fetch_one(&result, batch->cache_directory, worker->public.name, worker->url,
	    worker_progress, worker, worker_socket);

	(void)st_mutex_lock(&batch->mutex);
	worker->public.status  = status;
	worker->public.outcome = result.outcome;
	worker->public.state   = status == 0 ? ST_BBS_WEB_REFRESH_COMPLETE : ST_BBS_WEB_REFRESH_FAILED;
	batch->complete++;
	(void)st_condition_signal(&batch->changed);
	(void)st_mutex_unlock(&batch->mutex);
	return 0;
}

static int
finish_batch(struct st_bbs_web_batch *batch)
{
	int status = 0;

	for (size_t i = 0; i < batch->count; ++i) {
		struct refresh_worker *worker = &batch->workers[i];

		if (worker->started && st_thread_join(worker->thread, NULL) != ST_THREAD_SUCCESS)
			status = IO_ERROR_IO;
		if (status == 0)
			status = worker->public.status;
		free((char *)worker->public.name);
		free(worker->url);
	}
	st_condition_destroy(&batch->changed);
	st_mutex_destroy(&batch->mutex);
	free(batch->cache_directory);
	free(batch->workers);
	free(batch);
	return status;
}

static void
reap_batches(struct st_bbs_web_batch **link, bool wait)
{
	while (link != NULL && *link != NULL) {
		struct st_bbs_web_batch *batch = *link;

		(void)st_mutex_lock(&batch->mutex);
		bool done = batch->complete == batch->count;
		(void)st_mutex_unlock(&batch->mutex);
		if (wait || done) {
			*link = batch->next;
			(void)finish_batch(batch);
		}
		else
			link = &batch->next;
	}
}

void
st_bbs_web_finish(struct st_bbs_web_batch **cancelled)
{
	reap_batches(cancelled, true);
}

static int
wait_for_batch(struct st_bbs_web_batch *batch, st_bbs_web_refresh_progress_fn progress, void *context,
    struct st_bbs_web_refresh_item *snapshot, struct st_bbs_web_batch **cancelled)
{
	int status = 0;

	(void)st_mutex_lock(&batch->mutex);
	for (;;) {
		size_t complete = batch->complete;
		if (progress != NULL) {
			for (size_t i = 0; i < batch->count; ++i)
				snapshot[i] = batch->workers[i].public;
			(void)st_mutex_unlock(&batch->mutex);
			bool proceed = progress(snapshot, batch->count, context);
			(void)st_mutex_lock(&batch->mutex);
			if (!proceed && batch->complete < batch->count) {
				status = IO_ERROR_CANCELLED;
				break;
			}
		}
		if (complete == batch->count)
			break;
		if (batch->complete != complete)
			continue;
		struct timespec deadline;
		if (st_time_utc_deadline_after_ms(&deadline, 100) != 0) {
			status = IO_ERROR_IO;
			break;
		}
		int result = st_condition_timedwait(&batch->changed, &batch->mutex, &deadline);
		if (result != ST_THREAD_SUCCESS && result != ST_THREAD_TIMED_OUT) {
			status = IO_ERROR_IO;
			break;
		}
	}
	free(snapshot);
	if (status != 0) {
		batch->cancelled = true;
		/* The same lock prevents webget from closing and recycling a socket
		 * while we interrupt a stalled TLS handshake or HTTP read. */
		for (size_t i = 0; i < batch->count; ++i) {
			socket_handle_t socket = batch->workers[i].socket;
			if (socket_handle_is_valid(socket))
				(void)socket_shutdown(socket, SOCKET_SHUTDOWN_BOTH);
		}
	}
	bool defer = cancelled && batch->complete != batch->count;
	(void)st_mutex_unlock(&batch->mutex);
	if (defer) {
		batch->next = *cancelled;
		*cancelled  = batch;
		return status;
	}
	int result = finish_batch(batch);
	return status ? status : result;
}

static int
refresh_batch(const char *directory, size_t first, size_t count, bool system,
    st_bbs_web_refresh_progress_fn progress, void *context, struct st_bbs_web_batch **cancelled)
{
	struct st_bbs_web_refresh_item *snapshot = NULL;

	reap_batches(cancelled, false);
	if (directory == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (count == 0)
		return 0;
	if (count > SIZE_MAX / sizeof(struct refresh_worker) || count > SIZE_MAX / sizeof(*snapshot))
		return IO_ERROR_OUT_OF_RANGE;
	struct st_bbs_web_batch *batch = calloc(1, sizeof(*batch));
	if (batch == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&batch->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(batch);
		return IO_ERROR_IO;
	}
	if (st_condition_init(&batch->changed) != ST_THREAD_SUCCESS) {
		st_mutex_destroy(&batch->mutex);
		free(batch);
		return IO_ERROR_IO;
	}
	/* A cancelled worker may still be inside the system resolver. It must
	 * never borrow settings, paths or UI state after the menu resumes. */
	batch->cache_directory = strdup(directory);
	batch->workers         = calloc(count, sizeof(*batch->workers));
	if (progress != NULL)
		snapshot = calloc(count, sizeof(*snapshot));
	if (batch->cache_directory == NULL || batch->workers == NULL || (progress != NULL && snapshot == NULL)) {
		free(snapshot);
		(void)finish_batch(batch);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	batch->count = count;
	for (size_t i = 0; i < count; ++i) {
		struct refresh_worker *worker = &batch->workers[i];

		worker->batch         = batch;
		worker->socket        = SOCKET_HANDLE_INVALID;
		worker->public.state  = ST_BBS_WEB_REFRESH_PENDING;
		worker->public.status = IO_ERROR_IN_PROGRESS;
		if (system && i == 0) {
			worker->public.name = strdup("System List");
			worker->url         = strdup(st_settings.stored_list_path);
		}
		else {
			const struct name_value *item = st_settings_web_download_at(first++);

			worker->public.name = strdup(item->name);
			worker->url         = strdup(item->value);
		}
		bool allocated = worker->public.name && worker->url;
		if (allocated && st_thread_create(&worker->thread, refresh_worker, worker) == ST_THREAD_SUCCESS)
			worker->started = true;
		else {
			(void)st_mutex_lock(&batch->mutex);
			worker->public.state  = ST_BBS_WEB_REFRESH_FAILED;
			worker->public.status = allocated ? IO_ERROR_IO : IO_ERROR_OUT_OF_MEMORY;
			batch->complete++;
			(void)st_mutex_unlock(&batch->mutex);
		}
	}
	return wait_for_batch(batch, progress, context, snapshot, cancelled);
}

int
st_bbs_web_cache_refresh(const struct st_app_paths *paths, st_bbs_web_refresh_progress_fn progress,
    void *progress_context, struct st_bbs_web_batch **cancelled)
{
	size_t named  = st_settings_web_download_count();
	bool   system = st_settings.download_system_list && st_settings.stored_list_path != NULL;

	if (paths == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (system && named == SIZE_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	return refresh_batch(paths->system_cache_directory, 0, named + system, system, progress,
	    progress_context, cancelled);
}

static int
rebuild_after_refresh(st_bbs_list_t *list, int status)
{
	struct st_bbs_view view = {0};

	if (status != 0)
		return status;
	status = st_bbs_view_prepare(list, list->personal_document, &view);
	if (status == 0) {
		st_bbs_view_publish(list, &view);
		list->generation++;
	}
	st_bbs_view_dispose(&view);
	return status;
}

int
st_bbs_list_refresh_web(st_bbs_list_t *list, st_webget_progress_fn progress, void *progress_context)
{
	int status = 0;

	if (list == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_settings.download_system_list && st_settings.stored_list_path != NULL) {
		status = fetch_one(NULL, list->system_cache_path, "System List", st_settings.stored_list_path,
		    progress, progress_context, NULL);
	}
	for (size_t i = 0; status == 0 && i < st_settings_web_download_count(); ++i) {
		const struct name_value *item = st_settings_web_download_at(i);
		status =
		    fetch_one(NULL, list->system_cache_path, item->name, item->value, progress, progress_context, NULL);
	}
	return rebuild_after_refresh(list, status);
}

int
st_bbs_list_refresh_web_at(st_bbs_list_t *list, size_t index, st_bbs_web_refresh_progress_fn progress,
    void *progress_context, struct st_bbs_web_batch **cancelled)
{
	if (list == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (index >= st_settings_web_download_count())
		return IO_ERROR_OUT_OF_RANGE;
	int status = refresh_batch(list->system_cache_path, index, 1, false, progress, progress_context, cancelled);
	return rebuild_after_refresh(list, status);
}
