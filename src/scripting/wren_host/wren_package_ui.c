/* Trusted menu bridge for the isolated package manager. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "io_error.h"
#include "wren_package_store_internal.h"

static const char *
text(WrenVM *vm, int slot)
{
	if (wrenGetSlotType(vm, slot) != WREN_TYPE_STRING)
		return NULL;
	int         length;
	const char *value = wrenGetSlotBytes(vm, slot, &length);
	return length >= 0 && memchr(value, 0, (size_t)length) == NULL ? value : NULL;
}

static bool
flag(WrenVM *vm, int slot)
{
	return wrenGetSlotType(vm, slot) == WREN_TYPE_BOOL && wrenGetSlotBool(vm, slot);
}

static void
push_strings(WrenVM *vm, int slot, str_list_t list)
{
	wrenSetSlotNewList(vm, slot);
	for (size_t i = 0; list != NULL && list[i] != NULL; ++i) {
		wrenSetSlotString(vm, 7, list[i]);
		wrenInsertInList(vm, slot, -1, 7);
	}
}

static void
push_rows(WrenVM *vm, int slot, str_list_t names, str_list_t urls, str_list_t details)
{
	wrenSetSlotNewList(vm, slot);
	for (size_t i = 0; names != NULL && names[i] != NULL; ++i) {
		wrenSetSlotNewList(vm, 6);
		wrenSetSlotString(vm, 7, names[i]);
		wrenInsertInList(vm, 6, -1, 7);
		wrenSetSlotString(vm, 7, urls[i]);
		wrenInsertInList(vm, 6, -1, 7);
		if (details != NULL) {
			wrenSetSlotString(vm, 7, details[i]);
			wrenInsertInList(vm, 6, -1, 7);
		}
		wrenInsertInList(vm, slot, -1, 6);
	}
}

static int
plan_from_slots(WrenVM *vm, struct st_packages *manager, str_list_t *summary)
{
	if (wrenGetSlotType(vm, 2) != WREN_TYPE_LIST)
		return IO_ERROR_INVALID_ARGUMENT;
	int count = wrenGetListCount(vm, 2);
	if (count > (int)ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	str_list_t urls   = NULL;
	int        status = 0;
	for (int i = 0; !status && i < count; ++i) {
		wrenGetListElement(vm, 2, i, 6);
		const char *url = text(vm, 6);
		if (url == NULL)
			status = IO_ERROR_INVALID_ARGUMENT;
		else if (!str_list_append(&urls, url))
			status = IO_ERROR_OUT_OF_MEMORY;
	}
	if (!status)
		status = st_packages_plan(manager, urls, flag(vm, 3), summary);
	str_list_free(&urls);
	return status;
}

static void
package_native(WrenVM *vm)
{
	struct st_packages *manager = wrenGetUserData(vm);
	const char         *action  = text(vm, 1);
	manager->detail[0]          = 0;
	bool registries = !strcmp(action, "registries"), installed = !strcmp(action, "installed");
	bool registry = !strcmp(action, "registry"), updates = !strcmp(action, "updates");
	wrenEnsureSlots(vm, 8);
	str_list_t  names = NULL, urls = NULL, modes = NULL, categories = NULL;
	int         status = 0, refresh_status = 0;
	bool        startup = false;
	size_t      failed  = 0;
	const char *first   = text(vm, 2);
	if (registries)
		status = st_packages_registries(manager, &names, &urls, &startup);
	else if (installed)
		status = st_packages_installed(manager, &names, &urls, &modes);
	else if (registry)
		status = first == NULL
		             ? IO_ERROR_INVALID_ARGUMENT
		             : st_packages_registry(manager, first, flag(vm, 3), &names, &urls, &categories,
		                   &refresh_status);
	else if (updates) {
		status = st_packages_updates(manager, &names, &urls, &failed);
		if (status == IO_ERROR_NOT_SUPPORTED && flag(vm, 2)) {
			wrenSetSlotNull(vm, 0);
			return;
		}
	}
	else if (!strcmp(action, "setRegistry")) {
		const char *name = text(vm, 3), *url = text(vm, 4);
		if ((url == NULL && wrenGetSlotType(vm, 4) != WREN_TYPE_NULL)
		    || (first == NULL && wrenGetSlotType(vm, 2) != WREN_TYPE_NULL))
			status = IO_ERROR_INVALID_ARGUMENT;
		else {
			status = st_packages_set_registry(manager, first, name, url);
			if (!status && url != NULL) {
				int fetch = st_packages_registry(manager, url, true, &names, &urls, &categories,
				    &refresh_status);
				/* The subscription is saved even when its first fetch fails. */
				if (fetch)
					refresh_status = fetch;
			}
		}
	}
	else if (!strcmp(action, "startup"))
		status = st_packages_set_startup(manager, flag(vm, 2));
	else if (!strcmp(action, "plan"))
		status = plan_from_slots(vm, manager, &names);
	else if (!strcmp(action, "apply"))
		status = st_packages_apply(manager);
	else if (!strcmp(action, "cancel"))
		st_package_clear_plan(manager);
	else if (!strcmp(action, "activation"))
		status =
		    first == NULL ? IO_ERROR_INVALID_ARGUMENT : st_packages_activation(manager, first, &names);
	else if (!strcmp(action, "mode"))
		status = first == NULL ? IO_ERROR_INVALID_ARGUMENT : st_packages_mode(manager, first, flag(vm, 3));
	else if (!strcmp(action, "remove"))
		status = first == NULL ? IO_ERROR_INVALID_ARGUMENT : st_packages_remove(manager, first);
	else if (!strcmp(action, "preview") || !strcmp(action, "build")) {
		const char *source = first;
		if (source == NULL)
			status = IO_ERROR_INVALID_ARGUMENT;
		else if (!strcmp(action, "preview"))
			status = st_packages_build_preview(source, &names);
		else {
			char *output = NULL;
			status       = st_wren_build_package(manager->paths, source, &output);
			if (!status) {
				wrenSetSlotString(vm, 0, output);
				free(output);
				return;
			}
		}
	}
	else
		status = IO_ERROR_INVALID_ARGUMENT;
	if (status)
		wrenSetSlotString(vm, 0, st_packages_error(manager, status));
	else if (registries || registry || updates) {
		wrenSetSlotNewList(vm, 0);
		push_rows(vm, 5, names, urls, categories);
		wrenInsertInList(vm, 0, -1, 5);
		if (registries)
			wrenSetSlotBool(vm, 5, startup);
		else if (updates)
			wrenSetSlotDouble(vm, 5, (double)failed);
		else if (refresh_status)
			wrenSetSlotString(vm, 5, "Refresh failed. Showing the last validated registry.");
		else
			wrenSetSlotNull(vm, 5);
		wrenInsertInList(vm, 0, -1, 5);
	}
	else if (installed)
		push_rows(vm, 0, names, urls, modes);
	else if (!strcmp(action, "plan") || !strcmp(action, "preview") || !strcmp(action, "activation"))
		push_strings(vm, 0, names);
	else if (refresh_status)
		wrenSetSlotString(vm, 0, "Registry saved. Refresh failed.");
	else
		wrenSetSlotNull(vm, 0);
	str_list_free(&names);
	str_list_free(&urls);
	str_list_free(&modes);
	str_list_free(&categories);
}

