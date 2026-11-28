/* Shared HTTP/1.x request and response handling. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_HTTP_H_
#define ST_HTTP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ST_HTTP_HEADER_LIMIT (64U * 1024U)
#define ST_HTTP_LINE_LIMIT   8192U

struct st_http_endpoint {
	char    *host;
	char    *authority;
	char    *target;
	uint16_t port;
};

/* The result owns all three strings, including on failure. */
int  st_http_parse_endpoint(struct st_http_endpoint *result, const char *url, uint16_t default_port,
     bool websocket);
void st_http_endpoint_dispose(struct st_http_endpoint *endpoint);
/* Validate a bare path and query. Empty selects the origin root. */
bool st_http_websocket_host_valid(const char *host);
bool st_http_websocket_target_valid(const char *target);
bool st_http_copy_websocket_target(char *result, size_t capacity, const char *target);
int  st_http_host_header(char **result, const char *host, uint16_t port, uint16_t default_port);

struct st_http_header {
	const char *name;
	const char *value;
};

int st_http_make_get(char **result, const char *target, const char *host, const struct st_http_header *headers,
    size_t count);

typedef int (*st_http_receive_fn)(void *context, void *data, size_t size, size_t *received);
typedef int (*st_http_header_fn)(void *context, const char *name, char *value);

struct st_http_reader {
	st_http_receive_fn receive;
	void              *context;
	unsigned char      buffer[16384];
	size_t             begin, end;
};

int st_http_reader_fill(struct st_http_reader *reader);
int st_http_reader_byte(struct st_http_reader *reader, unsigned char *value);
int st_http_reader_line(struct st_http_reader *reader, char *line, size_t capacity, size_t *bytes, bool strict);
int st_http_read_response(struct st_http_reader *reader, bool strict, int *code, st_http_header_fn header,
    void *context);

#endif
