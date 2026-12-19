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
	if (*job->service) {
		if (!*job->entry)
			return IO_ERROR_INVALID_ARGUMENT;
		if (job->action == ST_SECRET_LIST)
			return st_secret_add(job, "one", job->entry);
		return st_secret_accept(job, "test", 4);
	}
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
	CHECK(!st_secret_start(&job, ST_SECRET_LIST, &p, p.name, false, "", ""));
	st_secret_finish(&job, &list);
	CHECK(!job && !list.status && list.count == 2);
	const char *ref = list.items[0].reference;
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, ref, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	CHECK(!result.password[0]);
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, p.name, true, ref, "") == IO_ERROR_CONFLICT);
	p.port++;
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, ref, "") == IO_ERROR_CONFLICT);
	p.port--;
	p.username[0] = 'A';
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, ref, "") == IO_ERROR_CONFLICT);
	p.username[0] = 'E';
	CHECK(!st_secret_start(&job, ST_SECRET_WRITE, &p, p.name, false, "", "test"));
	st_secret_finish(&job, &result);
	CHECK(!result.status && result.count == 1 && !strcmp(result.items[0].reference, ref));
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_WRITE, &p, p.name, false, ref, "mismatch"));
	st_secret_finish(&job, &result);
	CHECK(result.status == IO_ERROR_IO);
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, list.items[1].reference, ""));
	st_secret_cancel(job);
	st_secret_finish(&job, &result);
	CHECK(result.status == IO_ERROR_CANCELLED);
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, list.items[1].reference, ""));
	st_secret_finish(&job, NULL);
	CHECK(!job);
	st_secret_result_dispose(&list);
	const enum st_connection_type types[] = {ST_CONNECTION_SERIAL, ST_CONNECTION_SERIAL_3WIRE,
	    ST_CONNECTION_MODEM, ST_CONNECTION_SHELL, ST_CONNECTION_TELNET};
	for (size_t i = 0; i < sizeof(types) / sizeof(*types); ++i) {
		p.connection_type = types[i];
		strcpy(p.address, "/dev/tty00");
		strcpy(p.username, "same");
		if (types[i] == ST_CONNECTION_TELNET)
			p.username[0] = 0;
		CHECK(st_secret_start(&job, ST_SECRET_LIST, &p, "", false, "", "") == IO_ERROR_INVALID_ARGUMENT);
		CHECK(!st_secret_start(&job, ST_SECRET_LIST, &p, "First", false, "", ""));
		st_secret_finish(&job, &list);
		CHECK(!list.status && list.count == 1 && !strcmp(list.items[0].label, "First"));
		ref = list.items[0].reference;
		CHECK(st_secret_start(&job, ST_SECRET_READ, &p, "Second", false, ref, "") == IO_ERROR_CONFLICT);
		CHECK(st_secret_start(&job, ST_SECRET_READ, &p, "First", true, ref, "") == IO_ERROR_CONFLICT);
		CHECK(!st_secret_start(&job, ST_SECRET_READ, &p, "First", false, ref, ""));
		st_secret_finish(&job, &result);
		CHECK(!result.status && !strcmp(result.password, "test"));
		st_secret_result_dispose(&result);
		st_secret_result_dispose(&list);
	}
	p.address[0] = 0;
	strcpy(p.username, "test");
	CHECK(!st_secret_start(&job, ST_SECRET_LIST, &p, "No address", false, "", ""));
	st_secret_finish(&job, &list);
	CHECK(!list.status && list.count == 1 && !strcmp(list.items[0].label, "No address"));
	st_secret_result_dispose(&list);
	return 0;
}
