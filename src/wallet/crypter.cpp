// Copyright (c) 2009-2017 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <wallet/crypter.h>

#include <crypto/aes.h>
#include <crypto/hmac_sha256.h>
#include <random.h>
#include <openssl/evp.h>
#include <memory>
#include <limits>
#include <crypto/sha512.h>
#include <script/script.h>
#include <script/standard.h>
#include <util.h>

#include <string>
#include <vector>

namespace {
// Wipe live elements explicitly and release the entire backing allocation
// through secure_allocator (including any unused capacity).
void ClearKeyingMaterial(CKeyingMaterial& value)
{
    if (!value.empty()) memory_cleanse(value.data(), value.size());
    CKeyingMaterial().swap(value);
}

// CSHA512 is an ordinary value type. Wipe its key-dependent state and
// buffered passphrase data after the legacy KDF, including early exits.
struct ScopedPassphraseHash {
    CSHA512 hash;
    ~ScopedPassphraseHash() { memory_cleanse(&hash, sizeof(hash)); }
};

struct ScopedKDFBuffer {
    unsigned char data[CSHA512::OUTPUT_SIZE];
    ~ScopedKDFBuffer() { memory_cleanse(data, sizeof(data)); }
};
}

int CCrypter::BytesToKeySHA512AES(const std::vector<unsigned char>& chSalt, const SecureString& strKeyData, int count, unsigned char *key,unsigned char *iv) const
{
    // This mimics the behavior of openssl's EVP_BytesToKey with an aes256cbc
    // cipher and sha512 message digest. Because sha512's output size (64b) is
    // greater than the aes256 block size (16b) + aes256 key size (32b),
    // there's no need to process more than once (D_0).

    if(!count || !key || !iv)
        return 0;

    ScopedKDFBuffer scratch{};
    auto& buf = scratch.data;
    ScopedPassphraseHash state;
    CSHA512& di = state.hash;

    di.Write((const unsigned char*)strKeyData.c_str(), strKeyData.size());
    di.Write(chSalt.data(), chSalt.size());
    di.Finalize(buf);

    for(int i = 0; i != count - 1; i++)
        di.Reset().Write(buf, sizeof(buf)).Finalize(buf);

    memcpy(key, buf, WALLET_CRYPTO_KEY_SIZE);
    memcpy(iv, buf + WALLET_CRYPTO_KEY_SIZE, WALLET_CRYPTO_IV_SIZE);
    return WALLET_CRYPTO_KEY_SIZE;
}

bool CCrypter::SetKeyFromPassphrase(const SecureString& strKeyData, const std::vector<unsigned char>& chSalt, const unsigned int nRounds, const unsigned int nDerivationMethod)
{
    CleanKey();
    if (nRounds < 1 || nRounds > static_cast<unsigned int>(std::numeric_limits<int>::max()) ||
        chSalt.size() != WALLET_CRYPTO_SALT_SIZE)
        return false;

    int i = 0;
    if (nDerivationMethod == 0)
        i = BytesToKeySHA512AES(chSalt, strKeyData, nRounds, vchKey.data(), vchIV.data());

    if (i != (int)WALLET_CRYPTO_KEY_SIZE)
    {
        CleanKey();
        return false;
    }

    fKeySet = true;
    return true;
}

bool CCrypter::SetKey(const CKeyingMaterial& chNewKey, const std::vector<unsigned char>& chNewIV)
{
    CleanKey();
    if (chNewKey.size() != WALLET_CRYPTO_KEY_SIZE || chNewIV.size() != WALLET_CRYPTO_IV_SIZE)
        return false;

    memcpy(vchKey.data(), chNewKey.data(), chNewKey.size());
    memcpy(vchIV.data(), chNewIV.data(), chNewIV.size());

    fKeySet = true;
    return true;
}

