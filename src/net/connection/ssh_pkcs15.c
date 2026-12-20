/* SyncTERM cryptlib RSA identity import, adapted from Synchronet xptls.
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <deucessh-algorithms.h>

#include "filesystem.h"
#include "ssh_pkcs15.h"
#include "st_cipher.h"
#include "st_crypto.h"
#include "st_kdf.h"

struct element {
	unsigned            tag;
	struct st_ssh_bytes body, encoded;
};

static bool
next(struct st_ssh_bytes *in, struct element *out)
{
	if (in->n < 2)
		return false;
	const unsigned char *p      = in->p;
	size_t               header = 2, n = p[1];
	if ((p[0] & 31) == 31)
		return false;
	if (n >= 128) {
		size_t octets = n & 127;
		if (!octets || octets > sizeof(size_t) || octets > in->n - header || !p[2])
			return false;
		n = 0;
		while (octets--)
			n = n * 256 + p[header++];
		if (n < 128)
			return false;
	}
	if (n > in->n - header)
		return false;
	out->tag     = p[0];
	out->body    = (struct st_ssh_bytes) {p + header, n};
	out->encoded = (struct st_ssh_bytes) {p, header + n};
	in->p += header + n;
	in->n -= header + n;
	return true;
}

static bool
take(struct st_ssh_bytes *in, unsigned tag, struct st_ssh_bytes *body)
{
	struct element e;
	if (!next(in, &e) || e.tag != tag)
		return false;
	*body = e.body;
	return true;
}

static bool
same(struct st_ssh_bytes a, struct st_ssh_bytes b)
{
	return a.n == b.n && memcmp(a.p, b.p, a.n) == 0;
}

static bool
oid(struct st_ssh_bytes *in, const char *bytes, size_t len)
{
	struct st_ssh_bytes value;
	return take(in, 6, &value) && same(value, (struct st_ssh_bytes) {(const unsigned char *)bytes, len});
}

#define OID(input, bytes) oid(input, bytes, sizeof(bytes) - 1)
#define PKCS              "\x2a\x86\x48\x86\xf7\x0d\x01"
#define PBKDF2            PKCS "\x05\x0c"
#define HMAC_SHA256       "\x2a\x86\x48\x86\xf7\x0d\x02\x09"

static bool
uint_value(struct st_ssh_bytes *in, uint32_t *number)
{
	struct st_ssh_bytes v;
	if (!take(in, 2, &v) || !v.n || v.n > 4 || (v.p[0] & 128))
		return false;
	uint32_t n = 0;
	for (size_t i = 0; i < v.n; i++)
		n = n * 256 + v.p[i];
	*number = n;
	return true;
}

static bool
integer_is(struct st_ssh_bytes *in, uint32_t expected)
{
	uint32_t n;
	return uint_value(in, &n) && n == expected;
}

static bool
read_hmac(struct st_ssh_bytes *in, enum st_digest_algorithm *digest)
{
	struct st_ssh_bytes alg, id, null;
	if (!take(in, 0x30, &alg) || !take(&alg, 6, &id) || (alg.n && (!take(&alg, 5, &null) || null.n || alg.n)))
		return false;
	static const unsigned char sha256[] = HMAC_SHA256;
	static const unsigned char sha1[]   = "\x2b\x06\x01\x05\x05\x08\x01\x02";
	if (same(id, (struct st_ssh_bytes) {sha256, sizeof(sha256) - 1}))
		*digest = ST_DIGEST_SHA256;
	else if (same(id, (struct st_ssh_bytes) {sha1, sizeof(sha1) - 1}))
		*digest = ST_DIGEST_SHA1;
	else
		return false;
	return true;
}

struct kdf {
	struct st_ssh_bytes      salt;
	uint32_t                 iterations;
	enum st_digest_algorithm digest;
};

static bool
read_kdf(struct st_ssh_bytes *in, struct kdf *kdf)
{
	struct st_ssh_bytes alg, params;
	kdf->digest = ST_DIGEST_SHA1; /* PBKDF2's default PRF. */
	return take(in, 0xa0, &alg) && OID(&alg, PBKDF2) && take(&alg, 0x30, &params) && !alg.n
	       && take(&params, 4, &kdf->salt) && uint_value(&params, &kdf->iterations)
	       && (!params.n || read_hmac(&params, &kdf->digest)) && !params.n;
}

