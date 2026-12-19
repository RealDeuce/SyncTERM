/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <string.h>

#include "io_error.h"
#include "st_password.h"

int
main(int argc, char **argv)
{
	struct st_profile       p   = {.connection_type = ST_CONNECTION_TELNET,
		    .port                               = 23,
		    .address                            = "bbs.invalid",
		    .username                           = "Test"};
	struct st_secret_job   *job = NULL;
	struct st_secret_result result;
	if (st_secret_start(&job, ST_SECRET_LIST, &p, p.name, false, "", ""))
		return 1;
	st_secret_finish(&job, &result);
	int status = result.status;
	st_secret_result_dispose(&result);
	printf("Secret storage status %d\n", status);
	if (argc == 2 && !strcmp(argv[1], "absent"))
		return status != IO_ERROR_NOT_SUPPORTED;
	/* A build host with headers need not have a runtime provider. */
	return status != IO_ERROR_NOT_CONNECTED && status != IO_ERROR_NOT_SUPPORTED;
}