bool CCrypter::Encrypt(const CKeyingMaterial& vchPlaintext, std::vector<unsigned char> &vchCiphertext) const
{
    vchCiphertext.clear();
    if (!fKeySet || vchPlaintext.empty() ||
        vchPlaintext.size() > static_cast<size_t>(std::numeric_limits<int>::max() - AES_BLOCKSIZE))
        return false;

    // max ciphertext len for a n bytes of plaintext is
    // n + AES_BLOCKSIZE bytes
    vchCiphertext.resize(vchPlaintext.size() + AES_BLOCKSIZE);

    AES256CBCEncrypt enc(vchKey.data(), vchIV.data(), true);
    size_t nLen = enc.Encrypt(&vchPlaintext[0], vchPlaintext.size(), vchCiphertext.data());
    if(nLen < vchPlaintext.size()) {
        vchCiphertext.clear();
        return false;
    }
    vchCiphertext.resize(nLen);

    return true;
}

bool CCrypter::Decrypt(const std::vector<unsigned char>& vchCiphertext, CKeyingMaterial& vchPlaintext) const
{
    ClearKeyingMaterial(vchPlaintext);
    if (!fKeySet || vchCiphertext.empty() ||
        vchCiphertext.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        return false;

    // Keep unauthenticated/invalid-padding plaintext in a secure temporary.
    // On any failure the caller gets an empty output, not stale secrets.
    CKeyingMaterial plain(vchCiphertext.size());
    AES256CBCDecrypt dec(vchKey.data(), vchIV.data(), true);
    const int nLen = dec.Decrypt(vchCiphertext.data(), vchCiphertext.size(), plain.data());
    if (nLen <= 0 || static_cast<size_t>(nLen) > plain.size()) return false;
    // resize() alone does not wipe the removed tail.
    if (static_cast<size_t>(nLen) < plain.size())
        memory_cleanse(plain.data() + nLen, plain.size() - nLen);
    plain.resize(nLen);
    vchPlaintext.swap(plain);
    return true;
}


static bool EncryptSecret(const CKeyingMaterial& vMasterKey, const CKeyingMaterial &vchPlaintext, const uint256& nIV, std::vector<unsigned char> &vchCiphertext)
{
    CCrypter cKeyCrypter;
    std::vector<unsigned char> chIV(WALLET_CRYPTO_IV_SIZE);
    memcpy(chIV.data(), &nIV, WALLET_CRYPTO_IV_SIZE);
    if(!cKeyCrypter.SetKey(vMasterKey, chIV))
        return false;
    return cKeyCrypter.Encrypt(*((const CKeyingMaterial*)&vchPlaintext), vchCiphertext);
}

static bool DecryptSecret(const CKeyingMaterial& vMasterKey, const std::vector<unsigned char>& vchCiphertext, const uint256& nIV, CKeyingMaterial& vchPlaintext)
{
    CCrypter cKeyCrypter;
    std::vector<unsigned char> chIV(WALLET_CRYPTO_IV_SIZE);
    memcpy(chIV.data(), &nIV, WALLET_CRYPTO_IV_SIZE);
    if(!cKeyCrypter.SetKey(vMasterKey, chIV))
        return false;
    return cKeyCrypter.Decrypt(vchCiphertext, *((CKeyingMaterial*)&vchPlaintext));
}

static bool DecryptKey(const CKeyingMaterial& vMasterKey, const std::vector<unsigned char>& vchCryptedSecret, const CPubKey& vchPubKey, CKey& key)
{
    CKeyingMaterial vchSecret;
    if(!DecryptSecret(vMasterKey, vchCryptedSecret, vchPubKey.GetHash(), vchSecret))
        return false;

    if (vchSecret.size() != 32)
        return false;

    key.Set(vchSecret.begin(), vchSecret.end(), vchPubKey.IsCompressed());
    return key.VerifyPubKey(vchPubKey);
}

bool CCryptoKeyStore::SetCrypted()
{
    LOCK(cs_KeyStore);
    if (fUseCrypto)
        return true;
    if (!mapKeys.empty())
        return false;
    fUseCrypto = true;
    return true;
}

bool CCryptoKeyStore::IsLocked() const
{
    if (!IsCrypted()) {
        return false;
    }
    LOCK(cs_KeyStore);
    return vMasterKey.empty();
}

bool CCryptoKeyStore::Lock()
{
    if (!SetCrypted())
        return false;

    {
        LOCK(cs_KeyStore);
        ClearKeyingMaterial(vMasterKey);
    }

    NotifyStatusChanged(this);
    return true;
}

bool CCryptoKeyStore::Unlock(const CKeyingMaterial& vMasterKeyIn)
{
    {
        LOCK(cs_KeyStore);
        if (!SetCrypted())
            return false;

        bool keyPass = false;
        bool keyFail = false;
        CryptedKeyMap::const_iterator mi = mapCryptedKeys.begin();
        for (; mi != mapCryptedKeys.end(); ++mi)
        {
            const CPubKey &vchPubKey = (*mi).second.first;
            const std::vector<unsigned char> &vchCryptedSecret = (*mi).second.second;
            CKey key;
            if (!DecryptKey(vMasterKeyIn, vchCryptedSecret, vchPubKey, key))
            {
                keyFail = true;
                break;
            }
            keyPass = true;
            if (fDecryptionThoroughlyChecked)
                break;
        }
        if (keyPass && keyFail)
        {
            LogPrintf("The wallet is probably corrupted: Some keys decrypt but not all.\n");
            assert(false);
        }
        if (keyFail || !keyPass)
            return false;
        CKeyingMaterial replacement(vMasterKeyIn);
        ClearKeyingMaterial(vMasterKey);
        vMasterKey.swap(replacement);
        fDecryptionThoroughlyChecked = true;
    }
    NotifyStatusChanged(this);
    return true;
}

bool CCryptoKeyStore::AddKeyPubKey(const CKey& key, const CPubKey &pubkey)
{
    LOCK(cs_KeyStore);
    if (!IsCrypted()) {
        return CBasicKeyStore::AddKeyPubKey(key, pubkey);
    }

    if (IsLocked()) {
        return false;
    }

    std::vector<unsigned char> vchCryptedSecret;
    CKeyingMaterial vchSecret(key.begin(), key.end());
    if (!EncryptSecret(vMasterKey, vchSecret, pubkey.GetHash(), vchCryptedSecret)) {
        return false;
    }

    if (!AddCryptedKey(pubkey, vchCryptedSecret)) {
        return false;
    }
    return true;
}


bool CCryptoKeyStore::AddCryptedKey(const CPubKey &vchPubKey, const std::vector<unsigned char> &vchCryptedSecret)
{
    LOCK(cs_KeyStore);
    if (!SetCrypted()) {
        return false;
    }

    mapCryptedKeys[vchPubKey.GetID()] = make_pair(vchPubKey, vchCryptedSecret);
    ImplicitlyLearnRelatedKeyScripts(vchPubKey);
    return true;
}

bool CCryptoKeyStore::HaveKey(const CKeyID &address) const
{
    LOCK(cs_KeyStore);
    if (!IsCrypted()) {
        return CBasicKeyStore::HaveKey(address);
    }
    return mapCryptedKeys.count(address) > 0;
}

bool CCryptoKeyStore::GetKey(const CKeyID &address, CKey& keyOut) const
{
    LOCK(cs_KeyStore);
    if (!IsCrypted()) {
        return CBasicKeyStore::GetKey(address, keyOut);
    }

    CryptedKeyMap::const_iterator mi = mapCryptedKeys.find(address);
    if (mi != mapCryptedKeys.end())
    {
        const CPubKey &vchPubKey = (*mi).second.first;
        const std::vector<unsigned char> &vchCryptedSecret = (*mi).second.second;
        return DecryptKey(vMasterKey, vchCryptedSecret, vchPubKey, keyOut);
    }
    return false;
}

bool CCryptoKeyStore::GetPubKey(const CKeyID &address, CPubKey& vchPubKeyOut) const
{
    LOCK(cs_KeyStore);
    if (!IsCrypted())
        return CBasicKeyStore::GetPubKey(address, vchPubKeyOut);

    CryptedKeyMap::const_iterator mi = mapCryptedKeys.find(address);
    if (mi != mapCryptedKeys.end())
    {
        vchPubKeyOut = (*mi).second.first;
        return true;
    }
    // Check for watch-only pubkeys
    return CBasicKeyStore::GetPubKey(address, vchPubKeyOut);
}

std::set<CKeyID> CCryptoKeyStore::GetKeys() const
{
    LOCK(cs_KeyStore);
    if (!IsCrypted()) {
        return CBasicKeyStore::GetKeys();
    }
    std::set<CKeyID> set_address;
    for (const auto& mi : mapCryptedKeys) {
        set_address.insert(mi.first);
    }
    return set_address;
}

bool CCryptoKeyStore::EncryptKeys(CKeyingMaterial& vMasterKeyIn)
{
    LOCK(cs_KeyStore);
    if (!mapCryptedKeys.empty() || IsCrypted())
        return false;

    fUseCrypto = true;
    for (KeyMap::value_type& mKey : mapKeys)
    {
        const CKey &key = mKey.second;
        CPubKey vchPubKey = key.GetPubKey();
        CKeyingMaterial vchSecret(key.begin(), key.end());
        std::vector<unsigned char> vchCryptedSecret;
        if (!EncryptSecret(vMasterKeyIn, vchSecret, vchPubKey.GetHash(), vchCryptedSecret))
            return false;
        if (!AddCryptedKey(vchPubKey, vchCryptedSecret))
            return false;
    }
    mapKeys.clear();
    return true;
}

namespace {
constexpr int PQ_NONCE = 12;
constexpr int PQ_SEED = 32;
constexpr int PQ_TAG = 16;
const unsigned char PQ_WRAP_DOMAIN[] = "Garlicoin/wallet/ML-DSA-65/seed/v1";

CKeyingMaterial PQWrappingKey(const CKeyingMaterial& master)
{
    CKeyingMaterial key(32);
    CHMAC_SHA256(master.data(), master.size()).Write(PQ_WRAP_DOMAIN, sizeof(PQ_WRAP_DOMAIN)-1).Finalize(key.data());
    return key;
}
using CipherContext = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
}

// Versioned PRF from the random encryption master, not the passphrase
// or an EC key. Master is stable across passphrase changes.
bool CCryptoKeyStore::DerivePQSeed(uint32_t index, CKeyingMaterial& seed, bool mainnet) const
{
    LOCK(cs_KeyStore);
    ClearKeyingMaterial(seed);
    if (!IsCrypted() || vMasterKey.size() != 32) return false;
    static const unsigned char regtestDomain[] = "Garlicoin/wallet/ML-DSA-65/derive/regtest/v1";
    static const unsigned char mainnetDomain[] = "Garlicoin/wallet/ML-DSA-65/derive/mainnet/v1";
    const unsigned char* domain = mainnet ? mainnetDomain : regtestDomain;
    const size_t domainSize = mainnet ? sizeof(mainnetDomain)-1 : sizeof(regtestDomain)-1;
    const unsigned char child[4] = {
        static_cast<unsigned char>(index >> 24), static_cast<unsigned char>(index >> 16),
        static_cast<unsigned char>(index >> 8), static_cast<unsigned char>(index)
    };
    CKeyingMaterial result(32);
    CHMAC_SHA256(vMasterKey.data(), vMasterKey.size())
        .Write(domain, domainSize).Write(child, sizeof(child)).Finalize(result.data());
    seed.swap(result);
    return true;
}

// Authenticate public child metadata cheaply, without regenerating ML-DSA
// keys on normal unlock. Domain is distinct from seed derivation/wrapping.
bool CCryptoKeyStore::PQChildTag(uint32_t index, const uint256& id, uint256& tag, bool mainnet) const
{
    LOCK(cs_KeyStore);
    if (!IsCrypted() || vMasterKey.size() != 32) return false;
    static const unsigned char regtestDomain[] = "Garlicoin/wallet/ML-DSA-65/pool-auth/regtest/v2";
    static const unsigned char mainnetDomain[] = "Garlicoin/wallet/ML-DSA-65/pool-auth/mainnet/v2";
    const unsigned char* domain = mainnet ? mainnetDomain : regtestDomain;
    const size_t domainSize = mainnet ? sizeof(mainnetDomain)-1 : sizeof(regtestDomain)-1;
    const unsigned char child[4] = {
        static_cast<unsigned char>(index >> 24), static_cast<unsigned char>(index >> 16),
        static_cast<unsigned char>(index >> 8), static_cast<unsigned char>(index)
    };
    CHMAC_SHA256(vMasterKey.data(), vMasterKey.size())
        .Write(domain, domainSize).Write(child, sizeof(child))
        .Write(id.begin(), id.size()).Finalize(tag.begin());
    return true;
}

bool CCryptoKeyStore::WrapPQSeed(const uint256& id, const CKeyingMaterial& seed,
                                  std::vector<unsigned char>& record) const
{
    LOCK(cs_KeyStore);
    record.clear();
    if (!IsCrypted() || vMasterKey.size() != 32 || seed.size() != PQ_SEED) return false;
    const auto key = PQWrappingKey(vMasterKey);
    std::vector<unsigned char> data(PQ_NONCE + PQ_SEED + PQ_TAG);
    GetStrongRandBytes(data.data(), PQ_NONCE);
    CipherContext ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int len = 0, tail = 0;
    if (!ctx || EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, PQ_NONCE, nullptr) != 1 ||
        EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), data.data()) != 1 ||
        EVP_EncryptUpdate(ctx.get(), nullptr, &len, id.begin(), id.size()) != 1 ||
        EVP_EncryptUpdate(ctx.get(), data.data()+PQ_NONCE, &len, seed.data(), seed.size()) != 1 ||
        len != PQ_SEED ||
        EVP_EncryptFinal_ex(ctx.get(), data.data()+PQ_NONCE+len, &tail) != 1 || tail != 0 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, PQ_TAG, data.data()+PQ_NONCE+PQ_SEED) != 1)
        return false;
    record.swap(data);
    return true;
}

