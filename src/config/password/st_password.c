/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdint.h>
#include <string.h>

#include "io_error.h"
#include "st_crypto.h"
#include "st_password.h"

struct entropy {
	uint8_t bytes[128];
	size_t  remaining;
};

/* Rejection sampling leaves an integral number of equally sized buckets. */
static int
choose(struct entropy *pool, size_t range, size_t *index)
{
	unsigned byte;
	do {
		if (pool->remaining == 0) {
			if (st_crypto_random(pool->bytes, sizeof(pool->bytes)) != ST_CRYPTO_OK)
				return IO_ERROR_NOT_SUPPORTED;
			pool->remaining = sizeof(pool->bytes);
		}
		byte = pool->bytes[--pool->remaining];
	} while (byte >= 256 - 256 % range);
	*index = byte % range;
	return 0;
}

int
st_password_generate(char output[ST_PROFILE_PASSWORD_MAX + 1], const struct st_password_rules *rules)
{
	struct entropy pool = {0};
	char           alphabet[94];
	size_t         start[5], count = 0, required = 0, used = 0, index;
	int            status = IO_ERROR_INVALID_ARGUMENT;
	st_crypto_clear(output, ST_PROFILE_PASSWORD_MAX + 1);
	if (!rules || !rules->length || rules->length > ST_PROFILE_PASSWORD_MAX || !rules->symbols
	    || !rules->exclude)
		return status;
	for (const char *p = rules->symbols; *p; ++p)
		if (*p < '!' || *p > '~' || (*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z')
		    || (*p >= 'a' && *p <= 'z'))
			return status;
	for (const char *p = rules->exclude; *p; ++p)
		if (*p < '!' || *p > '~')
			return status;
	for (size_t i = 0; i < 4; ++i) {
		start[i] = count;
		if (rules->minimum[i] == -1)
			continue;
		if (rules->minimum[i] < 0 || (size_t)rules->minimum[i] > rules->length - required)
			return status;
		required += (size_t)rules->minimum[i];
		for (int ch = '!'; ch <= '~'; ++ch) {
			size_t group = ch >= 'A' && ch <= 'Z'   ? 0
			               : ch >= 'a' && ch <= 'z' ? 1
			               : ch >= '0' && ch <= '9' ? 2
			                                        : 3;
			if (group == i && (i != 3 || strchr(rules->symbols, ch)) && !strchr(rules->exclude, ch))
				alphabet[count++] = (char)ch;
		}
		if (count == start[i] && rules->minimum[i])
			return status;
	}
	if (!count)
		return status;
	start[4] = count;
	for (size_t i = 0; i <= 4; ++i) {
		size_t first = i == 4 ? 0 : start[i];
		size_t range = i == 4 ? count : start[i + 1] - first;
		int    n     = i == 4 ? (int)(rules->length - used) : rules->minimum[i];
		for (int j = 0; j < n; ++j) {
			status = choose(&pool, range, &index);
			if (status)
				goto done;
			output[used++] = alphabet[first + index];
		}
	}
	while (used > 1) {
		status = choose(&pool, used, &index);
		if (status)
			goto done;
		char temp     = output[--used];
		output[used]  = output[index];
		output[index] = temp;
	}
done:
	st_crypto_clear(&pool, sizeof(pool));
	if (status)
		st_crypto_clear(output, ST_PROFILE_PASSWORD_MAX + 1);
	return status;
}
