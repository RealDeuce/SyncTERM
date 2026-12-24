/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_VOIPMS_H
#define ST_VOIPMS_H

#include <stdbool.h>
#include <stdint.h>

#include "st_profile.h"
#include "st_webget.h"

struct st_voipms_call;
typedef int (*st_voipms_get_fn)(const struct st_webget_request *, const char *, char *, size_t);

struct st_voipms_destination {
	char number[16]; /* E.164 digits for the rate lookup */
	char dial[3 + 16]; /* empty to dial the original address */
	bool value_route;
};

bool st_voipms_prepare_destination(const char *domain, const struct st_profile *profile, bool default_value,
    struct st_voipms_destination *dest);
struct st_voipms_call *st_voipms_start(const char *number, const char *email, const char *password,
    bool value_route, st_voipms_get_fn get);
void st_voipms_answered(struct st_voipms_call *call, uint64_t now);
void st_voipms_ended(struct st_voipms_call *call, uint64_t now);
bool st_voipms_ready(struct st_voipms_call *call);
bool st_voipms_cost(struct st_voipms_call *call, uint64_t now, uint64_t *micro_usd);
void st_voipms_stop(struct st_voipms_call *call);

#endif
