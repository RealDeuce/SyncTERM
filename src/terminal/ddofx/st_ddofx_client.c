#include <stdio.h>
#include <string.h>

#include "st_ddofx_client.h"
#include "st_ddofx_resource.h"
#include "string_util.h"

bool
st_ddofx_client_parse(struct st_ddofx_client *client, const char *data, size_t size)
{
	static const char *const tags[] = {"[DDOFXPRO]=", "[AUTHOR]=", "[CONTACT]=", "[NAME]=",
	    "[TRIGGER STRING]=", "[DIR NAME]=", "[PROG NAME]=", "[COMMAND LINE]="};
	struct st_ddofx_client   parsed = {0};
	size_t                   pos    = 0;
	for (size_t i = 0; i < sizeof(tags) / sizeof(*tags); ++i) {
		while (pos < size && (data[pos] == '\r' || data[pos] == '\n'))
			++pos;
		size_t prefix = strlen(tags[i]);
		if (size - pos < prefix || memcmp(data + pos, tags[i], prefix))
			return false;
		pos += prefix;
		size_t start = pos;
		while (pos < size && data[pos] != '\r' && data[pos] != '\n' && data[pos] != '\x1a') {
			if (!data[pos])
				return false;
			++pos;
		}
		size_t len = pos - start;
		if (i == 0 && (len != 1 || ascii_to_upper((unsigned char)data[start]) != 'Y'))
			return false;
		if (i < 5)
			continue;
		size_t capacity = i == 5   ? sizeof(parsed.directory)
		                  : i == 6 ? sizeof(parsed.program)
		                           : sizeof(parsed.arguments);
		char  *field    = i == 5 ? parsed.directory : i == 6 ? parsed.program : parsed.arguments;
		if (len >= capacity)
			return false;
		memcpy(field, data + start, len);
	}
	if (!st_ddofx_dos_filename(parsed.directory) || strchr(parsed.directory, '.')
	    || !st_ddofx_dos_filename(parsed.program))
		return false;
	const char *ext = strchr(parsed.program, '.');
	if (!ext
	    || (ascii_case_compare(ext, ".EXE") && ascii_case_compare(ext, ".COM")
		&& ascii_case_compare(ext, ".BAT")))
		return false;
	*client = parsed;
	return true;
}

bool
st_ddofx_client_arguments(const struct st_ddofx_client *client, unsigned baud, char result[126])
{
	char rate[16];
	snprintf(rate, sizeof(rate), "%u", baud);
	const char *const fields[] = {"1", rate, "4", "3F8"};
	size_t            n        = 0;
	for (const char *p = client->arguments; *p; ++p) {
		if (*p == '%' && p[1] >= '1' && p[1] <= '4') {
			const char *field = fields[*++p - '1'];
			size_t      len   = strlen(field);
			if (125 - n < len)
				return false;
			memcpy(result + n, field, len);
			n += len;
		}
		else {
			if (n == 125)
				return false;
			result[n++] = *p;
		}
	}
	result[n] = 0;
	return true;
}
