/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stdlib.h>
#include <string.h>

#include "ini.h"
#include "io_error.h"
#include "st_settings.h"
#include "st_settings_internal.h"
#include "st_unicode_compare.h"
#include "string_compat.h"
#include "string_util.h"

struct st_settings st_settings;

bool
st_sip_is_voipms(const char *domain)
{
	size_t n = strcspn(domain, ":");
	if (domain[n]) {
		unsigned port = 0;
		for (const char *p = domain + n + 1; *p; ++p) {
			if (!ascii_is_digit((unsigned char)*p))
				return false;
			port = port * 10 + (unsigned)(*p - '0');
			if (port > 65535)
				return false;
		}
		if (!port)
			return false;
	}
	if (n && domain[n - 1] == '.')
		--n;
	if (n < 7 || ascii_case_ncompare(domain + n - 7, "voip.ms", 7) || (n > 7 && domain[n - 8] != '.'))
		return false;
	for (size_t i = 0; i < n; ++i) {
		unsigned char c = ascii_to_lower((unsigned char)domain[i]);
		if (c == '.' && i && domain[i - 1] != '.' && domain[i - 1] != '-')
			continue;
		if (c == '-' && i && domain[i - 1] != '.')
			continue;
		if ((c < 'a' || c > 'z') && !ascii_is_digit(c))
			return false;
	}
	return true;
}

struct st_custom_screen_mode
st_settings_custom_screen_mode(const struct st_custom_screen_mode *override)
{
	if (override != NULL && override->columns != 0)
		return *override;
	return (struct st_custom_screen_mode) {
	    .columns = st_settings.custom_columns,
	    .rows = st_settings.custom_rows,
	    .font_height = st_settings.custom_font_height,
	    .aspect_width = st_settings.custom_aspect_width,
	    .aspect_height = st_settings.custom_aspect_height,
	};
}

ARRAY_LIST_DEFINE(st_settings_font_list, struct st_settings_font)

static const struct name_value default_sort_profiles[] = {
    {.name = "Name",           .value = "29,1"  },
    {.name = "Last Connected", .value = "29,3,1"},
    {.name = "Most Called",    .value = "29,4,1"},
    {.name = "Date Added",     .value = "29,2,1"},
};

static bool
names_equal(const char *left, const char *right)
{
	bool equal;

	return st_unicode_caseless_equal(&equal, left, strlen(left), right, strlen(right)) == 0 && equal;
}

static bool
copy_path(char **result, const char *source)
{
	if (source == NULL) {
		*result = NULL;
		return true;
	}
	*result = strdup(source);
	return *result != NULL;
}

static bool
copy_web_downloads(name_value_list_t *result, name_value_list_t source)
{
	size_t i;

	for (i = 0; i < name_value_list_count(source); ++i) {
		if (!name_value_list_append(result, source[i]->name, source[i]->value))
			return false;
	}
	return true;
}

static void
font_free(struct st_settings_font *font)
{
	if (font == NULL)
		return;
	free(font->name);
	for (size_t i = 0; i < ST_SETTINGS_FONT_PATH_COUNT; ++i)
		free(font->path[i]);
	free(font);
}

static struct st_settings_font *
font_copy(const struct st_settings_font *source)
{
	struct st_settings_font *copy = calloc(1, sizeof(*copy));

	if (copy == NULL)
		return NULL;
	copy->name = strdup(source->name);
	if (copy->name == NULL)
		goto failed;
	for (size_t i = 0; i < ST_SETTINGS_FONT_PATH_COUNT; ++i) {
		if (source->path[i] == NULL)
			continue;
		copy->path[i] = strdup(source->path[i]);
		if (copy->path[i] == NULL)
			goto failed;
	}
	return copy;

failed:
	font_free(copy);
	return NULL;
}

bool
st_settings_fonts_copy(st_settings_font_list_t *result, st_settings_font_list_t source)
{
	for (size_t i = 0; i < st_settings_font_list_count(source); ++i) {
		struct st_settings_font *copy = font_copy(source[i]);

		if (copy == NULL || !st_settings_font_list_append(result, copy)) {
			font_free(copy);
			return false;
		}
	}
	return true;
}

void
st_settings_fonts_free(st_settings_font_list_t *fonts)
{
	for (size_t i = 0; i < st_settings_font_list_count(*fonts); ++i)
		font_free((*fonts)[i]);
	st_settings_font_list_free_storage(fonts);
}

