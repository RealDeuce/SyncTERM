/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>

#include "st_libc_random.h"
#include "st_threads.h"

static st_once_flag_t once = ST_ONCE_FLAG_INIT;
static st_mutex_t     lock;
static bool           ready;

static void
init_lock(void)
{
	ready = st_mutex_init(&lock, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS;
}

bool
st_libc_random_values(unsigned int *values, size_t count, const unsigned int *seed)
{
	st_call_once(&once, init_lock);
	if (!ready || st_mutex_lock(&lock) != ST_THREAD_SUCCESS)
		return false;
	if (seed != NULL)
		srand(*seed);
	for (size_t i = 0; i < count; ++i)
		values[i] = (unsigned int)rand();
	(void)st_mutex_unlock(&lock);
	return true;
}
