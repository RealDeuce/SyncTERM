/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "st_bbs_list.h"
#include "st_connections.h"
#include "st_session_history.h"
#include "st_settings.h"
#include "st_threads.h"
#include "st_time.h"

#ifdef ST_APP_COMMAND_GUI
 #define COMMAND_MODIFIER ST_CONSOLE_MODIFIER_GUI
#else
 #define COMMAND_MODIFIER ST_CONSOLE_MODIFIER_ALT
#endif

struct owner {
	struct st_connections        *manager;
	st_console_t                 *console, *view;
	st_audio_runtime_t           *audio;
	st_connection_t              *transport;
	struct owner                 *next;
	struct st_profile             profile;
	st_thread_t                   thread;
	uint64_t                      number, visited, last_yield;
	size_t                        queue_slot;
	enum st_connection_view_state state, before_prompt;
	unsigned                      prompts;
	bool                          changed, finished;
};

struct st_connections {
	/* Owners execute application code one at a time. Input and activity
	 * waits release the mutex, keeping synchronous VM calls on their own
	 * stacks. The condition wakes the directory on selection or teardown. */
	st_mutex_t                    mutex;
	st_condition_t                ready;
	struct st_connections_config  config;
	struct owner                  directory, list, *first, *active, *origin;
	st_thread_t                   list_thread;
	bool                          list_started, stopping;
	struct st_console_owner_hooks directory_hooks;
	struct st_console_shortcut    shortcuts[3];
	uint64_t                      serial, visits;
	int                           result;
};

static ST_THREAD_LOCAL struct owner *current;

static void
waiting(void *context, bool waiting_for_input)
{
	struct owner *owner = context;
	if (waiting_for_input)
		(void)st_mutex_unlock(&owner->manager->mutex);
	else
		(void)st_mutex_lock(&owner->manager->mutex);
}

static void
checkpoint(void *context)
{
	struct owner *owner = context;
	uint64_t      now;
	/* Setup, busy doors and flooded sockets can poll indefinitely without
	 * entering an input wait. Give other ready owners a turn as well. */
	if (st_time_monotonic_ms(&now) || now - owner->last_yield < 4)
		return;
	owner->last_yield = now;
	waiting(owner, true);
	st_thread_yield();
	waiting(owner, false);
}

static bool
foreground(void *context)
{
	struct owner *owner = context;
	return owner == owner->manager->active;
}

bool
st_connections_background(void)
{
	return current && !foreground(current);
}

bool
st_connections_stopping(void)
{
	return current && current->manager->stopping;
}

static void
select_view(void *context, st_console_t *console)
{
	struct owner *owner = context;
	owner->view         = console;
}

static void wake_list(struct st_connections *);

/* Transport EOF can arrive while the owning VM is parked in a modal
 * that deliberately suspends terminal parsing. The owner keeps this
 * borrowed handle registered until just before closing the transport. */
static bool
observe_disconnects(struct st_connections *m)
{
	bool updated = false;
	for (struct owner *o = m->first; o; o = o->next) {
		if (!o->transport || o->state >= ST_VIEW_DISCONNECTED || st_connection_is_connected(o->transport)
		    || st_connection_auxiliary_alive(o->transport))
			continue;
		o->state   = ST_VIEW_DISCONNECTED;
		o->changed = o != m->active;
		updated    = true;
	}
	if (updated && current != &m->list)
		wake_list(m);
	return updated;
}

void
st_connections_transport(st_connection_t *transport)
{
	if (current)
		current->transport = transport;
}

static bool
activate(struct st_connections *m, struct owner *target)
{
	if (!target || !target->view || target->finished)
		return false;
	(void)observe_disconnects(m);
	struct owner *old = m->active;
	if (old != target && st_console_display_select(m->config.directory.display, target->view) != 0)
		return false;
	if (old != target) {
		struct st_console_event focus = {.type = ST_CONSOLE_EVENT_FOCUS};
		if (old) {
			st_audio_runtime_set_audible(old->audio, false);
			(void)st_console_post_event(old->view, &focus);
		}
		focus.data.focus.focused = true;
		(void)st_console_post_event(target->view, &focus);
		st_audio_runtime_set_audible(target->audio, true);
	}
	m->active       = target;
	target->visited = ++m->visits;
	target->changed = false;
	(void)st_condition_broadcast(&m->ready);
	return true;
}

