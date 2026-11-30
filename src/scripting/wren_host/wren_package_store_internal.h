/* Package registry state and publication internals. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_WREN_PACKAGE_STORE_INTERNAL_H_
#define ST_WREN_PACKAGE_STORE_INTERNAL_H_

#include "ini.h"
#include "st_file_lock.h"
#include "wren_package_internal.h"

#define ST_PACKAGE_HASH_SIZE  65
#define ST_PACKAGE_STATE_NAME "state.ini"
#define ST_PACKAGE_TXN_NAME   "transaction.ini"

struct st_package_release {
	struct st_package_manifest manifest;
	char                      *archive;
	char                       digest[ST_PACKAGE_HASH_SIZE];
	str_list_t                 dependencies;
	bool                       automatic;
	bool                       insecure;
};

struct st_packages {
	const struct st_app_paths *paths;
	struct st_package_parser   parser;
	WrenVM                    *command_vm;
	WrenHandle                *commands;
	WrenHandle                *run_command;
	struct st_package_release *pending;
	size_t                     pending_count;
	uint64_t                   generation;
	char                       detail[320];
};

void           st_package_commands_dispose(struct st_packages *manager);
void           st_package_clear_plan(struct st_packages *manager);
int            st_package_lock(struct st_packages *manager, st_file_lock_t **lock);
int            st_package_state_read(struct st_packages *manager, ini_document_t **state);
int            st_package_state_write(struct st_packages *manager, ini_document_t *state);
int            st_package_ini_write(const char *path, ini_document_t *state);
int            st_package_save_change(struct st_packages *manager, ini_document_t *state);
int            st_package_recover_locked(struct st_packages *manager);
int            st_package_commit(struct st_packages *manager, ini_document_t *state, const char *remove_id);
int            st_package_hash_stream(FILE *stream, char hash[ST_PACKAGE_HASH_SIZE]);
int            st_package_hash_path(const char *path, char hash[ST_PACKAGE_HASH_SIZE]);
int            st_package_error(struct st_packages *manager, int status, const char *message, const char *subject);
ini_section_t *st_package_installed_url(ini_document_t *state, const char *url);

#endif
