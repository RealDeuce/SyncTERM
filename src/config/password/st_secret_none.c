/* SPDX-License-Identifier: BSD-2-Clause */
#include "st_secret_internal.h"

int
st_secret_backend(struct st_secret_job *job)
{
	(void)job;
	return IO_ERROR_NOT_SUPPORTED;
}

void
st_secret_backend_cancel(struct st_secret_job *job)
{
	(void)job;
}
