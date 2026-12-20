/* SyncTERM cryptlib RSA identity import, adapted from Synchronet xptls.
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */

#ifndef ST_SSH_PKCS15_H_
#define ST_SSH_PKCS15_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "st_digest.h"

#ifdef __cplusplus
extern "C" {
#endif

struct st_ssh_bytes {
	const unsigned char *p;
	size_t               n;
};

/* Read the v1.x ssh_key without changing the keyset. */
bool st_ssh_import_pkcs15(const char *path);

/* Provider operations specific to this importer. */
int st_ssh_verify_mac(enum st_digest_algorithm algorithm, const unsigned char *key, struct st_ssh_bytes params,
    struct st_ssh_bytes ciphertext, struct st_ssh_bytes expected);
int st_ssh_write_rsa(FILE *stream, const char *passphrase, struct st_ssh_bytes pub, struct st_ssh_bytes first,
    struct st_ssh_bytes second);

#ifdef __cplusplus
}
#endif
#endif