static struct owner *
recent(struct st_connections *m, struct owner *exclude)
{
	struct owner *best = NULL;
	for (struct owner *o = m->first; o; o = o->next)
		if (!o->finished && o != exclude && (!best || o->visited > best->visited))
			best = o;
	return best ? best : &m->directory;
}

static void
cycle(struct st_connections *m, bool forward)
{
	struct owner *from  = m->active == &m->list ? m->origin : m->active;
	struct owner *first = NULL, *previous = NULL, *next = NULL;
	for (struct owner *o = m->first; o; o = o->next) {
		if (o->finished)
			continue;
		if (!first)
			first = o;
		if (!forward && o == from)
			next = previous;
		if (forward && previous == from)
			next = o;
		previous = o;
	}
	if (first)
		(void)activate(m, next ? next : forward ? first : previous);
}

static int start_list(struct st_connections *);

void
st_connections_show(void)
{
	if (!current || !foreground(current) || current->manager->stopping)
		return;
	struct st_connections *m = current->manager;
	if (m->active == &m->list) {
		(void)activate(m, m->origin);
		return;
	}
	if (start_list(m) != 0)
		return;
	m->origin = m->active;
	(void)activate(m, &m->list);
}

bool
st_connections_other_changed(void)
{
	if (current) {
		(void)observe_disconnects(current->manager);
		for (struct owner *o = current->manager->first; o; o = o->next)
			if (o != current && !o->finished && o->changed)
				return true;
	}
	return false;
}

void
st_connections_notice(void)
{
	if (st_connections_background()) {
		current->changed = true;
		wake_list(current->manager);
	}
}

void
st_connections_state(enum st_connection_view_state state)
{
	if (current && current->number && current->state != state) {
		current->state = state;
		st_connections_notice();
	}
}

void
st_connections_prompt(bool entered)
{
	if (!current || !current->number || current->state >= ST_VIEW_DISCONNECTED)
		return;
	if (entered && current->prompts++ == 0) {
		current->before_prompt = current->state;
		st_connections_state(ST_VIEW_PROMPT);
	}
	else if (!entered && current->prompts && --current->prompts == 0 && current->state == ST_VIEW_PROMPT) {
		current->state = current->before_prompt;
		wake_list(current->manager);
	}
}

bool
st_connections_cancel_directory(void)
{
	if (!current || current != &current->manager->directory)
		return false;
	struct owner *target = recent(current->manager, NULL);
	return target != current && activate(current->manager, target);
}

static bool
filter(void *context, const struct st_console_event *e)
{
	struct owner *owner = context;
	uint32_t      key, mods;
	if (e->type == ST_CONSOLE_EVENT_KEY_CODE) {
		key  = e->data.key.code;
		mods = e->data.key.modifiers;
	}
	else if (e->type == ST_CONSOLE_EVENT_TEXT) {
		key  = e->data.text.codepoint;
		mods = e->data.text.modifiers;
	}
	else
		return false;
	if ((mods & ~(ST_CONSOLE_MODIFIER_CAPS_LOCK | ST_CONSOLE_MODIFIER_NUM_LOCK)) != COMMAND_MODIFIER)
		return false;
	if (key != 'j' && key != 'J' && key != ST_CONSOLE_KEY_PAGE_UP && key != ST_CONSOLE_KEY_PAGE_DOWN)
		return false;
	if (foreground(owner)) {
		if (key == 'j' || key == 'J')
			st_connections_show();
		else
			cycle(owner->manager, key == ST_CONSOLE_KEY_PAGE_DOWN);
	}
	return true;
}

static void
enter_owner(struct owner *owner, struct st_console_owner_hooks *hooks)
{
	current = owner;
	*hooks  = (struct st_console_owner_hooks) {.waiting = waiting,
	    .checkpoint                                    = checkpoint,
	    .filter                                        = filter,
	    .select                                        = select_view,
	    .foreground                                    = foreground,
	    .context                                       = owner};
	st_console_set_owner_hooks(hooks);
}

static int
new_console(struct st_connections *m, st_console_t **result)
{
	struct st_console_config config;
	uint16_t                 font;
	int                      status = st_console_get_config(m->directory.console, &config);
	if (!status)
		status = st_console_create_on_display(result, m->config.directory.display, &config);
	if (!status)
		status = st_console_register_static_font(*result, m->config.font, &font);
	if (!status)
		status = st_console_set_fallback_font(*result, font);
	return status;
}

static const char *const states[] = {"Connecting", "Online", "Needs input", "Disconnected", "Failed"};

