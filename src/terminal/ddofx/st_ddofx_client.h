#ifndef ST_DDOFX_CLIENT_H_
#define ST_DDOFX_CLIENT_H_

#include <stdbool.h>
#include <stddef.h>

struct st_ddofx_client {
	char directory[9], program[13], arguments[126];
};

bool st_ddofx_client_parse(struct st_ddofx_client *, const char *, size_t);
bool st_ddofx_client_arguments(const struct st_ddofx_client *, unsigned baud, char result[126]);

#endif
