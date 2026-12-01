/* Parse registry and release documents in an isolated VM. */
/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>

#include "filesystem_directory_internal.h"
#include "path.h"
#include "st_http.h"
#include "st_theme.h"
#include "st_unicode_text.h"
#include "st_utf8.h"
#include "string_compat.h"
#include "string_util.h"
#include "wren_package_internal.h"

const char *const st_package_events[ST_PACKAGE_EVENT_COUNT] = {"connected", "menu", "picker"};

static bool
valid_text(const char *text, size_t limit)
{
	size_t size       = strlen(text), normalized_size;
	char  *normalized = NULL;

	if (size == 0 || size > limit)
		return false;
	for (size_t i = 0; i < size; ++i)
		if ((unsigned char)text[i] < ' ' || text[i] == 0x7f)
			return false;
	int  status = st_unicode_text_normalize(&normalized, &normalized_size, text, size, NULL);
	bool valid  = status == 0 && normalized_size == size && memcmp(normalized, text, size) == 0;
	free(normalized);
	return valid;
}

bool
st_package_name_valid(const char *name)
{
	return name != NULL && valid_text(name, 255);
}

bool
st_package_url_valid(const char *url)
{
	if (url == NULL || strlen(url) > 4096)
		return false;
	for (const unsigned char *p = (const unsigned char *)url; *p; ++p)
		if (*p <= ' ' || *p >= 0x7f || *p == '\\')
			return false;
	bool https = strncmp(url, "https://", 8) == 0;
	if (!https && strncmp(url, "http://", 7) != 0)
		return false;
	struct st_http_endpoint endpoint = {0};
	int status = st_http_parse_endpoint(&endpoint, url + (https ? 8 : 7), https ? 443 : 80, false);
	st_http_endpoint_dispose(&endpoint);
	return status == 0;
}

bool
st_package_id_valid(const char *id)
{
	return id != NULL && id[0] != '-' && strlen(id) <= 48 && st_wren_zip_leaf_valid(id, false)
	       && strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(id);
}

static bool
module_valid(const char *name)
{
	return name[0] != 0 && strlen(name) <= 250
	       && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == strlen(name);
}

static bool
portable_path(const char *relative)
{
	if (!valid_text(relative, 4096))
		return false;
	for (const char *start = relative;;) {
		size_t length = strcspn(start, "/");
		char   leaf[256];
		if (length == 0 || length >= sizeof(leaf))
			return false;
		memcpy(leaf, start, length);
		leaf[length] = 0;
		if (!st_wren_zip_leaf_valid(leaf, true) || strpbrk(leaf, ":*?\"<>|") != NULL
		    || leaf[length - 1] == '.' || leaf[length - 1] == ' '
		    || !ascii_case_ncompare(leaf, ".syncterm-pkg-", 14))
			return false;
		if (!start[length])
			return true;
		start += length + 1;
	}
}

bool
st_package_payload_path(const char *path, enum st_package_root *root, const char **relative)
{
	static const char *const roots[] = {"scripts/", "dosbox-x/", "RIP/", "themes/"};
	if (path == NULL)
		return false;
	for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i) {
		size_t prefix = strlen(roots[i]);
		if (strncmp(path, roots[i], prefix) != 0)
			continue;
		const char *name = path + prefix;
		if (!portable_path(name) || (i != ST_PACKAGE_DOS && strchr(name, '/') != NULL))
			return false;
		if (i == ST_PACKAGE_SCRIPTS) {
			size_t length = strlen(name);
			char   module[251];
			if (length <= 5 || length > 255 || strcmp(name + length - 5, ".wren"))
				return false;
			memcpy(module, name, length - 5);
			module[length - 5] = 0;
			if (!module_valid(module))
				return false;
			for (const struct st_embedded_script *script = st_wren_embedded_scripts;
			    script->name != NULL; ++script)
				if (!ascii_case_compare(module, script->name))
					return false;
		}
		if (i == ST_PACKAGE_THEMES && !st_theme_valid_filename(name))
			return false;
		*root     = (enum st_package_root)i;
		*relative = name;
		return true;
	}
	return false;
}

static const char *
slot_text(WrenVM *vm, int slot)
{
	if (wrenGetSlotType(vm, slot) != WREN_TYPE_STRING)
		return NULL;
	int         size;
	const char *text = wrenGetSlotBytes(vm, slot, &size);
	return size >= 0 && memchr(text, 0, (size_t)size) == NULL ? text : NULL;
}

static void
validate_url(WrenVM *vm)
{
	wrenSetSlotBool(vm, 0, st_package_url_valid(slot_text(vm, 1)));
}

static void
validate_name(WrenVM *vm)
{
	wrenSetSlotBool(vm, 0, st_package_name_valid(slot_text(vm, 1)));
}

