/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "st_crypto.h"
#include "st_secret_internal.h"
#include "st_unicode_text.h"
#include "string_compat.h"

int
st_secret_add(struct st_secret_job *job, const char *id, const char *label)
{
	struct st_secret_result *r = &job->result;
	if (!id || !*id || !label || strlen(id) > 4096 || r->count >= 1024)
		return IO_ERROR_OUT_OF_RANGE;
	struct st_secret_item *items = realloc(r->items, (r->count + 1) * sizeof(*items));
	if (!items)
		return IO_ERROR_OUT_OF_MEMORY;
	r->items                    = items;
	struct st_secret_item *item = &items[r->count++];
	size_t                 size = strlen(job->prefix) + strlen(id) + 1;
	item->reference             = malloc(size);
	item->label                 = strdup(label);
	if (!item->reference || !item->label)
		return IO_ERROR_OUT_OF_MEMORY;
	snprintf(item->reference, size, "%s%s", job->prefix, id);
	return 0;
}

int
st_secret_accept(struct st_secret_job *job, const char *text, size_t size)
{
	if (!text || !size || size > ST_PROFILE_PASSWORD_MAX || memchr(text, 0, size) || memchr(text, '\r', size)
	    || memchr(text, '\n', size))
		return IO_ERROR_INVALID_FORMAT;
	char  *normalized = NULL;
	size_t length;
	bool   changed;
	int    status = st_unicode_text_normalize(&normalized, &length, text, size, &changed);
	if (status)
		return status;
	st_crypto_clear(normalized, length);
	free(normalized);
	/* The login path normalizes text. Never send a different password. */
	if (changed)
		return IO_ERROR_INVALID_ENCODING;
	memcpy(job->result.password, text, size);
	job->result.password[size] = 0;
	return 0;
}

static int
run(void *arg)
{
	struct st_secret_job *job    = arg;
	int                   status = st_secret_backend(job);
	if (!status && job->action == ST_SECRET_WRITE
	    && (job->result.count != 1 || strcmp(job->input, job->result.password)))
		status = IO_ERROR_IO;
	job->result.status = status;
	atomic_store(&job->done, true);
	return 0;
}

int
st_secret_start(struct st_secret_job **out, enum st_secret_action action, const struct st_profile *p,
    const char *entry, bool system, const char *reference, const char *password)
{
	static const char *const protocols[] = {NULL, "rlogin", "rlogin-reversed", "telnet", "raw", "ssh", "sshna",
	    "modem", "serial", "serial-3wire", "shell", "ghost", "telnets", NULL, "ws", "wss"};
	const char *user = p->connection_type == ST_CONNECTION_SSH_NO_AUTH ? p->password : p->username;
	bool by_entry = !*p->address || !*user || p->connection_type == ST_CONNECTION_MODEM
	    || p->connection_type == ST_CONNECTION_SERIAL || p->connection_type == ST_CONNECTION_SERIAL_3WIRE
	    || p->connection_type == ST_CONNECTION_SHELL;
	if (*out || (by_entry && (!entry || !*entry || strlen(entry) > ST_PROFILE_NAME_MAX))
	    || (unsigned)p->connection_type >= sizeof(protocols) / sizeof(*protocols)
	    || !protocols[p->connection_type]
	    || (!system
		&& (p->connection_type == ST_CONNECTION_SSH_NO_AUTH
		    || p->connection_type == ST_CONNECTION_MBBS_GHOST))
	    || (action == ST_SECRET_READ && !*reference)
	    || (action == ST_SECRET_WRITE && (!*password || strlen(password) > ST_PROFILE_PASSWORD_MAX)))
		return IO_ERROR_INVALID_ARGUMENT;
	struct st_secret_job *job = calloc(1, sizeof(*job));
	if (!job)
		return IO_ERROR_OUT_OF_MEMORY;
	job->action   = action;
	job->port     = p->port;
	job->protocol = protocols[p->connection_type];
	job->system   = system && p->connection_type != ST_CONNECTION_SSH_NO_AUTH;
	strcpy(job->host, p->address);
	/* Device paths and shell commands are case sensitive and can be shared by many BBSs. */
	if (by_entry) {
		strcpy(job->entry, entry);
		snprintf(job->service, sizeof(job->service), "SyncTERM:%s:%s", job->protocol,
		    job->system ? "system" : "login");
	}
	else {
		for (char *c = job->host; *c; ++c)
			if (*c >= 'A' && *c <= 'Z')
				*c += 'a' - 'A';
	}
	strcpy(job->user, user);
	if (action == ST_SECRET_WRITE)
		strcpy(job->input, password);
	/* Bind a selection to the destination even if the directory was edited externally. */
	int status = IO_ERROR_OUT_OF_RANGE;
	int n = snprintf(job->prefix, sizeof(job->prefix), "%s:%u:%d:%zu:%s:%zu:%s:", job->protocol, job->port,
	    system, strlen(job->host), job->host, strlen(user), user);
	if (n < 0 || (size_t)n >= sizeof(job->prefix))
		goto fail;
	if (by_entry) {
		size_t left = sizeof(job->prefix) - (size_t)n;
		n = snprintf(job->prefix + n, left, "%zu:%s:", strlen(entry), entry);
		if (n < 0 || (size_t)n >= left)
			goto fail;
	}
	status = IO_ERROR_CONFLICT;
	size_t len    = strlen(job->prefix);
	if (*reference && (strncmp(reference, job->prefix, len) || !reference[len]))
		goto fail;
	status  = IO_ERROR_OUT_OF_MEMORY;
	job->id = strdup(*reference ? reference + len : "");
	if (!job->id || st_mutex_init(&job->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS)
		goto fail;
	atomic_init(&job->done, false);
	atomic_init(&job->cancelled, false);
	if (st_thread_create(&job->thread, run, job) != ST_THREAD_SUCCESS) {
		st_mutex_destroy(&job->mutex);
		goto fail;
	}
	*out = job;
	return 0;
fail:
	free(job->id);
	st_crypto_clear(job, sizeof(*job));
	free(job);
	return status;
}

bool
st_secret_ready(struct st_secret_job *job)
{
	return atomic_load(&job->done);
}

void
st_secret_cancel(struct st_secret_job *job)
{
	atomic_store(&job->cancelled, true);
	st_secret_backend_cancel(job);
}

void
st_secret_result_dispose(struct st_secret_result *result)
{
	for (size_t i = 0; i < result->count; ++i) {
		free(result->items[i].reference);
		free(result->items[i].label);
	}
	free(result->items);
	st_crypto_clear(result, sizeof(*result));
}

void
st_secret_finish(struct st_secret_job **ptr, struct st_secret_result *result)
{
	struct st_secret_job *job = *ptr;
	if (!job)
		return;
	if (!result)
		st_secret_cancel(job);
	st_thread_join(job->thread, NULL);
	if (atomic_load(&job->cancelled))
		job->result.status = IO_ERROR_CANCELLED;
	if (result)
		*result = job->result;
	else
		st_secret_result_dispose(&job->result);
	st_mutex_destroy(&job->mutex);
	free(job->id);
	st_crypto_clear(job, sizeof(*job));
	free(job);
	*ptr = NULL;
}
