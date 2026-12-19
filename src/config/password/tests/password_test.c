/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include "io_error.h"
#include "st_crypto.h"
#include "st_password.h"

#define CHECK(x)                                                        \
	do {                                                            \
		if (!(x)) {                                             \
			fprintf(stderr, "line %d: %s\n", __LINE__, #x); \
			return 1;                                       \
		}                                                       \
	} while (0)

int
main(void)
{
	char                     password[129];
	struct st_password_rules rules = {
	    8, {2, 2, 2, 2},
             "!@!", "l10O@"
        };
	int status = st_password_generate(password, &rules);
	if (status == IO_ERROR_NOT_SUPPORTED) {
		CHECK(!password[0]);
		return 0;
	}
	for (int i = 0; i < 100; ++i) {
		CHECK(!st_password_generate(password, &rules));
		CHECK(strlen(password) == 8 && !strpbrk(password, rules.exclude));
		int counts[4] = {0};
		for (const char *p = password; *p; ++p)
			counts[*p == '!' ? 3 : *p <= '9' ? 2 : *p <= 'Z' ? 0 : 1]++;
		for (int j = 0; j < 4; ++j)
			CHECK(counts[j] == 2);
	}
	rules.length = 7;
	CHECK(st_password_generate(password, &rules) && !password[0]);
	rules = (struct st_password_rules) {
	    128, {-1, -1, -1, 0},
             "+", ""
        };
	CHECK(!st_password_generate(password, &rules) && strspn(password, "+") == 128);
	rules.length = 1;
	CHECK(!st_password_generate(password, &rules) && !strcmp(password, "+"));
	rules.exclude = "+";
	CHECK(st_password_generate(password, &rules));
	rules.symbols = "a\n";
	CHECK(st_password_generate(password, &rules));
	rules.minimum[3] = -1;
	CHECK(st_password_generate(password, &rules));
	return 0;
}