static struct owner *
row_at(struct st_connections *m, size_t row)
{
	if (!row)
		return NULL;
	for (struct owner *o = m->first; o; o = o->next)
		if (!o->finished && --row == 0)
			return o;
	return NULL;
}

static void
list_line(st_console_t *console, uint32_t row, const char *text, uint32_t width, bool selected)
{
	struct st_console_style style = {
	    .foreground = ST_CONSOLE_COLOR_RGB_VALUE(255, 255, 255),
	    .background =
		selected ? ST_CONSOLE_COLOR_RGB_VALUE(0, 110, 128) : ST_CONSOLE_COLOR_RGB_VALUE(0, 0, 120),
	};
	struct st_console_rect line = {0, row, width, 1};
	if (st_console_set_style(console, &style) || st_console_set_window(console, &line))
		return;
	(void)st_console_clear_window(console, ' ');
	(void)st_console_set_window_position(console, 0, 0);
	/* Leave a margin so writing the last column never scrolls the line. */
	size_t n = strlen(text);
	while (n && n >= width) {
		do {
			--n;
		} while (n && ((unsigned char)text[n] & 0xc0) == 0x80);
	}
	(void)st_console_write_utf8(console, text, n);
}

static void
request_stop(struct st_connections *m)
{
	if (m->stopping)
		return;
	m->stopping                         = true;
	const struct st_console_event close = {.type = ST_CONSOLE_EVENT_CLOSE};
	(void)st_console_post_event(m->directory.view, &close);
	for (struct owner *o = m->first; o; o = o->next) {
		if (!o->finished) {
			st_audio_runtime_stop(o->audio);
			(void)st_console_post_event(o->view, &close);
		}
	}
	if (m->list_started)
		(void)st_console_post_event(m->list.console, &close);
	(void)st_condition_broadcast(&m->ready);
}

static int
list_loop(void *argument)
{
	struct owner                 *owner = argument;
	struct st_connections        *m     = owner->manager;
	struct st_console_owner_hooks hooks;
	(void)st_mutex_lock(&m->mutex);
	enter_owner(owner, &hooks);
	while (!m->stopping) {
		while (!m->stopping && !foreground(owner))
			(void)st_condition_wait(&m->ready, &m->mutex);
		if (m->stopping)
			break;
		size_t selected = 0, top = 0, index = 0;
		for (struct owner *o = m->first; o; o = o->next) {
			if (o->finished)
				continue;
			++index;
			if (o == m->origin)
				selected = index;
		}
		while (!m->stopping && foreground(owner)) {
			(void)observe_disconnects(m);
			uint32_t w, h;
			if (st_console_size(owner->view, &w, &h) || !w || !h)
				break;
			size_t count = 1;
			for (struct owner *o = m->first; o; o = o->next)
				count += !o->finished;
			if (selected >= count)
				selected = count - 1;
			size_t visible = h > 1 ? h - 1 : 1;
			if (top > selected)
				top = selected;
			if (selected - top >= visible)
				top = selected - visible + 1;
			(void)st_console_begin_update(owner->view);
			if (h > 1)
				list_line(owner->view, 0, " Connections", w, false);
			for (uint32_t line = 0; line < visible; ++line) {
				size_t        row        = top + line;
				struct owner *o          = row_at(m, row);
				char          label[256] = "";
				if (row == 0)
					strcpy(label, " New connection...");
				else if (o)
					(void)snprintf(label, sizeof(label), " %c %llu  %s  (%s)",
					    o->changed ? '*' : ' ', (unsigned long long)o->number,
					    o->profile.name[0] ? o->profile.name : o->profile.address,
					    states[o->state]);
				list_line(owner->view, line + (h > 1), label, w, row == selected);
			}
			(void)st_console_end_update(owner->view);
			struct st_console_event event;
			int                     result;
			do {
				struct timespec deadline;
				result = st_time_utc_deadline_after_ms(&deadline, 200);
				if (!result)
					result = st_console_event_timedwait(owner->view, &event, &deadline);
			} while (result == IO_ERROR_TIMED_OUT && !m->stopping && foreground(owner)
				 && !observe_disconnects(m));
			if (result || !foreground(owner))
				continue;
			if (event.type == ST_CONSOLE_EVENT_CLOSE) {
				request_stop(m);
				break;
			}
			if (event.type == ST_CONSOLE_EVENT_RESIZE) {
				(void)st_console_resize(owner->view, event.data.resize.columns,
				    event.data.resize.rows);
				continue;
			}
			uint32_t key = 0;
			if (event.type == ST_CONSOLE_EVENT_KEY_CODE)
				key = event.data.key.code;
			else if (event.type == ST_CONSOLE_EVENT_TEXT)
				key = event.data.text.codepoint;
			else if (event.type == ST_CONSOLE_EVENT_MOUSE
				 && event.data.mouse.action == ST_CONSOLE_MOUSE_BUTTON
				 && (event.data.mouse.buttons & ST_CONSOLE_MOUSE_BUTTON_LEFT)
				 && event.data.mouse.y >= (int)(h > 1)) {
				size_t row = top + (size_t)event.data.mouse.y - (h > 1);
				if (row < count) {
					selected = row;
					key      = 13;
				}
			}
			if (key == 27)
				(void)activate(m, m->origin);
			else if (key == 13 || key == 10)
				(void)activate(m, selected ? row_at(m, selected) : &m->directory);
			else if (key == ST_CONSOLE_KEY_UP && selected)
				--selected;
			else if (key == ST_CONSOLE_KEY_DOWN && selected + 1 < count)
				++selected;
			else if (key == ST_CONSOLE_KEY_HOME)
				selected = 0;
			else if (key == ST_CONSOLE_KEY_END)
				selected = count - 1;
			else if (key == ST_CONSOLE_KEY_PAGE_UP)
				selected = selected > visible ? selected - visible : 0;
			else if (key == ST_CONSOLE_KEY_PAGE_DOWN)
				selected = selected + visible < count ? selected + visible : count - 1;
		}
	}
	st_console_set_owner_hooks(NULL);
	(void)st_mutex_unlock(&m->mutex);
	return 0;
}

