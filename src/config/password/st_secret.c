/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdint.h>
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
	size_t                 size = strlen(job->binding) + strlen(job->prefix) + strlen(id) + 1;
	item->reference             = malloc(size);
	item->label                 = strdup(label);
	if (!item->reference || !item->label)
		return IO_ERROR_OUT_OF_MEMORY;
	snprintf(item->reference, size, "%s%s%s", job->binding, job->prefix, id);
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

static const char *const protocols[] = {NULL, "rlogin", "rlogin-reversed", "telnet", "raw", "ssh", "sshna",
    "modem", "serial", "serial-3wire", "shell", "ghost", "telnets", NULL, "ws", "wss", "dmodem"};

static int
destination(struct st_secret_job *job, const struct st_profile *p, const char *entry, bool system,
    int type, unsigned port)
{
	const char *user = p->connection_type == ST_CONNECTION_SSH_NO_AUTH ? p->password : p->username;
	bool by_entry = !*p->address || !*user || type == ST_CONNECTION_MODEM || type == ST_CONNECTION_DMODEM
	    || type == ST_CONNECTION_SERIAL || type == ST_CONNECTION_SERIAL_3WIRE
	    || type == ST_CONNECTION_SHELL;
	if ((by_entry && (!entry || !*entry || strlen(entry) > ST_PROFILE_NAME_MAX))
	    || (unsigned)type >= sizeof(protocols) / sizeof(*protocols) || !protocols[type]
	    || (!system && (type == ST_CONNECTION_SSH_NO_AUTH || type == ST_CONNECTION_MBBS_GHOST)))
		return IO_ERROR_INVALID_ARGUMENT;
	job->port       = port;
	job->protocol   = protocols[type];
	job->system     = system && type != ST_CONNECTION_SSH_NO_AUTH;
	job->entry[0]   = 0;
	job->service[0] = 0;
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
	/* Bind a selection to the destination even if the directory was edited externally. */
	int n = snprintf(job->prefix, sizeof(job->prefix), "%s:%u:%d:%zu:%s:%zu:%s:", job->protocol, job->port,
	    system, strlen(job->host), job->host, strlen(user), user);
	if (n < 0 || (size_t)n >= sizeof(job->prefix))
		return IO_ERROR_OUT_OF_RANGE;
	if (by_entry) {
		size_t left = sizeof(job->prefix) - (size_t)n;
		n = snprintf(job->prefix + n, left, "%zu:%s:", strlen(entry), entry);
		if (n < 0 || (size_t)n >= left)
			return IO_ERROR_OUT_OF_RANGE;
	}
	return 0;
}

static int
store_destination(struct st_secret_job *job, const struct st_profile *p, const char *entry, bool system,
    const char *reference)
{
	size_t type;
	for (type = 0; type < sizeof(protocols) / sizeof(*protocols); ++type) {
		if (!protocols[type])
			continue;
		size_t n = strlen(protocols[type]);
		if (!strncmp(reference, protocols[type], n) && reference[n] == ':')
			break;
	}
	if (type == sizeof(protocols) / sizeof(*protocols))
		return IO_ERROR_CONFLICT;
	const char *port   = reference + strlen(protocols[type]) + 1;
	size_t      digits = strspn(port, "0123456789");
	if (!digits || digits > 5 || port[digits] != ':')
		return IO_ERROR_CONFLICT;
	unsigned long number = strtoul(port, NULL, 10);
	if (number > UINT16_MAX)
		return IO_ERROR_CONFLICT;
	bool by_entry = *job->entry != 0;
	bool role     = job->system;
	int  status   = destination(job, p, entry, system, (int)type, (unsigned)number);
	if (status || by_entry != (*job->entry != 0) || role != job->system)
		return IO_ERROR_CONFLICT;
	return 0;
}

/* A retained selection is @<current destination><original store reference>.
 * Reconstruct the store lookup from the original protocol and port only.
 * Both prefixes must match the profile's host, account, field and entry scope. */
static int
selection(struct st_secret_job *job, const struct st_profile *p, const char *entry, bool system,
    const char **reference)
{
	int status = destination(job, p, entry, system, p->connection_type, p->port);
	if (status || !**reference)
		return status;
	size_t len = strlen(job->prefix);
	if (**reference == '@') {
		const char *current = *reference + 1;
		if (strncmp(current, job->prefix, len))
			return IO_ERROR_CONFLICT;
		snprintf(job->binding, sizeof(job->binding), "@%s", job->prefix);
		*reference = current + len;
		status     = store_destination(job, p, entry, system, *reference);
		if (status)
			return status;
		len = strlen(job->prefix);
	}
	if (strncmp(*reference, job->prefix, len) || !(*reference)[len])
		return IO_ERROR_CONFLICT;
	*reference += len;
	return 0;
}

