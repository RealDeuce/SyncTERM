/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "voipms.h"
#include "st_crypto.h"
#include "st_settings.h"
#include "st_threads.h"
#include "string_util.h"

/* Only use the JSON and ordered dictionary interfaces from D-Modem's libre. */
struct pl;
#include <re_list.h>
#include <re_mem.h>
#include <re_odict.h>
#include <re_json.h>

struct st_voipms_call {
	st_thread_t thread;
	atomic_bool stop;
	atomic_bool ready;
	atomic_uint_fast64_t answered, ended;
	/* Only the lookup worker writes these, before publishing ready. */
	uint64_t per_minute;
	unsigned increment;
	char number[16];
	bool value_route;
	st_voipms_get_fn get;
	/* At most three bytes per escaped octet, plus keys and method arguments. */
	char params[3 * (254 + 128) + 160];
};

bool
st_voipms_prepare_destination(const char *domain, const struct st_profile *profile, bool default_value,
    struct st_voipms_destination *dest)
{
	if (!st_sip_is_voipms(domain))
		return false;
	const char *address = profile->address;
	char *digits = dest->number;
	bool international = true;
	if (*address == '+')
		++address;
	else if (!strncmp(address, "011", 3))
		address += 3;
	else if (!strncmp(address, "00", 2))
		address += 2;
	else if (!strncmp(address, "033", 3) || !strncmp(address, "044", 3)) {
		/* A manually dialed route also determines the default estimate. */
		default_value = address[1] == '3';
		address += 3;
	}
	else
		international = false;
	size_t n = 0;
	for (; *address; ++address) {
		if (strchr(" ()-.", *address))
			continue;
		if (n == 15 || !ascii_is_digit((unsigned char)*address))
			return false;
		digits[n++] = *address;
	}
	if (n < 7 || digits[0] == '0')
		return false;
	/* Only rewrite full international or North American phone numbers. */
	if (profile->voipms_route != ST_VOIPMS_ROUTE_DEFAULT && !international
	    && n != 10 && !(n == 11 && digits[0] == '1'))
		return false;
	if (n == 10 && !international) {
		memmove(digits + 1, digits, n);
		++n;
		digits[0] = '1';
	}
	digits[n] = 0;
	dest->value_route = default_value;
	dest->dial[0] = 0;
	if (profile->voipms_route == ST_VOIPMS_ROUTE_VALUE || profile->voipms_route == ST_VOIPMS_ROUTE_PREMIUM) {
		dest->value_route = profile->voipms_route == ST_VOIPMS_ROUTE_VALUE;
		memcpy(dest->dial, dest->value_route ? "033" : "044", 3);
		memcpy(dest->dial + 3, digits, n + 1);
	}
	return true;
}

/* REST fields can be JSON numbers or decimal strings. Keep money in
 * millionths of a dollar and avoid locale-dependent decimal conversion. */
static bool
decimal(const struct odict *row, const char *key, unsigned scale, uint64_t *result)
{
	const struct odict_entry *field = odict_lookup(row, key);
	uint64_t max = UINT64_C(9999) * scale;
	if (odict_entry_type(field) == ODICT_STRING) {
		const char *s = odict_entry_str(field);
		uint64_t v = 0;
		if (!ascii_is_digit((unsigned char)*s))
			return false;
		while (ascii_is_digit((unsigned char)*s)) {
			v = v * 10 + (unsigned)(*s++ - '0');
			if (v > 9999)
				return false;
		}
		v *= scale;
		if (*s == '.' && scale > 1) {
			++s;
			if (!*s)
				return false;
			while (ascii_is_digit((unsigned char)*s)) {
				scale /= 10;
				if (!scale && *s != '0')
					return false;
				v += scale * (unsigned)(*s++ - '0');
			}
		}
		if (*s || v > max)
			return false;
		*result = v;
		return true;
	}
	double v;
	if (odict_entry_type(field) == ODICT_INT)
		v = (double)odict_entry_int(field);
	else if (odict_entry_type(field) == ODICT_DOUBLE)
		v = odict_entry_dbl(field);
	else
		return false;
	v *= scale;
	if (!(v >= 0 && v <= (double)max))
		return false;
	*result = (uint64_t)(v + 0.5);
	return v - (double)*result < 0.00001 && (double)*result - v < 0.00001;
}

static void
find_rate(struct st_voipms_call *call, const struct odict *rates)
{
	size_t longest = 0;
	const struct odict *match = NULL;
	for (struct le *le = rates->lst.head; le; le = le->next) {
		const struct odict *row = odict_entry_object(le->data);
		if (!row)
			return;
		char digits[24];
		const char *prefix = odict_string(row, "prefix");
		if (!prefix) {
			const struct odict_entry *field = odict_lookup(row, "prefix");
			if (odict_entry_type(field) != ODICT_INT)
				return;
			snprintf(digits, sizeof(digits), "%" PRId64, odict_entry_int(field));
			prefix = digits;
		}
		size_t len = strlen(prefix);
		if (!len || len < longest || strncmp(call->number, prefix, len))
			continue;
		match = len == longest ? NULL : row;
		longest = len;
	}
	uint64_t increment;
	if (!match || !decimal(match, "increment", 1, &increment) || !increment || increment > 60 ||
	    !decimal(match, "rate", 1000000, &call->per_minute))
		return;
	call->increment = (unsigned)increment;
}

