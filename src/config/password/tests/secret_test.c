/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include "st_secret_internal.h"

#define CHECK(x)                                                        \
	do {                                                            \
		if (!(x)) {                                             \
			fprintf(stderr, "line %d: %s\n", __LINE__, #x); \
			return 1;                                       \
		}                                                       \
	} while (0)

int
st_secret_backend(struct st_secret_job *job)
{
	if (strcmp(job->host, "bbs.example") || strcmp(job->user, "Example"))
		return IO_ERROR_INVALID_ARGUMENT;
	if (job->action == ST_SECRET_LIST) {
		int status = st_secret_add(job, "one", "first");
		return status ? status : st_secret_add(job, "two", "second");
	}
	if (!strcmp(job->id, "two")) {
		while (!atomic_load(&job->cancelled))
			st_thread_yield();
		return IO_ERROR_CANCELLED;
	}
	if (job->action == ST_SECRET_WRITE) {
		int status = st_secret_add(job, "one", "first");
		if (status)
			return status;
	}
	return st_secret_accept(job, "test", 4);
}

void
st_secret_backend_cancel(struct st_secret_job *job)
{
	(void)job;
}

int
main(void)
{
	struct st_profile       p   = {.connection_type = ST_CONNECTION_TELNET,
		    .port                               = 23,
		    .address                            = "BBS.Example",
		    .username                           = "Example"};
	struct st_secret_job   *job = NULL;
	struct st_secret_result list, result;
	CHECK(!st_secret_start(&job, ST_SECRET_LIST, &p, false, "", ""));
	st_secret_finish(&job, &list);
	CHECK(!job && !list.status && list.count == 2);
	const char *ref = list.items[0].reference;
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, false, ref, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	CHECK(!result.password[0]);
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, true, ref, "") == IO_ERROR_CONFLICT);
	p.port++;
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, false, ref, "") == IO_ERROR_CONFLICT);
	p.port--;
	p.username[0] = 'A';
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, false, ref, "") == IO_ERROR_CONFLICT);
	p.username[0] = 'E';
	CHECK(!st_secret_start(&job, ST_SECRET_WRITE, &p, false, "", "test"));
	st_secret_finish(&job, &result);
	CHECK(!result.status && result.count == 1 && !strcmp(result.items[0].reference, ref));
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_WRITE, &p, false, ref, "mismatch"));
	st_secret_finish(&job, &result);
	CHECK(result.status == IO_ERROR_IO);
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, false, list.items[1].reference, ""));
	st_secret_cancel(job);
	st_secret_finish(&job, &result);
	CHECK(result.status == IO_ERROR_CANCELLED);
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, false, list.items[1].reference, ""));
	st_secret_finish(&job, NULL);
	CHECK(!job);
	st_secret_result_dispose(&list);
	return 0;
}
