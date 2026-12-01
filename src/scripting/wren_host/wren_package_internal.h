/* Package manager's private manifest, storage and UI interfaces. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#ifndef ST_WREN_PACKAGE_INTERNAL_H_
#define ST_WREN_PACKAGE_INTERNAL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "str_list.h"
#include "wren_host_internal.h"

#define ST_PACKAGE_DOCUMENT_LIMIT (1024U * 1024U)
#define ST_PACKAGE_ZIP_LIMIT      (256U * 1024U * 1024U)
#define ST_PACKAGE_PAYLOAD_LIMIT  (UINT64_C(1024) * 1024 * 1024)
#define ST_PACKAGE_ENTRY_LIMIT    8192U
#define ST_PACKAGE_EVENT_COUNT    3

struct st_package_manifest {
	char      *id;
	char      *name;
	char      *label;
	char      *url;
	uint64_t   version;
	str_list_t dependencies;
	str_list_t files;
	str_list_t events[ST_PACKAGE_EVENT_COUNT];
};

enum st_package_root {
	ST_PACKAGE_SCRIPTS,
	ST_PACKAGE_DOS,
	ST_PACKAGE_RIP,
	ST_PACKAGE_THEMES
};

extern const char *const st_package_events[ST_PACKAGE_EVENT_COUNT];

struct st_package_parser {
	WrenVM     *vm;
	WrenHandle *module;
	WrenHandle *registry;
	WrenHandle *release;
	char        error[256];
};

int  st_package_parser_init(struct st_package_parser *parser);
void st_package_parser_dispose(struct st_package_parser *parser);
int  st_package_parse_registry(struct st_package_parser *parser, const char *bytes, size_t length,
    str_list_t *names, str_list_t *urls, str_list_t *categories);
int  st_package_parse_release(struct st_package_parser *parser, const char *bytes, size_t length,
    struct st_package_manifest *manifest);
void st_package_manifest_dispose(struct st_package_manifest *manifest);
bool st_package_url_valid(const char *url);
bool st_package_name_valid(const char *name);
bool st_package_id_valid(const char *id);
bool st_package_payload_path(const char *path, enum st_package_root *root, const char **relative);
int  st_package_read_document(const char *path, char **bytes, size_t *length);

struct st_package_zip;
bool st_package_zip_available(void);
int  st_package_zip_open(struct st_package_zip **result, const char *path);
void st_package_zip_close(struct st_package_zip *archive);
int  st_package_zip_manifest(struct st_package_zip *archive, char **text, size_t *length);
int  st_package_zip_verify(struct st_package_zip *archive, str_list_t files);
int  st_package_zip_write_member(struct st_package_zip *archive, const char *name, FILE *out);
int  st_package_zip_build(FILE *out, const char *source, const char *manifest, size_t length, str_list_t files);

struct st_packages;
int  st_packages_open(struct st_packages **out, const struct st_app_paths *paths);
void st_packages_close(struct st_packages *manager);
int  st_packages_recover(struct st_packages *manager);
int  st_packages_autoload(struct st_packages *manager, const char *event, str_list_t *modules);
int  st_packages_registries(struct st_packages *manager, str_list_t *names, str_list_t *urls, bool *startup);
int  st_packages_set_registry(struct st_packages *manager, const char *old_url, const char *name, const char *url);
int  st_packages_set_startup(struct st_packages *manager, bool enabled);
int  st_packages_registry(struct st_packages *manager, const char *url, bool refresh, str_list_t *names,
    str_list_t *urls, str_list_t *categories, int *refresh_status);
int  st_packages_installed(struct st_packages *manager, str_list_t *names, str_list_t *urls, str_list_t *modes);
int  st_packages_updates(struct st_packages *manager, str_list_t *names, str_list_t *urls, size_t *failed);
int  st_packages_plan(struct st_packages *manager, str_list_t urls, bool automatic, str_list_t *summary);
int  st_packages_apply(struct st_packages *manager);
int  st_packages_activation(struct st_packages *manager, const char *url, str_list_t *entries);
int  st_packages_mode(struct st_packages *manager, const char *url, bool automatic);
int  st_packages_remove(struct st_packages *manager, const char *url);
int  st_packages_build_preview(const char *manifest, str_list_t *files);
const char         *st_packages_error(const struct st_packages *manager, int status);
WrenForeignMethodFn st_package_menu_bind(const char *class_name, bool is_static, const char *signature);

#endif
