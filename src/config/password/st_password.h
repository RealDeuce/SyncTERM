/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_PASSWORD_H
#define ST_PASSWORD_H

#include <stdbool.h>
#include <stddef.h>

#include "st_profile.h"

struct st_password_rules {
	size_t      length;
	int         minimum[4]; /* Upper, lower, digits, punctuation. -1 disables a class. */
	const char *symbols;
	const char *exclude;
};

int st_password_generate(char output[ST_PROFILE_PASSWORD_MAX + 1], const struct st_password_rules *rules);

struct st_secret_item {
	char *reference;
	char *label;
};

enum st_secret_action {
	ST_SECRET_LIST,
	ST_SECRET_READ,
	ST_SECRET_WRITE
};
struct st_secret_job;

struct st_secret_result {
	struct st_secret_item *items;
	size_t                 count;
	char                   password[ST_PROFILE_PASSWORD_MAX + 1];
	int                    status;
};

/* Prepare a caller-owned reference for an explicitly approved protocol or port change.
 * This does not access the store or change either profile. */
int st_secret_rebind(char **out, const struct st_profile *before, const struct st_profile *after,
    const char *entry, bool system);

/* The caller owns one operation until finish. Only finish reads its result. */
int  st_secret_start(struct st_secret_job **job, enum st_secret_action action, const struct st_profile *profile,
     const char *entry, bool system, const char *reference, const char *password);
int  st_secret_start_sip(struct st_secret_job **job, enum st_secret_action action, const char *domain,
     const char *user, const char *reference, const char *password);
int  st_secret_start_voipms(struct st_secret_job **job, enum st_secret_action action,
     const char *email, const char *reference, const char *password);
bool st_secret_ready(struct st_secret_job *job);
void st_secret_cancel(struct st_secret_job *job);
void st_secret_finish(struct st_secret_job **job, struct st_secret_result *result);
void st_secret_result_dispose(struct st_secret_result *result);
#endif
