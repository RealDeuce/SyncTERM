/* SyncTERM cryptlib RSA identity import, adapted from Synchronet xptls.
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */

#include <string.h>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#include <openssl/pem.h>

#include "ssh_pkcs15.h"
#include "st_crypto.h"

int
st_ssh_verify_mac(enum st_digest_algorithm algorithm, const unsigned char *key, struct st_ssh_bytes params,
    struct st_ssh_bytes ciphertext, struct st_ssh_bytes expected)
{
	unsigned char result[32];
	size_t        length = 0;
	char          sha1[] = "SHA1", sha256[] = "SHA256";
	char         *name     = algorithm == ST_DIGEST_SHA1 ? sha1 : sha256;
	OSSL_PARAM    config[] = {OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, name, 0),
	    OSSL_PARAM_construct_end()};
	EVP_MAC      *mac      = EVP_MAC_fetch(NULL, "HMAC", NULL);
	EVP_MAC_CTX  *ctx      = mac ? EVP_MAC_CTX_new(mac) : NULL;
	bool ok = ctx && EVP_MAC_init(ctx, key, expected.n, config) && EVP_MAC_update(ctx, params.p, params.n)
	          && EVP_MAC_update(ctx, ciphertext.p, ciphertext.n)
	          && EVP_MAC_final(ctx, result, &length, sizeof(result)) && length == expected.n
	          && CRYPTO_memcmp(result, expected.p, length) == 0;
	EVP_MAC_CTX_free(ctx);
	EVP_MAC_free(mac);
	st_crypto_clear(result, sizeof(result));
	return ok ? ST_CRYPTO_OK : ST_CRYPTO_ERR_VERIFY;
}

/* Reconstruct the standard RSA private exponent and CRT parameters from
 * the two stored primes. All intermediate private values use a secure BN_CTX. */
static int
recover_rsa_params(OSSL_PARAM_BLD *bld, EVP_PKEY *pub, BN_CTX *ctx, BIGNUM *p, BIGNUM *q, BIGNUM **modulus,
    BIGNUM **exponent)
{
	BIGNUM *pm = BN_CTX_get(ctx), *qm = BN_CTX_get(ctx), *phi = BN_CTX_get(ctx);
	BIGNUM *d = BN_CTX_get(ctx), *dp = BN_CTX_get(ctx), *dq = BN_CTX_get(ctx);
	BIGNUM *iq = BN_CTX_get(ctx), *n = BN_CTX_get(ctx);
	if (!n || !q || BN_cmp(p, BN_value_one()) <= 0 || BN_cmp(q, BN_value_one()) <= 0
	    || !EVP_PKEY_get_bn_param(pub, OSSL_PKEY_PARAM_RSA_N, modulus)
	    || !EVP_PKEY_get_bn_param(pub, OSSL_PKEY_PARAM_RSA_E, exponent) || !BN_mul(n, p, q, ctx)
	    || BN_cmp(n, *modulus) != 0 || !BN_sub(pm, p, BN_value_one()) || !BN_sub(qm, q, BN_value_one())
	    || !BN_mul(phi, pm, qm, ctx) || !BN_mod_inverse(d, *exponent, phi, ctx) || !BN_mod(dp, d, pm, ctx)
	    || !BN_mod(dq, d, qm, ctx) || !BN_mod_inverse(iq, q, p, ctx))
		return 0;
	return OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, *modulus)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, *exponent)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_D, d)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_FACTOR1, p)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_FACTOR2, q)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_EXPONENT1, dp)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_EXPONENT2, dq)
	       && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_COEFFICIENT1, iq);
}

int
st_ssh_write_rsa(FILE *stream, const char *passphrase, struct st_ssh_bytes spki, struct st_ssh_bytes first,
    struct st_ssh_bytes second)
{
	BN_CTX *ctx = BN_CTX_secure_new();
	if (!ctx)
		return ST_CRYPTO_ERR;
	BN_CTX_start(ctx);
	BIGNUM              *a = BN_CTX_get(ctx), *b = BN_CTX_get(ctx), *n = NULL, *e = NULL;
	OSSL_PARAM_BLD      *bld    = OSSL_PARAM_BLD_new();
	OSSL_PARAM          *params = NULL;
	EVP_PKEY_CTX        *from = NULL, *check = NULL;
	EVP_PKEY            *native = NULL;
	const unsigned char *cursor = spki.p;
	EVP_PKEY            *pub    = d2i_PUBKEY(NULL, &cursor, (long)spki.n);
	BIO                 *pem    = BIO_new(BIO_s_mem());
	char                *buffer;
	long                 length;
	int                  status = ST_CRYPTO_ERR_FORMAT;
	if (!b || !bld || !pub || cursor != spki.p + spki.n || !EVP_PKEY_is_a(pub, "RSA")
	    || !BN_bin2bn(first.p, (int)first.n, a) || !BN_bin2bn(second.p, (int)second.n, b)
	    || !recover_rsa_params(bld, pub, ctx, a, b, &n, &e))
		goto done;
	params = OSSL_PARAM_BLD_to_param(bld);
	from   = EVP_PKEY_CTX_new_from_name(NULL, EVP_PKEY_get0_type_name(pub), NULL);
	if (!params || !from || EVP_PKEY_fromdata_init(from) != 1
	    || EVP_PKEY_fromdata(from, &native, EVP_PKEY_KEYPAIR, params) != 1)
		goto done;
	check = EVP_PKEY_CTX_new_from_pkey(NULL, native, NULL);
	if (!check || EVP_PKEY_pairwise_check(check) != 1 || EVP_PKEY_eq(native, pub) != 1) {
		status = ST_CRYPTO_ERR_VERIFY;
		goto done;
	}
	status = ST_CRYPTO_ERR;
	if (pem
	    && PEM_write_bio_PKCS8PrivateKey(pem, native, EVP_aes_256_cbc(), passphrase, (int)strlen(passphrase),
		   NULL, NULL)
		   == 1) {
		length = BIO_get_mem_data(pem, &buffer);
		if (length > 0 && fwrite(buffer, 1, (size_t)length, stream) == (size_t)length)
			status = ST_CRYPTO_OK;
	}
done:
	BIO_free(pem);
	EVP_PKEY_free(pub);
	EVP_PKEY_free(native);
	EVP_PKEY_CTX_free(check);
	EVP_PKEY_CTX_free(from);
	OSSL_PARAM_free(params);
	OSSL_PARAM_BLD_free(bld);
	BN_free(n);
	BN_free(e);
	BN_CTX_end(ctx);
	BN_CTX_free(ctx);
	return status;
}