static int
start_list(struct st_connections *m)
{
	if (m->list_started)
		return 0;
	int status = new_console(m, &m->list.console);
	if (!status) {
		m->list.view = m->list.console;
		(void)st_console_set_cursor(m->list.view, false, ST_CONSOLE_CURSOR_BLOCK);
		(void)st_console_set_title(m->list.view, "SyncTERM - Connections");
		if (st_thread_create(&m->list_thread, list_loop, &m->list) != ST_THREAD_SUCCESS)
			status = IO_ERROR_IO;
	}
	if (status) {
		st_console_destroy(m->list.console);
		m->list.console = m->list.view = NULL;
	}
	m->list_started = !status;
	return status;
}

static void
wake_list(struct st_connections *m)
{
	if (m->list_started && m->active == &m->list) {
		const struct st_console_event wake = {.type = ST_CONSOLE_EVENT_FOCUS, .data.focus.focused = true};
		(void)st_console_post_event(m->list.console, &wake);
	}
}

static int
session_worker(void *argument)
{
	struct owner                 *owner = argument;
	struct st_connections        *m     = owner->manager;
	struct st_console_owner_hooks hooks;
	bool                          quit = false;
	(void)st_mutex_lock(&m->mutex);
	enter_owner(owner, &hooks);
	struct st_wren_host_config config = m->config.directory;
	config.console                    = owner->console;
	config.queue_slot                 = owner->queue_slot;
	config.picker_console             = NULL;
	config.session_history            = NULL;
	config.audio_runtime              = owner->audio;
	st_console_t *picker              = NULL;
	int           status              = new_console(m, &picker);
	if (!status)
		status = st_session_history_create(&config.session_history, (size_t)st_settings.scrollback_lines);
	config.picker_console = picker;
	if (!status && !m->stopping)
		status = m->config.run(m->config.context, &owner->profile, &config, &quit);
	if (status && !m->stopping && status != IO_ERROR_CANCELLED)
		fprintf(stderr, "SyncTERM: session failed (%d)\n", status);
	owner->finished    = true;
	struct owner *next = recent(m, owner);
	if (m->origin == owner)
		m->origin = next;
	if (m->active == owner && !activate(m, next)) {
		m->active = &m->directory;
		request_stop(m);
		m->result = 1;
	}
	if (!m->stopping
	    && (quit || st_console_close_pending(owner->console) || st_console_close_pending(picker)
		|| (m->config.direct && next == &m->directory))) {
		request_stop(m);
		m->result |= status != 0;
	}
	wake_list(m);
	(void)st_condition_broadcast(&m->ready);
	st_session_history_destroy(config.session_history);
	st_console_destroy(picker);
	st_console_set_owner_hooks(NULL);
	(void)st_mutex_unlock(&m->mutex);
	return 0;
}