struct cbc {
	enum st_cipher_algorithm algorithm;
	struct st_ssh_bytes      iv;
	size_t                   key_len;
};

static bool
read_cbc(struct st_ssh_bytes *in, struct cbc *cipher)
{
	struct st_ssh_bytes alg, id;
	if (!take(in, 0x30, &alg) || !take(&alg, 6, &id) || !take(&alg, 4, &cipher->iv) || alg.n)
		return false;
	static const unsigned char des3[] = "\x2a\x86\x48\x86\xf7\x0d\x03\x07";
	if (same(id, (struct st_ssh_bytes) {des3, sizeof(des3) - 1})) {
		cipher->algorithm = ST_CIPHER_3DES;
		cipher->key_len   = 24;
		return cipher->iv.n == 8;
	}
	if (id.n != 9 || memcmp(id.p, "\x60\x86\x48\x01\x65\x03\x04\x01", 8) != 0 || cipher->iv.n != 16)
		return false;
	cipher->algorithm = ST_CIPHER_AES;
	switch (id.p[8]) {
		case 2:
			cipher->key_len = 16;
			return true;
		case 22:
			cipher->key_len = 24;
			return true;
		case 42:
			cipher->key_len = 32;
			return true;
		default:
			return false;
	}
}

static int
cbc_decrypt(const struct cbc *params, const unsigned char *key, const unsigned char *iv, struct st_ssh_bytes input,
    unsigned char *out)
{
	return st_cipher_crypt(params->algorithm, ST_CIPHER_DECRYPT, key, params->key_len, iv, params->iv.n, 0,
	    input.p, input.n, out, input.n);
}

/* RFC 3211 password recipient key wrap, two CBC passes. */
static int
unwrap(struct st_ssh_bytes recipient, struct st_ssh_bytes password, unsigned char secret[64], size_t *secret_len)
{
	struct kdf          kdf;
	struct cbc          cipher;
	struct st_ssh_bytes alg, wrapped;
	if (!integer_is(&recipient, 0) || !read_kdf(&recipient, &kdf) || !kdf.salt.n || !kdf.iterations
	    || kdf.iterations > 10000000 || !take(&recipient, 0x30, &alg) || !OID(&alg, PKCS "\x09\x10\x03\x09")
	    || !read_cbc(&alg, &cipher) || alg.n || !take(&recipient, 4, &wrapped) || recipient.n
	    || wrapped.n < 2 * cipher.iv.n || wrapped.n > 80 || wrapped.n % cipher.iv.n)
		return ST_CRYPTO_ERR_FORMAT;
	unsigned char key[32], last[32], inner[96], plain[96];
	int    st = st_kdf_pbkdf2(kdf.digest, password.p, password.n, kdf.salt.p, kdf.salt.n, kdf.iterations, key,
	    cipher.key_len);
	size_t block = cipher.iv.n, prefix = wrapped.n - block;
	if (st == ST_CRYPTO_OK)
		st = cbc_decrypt(&cipher, key, wrapped.p + prefix - block,
		    (struct st_ssh_bytes) {wrapped.p + prefix, block}, last);
	if (st == ST_CRYPTO_OK)
		st = cbc_decrypt(&cipher, key, last, (struct st_ssh_bytes) {wrapped.p, prefix}, inner);
	if (st == ST_CRYPTO_OK) {
		memcpy(inner + prefix, last, block);
		st = cbc_decrypt(&cipher, key, cipher.iv.p, (struct st_ssh_bytes) {inner, wrapped.n}, plain);
	}
	if (st == ST_CRYPTO_OK) {
		if (plain[0] < 8 || plain[0] > 64 || plain[0] > wrapped.n - 4
		    || ((plain[1] ^ plain[4]) & (plain[2] ^ plain[5]) & (plain[3] ^ plain[6])) != 255)
			st = ST_CRYPTO_ERR_VERIFY;
		else {
			*secret_len = plain[0];
			memcpy(secret, plain + 4, *secret_len);
		}
	}
	st_crypto_clear(key, sizeof(key));
	st_crypto_clear(last, sizeof(last));
	st_crypto_clear(inner, sizeof(inner));
	st_crypto_clear(plain, sizeof(plain));
	return st;
}

