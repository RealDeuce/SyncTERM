/* Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause */
#include <botan/build.h>

/* Match the required components in libre's find_package(Botan) call. */
#if !defined(BOTAN_HAS_TLS_12) || !defined(BOTAN_HAS_TLS_13) || !defined(BOTAN_HAS_ECDSA) \
    || !defined(BOTAN_HAS_RSA) || !defined(BOTAN_HAS_AUTO_SEEDING_RNG) || !defined(BOTAN_HAS_SYSTEM_RNG) \
    || !defined(BOTAN_HAS_FFI) || !defined(BOTAN_HAS_MD5) || !defined(BOTAN_HAS_SHA1) \
    || !defined(BOTAN_HAS_SHA2_32) || !defined(BOTAN_HAS_HMAC) || !defined(BOTAN_HAS_AES) \
    || !defined(BOTAN_HAS_CTR_BE) || !defined(BOTAN_HAS_AEAD_GCM)
#error The selected Botan build lacks required libre modules
#endif

_Static_assert(BOTAN_VERSION_MAJOR == 3 && BOTAN_VERSION_MINOR >= 13, "libre requires Botan 3.13 or later");
