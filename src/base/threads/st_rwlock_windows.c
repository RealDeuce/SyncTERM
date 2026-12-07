/* Windows read/write lock with recursive readers and writer preference. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <windows.h>
#include <limits.h>
#include <stdlib.h>

#include "st_threads.h"

struct st_rwlock_reader {
	struct st_rwlock_reader *next;
	DWORD                    thread;
	unsigned                 count;
};

/* state_lock guards ownership and waiters. A zero writer_thread means no
 * writer owns the lock. Blocked readers stay in reader_threads with count 0. */
struct st_rwlock_impl {
	CRITICAL_SECTION         state_lock;
	CONDITION_VARIABLE       readers_ready;
	CONDITION_VARIABLE       writers_ready;
	unsigned                 readers;
	unsigned                 writers_waiting;
	DWORD                    writer_thread;
	struct st_rwlock_reader *reader_threads;
};

static struct st_rwlock_reader *
find_reader(struct st_rwlock_impl *lock, struct st_rwlock_reader ***previous, bool create)
{
	struct st_rwlock_reader *reader;
	DWORD                    self = GetCurrentThreadId();

	if (previous != NULL)
		*previous = &lock->reader_threads;
	for (reader = lock->reader_threads; reader != NULL; reader = reader->next) {
		if (reader->thread == self)
			return reader;
		if (previous != NULL)
			*previous = &reader->next;
	}
	if (!create)
		return NULL;
	reader = calloc(1, sizeof(*reader));
	if (reader == NULL)
		return NULL;
	reader->next         = lock->reader_threads;
	reader->thread       = self;
	lock->reader_threads = reader;
	return reader;
}

static void
remove_reader(struct st_rwlock_impl *lock, struct st_rwlock_reader *reader)
{
	struct st_rwlock_reader **entry;

	for (entry = &lock->reader_threads; *entry != NULL; entry = &(*entry)->next) {
		if (*entry == reader) {
			*entry = reader->next;
			free(reader);
			return;
		}
	}
}

int
st_rwlock_init(st_rwlock_t *handle)
{
	struct st_rwlock_impl *lock;

	if (handle == NULL)
		return ST_THREAD_ERROR;
	*handle = NULL;
	lock    = calloc(1, sizeof(*lock));
	if (lock == NULL)
		return ST_THREAD_NO_MEMORY;
	if (!InitializeCriticalSectionAndSpinCount(&lock->state_lock, 0)) {
		free(lock);
		return ST_THREAD_ERROR;
	}
	InitializeConditionVariable(&lock->readers_ready);
	InitializeConditionVariable(&lock->writers_ready);
	*handle = lock;
	return ST_THREAD_SUCCESS;
}

int
st_rwlock_read_lock(st_rwlock_t *handle)
{
	struct st_rwlock_impl   *lock;
	struct st_rwlock_reader *reader;

	if (handle == NULL || *handle == NULL)
		return ST_THREAD_ERROR;
	lock = *handle;
	EnterCriticalSection(&lock->state_lock);
	reader = find_reader(lock, NULL, true);
	if (reader == NULL) {
		LeaveCriticalSection(&lock->state_lock);
		return ST_THREAD_NO_MEMORY;
	}
	/* A reader that already holds the lock can recurse past a waiting writer. */
	while (reader->count == 0 && (lock->writer_thread != 0 || lock->writers_waiting != 0)) {
		if (!SleepConditionVariableCS(&lock->readers_ready, &lock->state_lock, INFINITE)) {
			remove_reader(lock, reader);
			LeaveCriticalSection(&lock->state_lock);
			return ST_THREAD_ERROR;
		}
	}
	if (lock->readers == UINT_MAX || reader->count == UINT_MAX) {
		if (reader->count == 0)
			remove_reader(lock, reader);
		LeaveCriticalSection(&lock->state_lock);
		return ST_THREAD_ERROR;
	}
	++lock->readers;
	++reader->count;
	LeaveCriticalSection(&lock->state_lock);
	return ST_THREAD_SUCCESS;
}

int
st_rwlock_try_read_lock(st_rwlock_t *handle)
{
	struct st_rwlock_impl   *lock;
	struct st_rwlock_reader *reader;
	int                      status;

	if (handle == NULL || *handle == NULL)
		return ST_THREAD_ERROR;
	lock = *handle;
	EnterCriticalSection(&lock->state_lock);
	reader = find_reader(lock, NULL, true);
	if (reader == NULL)
		status = ST_THREAD_NO_MEMORY;
	else if (reader->count == 0 && (lock->writer_thread != 0 || lock->writers_waiting != 0))
		status = ST_THREAD_BUSY;
	else if (lock->readers == UINT_MAX || reader->count == UINT_MAX)
		status = ST_THREAD_ERROR;
	else {
		++lock->readers;
		++reader->count;
		status = ST_THREAD_SUCCESS;
	}
	if (status != ST_THREAD_SUCCESS && reader != NULL && reader->count == 0)
		remove_reader(lock, reader);
	LeaveCriticalSection(&lock->state_lock);
	return status;
}