struct output {
	FILE       *stream;
	const char *passphrase;
};

static int
restore_components(struct st_ssh_bytes data, bool legacy, struct st_ssh_bytes pub, struct output *key)
{
	struct st_ssh_bytes first, second = {0};
	/* cryptlib 3.4.5 stored bare RSA components. Later versions also bind
	 * the encrypted object to the public SubjectPublicKeyInfo. */
	if (!legacy) {
		struct st_ssh_bytes wrapper, binding, hash;
		unsigned char       actual[32];
		size_t              len = sizeof(actual);
		if (!take(&data, 0x30, &wrapper) || data.n || !take(&wrapper, 0x30, &binding)
		    || !take(&binding, 4, &hash) || binding.n || hash.n != len)
			return ST_CRYPTO_ERR_FORMAT;
		int st = st_digest(ST_DIGEST_SHA256, pub.p, pub.n, actual, len);
		if (st != ST_CRYPTO_OK)
			return st;
		if (!same(hash, (struct st_ssh_bytes) {actual, len}))
			return ST_CRYPTO_ERR_VERIFY;
		data = wrapper;
	}
	struct st_ssh_bytes rsa;
	if (!take(&data, 0x30, &rsa) || data.n || !take(&rsa, 0x83, &first) || !take(&rsa, 0x84, &second)
	    || !second.n)
		return ST_CRYPTO_ERR_FORMAT;
	if (rsa.n) {
		/* The providers recompute the optional CRT acceleration values. */
		struct st_ssh_bytes value;
		for (unsigned tag = 0x85; tag <= 0x87; tag++)
			if (!take(&rsa, tag, &value) || !value.n)
				return ST_CRYPTO_ERR_FORMAT;
		if (rsa.n)
			return ST_CRYPTO_ERR_FORMAT;
	}
	if (!first.n || first.n > 1024 || second.n > 1024)
		return ST_CRYPTO_ERR_FORMAT;
	return st_ssh_write_rsa(key->stream, key->passphrase, pub, first, second);
}

static int
decrypt_identity(struct st_ssh_bytes envelope, struct st_ssh_bytes password, struct st_ssh_bytes pub,
    struct output *key)
{
	struct st_ssh_bytes      set, recipient, content, params, ciphertext, mac;
	struct element           auth;
	struct cbc               cipher;
	struct kdf               kdf = {.digest = ST_DIGEST_SHA1};
	enum st_digest_algorithm mac_algorithm;
	if (!integer_is(&envelope, 2) || !take(&envelope, 0x31, &set) || !take(&set, 0xa3, &recipient) || set.n
	    || !take(&envelope, 0x30, &content) || !take(&envelope, 4, &mac) || envelope.n
	    || !OID(&content, PKCS "\x07\x01") || !next(&content, &auth) || auth.tag != 0x30
	    || !take(&content, 0x80, &ciphertext) || content.n || !ciphertext.n || ciphertext.n > 16384
	    || !OID(&auth.body, PKCS "\x09\x10\x03\x0f") || !take(&auth.body, 0x30, &params) || auth.body.n
	    || !params.n)
		return ST_CRYPTO_ERR_UNSUPPORTED;
	bool default_prf = params.p[0] != 0xa0;
	if (!default_prf && (!read_kdf(&params, &kdf) || kdf.salt.n || kdf.iterations != 1))
		return ST_CRYPTO_ERR_UNSUPPORTED;
	if (!read_cbc(&params, &cipher) || ciphertext.n % cipher.iv.n || !read_hmac(&params, &mac_algorithm)
	    || params.n || mac.n != (mac_algorithm == ST_DIGEST_SHA1 ? 20u : 32u))
		return ST_CRYPTO_ERR_UNSUPPORTED;