bool
st_settings_fonts_equal(st_settings_font_list_t left, st_settings_font_list_t right)
{
	if (st_settings_font_list_count(left) != st_settings_font_list_count(right))
		return false;
	for (size_t i = 0; i < st_settings_font_list_count(left); ++i) {
		if (strcmp(left[i]->name, right[i]->name) != 0)
			return false;
		for (size_t path = 0; path < ST_SETTINGS_FONT_PATH_COUNT; ++path) {
			const char *a = left[i]->path[path];
			const char *b = right[i]->path[path];

			if (a == NULL ? b != NULL : b == NULL || strcmp(a, b) != 0)
				return false;
		}
	}
	return true;
}

static bool
font_name_available(st_settings_font_list_t fonts, const char *name, size_t except)
{
	for (size_t i = 0; i < st_settings_font_list_count(fonts); ++i) {
		if (i != except && names_equal(fonts[i]->name, name))
			return false;
	}
	return true;
}

static int
font_list_insert(st_settings_font_list_t *fonts, size_t index, const char *name)
{
	struct st_settings_font *font;

	if (!st_settings_font_name_valid(name) || index > st_settings_font_list_count(*fonts)
	    || st_settings_font_list_count(*fonts) >= ST_SETTINGS_CUSTOM_FONT_MAX
	    || !font_name_available(*fonts, name, SIZE_MAX))
		return -1;
	font = calloc(1, sizeof(*font));
	if (font == NULL || (font->name = strdup(name)) == NULL
	    || !st_settings_font_list_insert(fonts, index, font)) {
		font_free(font);
		return -1;
	}
	return 0;
}

static int
font_list_rename(st_settings_font_list_t fonts, size_t index, const char *name)
{
	char *replacement;

	if (index >= st_settings_font_list_count(fonts) || !st_settings_font_name_valid(name)
	    || !font_name_available(fonts, name, index))
		return -1;
	replacement = strdup(name);
	if (replacement == NULL)
		return -1;
	free(fonts[index]->name);
	fonts[index]->name = replacement;
	return 0;
}

static int
font_list_set_path(st_settings_font_list_t fonts, size_t index, enum st_settings_font_path slot, const char *path)
{
	char *replacement = NULL;

	if (index >= st_settings_font_list_count(fonts) || slot < 0 || slot >= ST_SETTINGS_FONT_PATH_COUNT)
		return -1;
	if (path != NULL && path[0] != '\0' && (replacement = strdup(path)) == NULL)
		return -1;
	free(fonts[index]->path[slot]);
	fonts[index]->path[slot] = replacement;
	return 0;
}

static int
font_list_remove(st_settings_font_list_t fonts, size_t index)
{
	struct st_settings_font *font;

	if (index >= st_settings_font_list_count(fonts))
		return -1;
	font = st_settings_font_list_take(fonts, index);
	font_free(font);
	return 0;
}

bool
st_settings_font_name_valid(const char *name)
{
	return name != NULL && st_unicode_name_valid(name, 50, 100, "[]");
}

void
st_settings_font_draft_init(struct st_settings_font_draft *draft)
{
	if (draft != NULL)
		memset(draft, 0, sizeof(*draft));
}

void
st_settings_font_draft_dispose(struct st_settings_font_draft *draft)
{
	if (draft == NULL)
		return;
	st_settings_fonts_free(&draft->fonts);
	st_settings_fonts_free(&draft->baseline);
	memset(draft, 0, sizeof(*draft));
}

int
st_settings_font_draft_replace(struct st_settings_font_draft *draft, st_settings_font_list_t fonts)
{
	struct st_settings_font_draft replacement = {0};

	if (draft == NULL)
		return -1;
	if (!st_settings_fonts_copy(&replacement.fonts, fonts)
	    || !st_settings_fonts_copy(&replacement.baseline, fonts)) {
		st_settings_font_draft_dispose(&replacement);
		return -1;
	}
	st_settings_font_draft_dispose(draft);
	*draft = replacement;
	return 0;
}

int
st_settings_font_draft_open(struct st_settings_font_draft *draft)
{
	struct st_settings_font_draft copy = {0};

	if (draft == NULL)
		return -1;
	if (!st_settings_fonts_copy(&copy.fonts, st_settings.custom_fonts)
	    || !st_settings_fonts_copy(&copy.baseline, st_settings.custom_fonts)) {
		st_settings_font_draft_dispose(&copy);
		return -1;
	}
	st_settings_font_draft_dispose(draft);
	*draft = copy;
	return 0;
}

size_t
st_settings_font_draft_count(const struct st_settings_font_draft *draft)
{
	return draft == NULL ? 0 : st_settings_font_list_count(draft->fonts);
}

const struct st_settings_font *
st_settings_font_draft_at(const struct st_settings_font_draft *draft, size_t index)
{
	return draft != NULL && index < st_settings_font_draft_count(draft) ? draft->fonts[index] : NULL;
}

