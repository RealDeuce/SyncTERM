/* Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */
#include "connection_stream.h"

int
st_connection_detect_ssh_cipher(struct st_connection_stream *stream, const struct st_profile *profile,
    const uint8_t *prefix, size_t size, struct st_connection_detection *result)
{
	(void)stream;
	(void)profile;
	(void)prefix;
	(void)size;
	(void)result;
	return IO_ERROR_NOT_SUPPORTED;
}

char *
st_connection_ssh_public_key(void)
{
	return NULL;
}

int
st_connection_connect_ssh(st_connection_t **result, const struct st_profile *profile,
    const struct st_screen_geometry *current, const struct st_connection_hooks *hooks,
    struct st_connection_error *error)
{
	if (result == NULL || profile == NULL || profile->address[0] == '\0'
	    || (profile->connection_type != ST_CONNECTION_SSH
	        && profile->connection_type != ST_CONNECTION_SSH_NO_AUTH))
		return IO_ERROR_INVALID_ARGUMENT;
	(void)current;
	(void)hooks;
	return st_connection_fail(error, IO_ERROR_NOT_SUPPORTED, ST_CONNECTION_SETUP_NONE,
	    "SSH requires a cryptographic provider");
}

int
st_connection_probe_ssh(const struct st_profile *profile, const struct st_connection_hooks *hooks,
    bool use_saved_login, bool *early_data, struct st_connection_error *error)
{
	(void)profile;
	(void)hooks;
	(void)use_saved_login;
	(void)early_data;
	return st_connection_fail(error, IO_ERROR_NOT_SUPPORTED, ST_CONNECTION_SETUP_NONE,
	    "SSH requires a cryptographic provider");
}