	unsigned char  secret[64], mac_key[32], enc_key[32];
	size_t         secret_len = 0;
	unsigned char *clear      = NULL;
	int            st         = unwrap(recipient, password, secret, &secret_len);
	if (st == ST_CRYPTO_OK)
		st = st_kdf_pbkdf2(kdf.digest, secret, secret_len, "authentication", 14, 1, mac_key, mac.n);
	if (st == ST_CRYPTO_OK)
		st = st_ssh_verify_mac(mac_algorithm, mac_key, auth.encoded, ciphertext, mac);
	if (st == ST_CRYPTO_OK)
		st = st_kdf_pbkdf2(kdf.digest, secret, secret_len, "encryption", 10, 1, enc_key, cipher.key_len);
	if (st == ST_CRYPTO_OK) {
		clear = malloc(ciphertext.n + 16);
		st    = clear ? cbc_decrypt(&cipher, enc_key, cipher.iv.p, ciphertext, clear) : ST_CRYPTO_ERR;
	}
	if (st == ST_CRYPTO_OK) {
		size_t pad = clear[ciphertext.n - 1];
		if (!pad || pad > cipher.iv.n)
			st = ST_CRYPTO_ERR_FORMAT;
		for (size_t i = 0; st == ST_CRYPTO_OK && i < pad; i++)
			if (clear[ciphertext.n - 1 - i] != pad)
				st = ST_CRYPTO_ERR_FORMAT;
		if (st == ST_CRYPTO_OK)
			st = restore_components((struct st_ssh_bytes) {clear, ciphertext.n - pad}, default_prf,
			    pub, key);
	}
	if (clear) {
		st_crypto_clear(clear, ciphertext.n + 16);
		free(clear);
	}
	st_crypto_clear(secret, sizeof(secret));
	st_crypto_clear(mac_key, sizeof(mac_key));
	st_crypto_clear(enc_key, sizeof(enc_key));
	return st;
}

struct stored_object {
	struct st_ssh_bytes label, id;
	struct element      value;
};

static bool
object_fields(struct st_ssh_bytes record, struct stored_object *out)
{
	struct st_ssh_bytes common, attributes, type, sequence;
	if (!take(&record, 0x30, &common) || !take(&record, 0x30, &attributes) || !take(&attributes, 4, &out->id)
	    || !out->id.n)
		return false;
	out->label = (struct st_ssh_bytes) {0};
	if (common.n && common.p[0] == 12 && !take(&common, 12, &out->label))
		return false;
	if (record.n && record.p[0] == 0xa0 && !take(&record, 0xa0, &type))
		return false;
	if (!take(&record, 0xa1, &type) || record.n || !take(&type, 0x30, &sequence) || type.n)
		return false;
	if (sequence.n && sequence.p[0] == 0xa0) {
		struct st_ssh_bytes direct;
		if (!take(&sequence, 0xa0, &direct))
			return false;
		return next(&direct, &out->value) && !direct.n;
	}
	return next(&sequence, &out->value);
}

static bool
container(struct st_ssh_bytes file, struct st_ssh_bytes *groups)
{
	struct st_ssh_bytes seq, wrapper, objects;
	return take(&file, 0x30, &seq) && !file.n && OID(&seq, PKCS "\x0f\x03\x01") && take(&seq, 0xa0, &wrapper)
	       && !seq.n && take(&wrapper, 0x30, &objects) && !wrapper.n && integer_is(&objects, 0)
	       && take(&objects, 0x30, groups) && !objects.n;
}

