/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_http.h"
#include "string_compat.h"
#include "string_util.h"

static int
parse_port(const char *text, size_t size, uint16_t *result)
{
	unsigned value = 0;

	if (size == 0)
		return IO_ERROR_INVALID_FORMAT;
	for (size_t i = 0; i < size; ++i) {
		unsigned digit;
		if (text[i] < '0' || text[i] > '9')
			return IO_ERROR_INVALID_FORMAT;
		digit = (unsigned)(text[i] - '0');
		if (value > (UINT16_MAX - digit) / 10)
			return IO_ERROR_INVALID_FORMAT;
		value = value * 10 + digit;
	}
	if (value == 0)
		return IO_ERROR_INVALID_FORMAT;
	*result = (uint16_t)value;
	return 0;
}

static bool
alphanumeric(unsigned char byte)
{
	return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9');
}

static bool
token(unsigned char byte)
{
	return alphanumeric(byte) || (byte != 0 && strchr("!#$%&'*+-.^_`|~", byte) != NULL);
}

static bool
hex_digit(unsigned char byte)
{
	return (byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'f') || (byte >= 'A' && byte <= 'F');
}

static bool
valid_host(const char *host, size_t length, bool literal)
{
	for (size_t i = 0; i < length; ++i) {
		unsigned char byte = (unsigned char)host[i];
		if (!alphanumeric(byte) && byte != '.' && byte != '-' && byte != '_' && !(literal && byte == ':'))
			return false;
	}
	return true;
}

bool
st_http_websocket_host_valid(const char *host)
{
	return *host != '\0' && valid_host(host, strlen(host), strchr(host, ':') != NULL);
}

bool
st_http_websocket_target_valid(const char *target)
{
	if (target[0] == '\0')
		return true;
	if (target[0] != '/')
		return false;
	for (const unsigned char *p = (const unsigned char *)target; *p != '\0'; ++p) {
		if (*p == '%') {
			if (!hex_digit(p[1]) || !hex_digit(p[2]))
				return false;
			p += 2;
		}
		else if (!alphanumeric(*p) && strchr("-._~!$&'()*+,;=:@/?", *p) == NULL)
			return false;
	}
	return true;
}

bool
st_http_copy_websocket_target(char *result, size_t capacity, const char *target)
{
	size_t length = strlen(target);

	if (length >= capacity || !st_http_websocket_target_valid(target))
		return false;
	const char *query = strchr(target, '?');
	if (query != NULL && query[1] == '\0')
		length--;
	memmove(result, target, length);
	result[length] = '\0';
	return true;
}

