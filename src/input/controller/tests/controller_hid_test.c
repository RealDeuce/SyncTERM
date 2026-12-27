/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>

#include "controller_internal.h"
#include "st_threads.h"

static int
query_controllers(void *hub)
{
	return st_controllers_available(hub) ? EXIT_SUCCESS : 77;
}

int
main(void)
{
	/* A BBS capability query initializes HIDAPI without opening any devices.
	 * The connection thread exits before the application closes the manager. */
	static const struct pad_driver driver = {.init = pad_hid_init, .close = pad_hid_close};
	struct st_controllers *hub = pad_create(NULL, NULL, &driver);
	if (!hub)
		return EXIT_FAILURE;
	st_thread_t worker;
	if (st_thread_create(&worker, query_controllers, hub) != ST_THREAD_SUCCESS) {
		st_controllers_destroy(hub);
		return EXIT_FAILURE;
	}
	int result;
	if (st_thread_join(worker, &result) != ST_THREAD_SUCCESS)
		return EXIT_FAILURE;
	st_controllers_destroy(hub);
	if (result == 77)
		fprintf(stderr, "HIDAPI unavailable\n");
	return result;
}
