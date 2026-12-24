/* SPDX-License-Identifier: BSD-2-Clause */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include <wincred.h>

#include "st_crypto.h"
#include "st_secret_internal.h"
#include "st_windows_utf.h"

/* Generic credentials have opaque blobs. Only use UTF-16 text from exact
 * network targets, never arbitrary application or domain credentials. */
static int
target(struct st_secret_job *job, const char *name, bool create)
{
	wchar_t     *wide = NULL, *user = NULL, *secret = NULL;
	PCREDENTIALW cred   = NULL;
	int          status = st_windows_utf8_to_utf16(&wide, name);
	if (!status)
		status = st_windows_utf8_to_utf16(&user, *job->entry ? job->entry : job->user);
	if (status)
		goto done;
	if (!CredReadW(wide, CRED_TYPE_GENERIC, 0, &cred)) {
		DWORD error = GetLastError();
		if (error != ERROR_NOT_FOUND || !create) {
			status = error == ERROR_NOT_FOUND ? IO_ERROR_NOT_FOUND : IO_ERROR_PERMISSION_DENIED;
			goto done;
		}
	}
	else if (create) {
		status = IO_ERROR_ALREADY_EXISTS;
		goto done;
	}
	else if (!cred->UserName || wcscmp(user, cred->UserName)) {
		status = IO_ERROR_NOT_FOUND;
		goto done;
	}
	if (job->action == ST_SECRET_LIST) {
		status = st_secret_add(job, name, name);
		goto done;
	}
	if (job->action == ST_SECRET_WRITE) {
		if (atomic_load(&job->cancelled)) {
			status = IO_ERROR_CANCELLED;
			goto done;
		}
		status = st_windows_utf8_to_utf16(&secret, job->input);
		if (status)
			goto done;
		CREDENTIALW update = {0};
		if (cred)
			update = *cred;
		else {
			update.TargetName = wide;
			update.UserName   = user;
			update.Type       = CRED_TYPE_GENERIC;
			update.Persist    = CRED_PERSIST_LOCAL_MACHINE;
		}
		update.CredentialBlob     = (LPBYTE)secret;
		update.CredentialBlobSize = (DWORD)(wcslen(secret) * sizeof(*secret));
		if (!CredWriteW(&update, 0)) {
			status = IO_ERROR_IO;
			goto done;
		}
		if (cred) {
			CredFree(cred);
			cred = NULL;
		}
		if (!CredReadW(wide, CRED_TYPE_GENERIC, 0, &cred)) {
			status = IO_ERROR_IO;
			goto done;
		}
		status = st_secret_add(job, name, name);
		if (status)
			goto done;
	}
	wchar_t text[ST_PROFILE_PASSWORD_MAX + 1] = {0};
	size_t  bytes                             = cred->CredentialBlobSize;
	if (!bytes || bytes % sizeof(*text) || bytes >= sizeof(text)) {
		status = IO_ERROR_INVALID_FORMAT;
		goto done;
	}
	memcpy(text, cred->CredentialBlob, bytes);
	char *utf8 = NULL;
	status     = wcslen(text) * sizeof(*text) == bytes ? st_windows_utf16_to_utf8(&utf8, text)
	                                                   : IO_ERROR_INVALID_FORMAT;
	st_crypto_clear(text, sizeof(text));
	if (!status) {
		status = st_secret_accept(job, utf8, strlen(utf8));
		st_crypto_clear(utf8, strlen(utf8));
		free(utf8);
	}
done:
	if (cred)
		CredFree(cred);
	if (secret)
		st_crypto_clear(secret, wcslen(secret) * sizeof(*secret));
	free(secret);
	free(user);
	free(wide);
	return status;
}

int
st_secret_backend(struct st_secret_job *job)
{
	char own[sizeof(job->service) + sizeof(job->entry) + sizeof("SyncTERM:")], endpoint[96];
	if (*job->entry) {
		snprintf(own, sizeof(own), "%s:%s", job->service, job->entry);
		if (*job->id && strcmp(job->id, own))
			return IO_ERROR_NOT_FOUND;
		int status = target(job, own, job->action == ST_SECRET_WRITE && !*job->id);
		return job->action == ST_SECRET_LIST && status == IO_ERROR_NOT_FOUND ? 0 : status;
	}
	snprintf(own, sizeof(own), "SyncTERM:%s", job->prefix);
	snprintf(endpoint, sizeof(endpoint), "%s:%u", job->host, job->port);
	if (job->action == ST_SECRET_WRITE && !*job->id)
		return target(job, own, true);
	const char *names[] = {own, endpoint, job->host};
	for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i) {
		if (atomic_load(&job->cancelled))
			return IO_ERROR_CANCELLED;
		if (job->action != ST_SECRET_LIST && strcmp(job->id, names[i]))
			continue;
		int status = target(job, names[i], false);
		if (job->action != ST_SECRET_LIST || (status && status != IO_ERROR_NOT_FOUND))
			return status;
	}
	return job->action == ST_SECRET_LIST ? 0 : IO_ERROR_NOT_FOUND;
}

void
st_secret_backend_cancel(struct st_secret_job *job)
{
	(void)job;
}