int
st_http_parse_endpoint(struct st_http_endpoint *result, const char *authority, uint16_t default_port,
    bool websocket)
{
	const char *path;
	const char *host_begin;
	const char *host_end;
	const char *port = NULL;
	size_t      host_size;
	size_t      authority_size;

	memset(result, 0, sizeof(*result));
	result->port = default_port;
	path         = authority + strcspn(authority, "/?#");
	if (*path == '#')
		return IO_ERROR_INVALID_FORMAT;
	authority_size = (size_t)(path - authority);
	if (authority_size == 0 || memchr(authority, '@', authority_size) != NULL
	    || memchr(authority, '#', authority_size) != NULL)
		return IO_ERROR_INVALID_FORMAT;
	for (size_t i = 0; i < authority_size; ++i) {
		unsigned char value = (unsigned char)authority[i];
		if (value <= ' ' || value == 0x7f)
			return IO_ERROR_INVALID_FORMAT;
	}
	host_begin = authority;
	if (*host_begin == '[') {
		host_begin++;
		host_end = memchr(host_begin, ']', authority_size - 1);
		if (host_end == NULL)
			return IO_ERROR_INVALID_FORMAT;
		if ((size_t)(host_end - authority + 1) < authority_size) {
			if (host_end[1] != ':')
				return IO_ERROR_INVALID_FORMAT;
			port = host_end + 2;
		}
	}
	else {
		host_end = memchr(authority, ':', authority_size);
		if (host_end == NULL)
			host_end = authority + authority_size;
		else
			port = host_end + 1;
	}
	host_size = (size_t)(host_end - host_begin);
	if (host_size == 0
	    || (websocket
		&& (!valid_host(host_begin, host_size, *authority == '[')
		    || (*authority == '[' && memchr(host_begin, ':', host_size) == NULL))))
		return IO_ERROR_INVALID_FORMAT;
	if (port != NULL) {
		int status = parse_port(port, authority_size - (size_t)(port - authority), &result->port);
		if (status < 0)
			return status;
	}
	result->host      = strndup(host_begin, host_size);
	result->authority = strndup(authority, authority_size);
	if (strchr(path, '#') != NULL)
		return IO_ERROR_INVALID_FORMAT;
	for (const char *scan = path; *scan != '\0'; ++scan) {
		unsigned char value = (unsigned char)*scan;
		if (value <= ' ' || value == 0x7f)
			return IO_ERROR_INVALID_FORMAT;
	}
	if (*path == '?' && (!websocket || path[1] != '\0')) {
		size_t length  = strlen(path);
		result->target = malloc(length + 2);
		if (result->target != NULL) {
			result->target[0] = '/';
			memcpy(result->target + 1, path, length + 1);
		}
	}
	else
		result->target = *path == '\0' || *path == '?' ? strdup("/") : strdup(path);
	if (result->host == NULL || result->authority == NULL || result->target == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (websocket
	    && !st_http_copy_websocket_target(result->target, strlen(result->target) + 1, result->target))
		return IO_ERROR_INVALID_FORMAT;
	return 0;
}

void
st_http_endpoint_dispose(struct st_http_endpoint *url)
{
	free(url->host);
	free(url->authority);
	free(url->target);
}

int
st_http_host_header(char **result, const char *host, uint16_t port, uint16_t default_port)
{
	size_t length    = strlen(host);
	bool   literal   = strchr(host, ':') != NULL;
	char   suffix[7] = "";

	*result = NULL;
	if (!st_http_websocket_host_valid(host))
		return IO_ERROR_INVALID_FORMAT;
	if (port != default_port)
		(void)snprintf(suffix, sizeof(suffix), ":%u", (unsigned)port);
	size_t capacity = length + strlen(suffix) + (literal ? 3 : 1);
	*result         = malloc(capacity);
	if (*result == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	(void)snprintf(*result, capacity, literal ? "[%s]%s" : "%s%s", host, suffix);
	return 0;
}

int
st_http_make_get(char **result, const char *target, const char *host, const struct st_http_header *headers,
    size_t count)
{
	static const char format[] = "GET %s HTTP/1.1\r\nHost: %s\r\n";
	int               prefix   = snprintf(NULL, 0, format, target, host);
	size_t            length;
	char             *out;

	*result = NULL;
	if (prefix < 0)
		return IO_ERROR_IO;
	length = (size_t)prefix + 3;
	for (size_t i = 0; i < count; ++i) {
		if (headers[i].value != NULL) {
			size_t line = strlen(headers[i].name) + strlen(headers[i].value) + 4;
			if (line > SIZE_MAX - length)
				return IO_ERROR_MESSAGE_TOO_LARGE;
			length += line;
		}
	}
	*result = malloc(length);
	if (*result == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	(void)snprintf(*result, length, format, target, host);
	out = *result + prefix;
	for (size_t i = 0; i < count; ++i) {
		if (headers[i].value != NULL)
			out += snprintf(out, length - (size_t)(out - *result), "%s: %s\r\n", headers[i].name,
			    headers[i].value);
	}
	memcpy(out, "\r\n", 3);
	return 0;
}

int
st_http_reader_fill(struct st_http_reader *reader)
{
	size_t received = 0;
	int    status   = reader->receive(reader->context, reader->buffer, sizeof(reader->buffer), &received);

	if (status < 0)
		return status;
	reader->begin = 0;
	reader->end   = received;
	return received == 0 ? IO_ERROR_NOT_CONNECTED : 0;
}

int
st_http_reader_byte(struct st_http_reader *reader, unsigned char *value)
{
	int status;
	if (reader->begin == reader->end) {
		status = st_http_reader_fill(reader);
		if (status < 0)
			return status;
	}
	*value = reader->buffer[reader->begin++];
	return 0;
}

int
st_http_reader_line(struct st_http_reader *reader, char *line, size_t capacity, size_t *header_bytes, bool strict)
{
	size_t        length = 0;
	unsigned char value;
	bool          cr = false;
	int           status;

	for (;;) {
		status = st_http_reader_byte(reader, &value);
		if (status < 0)
			return status;
		if (++*header_bytes > ST_HTTP_HEADER_LIMIT || length + 1 >= capacity)
			return IO_ERROR_MESSAGE_TOO_LARGE;
		if (value == '\n') {
			if (strict && !cr)
				return IO_ERROR_PROTOCOL;
			break;
		}
		if (strict && (cr || (value < ' ' && value != '\t' && value != '\r') || value == 127))
			return IO_ERROR_PROTOCOL;
		cr = value == '\r';
		if (!cr)
			line[length++] = (char)value;
	}
	line[length] = '\0';
	return 0;
}

static char *
trim_value(char *value)
{
	char *end;
	while (*value == ' ' || *value == '\t')
		value++;
	end = value + strlen(value);
	while (end != value && (end[-1] == ' ' || end[-1] == '\t'))
		*--end = '\0';
	return value;
}

int
st_http_read_response(struct st_http_reader *reader, bool strict, int *result, st_http_header_fn header,
    void *context)
{
	char   line[ST_HTTP_LINE_LIMIT];
	size_t bytes  = 0;
	int    status = st_http_reader_line(reader, line, sizeof(line), &bytes, strict);
	char  *code;

	if (status < 0)
		return status;
	if (strlen(line) < 12
	    || (ascii_case_ncompare(line, "HTTP/1.1 ", 9) != 0
		&& (strict || ascii_case_ncompare(line, "HTTP/1.0 ", 9) != 0)))
		return IO_ERROR_PROTOCOL;
	code = line + 9;
	if (code[0] < '0' || code[0] > '9' || code[1] < '0' || code[1] > '9' || code[2] < '0' || code[2] > '9'
	    || (strict && code[3] != ' ' && code[3] != '\0'))
		return IO_ERROR_PROTOCOL;
	*result = (code[0] - '0') * 100 + (code[1] - '0') * 10 + (code[2] - '0');
	for (;;) {
		char *colon;
		char *value;
		status = st_http_reader_line(reader, line, sizeof(line), &bytes, strict);
		if (status < 0)
			return status;
		if (line[0] == '\0')
			break;
		colon = strchr(line, ':');
		if (colon == NULL)
			return IO_ERROR_PROTOCOL;
		*colon = '\0';
		value  = trim_value(colon + 1);
		if (strict) {
			for (const char *p = line; *p != '\0'; ++p) {
				if (!token((unsigned char)*p))
					return IO_ERROR_PROTOCOL;
			}
			if (line[0] == '\0')
				return IO_ERROR_PROTOCOL;
		}
		status = header(context, line, value);
		if (status != 0)
			return status;
	}
	return 0;
}