/* Private and public objects can appear in either order. Select by label
 * first, then require a unique public object with the same identifier. */
static bool
find_object(struct st_ssh_bytes groups, unsigned kind, struct st_ssh_bytes match, struct stored_object *result)
{
	bool found = false;
	while (groups.n) {
		struct element      group;
		struct st_ssh_bytes records;
		if (!next(&groups, &group))
			return false;
		if (group.tag != kind)
			continue;
		if (!take(&group.body, 0xa0, &records) || group.body.n)
			return false;
		while (records.n) {
			struct stored_object object;
			struct element       record;
			if (!next(&records, &record) || !object_fields(record.body, &object))
				return false;
			if (!same(kind == 0xa0 ? object.label : object.id, match))
				continue;
			if (found)
				return false;
			*result = object;
			found   = true;
		}
	}
	return found;
}

static bool
convert(unsigned char *data, size_t size, struct output *output)
{
	static const unsigned char label[]    = "ssh_key";
	static const unsigned char password[] = "TODO:ThisIsDumb"; /* v1.x file format */
	struct stored_object       priv, pub;
	struct st_ssh_bytes        groups;
	if (!container((struct st_ssh_bytes) {data, size}, &groups)
	    || !find_object(groups, 0xa0, (struct st_ssh_bytes) {label, sizeof(label) - 1}, &priv)
	    || priv.value.tag != 0xa4 || !find_object(groups, 0xa1, priv.id, &pub)
	    || (pub.value.tag != 0xa1 && pub.value.tag != 0x30))
		return false;
	/* Undo ObjectValue.direct's implicit [1] tag on the SPKI in our copy. */
	data[pub.value.encoded.p - data] = 0x30;
	return decrypt_identity(priv.value.body, (struct st_ssh_bytes) {password, sizeof(password) - 1},
		   pub.value.encoded, output)
	       == ST_CRYPTO_OK;
}

static int
read_password(char *buffer, int size, int writing, void *context)
{
	if (writing || size < 64)
		return -1;
	memcpy(buffer, context, 64);
	return 64;
}

bool
st_ssh_import_pkcs15(const char *path)
{
	FILE *input;
	if (fs_open(&input, path, "rb") != 0)
		return false;
	int64_t        size = fs_stream_size(input);
	unsigned char *data = size > 0 && size <= 65536 ? malloc((size_t)size) : NULL;
	bool           ok   = data && fread(data, 1, (size_t)size, input) == (size_t)size && data[0] == 0x30;
	fclose(input);

	/* DeuceSSH imports PEM by filename. Only an encrypted PKCS #8 with
	 * a fresh, memory-only password ever crosses that boundary. */
	unsigned char random[32];
	char          passphrase[65];
	char         *temporary;
	FILE         *stream;
	ok = ok && st_crypto_random(random, sizeof(random)) == ST_CRYPTO_OK
	     && fs_create_key_temp(&temporary, &stream, path) == 0;
	if (ok) {
		static const char hex[] = "0123456789abcdef";
		for (size_t i = 0; i < sizeof(random); ++i) {
			passphrase[2 * i]     = hex[random[i] >> 4];
			passphrase[2 * i + 1] = hex[random[i] & 15];
		}
		passphrase[64]       = '\0';
		struct output output = {stream, passphrase};
		ok                   = convert(data, (size_t)size, &output);
		if (fclose(stream) != 0)
			ok = false;
		if (ok)
			ok = dssh_rsa_sha2_256_load_key_file(temporary, read_password, passphrase) == 0;
		(void)fs_remove_file(temporary);
		free(temporary);
	}
	st_crypto_clear(passphrase, sizeof(passphrase));
	st_crypto_clear(random, sizeof(random));
	if (data) {
		st_crypto_clear(data, (size_t)size);
		free(data);
	}
	return ok;
}