bool CCryptoKeyStore::UnwrapPQSeed(const uint256& id, const std::vector<unsigned char>& record,
                                    CKeyingMaterial& seed) const
{
    LOCK(cs_KeyStore);
    ClearKeyingMaterial(seed);
    if (!IsCrypted() || vMasterKey.size() != 32 || record.size() != PQ_NONCE+PQ_SEED+PQ_TAG) return false;
    const auto key = PQWrappingKey(vMasterKey);
    CKeyingMaterial plain(PQ_SEED + 16);
    std::vector<unsigned char> tag(record.end()-PQ_TAG, record.end());
    CipherContext ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int len = 0, tail = 0;
    if (!ctx || EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_IVLEN, PQ_NONCE, nullptr) != 1 ||
        EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.data(), record.data()) != 1 ||
        EVP_DecryptUpdate(ctx.get(), nullptr, &len, id.begin(), id.size()) != 1 ||
        EVP_DecryptUpdate(ctx.get(), plain.data(), &len, record.data()+PQ_NONCE, PQ_SEED) != 1 ||
        len != PQ_SEED ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, PQ_TAG, tag.data()) != 1 ||
        EVP_DecryptFinal_ex(ctx.get(), plain.data()+len, &tail) != 1 || tail != 0)
        return false;
    memory_cleanse(plain.data() + PQ_SEED, plain.size() - PQ_SEED);
    plain.resize(PQ_SEED);
    seed.swap(plain);
    return true;
}
