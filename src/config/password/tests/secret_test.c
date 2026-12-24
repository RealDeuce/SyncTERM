/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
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
	/* This store locates the original item by protocol and port. */
	if (strcmp(job->protocol, "telnet") || job->port != 23)
		return IO_ERROR_NOT_FOUND;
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
	struct st_profile ssh = p;
	ssh.connection_type   = ST_CONNECTION_SSH;
	ssh.port              = 22;
	p.password_ref        = list.items[0].reference;
	char *kept = NULL, *again = NULL;
	CHECK(!st_secret_rebind(&kept, &p, &ssh, p.name, false));
	CHECK(kept && strcmp(kept, ref));
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, kept, "") == IO_ERROR_CONFLICT);
	CHECK(st_secret_start(&job, ST_SECRET_READ, &ssh, p.name, true, kept, "") == IO_ERROR_CONFLICT);
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &ssh, p.name, false, kept, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	CHECK(!st_secret_start(&job, ST_SECRET_WRITE, &ssh, p.name, false, kept, "test"));
	st_secret_finish(&job, &result);
	CHECK(!result.status && result.count == 1 && !strcmp(result.items[0].reference, kept));
	st_secret_result_dispose(&result);
	ssh.password_ref = kept;
	CHECK(!st_secret_rebind(&again, &ssh, &p, p.name, false) && !strcmp(again, ref));
	free(again);
	struct st_profile alternate = ssh;
	alternate.port = 2222;
	CHECK(!st_secret_rebind(&again, &ssh, &alternate, p.name, false));
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &alternate, p.name, false, again, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	free(again);
	const char *invalid[] = {"", "unknown:1:", "ssh:65536:", "telnet:23:0:11:bbs.example:7:Example:",
	    "telnet:23:0:11:bbs.example:7:Changed:one", "telnet:23:1:11:bbs.example:7:Example:one"};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
		char bad[128];
		snprintf(bad, sizeof(bad), "@ssh:22:0:11:bbs.example:7:Example:%s", invalid[i]);
		CHECK(st_secret_start(&job, ST_SECRET_READ, &ssh, p.name, false, bad, "") == IO_ERROR_CONFLICT);
	}
	ssh.port++;
	CHECK(st_secret_rebind(&again, &ssh, &p, p.name, false) == IO_ERROR_CONFLICT);
	CHECK(st_secret_start(&job, ST_SECRET_READ, &ssh, p.name, false, kept, "") == IO_ERROR_CONFLICT);
	ssh.username[0] = 'X';
	CHECK(st_secret_rebind(&again, &p, &ssh, p.name, false) == IO_ERROR_CONFLICT);
	ssh.username[0] = 'E';
	ssh.address[0]  = 'X';
	CHECK(st_secret_rebind(&again, &p, &ssh, p.name, false) == IO_ERROR_CONFLICT);
	free(kept);
	p.password_ref = NULL;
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
	CHECK(!st_secret_start_sip(&job, ST_SECRET_LIST, "sip.example", "alice", "", ""));
	st_secret_finish(&job, &list);
	CHECK(!list.status && list.count == 1);
	ref = list.items[0].reference;
	CHECK(st_secret_start_voipms(&job, ST_SECRET_READ, "alice", ref, "") == IO_ERROR_CONFLICT);
	CHECK(st_secret_start_sip(&job, ST_SECRET_READ, "elsewhere", "alice", ref, "") == IO_ERROR_CONFLICT);
	CHECK(st_secret_start_sip(&job, ST_SECRET_READ, "sip.example", "bob", ref, "") == IO_ERROR_CONFLICT);
	CHECK(st_secret_start(&job, ST_SECRET_READ, &p, p.name, false, ref, "") == IO_ERROR_CONFLICT);
	CHECK(!st_secret_start_sip(&job, ST_SECRET_READ, "sip.example", "alice", ref, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	st_secret_result_dispose(&list);
	CHECK(!st_secret_start_voipms(&job, ST_SECRET_LIST, "alice@example.org", "", ""));
	st_secret_finish(&job, &list);
	CHECK(!list.status && list.count == 1);
	ref = list.items[0].reference;
	CHECK(st_secret_start_sip(&job, ST_SECRET_READ, "voip.ms", "alice@example.org", ref, "") == IO_ERROR_CONFLICT);
	CHECK(st_secret_start_voipms(&job, ST_SECRET_READ, "bob@example.org", ref, "") == IO_ERROR_CONFLICT);
	CHECK(!st_secret_start_voipms(&job, ST_SECRET_READ, "alice@example.org", ref, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	st_secret_result_dispose(&list);
	const enum st_connection_type types[] = {ST_CONNECTION_SERIAL, ST_CONNECTION_SERIAL_3WIRE,
	    ST_CONNECTION_MODEM, ST_CONNECTION_DMODEM, ST_CONNECTION_SHELL, ST_CONNECTION_TELNET};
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
	p.password_ref = list.items[0].reference;
	ssh = p;
	ssh.connection_type = ST_CONNECTION_SSH;
	CHECK(!st_secret_rebind(&kept, &p, &ssh, "No address", false));
	CHECK(st_secret_start(&job, ST_SECRET_READ, &ssh, "Different", false, kept, "") == IO_ERROR_CONFLICT);
	CHECK(!st_secret_start(&job, ST_SECRET_READ, &ssh, "No address", false, kept, ""));
	st_secret_finish(&job, &result);
	CHECK(!result.status && !strcmp(result.password, "test"));
	st_secret_result_dispose(&result);
	free(kept);
	st_secret_result_dispose(&list);
	return 0;
}
