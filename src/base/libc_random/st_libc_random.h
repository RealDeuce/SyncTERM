/* Synchronized access to the C library's pseudo-random generator. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_LIBC_RANDOM_H_
#define ST_LIBC_RANDOM_H_

#include <stdbool.h>
#include <stddef.h>

/* A non-NULL seed resets the generator in the same critical section as the draws. */
bool st_libc_random_values(unsigned int *values, size_t count, const unsigned int *seed);

#endif