int
st_settings_font_draft_insert(struct st_settings_font_draft *draft, size_t index, const char *name)
{
	return draft == NULL ? -1 : font_list_insert(&draft->fonts, index, name);
}

int
st_settings_font_draft_rename(struct st_settings_font_draft *draft, size_t index, const char *name)
{
	return draft == NULL ? -1 : font_list_rename(draft->fonts, index, name);
}

int
st_settings_font_draft_set_path(struct st_settings_font_draft *draft, size_t index,
    enum st_settings_font_path slot, const char *path)
{
	return draft == NULL ? -1 : font_list_set_path(draft->fonts, index, slot, path);
}

int
st_settings_font_draft_remove(struct st_settings_font_draft *draft, size_t index)
{
	return draft == NULL ? -1 : font_list_remove(draft->fonts, index);
}

static bool
append_default_sort_profiles(name_value_list_t *profiles)
{
	for (size_t i = 0; i < sizeof(default_sort_profiles) / sizeof(default_sort_profiles[0]); ++i) {
		if (!name_value_list_append(profiles, default_sort_profiles[i].name,
			default_sort_profiles[i].value))
			return false;
	}
	return true;
}

void
st_settings_init(struct st_settings *settings)
{
	if (settings != NULL)
		memset(settings, 0, sizeof(*settings));
}

void
st_settings_dispose(struct st_settings *settings)
{
	if (settings == NULL)
		return;
	free(settings->modem_device);
	free(settings->list_path);
	free(settings->stored_list_path);
	free(settings->tls_client_certificate);
	free(settings->tls_client_key);
	free(settings->gl_preset);
	free(settings->gl_parameters);
	free(settings->theme_file);
	free(settings->theme_package);
	free(settings->sort_order);
	free(settings->active_sort_profile);
	name_value_list_free(&settings->web_downloads);
	name_value_list_free(&settings->sort_profiles);
	st_settings_fonts_free(&settings->custom_fonts);
	memset(settings, 0, sizeof(*settings));
}

bool
st_settings_copy(struct st_settings *result, const struct st_settings *source)
{
	struct st_settings copy;

	if (result == NULL || source == NULL)
		return false;
	if (result == source)
		return true;
	copy                        = *source;
	copy.modem_device           = NULL;
	copy.list_path              = NULL;
	copy.stored_list_path       = NULL;
	copy.tls_client_certificate = NULL;
	copy.tls_client_key         = NULL;
	copy.gl_preset              = NULL;
	copy.gl_parameters          = NULL;
	copy.theme_file             = NULL;
	copy.theme_package          = NULL;
	copy.sort_order             = NULL;
	copy.active_sort_profile    = NULL;
	copy.web_downloads          = NULL;
	copy.sort_profiles          = NULL;
	copy.custom_fonts           = NULL;
	if (!copy_web_downloads(&copy.web_downloads, source->web_downloads)
	    || !copy_web_downloads(&copy.sort_profiles, source->sort_profiles)
	    || !st_settings_fonts_copy(&copy.custom_fonts, source->custom_fonts)
	    || !copy_path(&copy.modem_device, source->modem_device)
	    || !copy_path(&copy.list_path, source->list_path)
	    || !copy_path(&copy.stored_list_path, source->stored_list_path)
	    || !copy_path(&copy.tls_client_certificate, source->tls_client_certificate)
	    || !copy_path(&copy.tls_client_key, source->tls_client_key)
	    || !copy_path(&copy.gl_preset, source->gl_preset)
	    || !copy_path(&copy.gl_parameters, source->gl_parameters)
	    || !copy_path(&copy.theme_file, source->theme_file)
	    || !copy_path(&copy.theme_package, source->theme_package)
	    || !copy_path(&copy.sort_order, source->sort_order)
	    || !copy_path(&copy.active_sort_profile, source->active_sort_profile)) {
		st_settings_dispose(&copy);
		return false;
	}
	st_settings_dispose(result);
	*result = copy;
	return true;
}

size_t
st_settings_sort_profile_count(void)
{
	return name_value_list_count(st_settings.sort_profiles);
}

const struct name_value *
st_settings_sort_profile_at(size_t index)
{
	return index < st_settings_sort_profile_count() ? st_settings.sort_profiles[index] : NULL;
}

size_t
st_settings_active_sort_profile(void)
{
	for (size_t i = 0; i < st_settings_sort_profile_count(); ++i) {
		if (st_settings.active_sort_profile != NULL
		    && names_equal(st_settings.sort_profiles[i]->name, st_settings.active_sort_profile))
			return i;
	}
	return 0;
}