static WrenForeignMethodFn
bind_package_commands(WrenVM *vm, const char *module, const char *klass, bool is_static, const char *signature)
{
	(void)vm;
	return is_static && !strcmp(module, "package_manager") && !strcmp(klass, "PackageCommands")
	               && !strcmp(signature, "native_(_,_,_,_)")
		   ? package_native
		   : NULL;
}

void
st_package_commands_dispose(struct st_packages *manager)
{
	WrenVM *vm = manager->command_vm;
	if (vm == NULL)
		return;
	if (manager->commands != NULL)
		wrenReleaseHandle(vm, manager->commands);
	if (manager->run_command != NULL)
		wrenReleaseHandle(vm, manager->run_command);
	wrenFreeVM(vm);
	manager->command_vm = NULL;
}

static int
open_commands(struct st_packages *manager)
{
	if (manager->command_vm != NULL)
		return 0;
	const struct st_embedded_script *script = st_wren_embedded_scripts;
	while (script->name != NULL && strcmp(script->name, "package_manager"))
		++script;
	if (script->name == NULL)
		return IO_ERROR_INVALID_FORMAT;
	WrenConfiguration config;
	wrenInitConfiguration(&config);
	config.bindForeignMethodFn = bind_package_commands;
	config.userData            = manager;
	WrenVM *vm                 = wrenNewVM(&config);
	if (vm == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (wrenInterpret(vm, script->name, script->source) != WREN_RESULT_SUCCESS) {
		wrenFreeVM(vm);
		return IO_ERROR_INVALID_FORMAT;
	}
	manager->command_vm = vm;
	wrenEnsureSlots(vm, 1);
	wrenGetVariable(vm, script->name, "PackageCommands", 0);
	manager->commands    = wrenGetSlotHandle(vm, 0);
	manager->run_command = wrenMakeCallHandle(vm, "run(_,_,_,_)");
	return 0;
}

/* Only values with an explicit data representation cross the VM boundary. */
static bool
copy_value(WrenVM *source, int from, WrenVM *dest, int to, int depth)
{
	const int scratch = 8 + depth;
	switch (wrenGetSlotType(source, from)) {
		case WREN_TYPE_NULL:
			wrenSetSlotNull(dest, to);
			return true;
		case WREN_TYPE_STRING:
		{
			int         length;
			const char *value = wrenGetSlotBytes(source, from, &length);
			wrenSetSlotBytes(dest, to, value, (size_t)length);
			return true;
		}
		case WREN_TYPE_BOOL:
			wrenSetSlotBool(dest, to, wrenGetSlotBool(source, from));
			return true;
		case WREN_TYPE_NUM:
			wrenSetSlotDouble(dest, to, wrenGetSlotDouble(source, from));
			return true;
		case WREN_TYPE_LIST:
			if (depth >= 4 || wrenGetListCount(source, from) > (int)ST_PACKAGE_ENTRY_LIMIT)
				return false;
			wrenEnsureSlots(source, scratch + 1);
			wrenEnsureSlots(dest, scratch + 1);
			wrenSetSlotNewList(dest, to);
			for (int i = 0; i < wrenGetListCount(source, from); ++i) {
				wrenGetListElement(source, from, i, scratch);
				if (!copy_value(source, scratch, dest, scratch, depth + 1))
					return false;
				wrenInsertInList(dest, to, -1, scratch);
			}
			return true;
		default:
			return false;
	}
}

static WrenVM *
prepare_command(struct st_packages *manager, const char *action)
{
	WrenVM *vm = manager->command_vm;
	wrenEnsureSlots(vm, 8);
	wrenSetSlotHandle(vm, 0, manager->commands);
	wrenSetSlotString(vm, 1, action);
	for (int i = 2; i <= 4; ++i)
		wrenSetSlotNull(vm, i);
	return vm;
}

static void
package_request(WrenVM *vm)
{
	struct st_wren_host *host    = st_wren_host_from_vm(vm);
	struct st_packages  *manager = host->packages;
	const char          *action  = text(vm, 1);
	if (action == NULL || vm != host->vm || manager == NULL) {
		wrenSetSlotString(vm, 0, "Package manager unavailable");
		return;
	}
	bool read = !strcmp(action, "registries") || !strcmp(action, "installed")
	            || (!strcmp(action, "registry") && !flag(vm, 3));
	if (!read && host->config.safe_mode) {
		wrenSetSlotString(vm, 0, "Package changes and refresh are disabled in safe mode");
		return;
	}
	if (open_commands(manager) != 0) {
		wrenSetSlotString(vm, 0, "Unable to initialize the package manager");
		return;
	}
	WrenVM *command = prepare_command(manager, action);
	for (int slot = 2; slot <= 4; ++slot) {
		if (slot == 2 && (!strcmp(action, "preview") || !strcmp(action, "build"))) {
			const char *source = st_wren_file_read_path(vm, slot);
			if (source == NULL) {
				wrenSetSlotString(vm, 0, "Select a readable package.won first");
				return;
			}
			wrenSetSlotString(command, slot, source);
		}
		else if (!copy_value(vm, slot, command, slot, 0)) {
			wrenSetSlotString(vm, 0, "Invalid package command arguments");
			return;
		}
	}
	if (wrenCall(command, manager->run_command) != WREN_RESULT_SUCCESS || !copy_value(command, 0, vm, 0, 0)) {
		st_package_clear_plan(manager);
		wrenSetSlotString(vm, 0, "Package manager command failed");
	}
}

WrenForeignMethodFn
st_package_menu_bind(const char *class_name, bool is_static, const char *signature)
{
	return is_static && !strcmp(class_name, "PackageManager") && !strcmp(signature, "request(_,_,_,_)")
		   ? package_request
		   : NULL;
}

static const char *
run_command(struct st_packages *manager)
{
	if (wrenCall(manager->command_vm, manager->run_command) != WREN_RESULT_SUCCESS)
		return "Package manager command failed";
	return text(manager->command_vm, 0);
}

static bool
read_update_choices(WrenVM *vm, str_list_t *names, str_list_t *urls, bool *failed)
{
	if (wrenGetSlotType(vm, 0) != WREN_TYPE_LIST)
		return false;
	wrenEnsureSlots(vm, 6);
	wrenGetListElement(vm, 0, 1, 1);
	*failed = wrenGetSlotDouble(vm, 1) > 0;
	wrenGetListElement(vm, 0, 0, 2);
	for (int i = 0; i < wrenGetListCount(vm, 2); ++i) {
		wrenGetListElement(vm, 2, i, 3);
		wrenGetListElement(vm, 3, 0, 4);
		wrenGetListElement(vm, 3, 1, 5);
		if (!str_list_append(names, wrenGetSlotString(vm, 4))
		    || !str_list_append(urls, wrenGetSlotString(vm, 5)))
			return false;
	}
	return true;
}

static void
review_startup_update(st_wren_host_t *host, str_list_t urls, int selected)
{
	struct st_packages *manager = host->packages;
	WrenVM             *vm      = prepare_command(manager, "plan");
	if ((size_t)selected == str_list_count(urls)) {
		push_strings(vm, 2, urls);
	}
	else {
		wrenSetSlotNewList(vm, 2);
		wrenSetSlotString(vm, 7, urls[selected]);
		wrenInsertInList(vm, 2, -1, 7);
	}
	const char *error   = run_command(manager);
	str_list_t  summary = NULL;
	if (error == NULL) {
		wrenEnsureSlots(vm, 2);
		for (int i = 0; i < wrenGetListCount(vm, 0); ++i) {
			wrenGetListElement(vm, 0, i, 1);
			if (!str_list_append(&summary, wrenGetSlotString(vm, 1))) {
				error = "Unable to prepare the package update review";
				break;
			}
		}
	}
	if (error == NULL) {
		char *body = str_list_join(summary, "\n");
		if (body == NULL)
			error = "Unable to prepare the package update review";
		else {
			(void)st_wren_host_help(host, "Review Package Updates", body);
			static const char *const actions[] = {"Cancel", "Apply updates"};
			if (st_wren_host_choice(host, "Package Updates", "Apply this plan?", actions, 2) == 1) {
				prepare_command(manager, "apply");
				error = run_command(manager);
			}
		}
		str_list_free_item(body);
	}
	if (error != NULL)
		(void)st_wren_host_alert(host, "Package Updates", error);
	prepare_command(manager, "cancel");
	(void)run_command(manager);
	str_list_free(&summary);
}

void
st_wren_host_check_package_updates(st_wren_host_t *host)
{
	if (host == NULL || host->config.safe_mode || !host->packages_ready)
		return;
	struct st_packages *manager = host->packages;
	if (open_commands(manager) != 0)
		return;
	WrenVM     *vm    = prepare_command(manager, "startupUpdates");
	const char *error = run_command(manager);
	str_list_t  names = NULL, urls = NULL;
	bool        failed = false;
	if (error != NULL) {
		(void)st_wren_host_alert(host, "Package Updates", error);
	}
	else if (wrenGetSlotType(vm, 0) != WREN_TYPE_NULL) {
		if (!read_update_choices(vm, &names, &urls, &failed)) {
			(void)st_wren_host_alert(host, "Package Updates", "Unable to list available updates");
		}
		else if (str_list_count(names) > 0 && str_list_append(&names, "Review all updates")) {
			int selected = st_wren_host_choice(host, "Package Updates", "Choose an update to review",
			    (const char *const *)names, str_list_count(names));
			if (selected >= 0)
				review_startup_update(host, urls, selected);
		}
		if (failed)
			(void)st_wren_host_alert(host, "Package Updates",
			    "Some installed releases could not be checked.");
	}
	str_list_free(&names);
	str_list_free(&urls);
}
