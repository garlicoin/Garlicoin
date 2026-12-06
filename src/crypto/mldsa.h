// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
// Experimental ML-DSA-65 implementation; opt-in regtest only.
#ifndef GARLICOIN_CRYPTO_MLDSA_H
#define GARLICOIN_CRYPTO_MLDSA_H

#include <openssl/evp.h>
#include <array>
#include <cstddef>
#include <memory>

namespace mldsa65 {
constexpr std::size_t SEED_SIZE = 32;
constexpr std::size_t PUBLIC_KEY_SIZE = 1952;
constexpr std::size_t SIGNATURE_SIZE = 3309;
using Seed = std::array<unsigned char, SEED_SIZE>;
using PublicKey = std::array<unsigned char, PUBLIC_KEY_SIZE>;
using Signature = std::array<unsigned char, SIGNATURE_SIZE>;
using KeyHash = std::array<unsigned char, 32>;
using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;

// Research interface. Seeds are private material; callers must cleanse them.
// This is not a wallet key storage or transaction signing interface.
Key Generate();
Key FromSeed(const Seed& seed);
bool ExportSeed(const Key& key, Seed& seed);
bool ExportPublic(const Key& key, PublicKey& pub);
bool PublicKeyHash(const PublicKey& pub, KeyHash& hash);
// Pure ML-DSA, empty context, provider-generated signing randomness.
bool Sign(const Key& key, const unsigned char* msg, std::size_t len, Signature& sig);
enum class VerifyResult { VALID, INVALID, INTERNAL_ERROR };

// Owns the calling thread's OpenSSL error queue for this operation.
// INTERNAL_ERROR is not a consensus verdict.
VerifyResult VerifyDetailed(const unsigned char* pub, std::size_t pub_len,
                            const unsigned char* msg, std::size_t len,
                            const unsigned char* sig, std::size_t sig_len);
bool VerificationSelfTest();

bool Verify(const unsigned char* pub, std::size_t pub_len,
            const unsigned char* msg, std::size_t len,
            const unsigned char* sig, std::size_t sig_len);
} // namespace mldsa65
#endif
