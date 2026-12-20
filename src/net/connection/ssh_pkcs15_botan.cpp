/* SyncTERM cryptlib RSA identity import, adapted from Synchronet xptls.
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause */

#include <chrono>
#include <cstdio>
#include <span>
#include <string>

#include <botan/mac.h>
#include <botan/pkcs8.h>
#include <botan/rsa.h>
#include <botan/system_rng.h>
#include <botan/x509_key.h>

#include "ssh_pkcs15.h"
#include "st_crypto.h"

extern "C" int
st_ssh_verify_mac(enum st_digest_algorithm algorithm, const unsigned char *key, struct st_ssh_bytes params,
    struct st_ssh_bytes ciphertext, struct st_ssh_bytes expected)
{
	try {
		auto mac = Botan::MessageAuthenticationCode::create_or_throw(
		    algorithm == ST_DIGEST_SHA1 ? "HMAC(SHA-1)" : "HMAC(SHA-256)");
		mac->set_key(std::span {key, expected.n});
		mac->update(std::span {params.p, params.n});
		mac->update(std::span {ciphertext.p, ciphertext.n});
		return mac->verify_mac(std::span {expected.p, expected.n}) ? ST_CRYPTO_OK : ST_CRYPTO_ERR_VERIFY;
	}
	catch (...) {
		return ST_CRYPTO_ERR;
	}
}

extern "C" int
st_ssh_write_rsa(FILE *stream, const char *passphrase, struct st_ssh_bytes spki, struct st_ssh_bytes first,
    struct st_ssh_bytes second)
{
	try {
		auto pub = Botan::X509::load_key(std::span {spki.p, spki.n});
		auto rsa = dynamic_cast<const Botan::RSA_PublicKey *>(pub.get());
		if (!rsa)
			return ST_CRYPTO_ERR_FORMAT;
		Botan::BigInt         p(std::span {first.p, first.n});
		Botan::BigInt         q(std::span {second.p, second.n});
		Botan::RSA_PrivateKey key(p, q, rsa->get_e());
		auto&                 rng = Botan::system_rng();
		if (!key.check_key(rng, true) || Botan::X509::BER_encode(*rsa) != Botan::X509::BER_encode(key))
			return ST_CRYPTO_ERR_VERIFY;
		auto pem = Botan::PKCS8::PEM_encode_encrypted_pbkdf_msec(key, rng, passphrase,
		    std::chrono::milliseconds(100), nullptr, "AES-256/CBC");
		return fwrite(pem.data(), 1, pem.size(), stream) == pem.size() ? ST_CRYPTO_OK : ST_CRYPTO_ERR;
	}
	catch (...) {
		return ST_CRYPTO_ERR_FORMAT;
	}
}
