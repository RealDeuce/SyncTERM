/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include "audio_internal.h"
#include "dynamic_library.h"

/* Supply runtime exports independently of the build host's PipeWire headers.
 * The availability check resolves addresses without calling any of them. */
static struct dynamic_library {
	const char *init;
	const char *deinit;
	bool        closed;
} fixture;

int
dynamic_library_open(dynamic_library_t **result, const char *const names[], size_t count,
    unsigned major, enum dynamic_library_visibility visibility)
{
	if (count != 1 || strcmp(names[0], "pipewire-0.3") || major != 0 || visibility != DYNAMIC_LIBRARY_LOCAL)
		return IO_ERROR_NOT_FOUND;
	*result = &fixture;
	return 0;
}

void *
dynamic_library_symbol(const dynamic_library_t *library, const char *name)
{
	if (!strcmp(name, library->init) || !strcmp(name, library->deinit))
		return &fixture;
	if (!strncmp(name, "pw_thread_loop_", 15) || !strncmp(name, "pw_stream_", 10))
		return &fixture;
	return NULL;
}

int
dynamic_library_close(dynamic_library_t *library)
{
	library->closed = true;
	return 0;
}

static bool
check(const char *init, const char *deinit, bool expected)
{
	fixture = (struct dynamic_library){init, deinit, false};
	if (audio_backend_pipewire.available() == expected && fixture.closed == !expected)
		return true;
	fprintf(stderr, "Unexpected PipeWire load result for %s and %s\n", init, deinit);
	return false;
}

int
main(void)
{
	return !(check("pw_init", "pw_deinit", true)
	    && check("pipewire_init", "pipewire_deinit", true)
	    && check("pw_init", "pipewire_deinit", false)
	    && check("pipewire_init", "pw_deinit", false));
}