int
st_settings_sort_profile_select(size_t index)
{
	const struct name_value *profile = st_settings_sort_profile_at(index);
	char                    *name;
	char                    *order;

	if (profile == NULL)
		return -1;
	name  = strdup(profile->name);
	order = strdup(profile->value);
	if (name == NULL || order == NULL) {
		free(name);
		free(order);
		return -1;
	}
	free(st_settings.active_sort_profile);
	free(st_settings.sort_order);
	st_settings.active_sort_profile = name;
	st_settings.sort_order          = order;
	return 0;
}

int
st_settings_sort_profile_add(size_t index, const char *name, const char *order)
{
	struct name_value *profile;

	if (!st_unicode_name_valid(name, 19, 38, "=:") || name[0] == ';' || name[0] == '[' || order == NULL
	    || index > st_settings_sort_profile_count())
		return -1;
	for (size_t i = 0; i < st_settings_sort_profile_count(); ++i) {
		if (names_equal(st_settings.sort_profiles[i]->name, name))
			return -1;
	}
	profile = name_value_create(name, order);
	if (profile == NULL)
		return -1;
	if (!name_value_array_insert(&st_settings.sort_profiles, index, profile)) {
		name_value_free_item(profile);
		return -1;
	}
	return 0;
}

int
st_settings_sort_profile_update(size_t index, const char *name, const char *order)
{
	struct name_value *replacement;
	struct name_value *old;
	bool               active;

	if (index >= st_settings_sort_profile_count() || !st_unicode_name_valid(name, 19, 38, "=:")
	    || name[0] == ';' || name[0] == '[' || order == NULL)
		return -1;
	for (size_t i = 0; i < st_settings_sort_profile_count(); ++i) {
		if (i != index && names_equal(st_settings.sort_profiles[i]->name, name))
			return -1;
	}
	old = st_settings.sort_profiles[index];
	active =
	    st_settings.active_sort_profile != NULL && names_equal(old->name, st_settings.active_sort_profile);
	replacement = name_value_create(name, order);
	if (replacement == NULL)
		return -1;
	st_settings.sort_profiles[index] = replacement;
	name_value_free_item(old);
	if (active && st_settings_sort_profile_select(index) < 0)
		return -1;
	return 0;
}

int
st_settings_sort_profile_remove(size_t index)
{
	size_t count = st_settings_sort_profile_count();
	bool   active;

	if (index >= count)
		return -1;
	active = index == st_settings_active_sort_profile();
	if (!name_value_list_remove(st_settings.sort_profiles, index))
		return -1;
	if (count == 1) {
		if (!append_default_sort_profiles(&st_settings.sort_profiles))
			return -1;
		return st_settings_sort_profile_select(0);
	}
	if (active) {
		if (index >= count - 1)
			--index;
		return st_settings_sort_profile_select(index);
	}
	return 0;
}

size_t
st_settings_font_count(void)
{
	return st_settings_font_list_count(st_settings.custom_fonts);
}

const struct st_settings_font *
st_settings_font_at(size_t index)
{
	return index < st_settings_font_count() ? st_settings.custom_fonts[index] : NULL;
}

int
st_settings_gl_parameters(const struct st_settings *settings, char **result)
{
	/* One relative preset path per line, followed by ':' and NAME=value pairs.
	 * The preset path resolver excludes colons. Parameter IDs are case-sensitive. */
	if (!settings || !result)
		return IO_ERROR_INVALID_ARGUMENT;
	const char *path = settings->gl_preset;
	*result          = NULL;
	if (!path || !*path || !settings->gl_parameters)
		return 0;
	size_t length = strlen(path);
	for (const char *line = settings->gl_parameters; *line;) {
		const char *end = line + strcspn(line, "\n");
		if ((size_t)(end - line) > length && line[length] == ':' && !memcmp(line, path, length)) {
			const char *values = line + length + 1;
			*result            = strndup(values, (size_t)(end - values));
			return *result ? 0 : IO_ERROR_OUT_OF_MEMORY;
		}
		line = *end ? end + 1 : end;
	}
	return 0;
}

enum st_settings_scaler
st_settings_scaler(const struct st_settings *settings)
{
	if (settings->opengl_scaling)
		return ST_SCALER_OPENGL;
	if (settings->external_scaling)
		return ST_SCALER_EXTERNAL;
	return settings->blocky_scaling ? ST_SCALER_BLOCKY : ST_SCALER_POINTY;
}

void
st_settings_set_scaler(struct st_settings *settings, enum st_settings_scaler scaler)
{
	settings->opengl_scaling   = scaler == ST_SCALER_OPENGL;
	settings->external_scaling = scaler == ST_SCALER_EXTERNAL;
	settings->blocky_scaling   = scaler == ST_SCALER_BLOCKY || scaler == ST_SCALER_OPENGL;
}
