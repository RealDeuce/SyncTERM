/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_SECRET_INTERNAL_H
#define ST_SECRET_INTERNAL_H

#include <stdatomic.h>

#include "io_error.h"
#include "st_password.h"
#include "st_threads.h"

struct st_secret_job {
	st_thread_t             thread;
	atomic_bool             done, cancelled;
	st_mutex_t              mutex; /* Protects the backend cancellation handle. */
	void                   *cancel_handle;
	enum st_secret_action   action;
	char                    host[ST_PROFILE_ADDRESS_MAX + 1], user[ST_PROFILE_PASSWORD_MAX + 1];
	const char             *protocol;
	unsigned                port;
	bool                    system;
	char                    service[ST_PROFILE_ADDRESS_MAX + sizeof("SyncTERM:SIP:")], entry[ST_PROFILE_NAME_MAX + 1];
	char                    prefix[320];
	char                    binding[321]; /* Optional @destination prefix for a retained selection. */
	char                   *id;
	char                    input[ST_PROFILE_PASSWORD_MAX + 1];
	struct st_secret_result result;
};

int  st_secret_add(struct st_secret_job *, const char *id, const char *label);
int  st_secret_accept(struct st_secret_job *, const char *text, size_t size);
int  st_secret_backend(struct st_secret_job *);
void st_secret_backend_cancel(struct st_secret_job *);
#endif
