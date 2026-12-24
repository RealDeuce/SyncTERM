/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "st_profile.h"
#include "string_compat.h"

bool
st_profile_custom_screen_mode(struct st_custom_screen_mode *result, const int64_t values[5])
{
	/* Directory profiles may come from a downloaded list. Bound the raster
	 * to the largest grid and cell height offered in the settings editors. */
	if (result == NULL || values == NULL || values[0] < 1 || values[0] > 255
	    || values[1] < 1 || values[1] > 255 || values[2] < 1 || values[2] > 64
	    || values[3] < 1 || values[3] > INT_MAX || values[4] < 1 || values[4] > INT_MAX)
		return false;
	*result = (struct st_custom_screen_mode) {
	    .columns = (int)values[0], .rows = (int)values[1], .font_height = (int)values[2],
	    .aspect_width = (int)values[3], .aspect_height = (int)values[4],
	};
	return true;
}

int
st_profile_effective_encoding(const struct st_profile *profile)
{
	if (profile->graphics_mode == ST_GRAPHICS_TURBO56K)
		return ST_CODEPAGE_PETSCII_UPPER;
	/* These graphics modes use the selected screen as a canvas. */
	if (profile->graphics_mode != ST_GRAPHICS_SKYPIX_13 && profile->graphics_mode != ST_GRAPHICS_SKYPIX_31
	    && profile->graphics_mode != ST_GRAPHICS_BIG_103) {
		if (profile->screen_mode == ST_SCREEN_MODE_VIC20)
			return profile->encoding == ST_CODEPAGE_PETSCII_LOWER ? ST_CODEPAGE_PETSCII_LOWER : ST_CODEPAGE_PETSCII_UPPER;
		if (profile->screen_mode == ST_SCREEN_MODE_PROTERM_IIC)
			return ST_CODEPAGE_APPLE_IIC;
		if (profile->screen_mode == ST_SCREEN_MODE_PROTERM_IIGS)
			return ST_CODEPAGE_APPLE_IIGS;
	}
	return profile->encoding;
}

int
st_profile_encoding_canonical(int encoding)
{
	switch (encoding) {
		case ST_CODEPAGE_CP1251_B:
			return ST_CODEPAGE_CP1251;
		case ST_CODEPAGE_CP850_B:
			return ST_CODEPAGE_CP850;
		case ST_CODEPAGE_CP865_B:
			return ST_CODEPAGE_CP865;
		case ST_CODEPAGE_PRESTEL_SEPARATED:
			return ST_CODEPAGE_PRESTEL;
		default:
			return encoding;
	}
}

bool
st_profile_encoding_valid(int encoding)
{
	return encoding == ST_PROFILE_ENCODING_UTF8
	       || (encoding >= ST_CODEPAGE_CP437 && encoding < ST_CODEPAGE_COUNT
	           && st_profile_encoding_canonical(encoding) == encoding);
}

const char *
st_profile_encoding_name(int encoding)
{
	if (encoding == ST_PROFILE_ENCODING_UTF8)
		return "UTF-8";
	return st_profile_encoding_valid(encoding) ? st_codepage_name((enum st_codepage)encoding) : NULL;
}