static void
validate_id(WrenVM *vm)
{
	wrenSetSlotBool(vm, 0, st_package_id_valid(slot_text(vm, 1)));
}

static void
validate_module(WrenVM *vm)
{
	const char *name = slot_text(vm, 1);
	wrenSetSlotBool(vm, 0, name != NULL && module_valid(name));
}

static void
validate_path(WrenVM *vm)
{
	enum st_package_root root;
	const char          *relative;
	wrenSetSlotBool(vm, 0, st_package_payload_path(slot_text(vm, 1), &root, &relative));
}

static WrenForeignMethodFn
bind_method(WrenVM *vm, const char *module, const char *class_name, bool is_static, const char *signature)
{
	(void)vm;
	if (!is_static || strcmp(module, "package_manifest") || strcmp(class_name, "PackageManifest"))
		return NULL;

	static const struct {
		const char         *signature;
		WrenForeignMethodFn method;
	} methods[] = {
	    {"parse_(_)",  st_wren_won_deserialize_package},
	    {"url_(_)",    validate_url                   },
	    {"path_(_)",   validate_path                  },
	    {"id_(_)",     validate_id                    },
	    {"name_(_)",   validate_name                  },
	    {"module_(_)", validate_module                },
	};

	for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); ++i)
		if (!strcmp(methods[i].signature, signature))
			return methods[i].method;
	return NULL;
}

static void
parse_error(WrenVM *vm, WrenErrorType type, const char *module, int line, const char *message)
{
	(void)module;
	(void)line;
	struct st_package_parser *parser = wrenGetUserData(vm);
	if (type != WREN_ERROR_STACK_TRACE)
		(void)snprintf(parser->error, sizeof(parser->error), "%s", message);
}

int
st_package_parser_init(struct st_package_parser *parser)
{
	const struct st_embedded_script *script = st_wren_embedded_scripts;
	while (script->name != NULL && strcmp(script->name, "package_manifest"))
		++script;
	if (script->name == NULL)
		return IO_ERROR_INVALID_FORMAT;
	WrenConfiguration config;
	wrenInitConfiguration(&config);
	config.bindForeignMethodFn = bind_method;
	config.errorFn             = parse_error;
	config.userData            = parser;
	parser->vm                 = wrenNewVM(&config);
	if (parser->vm == NULL)
		return IO_ERROR_OUT_OF_MEMORY;
	if (wrenInterpret(parser->vm, script->name, script->source) != WREN_RESULT_SUCCESS)
		return IO_ERROR_INVALID_FORMAT;
	wrenEnsureSlots(parser->vm, 1);
	wrenGetVariable(parser->vm, script->name, "PackageManifest", 0);
	parser->module   = wrenGetSlotHandle(parser->vm, 0);
	parser->registry = wrenMakeCallHandle(parser->vm, "registry(_)");
	parser->release  = wrenMakeCallHandle(parser->vm, "release(_)");
	return 0;
}

void
st_package_parser_dispose(struct st_package_parser *parser)
{
	if (parser->vm == NULL)
		return;
	if (parser->module != NULL)
		wrenReleaseHandle(parser->vm, parser->module);
	if (parser->registry != NULL)
		wrenReleaseHandle(parser->vm, parser->registry);
	if (parser->release != NULL)
		wrenReleaseHandle(parser->vm, parser->release);
	wrenFreeVM(parser->vm);
	parser->vm = NULL;
}

