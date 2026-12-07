/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "audio_internal.h"
#include "io_error.h"
#include "st_audio_runtime.h"
#include "st_threads.h"

struct st_audio_runtime {
	struct st_audio_runtime *output;
	size_t                   session_engines;
	void                    *midi_owner;
	bool                     direct_engine;
	atomic_bool              audible;
	audio_engine_t *engine;
	uint32_t        allowed;
	uint32_t        midi_allowed;
	st_mutex_t      mutex;
	bool            pull;
	bool            stopped;
	bool            device_closed;
};

int
st_audio_runtime_create(st_audio_runtime_t **result, uint32_t allowed_backends)
{
	st_audio_runtime_t *runtime;

	if (result == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	runtime = calloc(1, sizeof(*runtime));
	if (runtime == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&runtime->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(runtime);
		return IO_ERROR_IO;
	}
	runtime->allowed = allowed_backends;
	*result          = runtime;
	return 0;
}

int
st_audio_runtime_create_session(st_audio_runtime_t **result, st_audio_runtime_t *output)
{
	if (!output || output->output)
		return IO_ERROR_INVALID_ARGUMENT;
	int status = st_audio_runtime_create(result, st_audio_runtime_allowed(output));
	if (!status) {
		(*result)->output = output;
		(*result)->pull   = output->pull;
		atomic_init(&(*result)->audible, false);
	}
	return status;
}

void
st_audio_runtime_set_audible(st_audio_runtime_t *runtime, bool audible)
{
	if (runtime && runtime->output)
		atomic_store_explicit(&runtime->audible, audible, memory_order_release);
}

bool
st_audio_runtime_audible(st_audio_runtime_t *runtime)
{
	return !runtime || !runtime->output || atomic_load_explicit(&runtime->audible, memory_order_acquire);
}

int
st_audio_runtime_create_pull(st_audio_runtime_t **result)
{
	int status = st_audio_runtime_create(result, 0);
	if (status == 0)
		(*result)->pull = true;
	return status;
}

int
st_audio_runtime_pull(st_audio_runtime_t *runtime, int16_t *frames, size_t frame_count)
{
	int status = 0;
	if (runtime == NULL || runtime->output || !runtime->pull || frames == NULL
	    || frame_count > SIZE_MAX / AUDIO_FRAME_SIZE)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (runtime->engine == NULL || runtime->device_closed)
		memset(frames, 0, frame_count * AUDIO_FRAME_SIZE);
	else
		status = audio_engine_pull(runtime->engine, frames, frame_count);
	(void)st_mutex_unlock(&runtime->mutex);
	return status;
}

void
st_audio_runtime_stop(st_audio_runtime_t *runtime)
{
	if (runtime == NULL || st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return;
	runtime->stopped = true;
	audio_engine_stop(runtime->engine);
	(void)st_mutex_unlock(&runtime->mutex);
}

void
st_audio_runtime_close_device(st_audio_runtime_t *runtime)
{
	if (runtime == NULL || st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return;
	runtime->device_closed = true;
	audio_engine_t *engine = runtime->engine;
	(void)st_mutex_unlock(&runtime->mutex);
	audio_engine_close_device(engine);
}

void
st_audio_runtime_release_engine(st_audio_runtime_t *runtime)
{
	if (runtime == NULL || st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return;
	if (runtime->output && runtime->engine) {
		st_audio_runtime_t *output = runtime->output;
		(void)st_mutex_lock(&output->mutex);
		audio_engine_destroy(runtime->engine);
		if (--output->session_engines == 0 && !output->direct_engine) {
			audio_engine_destroy(output->engine);
			output->engine = NULL;
		}
		(void)st_mutex_unlock(&output->mutex);
	}
	else if (runtime->session_engines) {
		runtime->direct_engine = false;
		(void)st_mutex_unlock(&runtime->mutex);
		return;
	}
	else
		audio_engine_destroy(runtime->engine);
	runtime->direct_engine = false;
	runtime->engine        = NULL;
	runtime->device_closed = false;
	(void)st_mutex_unlock(&runtime->mutex);
}

void
st_audio_runtime_destroy(st_audio_runtime_t *runtime)
{
	if (runtime == NULL)
		return;
	st_audio_runtime_release_engine(runtime);
	st_mutex_destroy(&runtime->mutex);
	free(runtime);
}

void
st_audio_runtime_set_allowed(st_audio_runtime_t *runtime, uint32_t allowed_backends)
{
	if (runtime && runtime->output)
		runtime = runtime->output;
	if (runtime == NULL || st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return;
	runtime->allowed = allowed_backends;
	(void)st_mutex_unlock(&runtime->mutex);
}

uint32_t
st_audio_runtime_allowed(st_audio_runtime_t *runtime)
{
	if (runtime && runtime->output)
		runtime = runtime->output;
	uint32_t allowed = 0;

	if (runtime != NULL && st_mutex_lock(&runtime->mutex) == ST_THREAD_SUCCESS) {
		allowed = runtime->allowed;
		(void)st_mutex_unlock(&runtime->mutex);
	}
	return allowed;
}

void
st_audio_runtime_set_midi_allowed(st_audio_runtime_t *runtime, uint32_t allowed)
{
	if (runtime && runtime->output)
		runtime = runtime->output;
	if (runtime == NULL || st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return;
	runtime->midi_allowed = allowed;
	(void)st_mutex_unlock(&runtime->mutex);
}

uint32_t
st_audio_runtime_midi_allowed(st_audio_runtime_t *runtime)
{
	if (runtime && runtime->output)
		runtime = runtime->output;
	uint32_t value = 0;
	if (runtime != NULL && st_mutex_lock(&runtime->mutex) == ST_THREAD_SUCCESS) {
		value = runtime->midi_allowed;
		(void)st_mutex_unlock(&runtime->mutex);
	}
	return value;
}

/* Native sequencer ports have shared channels and volume. Keep the device
 * with one player until it closes. Other players may use a PCM synthesizer. */
bool
st_audio_runtime_claim_midi(st_audio_runtime_t *runtime, void *player)
{
	if (!runtime)
		return false;
	if (runtime->output)
		runtime = runtime->output;
	(void)st_mutex_lock(&runtime->mutex);
	bool available = !runtime->midi_owner || runtime->midi_owner == player;
	if (available)
		runtime->midi_owner = player;
	(void)st_mutex_unlock(&runtime->mutex);
	return available;
}

void
st_audio_runtime_release_midi(st_audio_runtime_t *runtime, void *player)
{
	if (!runtime)
		return;
	if (runtime->output)
		runtime = runtime->output;
	(void)st_mutex_lock(&runtime->mutex);
	if (runtime->midi_owner == player)
		runtime->midi_owner = NULL;
	(void)st_mutex_unlock(&runtime->mutex);
}

bool
st_audio_runtime_is_pull(st_audio_runtime_t *runtime)
{
	/* The frontend kind is immutable after creation. */
	return runtime != NULL && runtime->pull;
}

bool
st_audio_runtime_stopped(st_audio_runtime_t *runtime)
{
	bool value = false;
	if (runtime != NULL && st_mutex_lock(&runtime->mutex) == ST_THREAD_SUCCESS) {
		value = runtime->stopped || runtime->device_closed;
		(void)st_mutex_unlock(&runtime->mutex);
	}
	return value || (runtime && runtime->output && st_audio_runtime_stopped(runtime->output));
}

static int
acquire_locked(st_audio_runtime_t *runtime)
{
	if (runtime->stopped || runtime->device_closed)
		return IO_ERROR_CANCELLED;
	if (runtime->engine)
		return 0;
	return runtime->pull ? audio_engine_create_pull(&runtime->engine)
	                     : audio_engine_create(&runtime->engine, runtime->allowed);
}

int
st_audio_runtime_acquire(st_audio_runtime_t *runtime, audio_engine_t **result)
{
	int status = 0;

	if (runtime == NULL || result == NULL)
		return IO_ERROR_INVALID_ARGUMENT;
	if (st_mutex_lock(&runtime->mutex) != ST_THREAD_SUCCESS)
		return IO_ERROR_IO;
	if (runtime->stopped || runtime->device_closed)
		status = IO_ERROR_CANCELLED;
	else if (runtime->output) {
		st_audio_runtime_t *output = runtime->output;
		(void)st_mutex_lock(&output->mutex);
		status = acquire_locked(output);
		if (!status && !runtime->engine) {
			status = audio_engine_create_session(&runtime->engine, output->engine, &runtime->audible);
			if (!status)
				++output->session_engines;
		}
		(void)st_mutex_unlock(&output->mutex);
	}
	else {
		status = acquire_locked(runtime);
		if (!status)
			runtime->direct_engine = true;
	}
	if (status == 0)
		*result = runtime->engine;
	(void)st_mutex_unlock(&runtime->mutex);
	return status;
}