int
st_rwlock_write_lock(st_rwlock_t *handle)
{
	struct st_rwlock_impl *lock;

	if (handle == NULL || *handle == NULL)
		return ST_THREAD_ERROR;
	lock = *handle;
	EnterCriticalSection(&lock->state_lock);
	if (lock->writer_thread == GetCurrentThreadId() || lock->writers_waiting == UINT_MAX) {
		LeaveCriticalSection(&lock->state_lock);
		return ST_THREAD_ERROR;
	}
	++lock->writers_waiting;
	while (lock->writer_thread != 0 || lock->readers != 0) {
		if (!SleepConditionVariableCS(&lock->writers_ready, &lock->state_lock, INFINITE)) {
			--lock->writers_waiting;
			if (lock->writers_waiting != 0)
				WakeConditionVariable(&lock->writers_ready);
			else if (lock->writer_thread == 0)
				WakeAllConditionVariable(&lock->readers_ready);
			LeaveCriticalSection(&lock->state_lock);
			return ST_THREAD_ERROR;
		}
	}
	--lock->writers_waiting;
	lock->writer_thread = GetCurrentThreadId();
	LeaveCriticalSection(&lock->state_lock);
	return ST_THREAD_SUCCESS;
}

int
st_rwlock_try_write_lock(st_rwlock_t *handle)
{
	struct st_rwlock_impl *lock;
	int                    status = ST_THREAD_BUSY;

	if (handle == NULL || *handle == NULL)
		return ST_THREAD_ERROR;
	lock = *handle;
	if (!TryEnterCriticalSection(&lock->state_lock))
		return ST_THREAD_BUSY;
	if (lock->readers == 0 && lock->writer_thread == 0 && lock->writers_waiting == 0) {
		lock->writer_thread = GetCurrentThreadId();
		status = ST_THREAD_SUCCESS;
	}
	LeaveCriticalSection(&lock->state_lock);
	return status;
}

int
st_rwlock_unlock(st_rwlock_t *handle)
{
	struct st_rwlock_impl    *lock;
	struct st_rwlock_reader  *reader;
	struct st_rwlock_reader **previous;

	if (handle == NULL || *handle == NULL)
		return ST_THREAD_ERROR;
	lock = *handle;
	EnterCriticalSection(&lock->state_lock);
	if (lock->writer_thread != 0) {
		if (lock->writer_thread != GetCurrentThreadId()) {
			LeaveCriticalSection(&lock->state_lock);
			return ST_THREAD_ERROR;
		}
		lock->writer_thread = 0;
		if (lock->writers_waiting != 0)
			WakeConditionVariable(&lock->writers_ready);
		else if (lock->reader_threads != NULL)
			WakeAllConditionVariable(&lock->readers_ready);
		LeaveCriticalSection(&lock->state_lock);
		return ST_THREAD_SUCCESS;
	}
	reader = find_reader(lock, &previous, false);
	if (reader == NULL || reader->count == 0) {
		LeaveCriticalSection(&lock->state_lock);
		return ST_THREAD_ERROR;
	}
	--reader->count;
	--lock->readers;
	if (reader->count == 0) {
		*previous = reader->next;
		free(reader);
	}
	if (lock->readers == 0 && lock->writers_waiting != 0)
		WakeConditionVariable(&lock->writers_ready);
	LeaveCriticalSection(&lock->state_lock);
	return ST_THREAD_SUCCESS;
}

int
st_rwlock_destroy(st_rwlock_t *handle)
{
	struct st_rwlock_impl *lock;

	if (handle == NULL || *handle == NULL)
		return ST_THREAD_ERROR;
	lock = *handle;
	EnterCriticalSection(&lock->state_lock);
	if (lock->readers != 0 || lock->writer_thread != 0 || lock->writers_waiting != 0
	    || lock->reader_threads != NULL) {
		LeaveCriticalSection(&lock->state_lock);
		return ST_THREAD_BUSY;
	}
	LeaveCriticalSection(&lock->state_lock);
	DeleteCriticalSection(&lock->state_lock);
	free(lock);
	*handle = NULL;
	return ST_THREAD_SUCCESS;
}