static int
parse_document(struct st_package_parser *parser, WrenHandle *method, const char *bytes, size_t length)
{
	parser->error[0] = 0;
	if (length > ST_PACKAGE_DOCUMENT_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	for (size_t offset = 0; offset < length;) {
		uint32_t scalar;
		size_t   consumed;
		if (st_utf8_decode_one(&scalar, &consumed, bytes + offset, length - offset) != 0 || scalar == 0)
			return IO_ERROR_INVALID_ENCODING;
		offset += consumed;
	}
	WrenVM *vm = parser->vm;
	wrenEnsureSlots(vm, 2);
	wrenSetSlotHandle(vm, 0, parser->module);
	wrenSetSlotBytes(vm, 1, bytes, length);
	if (wrenCall(vm, method) != WREN_RESULT_SUCCESS)
		return IO_ERROR_INVALID_FORMAT;
	return 0;
}

static void
map_get(WrenVM *vm, int map, int value, const char *key)
{
	wrenSetSlotString(vm, value, key);
	wrenGetMapValue(vm, map, value, value);
}

int
st_package_parse_registry(struct st_package_parser *parser, const char *bytes, size_t length, str_list_t *names,
    str_list_t *urls, str_list_t *categories)
{
	int status = parse_document(parser, parser->registry, bytes, length);
	if (status)
		return status;
	WrenVM *vm = parser->vm;
	wrenEnsureSlots(vm, 3);
	int count = wrenGetListCount(vm, 0);
	if (count > (int)ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	for (int i = 0; i < count; ++i) {
		wrenGetListElement(vm, 0, i, 1);
		map_get(vm, 1, 2, "name");
		if (!str_list_append(names, wrenGetSlotString(vm, 2)))
			return IO_ERROR_OUT_OF_MEMORY;
		map_get(vm, 1, 2, "url");
		if (!str_list_append(urls, wrenGetSlotString(vm, 2)))
			return IO_ERROR_OUT_OF_MEMORY;
		map_get(vm, 1, 2, "category");
		if (!str_list_append(categories, wrenGetSlotString(vm, 2)))
			return IO_ERROR_OUT_OF_MEMORY;
	}
	return 0;
}

static int
copy_list(WrenVM *vm, int slot, int scratch, str_list_t *result)
{
	int count = wrenGetListCount(vm, slot);
	if (count > (int)ST_PACKAGE_ENTRY_LIMIT)
		return IO_ERROR_MESSAGE_TOO_LARGE;
	for (int i = 0; i < count; ++i) {
		wrenGetListElement(vm, slot, i, scratch);
		if (!str_list_append(result, wrenGetSlotString(vm, scratch)))
			return IO_ERROR_OUT_OF_MEMORY;
	}
	return 0;
}

int
st_package_parse_release(struct st_package_parser *parser, const char *bytes, size_t length,
    struct st_package_manifest *manifest)
{
	int status = parse_document(parser, parser->release, bytes, length);
	if (status)
		return status;
	WrenVM *vm = parser->vm;
	wrenEnsureSlots(vm, 4);

	struct {
		const char *key;
		char      **out;
	} strings[] = {
	    {"id",           &manifest->id   },
            {"name",         &manifest->name },
            {"url",          &manifest->url  },
	    {"versionLabel", &manifest->label}
        };

	for (size_t i = 0; i < sizeof(strings) / sizeof(strings[0]); ++i) {
		map_get(vm, 0, 1, strings[i].key);
		if (wrenGetSlotType(vm, 1) == WREN_TYPE_STRING
		    && (*strings[i].out = strdup(wrenGetSlotString(vm, 1))) == NULL)
			return IO_ERROR_OUT_OF_MEMORY;
	}
	map_get(vm, 0, 1, "version");
	manifest->version = (uint64_t)wrenGetSlotDouble(vm, 1);
	map_get(vm, 0, 1, "files");
	status = copy_list(vm, 1, 2, &manifest->files);
	if (!status) {
		map_get(vm, 0, 1, "dependencies");
		status = copy_list(vm, 1, 2, &manifest->dependencies);
	}
	if (!status) {
		map_get(vm, 0, 1, "auto");
		if (wrenGetSlotType(vm, 1) == WREN_TYPE_MAP) {
			for (size_t i = 0; !status && i < ST_PACKAGE_EVENT_COUNT; ++i) {
				map_get(vm, 1, 2, st_package_events[i]);
				if (wrenGetSlotType(vm, 2) == WREN_TYPE_LIST)
					status = copy_list(vm, 2, 3, &manifest->events[i]);
			}
		}
	}
	return status;
}

void
st_package_manifest_dispose(struct st_package_manifest *manifest)
{
	free(manifest->id);
	free(manifest->name);
	free(manifest->label);
	free(manifest->url);
	str_list_free(&manifest->dependencies);
	str_list_free(&manifest->files);
	for (size_t i = 0; i < ST_PACKAGE_EVENT_COUNT; ++i)
		str_list_free(&manifest->events[i]);
	*manifest = (struct st_package_manifest) {0};
}

int
st_package_read_document(const char *path, char **bytes, size_t *length)
{
	FILE          *file;
	struct fs_info info;
	int            status = fs_get_link_info(&info, path);
	if (status)
		return status;
	if (info.kind != FS_ENTRY_FILE)
		return IO_ERROR_INVALID_FORMAT;
	status = fs_directory_read(&file, NULL, NULL, path);
	if (status)
		return status;
	char *buffer = malloc(ST_PACKAGE_DOCUMENT_LIMIT + 1U);
	if (buffer == NULL) {
		fclose(file);
		return IO_ERROR_OUT_OF_MEMORY;
	}
	size_t count  = fread(buffer, 1, ST_PACKAGE_DOCUMENT_LIMIT + 1U, file);
	bool   failed = ferror(file);
	if (fclose(file) != 0 || failed)
		status = IO_ERROR_IO;
	else if (count > ST_PACKAGE_DOCUMENT_LIMIT)
		status = IO_ERROR_MESSAGE_TOO_LARGE;
	if (status)
		free(buffer);
	else {
		*bytes  = buffer;
		*length = count;
	}
	return status;
}
