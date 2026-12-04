// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
#include "crypto/mldsa.h"
#include "crypto/mldsa_kat.h"
#include <openssl/err.h>
#include <openssl/evperr.h>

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

struct ScopedSeedCopy {
    Seed value;
    explicit ScopedSeedCopy(const Seed& seed) : value(seed) {}
    ~ScopedSeedCopy() { OPENSSL_cleanse(value.data(), value.size()); }
    ScopedSeedCopy(const ScopedSeedCopy&) = delete;
    ScopedSeedCopy& operator=(const ScopedSeedCopy&) = delete;
};

Key GenerateInternal(const Seed* seed)
{
    PkeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, ALGORITHM, PROPERTIES), EVP_PKEY_CTX_free);
    if (!ctx || EVP_PKEY_keygen_init(ctx.get()) != 1) return EmptyKey();
    if (seed) {
        ScopedSeedCopy copy(*seed);
        OSSL_PARAM params[] = {
            OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_ML_DSA_SEED, copy.value.data(), copy.value.size()),
            OSSL_PARAM_construct_end()
        };
        const int ok = EVP_PKEY_CTX_set_params(ctx.get(), params);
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

VerifyResult VerifyDetailed(const unsigned char* pub, std::size_t pub_len,
                            const unsigned char* msg, std::size_t len,
                            const unsigned char* sig, std::size_t sig_len)
{
    ERR_clear_error();
    if (!pub || pub_len != PUBLIC_KEY_SIZE || !msg || !sig || sig_len != SIGNATURE_SIZE)
        return VerifyResult::INVALID;

    // FIPS 204 pkDecode accepts all bit strings of the exact ML-DSA-65
    // public key length (rho + six 10-bit packed polynomial vectors).
    // For the pinned provider an import/init failure is a local error.
    Key key = ImportPublic(pub, pub_len);
    if (!key) {
        ERR_clear_error();
        return VerifyResult::INTERNAL_ERROR;
    }
    MdCtx ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx || EVP_DigestVerifyInit_ex(ctx.get(), nullptr, nullptr, nullptr,
                                        PROPERTIES, key.get(), nullptr) != 1) {
        ERR_clear_error();
        return VerifyResult::INTERNAL_ERROR;
    }
    ERR_clear_error();
    const int result = EVP_DigestVerify(ctx.get(), sig, sig_len, msg, len);
    // In OpenSSL 3.5.9 the ML-DSA provider returns 0 for both an invalid
    // signature and some internal errors. EVP_DigestVerify supplies the
    // generic PROVIDER_SIGNATURE_FAILURE if the provider recorded no
    // error. A specific error (e.g. allocation or SHAKE failure) is not
    // a consensus verdict. Silent backend failures remain a review concern.
    bool generic = false, specific = false;
    for (unsigned long err; (err = ERR_get_error()) != 0;) {
        if (ERR_GET_LIB(err) == ERR_LIB_EVP &&
            ERR_GET_REASON(err) == EVP_R_PROVIDER_SIGNATURE_FAILURE)
            generic = true;
        else
            specific = true;
    }
    if (specific) return VerifyResult::INTERNAL_ERROR;
    if (result == 1) return VerifyResult::VALID;
    if (result == 0 && generic) return VerifyResult::INVALID;
    return VerifyResult::INTERNAL_ERROR;
}

bool Verify(const unsigned char* pub, std::size_t pub_len,
            const unsigned char* msg, std::size_t len,
            const unsigned char* sig, std::size_t sig_len)
{
    return VerifyDetailed(pub, pub_len, msg, len, sig, sig_len) == VerifyResult::VALID;
}

bool VerificationSelfTest()
{
    using namespace startup_kat;
    if (VerifyDetailed(PUBLIC_KEY, sizeof(PUBLIC_KEY), MESSAGE, sizeof(MESSAGE),
                       SIGNATURE, sizeof(SIGNATURE)) != VerifyResult::VALID)
        return false;
    auto msg = std::array<unsigned char, sizeof(MESSAGE)>{};
    std::copy_n(MESSAGE, msg.size(), msg.begin());
    msg[0] ^= 1;
    if (VerifyDetailed(PUBLIC_KEY, sizeof(PUBLIC_KEY), msg.data(), msg.size(),
                       SIGNATURE, sizeof(SIGNATURE)) != VerifyResult::INVALID)
        return false;
    Signature sig{};
    std::copy_n(SIGNATURE, sig.size(), sig.begin());
    sig[0] ^= 1;
    return VerifyDetailed(PUBLIC_KEY, sizeof(PUBLIC_KEY), MESSAGE, sizeof(MESSAGE),
                          sig.data(), sig.size()) == VerifyResult::INVALID;
}
} // namespace mldsa65