bool
st_profile_encoding_parse(const char *name, int *encoding)
{
	if (name == NULL || encoding == NULL)
		return false;
	if (strcmp(name, "UTF-8") == 0) {
		*encoding = ST_PROFILE_ENCODING_UTF8;
		return true;
	}
	for (int i = 0; i < ST_CODEPAGE_COUNT; ++i) {
		const char *candidate = st_codepage_name((enum st_codepage)i);

		if (candidate != NULL && strcmp(name, candidate) == 0) {
			*encoding = st_profile_encoding_canonical(i);
			return true;
		}
	}
	return false;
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

uint16_t
st_connection_default_port(enum st_connection_type type)
{
	switch (type) {
		case ST_CONNECTION_RLOGIN:
		case ST_CONNECTION_RLOGIN_REVERSED:
			return 513;
		case ST_CONNECTION_TELNET:
			return 23;
		case ST_CONNECTION_SSH:
		case ST_CONNECTION_SSH_NO_AUTH:
			return 22;
		case ST_CONNECTION_MBBS_GHOST:
			return UINT16_MAX;
		case ST_CONNECTION_TELNET_TLS:
			return 992;
		case ST_CONNECTION_MQTT:
			return 8883;
		case ST_CONNECTION_TELNET_WS:
			return 80;
		case ST_CONNECTION_TELNET_WSS:
			return 443;
		case ST_CONNECTION_UNKNOWN:
		case ST_CONNECTION_RAW:
		case ST_CONNECTION_DMODEM:
		case ST_CONNECTION_MODEM:
		case ST_CONNECTION_SERIAL:
		case ST_CONNECTION_SERIAL_3WIRE:
		case ST_CONNECTION_SHELL:
		default:
			return 0;
	}
}

void
st_profile_init(struct st_profile *profile)
{
	if (profile != NULL) {
		memset(profile, 0, sizeof(*profile));
		profile->identifier         = -1;
		profile->connection_type    = ST_CONNECTION_SSH;
		profile->port               = st_connection_default_port(ST_CONNECTION_SSH);
		profile->screen_mode        = ST_SCREEN_MODE_CURRENT;
		profile->encoding           = ST_CODEPAGE_CP437;
		profile->flow_control       = ST_PROFILE_FLOW_RTS_CTS;
		profile->data_bits          = 8;
		profile->stop_bits          = 1;
		profile->parity             = ST_PROFILE_PARITY_NONE;
		profile->transfer_log_level = ST_PROFILE_LOG_INFO;
		profile->protocol_log_level = ST_PROFILE_LOG_ERROR;
		profile->cterm_log_level    = ST_PROFILE_LOG_ERROR;
		profile->music              = ST_PROFILE_MUSIC_BANSI;
		profile->amiga_font_size    = 8;
		(void)strlcpy(profile->amiga_font, "Pearl.font", sizeof(profile->amiga_font));
		profile->tls_trust_web_pki = true;
		profile->tls_psk_version   = ST_TLS_VERSION_1_3;
		profile->append_log        = true;
		profile->auto_detect_multi_punter = true;
		profile->sort_order        = INT32_MAX;
		(void)strlcpy(profile->font, "Codepage 437 English", sizeof(profile->font));
	}
}

void
st_profile_dispose(struct st_profile *profile)
{
	if (profile == NULL)
		return;
	free(profile->password_ref);
	free(profile->system_password_ref);
	free(profile->download_directory);
	free(profile->upload_directory);
	free(profile->log_path);
	free(profile->tls_trusted_certificate);
	free(profile->tls_client_certificate);
	free(profile->tls_client_key);
	memset(profile, 0, sizeof(*profile));
}

bool
st_profile_copy(struct st_profile *result, const struct st_profile *source)
{
	struct st_profile copy;

	if (result == NULL || source == NULL)
		return false;
	if (result == source)
		return true;
	copy                         = *source;
	copy.password_ref            = NULL;
	copy.system_password_ref     = NULL;
	copy.download_directory      = NULL;
	copy.upload_directory        = NULL;
	copy.log_path                = NULL;
	copy.tls_trusted_certificate = NULL;
	copy.tls_client_certificate  = NULL;
	copy.tls_client_key          = NULL;
	if (!copy_path(&copy.password_ref, source->password_ref)
	    || !copy_path(&copy.system_password_ref, source->system_password_ref)
	    || !copy_path(&copy.download_directory, source->download_directory)
	    || !copy_path(&copy.upload_directory, source->upload_directory)
	    || !copy_path(&copy.log_path, source->log_path)
	    || !copy_path(&copy.tls_trusted_certificate, source->tls_trusted_certificate)
	    || !copy_path(&copy.tls_client_certificate, source->tls_client_certificate)
	    || !copy_path(&copy.tls_client_key, source->tls_client_key)) {
		st_profile_dispose(&copy);
		return false;
	}
	st_profile_dispose(result);
	*result = copy;
	return true;
}

const char *
st_profile_ghost_program(const struct st_profile *profile)
{
	return profile->ghost_program[0] != '\0'                      ? profile->ghost_program
	       : profile->connection_type == ST_CONNECTION_MBBS_GHOST ? profile->password
	                                                              : "";
}

bool
st_profile_script_name_valid(const char *name, size_t length)
{
	static const char *const reserved[] = {"syncterm_menu", "syncterm_picker", "picker_bootstrap"};
	if (name == NULL || length == 0 || length > 255)
		return false;
	for (size_t i = 0; i < length; ++i) {
		unsigned char c = (unsigned char)name[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
			return false;
	}
	for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
		if (strlen(reserved[i]) == length && memcmp(reserved[i], name, length) == 0)
			return false;
	}
	return true;
}

bool
st_profile_scripts_append(char *scripts, const char *name, size_t length)
{
	size_t used;
	if (!st_profile_script_name_valid(name, length))
		return false;
	for (const char *next = scripts; *next != '\0';) {
		const char *comma = strchr(next, ',');
		size_t      size  = comma == NULL ? strlen(next) : (size_t)(comma - next);
		if (size == length && memcmp(next, name, length) == 0)
			return true;
		if (comma == NULL)
			break;
		next = comma + 1;
	}
	used = strlen(scripts);
	if (used + (used != 0) + length > ST_PROFILE_WREN_SCRIPTS_MAX)
		return false;
	if (used != 0)
		scripts[used++] = ',';
	memcpy(scripts + used, name, length);
	scripts[used + length] = '\0';
	return true;
}

static bool
script_space(unsigned char c)
{
	return c == ' ' || (c >= '\t' && c <= '\r');
}

bool
st_profile_scripts_parse(char *result, const char *input)
{
	char scripts[ST_PROFILE_WREN_SCRIPTS_MAX + 1] = "";
	if (input == NULL)
		return false;
	for (const char *next = input; *next != '\0';) {
		const char *comma = strchr(next, ',');
		const char *end   = comma == NULL ? next + strlen(next) : comma;
		while (next < end && script_space((unsigned char)*next))
			++next;
		while (end > next && script_space((unsigned char)end[-1]))
			--end;
		if (!st_profile_scripts_append(scripts, next, (size_t)(end - next)))
			return false;
		if (comma == NULL)
			break;
		next = comma + 1;
	}
	strcpy(result, scripts);
	return true;
}