int
st_connections_create(st_connections_t **result, const struct st_connections_config *config)
{
	struct st_connections *m = calloc(1, sizeof(*m));
	if (!m)
		return IO_ERROR_OUT_OF_MEMORY;
	if (st_mutex_init(&m->mutex, ST_MUTEX_PLAIN) != ST_THREAD_SUCCESS) {
		free(m);
		return IO_ERROR_IO;
	}
	if (st_condition_init(&m->ready) != ST_THREAD_SUCCESS) {
		st_mutex_destroy(&m->mutex);
		free(m);
		return IO_ERROR_IO;
	}
	m->config            = *config;
	m->active            = &m->directory;
	m->directory.manager = m->list.manager = m;
	m->directory.console = m->directory.view = config->directory.console;
	(void)st_mutex_lock(&m->mutex);
	enter_owner(&m->directory, &m->directory_hooks);
	m->shortcuts[0] = (struct st_console_shortcut) {36, 'j', COMMAND_MODIFIER, false};
	m->shortcuts[1] = (struct st_console_shortcut) {104, ST_CONSOLE_KEY_PAGE_UP, COMMAND_MODIFIER, false};
	m->shortcuts[2] = (struct st_console_shortcut) {109, ST_CONSOLE_KEY_PAGE_DOWN, COMMAND_MODIFIER, false};
	st_console_display_set_shortcuts(config->directory.display, m->shortcuts, 3);
	*result = m;
	return 0;
}

static void
dispose_owner(struct owner *o)
{
	st_audio_runtime_destroy(o->audio);
	st_console_destroy(o->console);
	st_profile_dispose(&o->profile);
	free(o);
}

int
st_connections_open(st_connections_t *m, const struct st_profile *profile)
{
	if (m->serial == UINT64_MAX)
		return IO_ERROR_OUT_OF_RANGE;
	struct owner *o = calloc(1, sizeof(*o));
	if (!o)
		return IO_ERROR_OUT_OF_MEMORY;
	o->manager = m;
	o->number  = ++m->serial;
	/* Identical directory entries share a cache. Give overlapping SFTP
	 * queues separate files and reuse the lowest free slot on reconnect. */
	for (o->queue_slot = 1;; ++o->queue_slot) {
		struct owner *other = m->first;
		while (other
		       && (other->finished || other->queue_slot != o->queue_slot
			   || !st_bbs_name_equal(other->profile.name, profile->name)))
			other = other->next;
		if (!other)
			break;
	}
	st_profile_init(&o->profile);
	int status = st_profile_copy(&o->profile, profile) ? 0 : IO_ERROR_OUT_OF_MEMORY;
	if (!status)
		status = new_console(m, &o->console);
	if (!status)
		status = st_audio_runtime_create_session(&o->audio, m->config.directory.audio_runtime);
	o->view = o->console;
	if (!status && !activate(m, o))
		status = IO_ERROR_IO;
	if (!status && st_thread_create(&o->thread, session_worker, o) != ST_THREAD_SUCCESS) {
		if (!activate(m, recent(m, o))) {
			m->active = &m->directory;
			request_stop(m);
		}
		status = IO_ERROR_IO;
	}
	if (status) {
		dispose_owner(o);
		return status;
	}
	struct owner **tail = &m->first;
	while (*tail)
		tail = &(*tail)->next;
	*tail = o;
	return 0;
}

static void
reap(struct st_connections *m)
{
	struct owner **link = &m->first;
	while (*link) {
		struct owner *o = *link;
		if (!o->finished) {
			link = &o->next;
			continue;
		}
		*link = o->next;
		(void)st_thread_join(o->thread, NULL);
		dispose_owner(o);
	}
}

bool
st_connections_directory(st_connections_t *m)
{
	for (;;) {
		reap(m);
		if (m->stopping)
			return false;
		if (m->active == &m->directory)
			return true;
		(void)st_condition_wait(&m->ready, &m->mutex);
	}
}

int
st_connections_destroy(st_connections_t *m)
{
	if (!m)
		return 0;
	request_stop(m);
	while (m->first) {
		reap(m);
		if (m->first)
			(void)st_condition_wait(&m->ready, &m->mutex);
	}
	st_console_set_owner_hooks(NULL);
	current = NULL;
	st_console_display_set_shortcuts(m->config.directory.display, NULL, 0);
	(void)st_mutex_unlock(&m->mutex);
	if (m->list_started)
		(void)st_thread_join(m->list_thread, NULL);
	st_console_destroy(m->list.console);
	st_condition_destroy(&m->ready);
	st_mutex_destroy(&m->mutex);
	int result = m->result;
	free(m);
	return result;
}