int
st_secret_rebind(char **out, const struct st_profile *before, const struct st_profile *after,
    const char *entry, bool system)
{
	const char          *id = system ? before->system_password_ref : before->password_ref;
	struct st_secret_job source = {0}, target = {0};
	*out = NULL;
	if (!id || !*id || selection(&source, before, entry, system, &id)
	    || destination(&target, after, entry, system, after->connection_type, after->port)
	    || strcmp(source.host, target.host) || strcmp(source.user, target.user)
	    || strcmp(source.entry, target.entry) || source.system != target.system || strlen(id) > 4096)
		return IO_ERROR_CONFLICT;
	/* Collapse repeated edits to one binding, and drop it on a round trip. */
	const char *binding = strcmp(source.prefix, target.prefix) ? target.prefix : "";
	size_t      size    = strlen(binding) + strlen(source.prefix) + strlen(id) + 2;
	*out = malloc(size);
	if (!*out)
		return IO_ERROR_OUT_OF_MEMORY;
	snprintf(*out, size, "%s%s%s%s", *binding ? "@" : "", binding, source.prefix, id);
	return 0;
}

/* SIP credentials belong to the account, never to a BBS login. Keep the
 * store service and reference namespace distinct even for the same user. */
static int
sip_selection(struct st_secret_job *job, const char *domain, const char *user, const char **reference)
{
	if (!*user || strlen(user) >= sizeof(job->entry))
		return IO_ERROR_INVALID_ARGUMENT;
	strcpy(job->entry, user);
	if (domain) {
		if (!*domain || strlen(domain) > ST_PROFILE_ADDRESS_MAX || strlen(user) > ST_PROFILE_NAME_MAX)
			return IO_ERROR_INVALID_ARGUMENT;
		job->protocol = "sip";
		snprintf(job->service, sizeof(job->service), "SyncTERM:SIP:%s", domain);
		snprintf(job->prefix, sizeof(job->prefix), "sip:%zu:%s:%zu:%s:", strlen(domain), domain, strlen(user), user);
	}
	else {
		job->protocol = "voipms-api";
		strcpy(job->service, "SyncTERM:VoIP.ms API");
		snprintf(job->prefix, sizeof(job->prefix), "voipms-api:%zu:%s:", strlen(user), user);
	}
	if (**reference) {
		size_t length = strlen(job->prefix);
		if (strncmp(*reference, job->prefix, length) || !(*reference)[length])
			return IO_ERROR_CONFLICT;
		*reference += length;
	}
	return 0;
}

static int
start(struct st_secret_job **out, enum st_secret_action action, const struct st_profile *p,
    const char *entry, bool system, const char *domain, const char *user, const char *reference, const char *password)
{
	if (*out || (action == ST_SECRET_READ && !*reference)
	    || (action == ST_SECRET_WRITE && (!*password || strlen(password) > ST_PROFILE_PASSWORD_MAX)))
		return IO_ERROR_INVALID_ARGUMENT;
	struct st_secret_job *job = calloc(1, sizeof(*job));
	if (!job)
		return IO_ERROR_OUT_OF_MEMORY;
	int status = p ? selection(job, p, entry, system, &reference) : sip_selection(job, domain, user, &reference);
	if (status)
		goto fail;
	job->action = action;
	if (action == ST_SECRET_WRITE)
		strcpy(job->input, password);
	status  = IO_ERROR_OUT_OF_MEMORY;
	job->id = strdup(reference);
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

int
st_secret_start(struct st_secret_job **out, enum st_secret_action action, const struct st_profile *p,
    const char *entry, bool system, const char *reference, const char *password)
{
	return start(out, action, p, entry, system, NULL, NULL, reference, password);
}

int
st_secret_start_sip(struct st_secret_job **out, enum st_secret_action action, const char *domain,
    const char *user, const char *reference, const char *password)
{
	return start(out, action, NULL, NULL, false, domain, user, reference, password);
}

int
st_secret_start_voipms(struct st_secret_job **out, enum st_secret_action action, const char *email,
    const char *reference, const char *password)
{
	return start(out, action, NULL, NULL, false, NULL, email, reference, password);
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
