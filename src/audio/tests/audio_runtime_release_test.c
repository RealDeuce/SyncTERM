/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>

#include "audio_internal.h"
#include "io_error.h"
#include "st_audio_runtime.h"
#include "st_threads.h"

#define CHECK(e)                                                   \
	do {                                                       \
		if (!(e)) {                                        \
			fprintf(stderr, "%d: %s\n", __LINE__, #e); \
			exit(1);                                   \
		}                                                  \
	} while (0)

static st_mutex_t     mutex;
static st_condition_t changed;
static bool           closing, finish_close;

static int
open_device(void **result, const struct audio_backend_callbacks *callbacks)
{
	*result = callbacks->context;
	return 0;
}

static void
close_device(void *state)
{
	(void)state;
	CHECK(st_mutex_lock(&mutex) == ST_THREAD_SUCCESS);
	closing = true;
	CHECK(st_condition_broadcast(&changed) == ST_THREAD_SUCCESS);
	while (!finish_close)
		CHECK(st_condition_wait(&changed, &mutex) == ST_THREAD_SUCCESS);
	CHECK(st_mutex_unlock(&mutex) == ST_THREAD_SUCCESS);
}

/* Link a controllable device in place of the native backend table. */
static const struct audio_backend_descriptor backend = {
    .backend = AUDIO_BACKEND_OSS,
    .open    = open_device,
    .close   = close_device,
};
const struct audio_backend_descriptor *const audio_backends[]    = {&backend};
const size_t                                 audio_backend_count = 1;

static int
release(void *runtime)
{
	st_audio_runtime_release_engine(runtime);
	return 0;
}

static int
acquire(void *runtime)
{
	audio_engine_t *engine = NULL;
	return st_audio_runtime_acquire(runtime, &engine);
}

static void
exercise(bool session, bool stop)
{
	st_audio_runtime_t *output, *owner, *next;
	st_thread_t         releasing, acquiring;
	int                 result;
	CHECK(st_audio_runtime_create(&output, AUDIO_BACKEND_OSS) == 0);
	owner = output;
	if (session)
		CHECK(st_audio_runtime_create_session(&owner, output) == 0);
	CHECK(st_audio_runtime_create_session(&next, output) == 0);
	CHECK(acquire(owner) == 0);
	closing = finish_close = false;
	CHECK(st_thread_create(&releasing, release, owner) == ST_THREAD_SUCCESS);
	CHECK(st_mutex_lock(&mutex) == ST_THREAD_SUCCESS);
	while (!closing)
		CHECK(st_condition_wait(&changed, &mutex) == ST_THREAD_SUCCESS);
	CHECK(st_mutex_unlock(&mutex) == ST_THREAD_SUCCESS);

	/* The device is still closing. Policy queries and shutdown must progress
	 * for both the releasing owner and the shared output. */
	CHECK(!st_audio_runtime_stopped(owner));
	CHECK(st_audio_runtime_allowed(output) == AUDIO_BACKEND_OSS);
	CHECK(st_thread_create(&acquiring, acquire, next) == ST_THREAD_SUCCESS);
	if (stop) {
		st_audio_runtime_stop(output);
		CHECK(st_thread_join(acquiring, &result) == ST_THREAD_SUCCESS);
		CHECK(result == IO_ERROR_CANCELLED);
	}
	CHECK(st_mutex_lock(&mutex) == ST_THREAD_SUCCESS);
	finish_close = true;
	CHECK(st_condition_broadcast(&changed) == ST_THREAD_SUCCESS);
	CHECK(st_mutex_unlock(&mutex) == ST_THREAD_SUCCESS);
	CHECK(st_thread_join(releasing, NULL) == ST_THREAD_SUCCESS);
	if (!stop) {
		CHECK(st_thread_join(acquiring, &result) == ST_THREAD_SUCCESS);
		CHECK(result == 0);
	}
	st_audio_runtime_destroy(next);
	if (session)
		st_audio_runtime_destroy(owner);
	st_audio_runtime_destroy(output);
}

int
main(void)
{
	CHECK(st_mutex_init(&mutex, ST_MUTEX_PLAIN) == ST_THREAD_SUCCESS);
	CHECK(st_condition_init(&changed) == ST_THREAD_SUCCESS);
	exercise(false, false);
	exercise(false, true);
	exercise(true, false);
	exercise(true, true);
	st_condition_destroy(&changed);
	st_mutex_destroy(&mutex);
	return 0;
}
