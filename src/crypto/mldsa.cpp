// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
#include "crypto/mldsa.h"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/opensslv.h>
#include <openssl/params.h>
#include <algorithm>

#if OPENSSL_VERSION_NUMBER < 0x30500000L
#error "ML-DSA research requires OpenSSL 3.5 or later"
#endif

namespace mldsa65 {
namespace {
constexpr char ALGORITHM[] = "ML-DSA-65";
constexpr char PROPERTIES[] = "provider=default";
using PkeyCtx = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
using MdCtx = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

Key EmptyKey() { return Key(nullptr, EVP_PKEY_free); }

Key GenerateInternal(const Seed* seed)
{
    PkeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, ALGORITHM, PROPERTIES), EVP_PKEY_CTX_free);
    if (!ctx || EVP_PKEY_keygen_init(ctx.get()) != 1) return EmptyKey();
    if (seed) {
        Seed copy = *seed;
        OSSL_PARAM params[] = {
            OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_ML_DSA_SEED, copy.data(), copy.size()),
            OSSL_PARAM_construct_end()
        };
        const int ok = EVP_PKEY_CTX_set_params(ctx.get(), params);
        OPENSSL_cleanse(copy.data(), copy.size());
        if (ok != 1) return EmptyKey();
    }
    EVP_PKEY* raw = nullptr;
    const int ok = EVP_PKEY_keygen(ctx.get(), &raw);
    Key key(raw, EVP_PKEY_free);
    return ok == 1 ? std::move(key) : EmptyKey();
}

Key ImportPublic(const unsigned char* pub, std::size_t len)
{
    if (!pub || len != PUBLIC_KEY_SIZE) return EmptyKey();
    PublicKey copy;
    std::copy_n(pub, len, copy.begin());
    PkeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, ALGORITHM, PROPERTIES), EVP_PKEY_CTX_free);
    if (!ctx || EVP_PKEY_fromdata_init(ctx.get()) != 1) return EmptyKey();
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, copy.data(), copy.size()),
        OSSL_PARAM_construct_end()
    };
    EVP_PKEY* raw = nullptr;
    const int ok = EVP_PKEY_fromdata(ctx.get(), &raw, EVP_PKEY_PUBLIC_KEY, params);
    Key key(raw, EVP_PKEY_free);
    return ok == 1 ? std::move(key) : EmptyKey();
}

bool IsExpectedKey(const Key& key)
{
    return key && EVP_PKEY_is_a(key.get(), ALGORITHM) == 1;
}
} // namespace

Key Generate() { return GenerateInternal(nullptr); }
Key FromSeed(const Seed& seed) { return GenerateInternal(&seed); }

bool ExportSeed(const Key& key, Seed& seed)
{
    OPENSSL_cleanse(seed.data(), seed.size());
    std::size_t len = 0;
    if (IsExpectedKey(key) &&
        EVP_PKEY_get_octet_string_param(key.get(), OSSL_PKEY_PARAM_ML_DSA_SEED,
                                       seed.data(), seed.size(), &len) == 1 &&
        len == seed.size()) return true;
    OPENSSL_cleanse(seed.data(), seed.size());
    return false;
}

bool ExportPublic(const Key& key, PublicKey& pub)
{
    pub.fill(0);
    std::size_t len = 0;
    if (IsExpectedKey(key) &&
        EVP_PKEY_get_octet_string_param(key.get(), OSSL_PKEY_PARAM_PUB_KEY,
                                       pub.data(), pub.size(), &len) == 1 &&
        len == pub.size()) return true;
    pub.fill(0);
    return false;
}

bool PublicKeyHash(const PublicKey& pub, KeyHash& hash)
{
    hash.fill(0);
    std::size_t len = 0;
    if (EVP_Q_digest(nullptr, "SHA256", PROPERTIES, pub.data(), pub.size(), hash.data(), &len) == 1 &&
        len == hash.size()) return true;
    hash.fill(0);
    return false;
}

bool Sign(const Key& key, const unsigned char* msg, std::size_t len, Signature& sig)
{
    sig.fill(0);
    if (!IsExpectedKey(key) || !msg) return false;
    MdCtx ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestSignInit_ex(ctx.get(), nullptr, nullptr, nullptr,
                                      PROPERTIES, key.get(), nullptr) != 1) return false;
    std::size_t outlen = sig.size();
    if (EVP_DigestSign(ctx.get(), sig.data(), &outlen, msg, len) == 1 &&
        outlen == sig.size()) return true;
    sig.fill(0);
    return false;
}

bool Verify(const unsigned char* pub, std::size_t pub_len,
            const unsigned char* msg, std::size_t len,
            const unsigned char* sig, std::size_t sig_len)
{
    if (!pub || pub_len != PUBLIC_KEY_SIZE || !msg || !sig || sig_len != SIGNATURE_SIZE) return false;
    Key key = ImportPublic(pub, pub_len);
    if (!key) return false;
    MdCtx ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestVerifyInit_ex(ctx.get(), nullptr, nullptr, nullptr,
                                        PROPERTIES, key.get(), nullptr) != 1) return false;
    return EVP_DigestVerify(ctx.get(), sig, sig_len, msg, len) == 1;
}
} // namespace mldsa65