static bool
progress(const struct st_webget_progress *unused, void *context)
{
	struct st_voipms_call *call = context;
	(void)unused;
	return !atomic_load(&call->stop);
}

static struct odict *
query(struct st_voipms_call *call, const char *key)
{
	const struct st_webget_request request = {
		.url = "https://voip.ms/api/v1/rest.php",
		.connect_timeout_ms = 2500, .io_timeout_ms = 2500,
		.progress = progress, .progress_context = call,
	};
	size_t size = 65536;
	char *body = malloc(size);
	struct odict *root = NULL, *rows = NULL;
	if (body && !atomic_load(&call->stop) && !call->get(&request, call->params, body, size) &&
	    !json_decode_odict(&root, 16, body, strlen(body), 8)) {
		const char *status = odict_string(root, "status");
		if (status && !strcmp(status, "success"))
			rows = mem_ref(odict_get_array(root, key));
	}
	mem_deref(root);
	free(body);
	return rows;
}

static int
lookup(void *context)
{
	struct st_voipms_call *call = context;
	size_t used = strlen(call->params);
	char *method = call->params + used;
	size_t room = sizeof(call->params) - used;
	snprintf(method, room, "&method=getRoutes");
	struct odict *routes = query(call, "routes");
	if (routes) {
		const char *name = call->value_route ? "Value" : "Premium";
		for (struct le *le = routes->lst.head; le; le = le->next) {
			const struct odict *row = odict_entry_object(le->data);
			const char *desc = row ? odict_string(row, "description") : NULL;
			uint64_t route;
			if (!desc || ascii_case_compare(desc, name) || !decimal(row, "value", 1, &route))
				continue;
			snprintf(method, room, "&method=getTerminationRates&query=%s&route=%" PRIu64,
			    call->number, route);
			struct odict *rates = query(call, "rates");
			if (rates)
				find_rate(call, rates);
			mem_deref(rates);
			break;
		}
		mem_deref(routes);
	}
	st_crypto_clear(call->params, sizeof(call->params));
	atomic_store(&call->ready, true);
	return 0;
}

static char *
encode(char *out, const char *s)
{
	static const char hex[] = "0123456789ABCDEF";
	while (*s) {
		unsigned char c = (unsigned char)*s++;
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || ascii_is_digit(c) || strchr("-_.~", c))
			*out++ = (char)c;
		else {
			*out++ = '%';
			*out++ = hex[c >> 4];
			*out++ = hex[c & 15];
		}
	}
	*out = 0;
	return out;
}

struct st_voipms_call *
st_voipms_start(const char *number, const char *email, const char *password, bool value_route, st_voipms_get_fn get)
{
	if (!*email || !*password || strlen(email) > 254 || strlen(password) > 128 ||
	    !*number || strlen(number) > 15 || number[strspn(number, "0123456789")])
		return NULL;
	struct st_voipms_call *call = calloc(1, sizeof(*call));
	if (!call)
		return NULL;
	atomic_init(&call->stop, false);
	atomic_init(&call->ready, false);
	atomic_init(&call->answered, 0);
	atomic_init(&call->ended, 0);
	call->get = get;
	call->value_route = value_route;
	memcpy(call->number, number, strlen(number) + 1);
	static const char username_key[] = "api_username=";
	static const char password_key[] = "&api_password=";
	memcpy(call->params, username_key, sizeof(username_key) - 1);
	char *p = encode(call->params + sizeof(username_key) - 1, email);
	memcpy(p, password_key, sizeof(password_key) - 1);
	encode(p + sizeof(password_key) - 1, password);
	if (st_thread_create(&call->thread, lookup, call) != ST_THREAD_SUCCESS) {
		st_crypto_clear(call->params, sizeof(call->params));
		free(call);
		return NULL;
	}
	return call;
}

void
st_voipms_stop(struct st_voipms_call *call)
{
	if (!call)
		return;
	atomic_store(&call->stop, true);
	st_thread_join(call->thread, NULL);
	free(call);
}

/* SIP answer precedes the modem's CONNECT by the negotiation time. */
void
st_voipms_answered(struct st_voipms_call *call, uint64_t now)
{
	uint_fast64_t unset = 0;
	atomic_compare_exchange_strong(&call->answered, &unset, now);
}

void
st_voipms_ended(struct st_voipms_call *call, uint64_t now)
{
	uint_fast64_t unset = 0;
	atomic_compare_exchange_strong(&call->ended, &unset, now);
}

bool
st_voipms_ready(struct st_voipms_call *call)
{
	return atomic_load(&call->ready);
}

bool
st_voipms_cost(struct st_voipms_call *call, uint64_t now, uint64_t *micro_usd)
{
	if (!call || !st_voipms_ready(call) || !call->increment)
		return false;
	uint64_t start = atomic_load(&call->answered);
	uint64_t end = atomic_load(&call->ended);
	if (end)
		now = end;
	if (!start || now < start)
		return false;
	uint64_t period = 1000 * call->increment;
	uint64_t periods = now == start ? 1 : 1 + (now - start - 1) / period;
	uint64_t price = call->per_minute * call->increment;
	if (price && periods > (UINT64_MAX - 30) / price)
		return false;
	*micro_usd = (periods * price + 30) / 60;
	return true;
}
