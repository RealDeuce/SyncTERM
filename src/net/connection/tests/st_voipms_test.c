/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "st_threads.h"
#include "voipms.h"

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #test); return 1; } } while (0)

static const char *rates;
static unsigned requests;
static bool value;
static atomic_bool waiting;
static const struct timespec pause_time = {0, 1000000};

static int
get(const struct st_webget_request *request, const char *params, char *body, size_t capacity)
{
	CHECK(!strcmp(request->url, "https://voip.ms/api/v1/rest.php"));
	CHECK(strstr(params, "api_username=a%2Bb%40example.org&api_password=p%26%25%3D&"));
	if (!rates) {
		atomic_store(&waiting, true);
		while (request->progress(NULL, request->progress_context))
			st_thread_sleep(&pause_time, NULL);
		return -1;
	}
	const char *reply = rates;
	if (++requests == 1) {
		CHECK(strstr(params, "method=getRoutes"));
		reply = "{\"status\":\"success\",\"routes\":[{\"description\":\"Premium\",\"value\":\"2\"},"
		    "{\"description\":\"Value\",\"value\":1}]}";
	}
	else {
		CHECK(requests == 2 && strstr(params, "method=getTerminationRates"));
		CHECK(strstr(params, "query=14165550123") && strstr(params, value ? "route=1" : "route=2"));
	}
	CHECK(strlen(reply) < capacity);
	memcpy(body, reply, strlen(reply) + 1);
	return 0;
}

static struct st_voipms_call *
start(void)
{
	requests = 0;
	return st_voipms_start("14165550123", "a+b@example.org", "p&%=", value, get);
}

int
main(void)
{
	struct st_profile profile = {0};
	struct st_voipms_destination dest;
	const char *provider = "toronto1.voip.ms";
	strcpy(profile.address, "(416) 555-0123");
	CHECK(st_voipms_prepare_destination(provider, &profile, true, &dest));
	CHECK(!strcmp(dest.number, "14165550123") && !*dest.dial && dest.value_route);
	profile.voipms_route = ST_VOIPMS_ROUTE_PREMIUM;
	CHECK(!st_voipms_prepare_destination("example.org", &profile, true, &dest));
	CHECK(st_voipms_prepare_destination(provider, &profile, true, &dest));
	CHECK(!strcmp(dest.dial, "04414165550123") && !dest.value_route);
	profile.voipms_route = ST_VOIPMS_ROUTE_VALUE;
	const char *international[] = {"+442012345678", "011442012345678", "00442012345678", "044442012345678"};
	for (size_t i = 0; i < sizeof(international) / sizeof(*international); ++i) {
		strcpy(profile.address, international[i]);
		CHECK(st_voipms_prepare_destination(provider, &profile, false, &dest));
		CHECK(!strcmp(dest.number, "442012345678") && !strcmp(dest.dial, "033442012345678"));
		CHECK(dest.value_route);
	}
	const char *skip[] = {"sip:123@example.org", "1234567890123456", "911", "4443", "1234567", "*97"};
	for (size_t i = 0; i < sizeof(skip) / sizeof(*skip); ++i) {
		strcpy(profile.address, skip[i]);
		CHECK(!st_voipms_prepare_destination(provider, &profile, false, &dest));
	}
	profile.voipms_route = ST_VOIPMS_ROUTE_DEFAULT;
	strcpy(profile.address, "03314165550123");
	CHECK(st_voipms_prepare_destination(provider, &profile, false, &dest));
	CHECK(!strcmp(dest.number, "14165550123") && !*dest.dial && dest.value_route);
	rates = "{\"status\":\"success\",\"rates\":[{\"prefix\":1416,\"rate\":\"0.00900\",\"increment\":\"6\"},"
	    "{\"prefix\":\"1\",\"rate\":0.02,\"increment\":60},{\"prefix\":1417,\"rate\":0.03,\"increment\":60}]}";
	uint64_t cost;
	for (int i = 0; i < 2; i++) {
		value = i != 0;
		struct st_voipms_call *call = start();
		CHECK(call && !st_voipms_cost(call, 1000, &cost));
		st_voipms_answered(call, 1000);
		for (int n = 0; n < 2000 && !st_voipms_cost(call, 1000, &cost); ++n)
			st_thread_sleep(&pause_time, NULL);
		CHECK(st_voipms_cost(call, 1000, &cost) && cost == 900);
		CHECK(st_voipms_cost(call, 7000, &cost) && cost == 900);
		CHECK(st_voipms_cost(call, 7001, &cost) && cost == 1800);
		st_voipms_answered(call, 30000);
		st_voipms_ended(call, 61000);
		st_voipms_ended(call, 75000);
		CHECK(st_voipms_cost(call, 80000, &cost) && cost == 9000);
		st_voipms_stop(call);
		CHECK(requests == 2);
		rates = "{\"status\":\"success\",\"rates\":[{\"prefix\":\"1\",\"rate\":0.009,\"increment\":6}]}";
	}
	const char *invalid[] = {
		"{",
		"{\"status\":\"invalid_credentials\"}",
		"{\"status\":\"success\",\"rates\":[{\"prefix\":44,\"rate\":1,\"increment\":6}]}",
		"{\"status\":\"success\",\"rates\":[{\"prefix\":1,\"rate\":1,\"increment\":0}]}",
		"{\"status\":\"success\",\"rates\":[{\"prefix\":1,\"rate\":\"-1\",\"increment\":6}]}",
		("{\"status\":\"success\",\"rates\":[{\"prefix\":1,\"rate\":1,\"increment\":6},"
		    "{\"prefix\":1,\"rate\":2,\"increment\":6}]}"),
	};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
		rates = invalid[i];
		struct st_voipms_call *call = start();
		CHECK(call);
		st_voipms_answered(call, 1000);
		while (!st_voipms_ready(call))
			st_thread_sleep(&pause_time, NULL);
		CHECK(!st_voipms_cost(call, 2000, &cost));
		st_voipms_stop(call);
		CHECK(requests == 2);
	}
	rates = NULL;
	struct st_voipms_call *call = start();
	CHECK(call);
	while (!atomic_load(&waiting))
		st_thread_sleep(&pause_time, NULL);
	st_voipms_stop(call);
	return 0;
}
