// Copyright (c) 2014-2017 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <test/test_bitcoin.h>
#include <utilstrencodings.h>
#include <wallet/crypter.h>

#include <vector>
#include <algorithm>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(wallet_crypto, BasicTestingSetup)

class TestCrypter
{
public:
static void CheckCleared(const CCrypter& crypt)
{
    BOOST_CHECK(!crypt.fKeySet);
    BOOST_CHECK(std::all_of(crypt.vchKey.begin(), crypt.vchKey.end(), [](unsigned char c) { return c == 0; }));
    BOOST_CHECK(std::all_of(crypt.vchIV.begin(), crypt.vchIV.end(), [](unsigned char c) { return c == 0; }));
}

static void TestPassphraseSingle(const std::vector<unsigned char>& vchSalt, const SecureString& passphrase, uint32_t rounds,
                 const std::vector<unsigned char>& correctKey = std::vector<unsigned char>(),
                 const std::vector<unsigned char>& correctIV=std::vector<unsigned char>())
{
    CCrypter crypt;
    crypt.SetKeyFromPassphrase(passphrase, vchSalt, rounds, 0);

    if(!correctKey.empty())
        BOOST_CHECK_MESSAGE(memcmp(crypt.vchKey.data(), correctKey.data(), crypt.vchKey.size()) == 0, \
            HexStr(crypt.vchKey.begin(), crypt.vchKey.end()) + std::string(" != ") + HexStr(correctKey.begin(), correctKey.end()));
    if(!correctIV.empty())
        BOOST_CHECK_MESSAGE(memcmp(crypt.vchIV.data(), correctIV.data(), crypt.vchIV.size()) == 0,
            HexStr(crypt.vchIV.begin(), crypt.vchIV.end()) + std::string(" != ") + HexStr(correctIV.begin(), correctIV.end()));
}

static void TestPassphrase(const std::vector<unsigned char>& vchSalt, const SecureString& passphrase, uint32_t rounds,
                 const std::vector<unsigned char>& correctKey = std::vector<unsigned char>(),
                 const std::vector<unsigned char>& correctIV=std::vector<unsigned char>())
{
    TestPassphraseSingle(vchSalt, passphrase, rounds, correctKey, correctIV);
    for(SecureString::const_iterator i(passphrase.begin()); i != passphrase.end(); ++i)
        TestPassphraseSingle(vchSalt, SecureString(i, passphrase.end()), rounds);
}

static void TestDecrypt(const CCrypter& crypt, const std::vector<unsigned char>& vchCiphertext, \
                        const std::vector<unsigned char>& vchPlaintext = std::vector<unsigned char>())
{
    CKeyingMaterial vchDecrypted;
    crypt.Decrypt(vchCiphertext, vchDecrypted);
    if (vchPlaintext.size())
        BOOST_CHECK(CKeyingMaterial(vchPlaintext.begin(), vchPlaintext.end()) == vchDecrypted);
}

static void TestEncryptSingle(const CCrypter& crypt, const CKeyingMaterial& vchPlaintext,
                       const std::vector<unsigned char>& vchCiphertextCorrect = std::vector<unsigned char>())
{
    std::vector<unsigned char> vchCiphertext;
    crypt.Encrypt(vchPlaintext, vchCiphertext);

    if (!vchCiphertextCorrect.empty())
        BOOST_CHECK(vchCiphertext == vchCiphertextCorrect);

    const std::vector<unsigned char> vchPlaintext2(vchPlaintext.begin(), vchPlaintext.end());
    TestDecrypt(crypt, vchCiphertext, vchPlaintext2);
}

static void TestEncrypt(const CCrypter& crypt, const std::vector<unsigned char>& vchPlaintextIn, \
                       const std::vector<unsigned char>& vchCiphertextCorrect = std::vector<unsigned char>())
{
    TestEncryptSingle(crypt, CKeyingMaterial(vchPlaintextIn.begin(), vchPlaintextIn.end()), vchCiphertextCorrect);
    for(std::vector<unsigned char>::const_iterator i(vchPlaintextIn.begin()); i != vchPlaintextIn.end(); ++i)
        TestEncryptSingle(crypt, CKeyingMaterial(i, vchPlaintextIn.end()));
}

};

BOOST_AUTO_TEST_CASE(passphrase) {
    // These are expensive.

    TestCrypter::TestPassphrase(ParseHex("0000deadbeef0000"), "test", 25000, \
                                ParseHex("fc7aba077ad5f4c3a0988d8daa4810d0d4a0e3bcb53af662998898f33df0556a"), \
                                ParseHex("cf2f2691526dd1aa220896fb8bf7c369"));

    std::string hash(GetRandHash().ToString());
    std::vector<unsigned char> vchSalt(8);
    GetRandBytes(vchSalt.data(), vchSalt.size());
    uint32_t rounds = InsecureRand32();
    if (rounds > 30000)
        rounds = 30000;
    TestCrypter::TestPassphrase(vchSalt, SecureString(hash.begin(), hash.end()), rounds);
}

BOOST_AUTO_TEST_CASE(encrypt) {
    std::vector<unsigned char> vchSalt = ParseHex("0000deadbeef0000");
    BOOST_CHECK(vchSalt.size() == WALLET_CRYPTO_SALT_SIZE);
    CCrypter crypt;
    crypt.SetKeyFromPassphrase("passphrase", vchSalt, 25000, 0);
    TestCrypter::TestEncrypt(crypt, ParseHex("22bcade09ac03ff6386914359cfe885cfeb5f77ff0d670f102f619687453b29d"));

    for (int i = 0; i != 100; i++)
    {
        uint256 hash(GetRandHash());
        TestCrypter::TestEncrypt(crypt, std::vector<unsigned char>(hash.begin(), hash.end()));
    }

}

BOOST_AUTO_TEST_CASE(decrypt) {
    std::vector<unsigned char> vchSalt = ParseHex("0000deadbeef0000");
    BOOST_CHECK(vchSalt.size() == WALLET_CRYPTO_SALT_SIZE);
    CCrypter crypt;
    crypt.SetKeyFromPassphrase("passphrase", vchSalt, 25000, 0);

    // Some corner cases the came up while testing
    TestCrypter::TestDecrypt(crypt,ParseHex("795643ce39d736088367822cdc50535ec6f103715e3e48f4f3b1a60a08ef59ca"));
    TestCrypter::TestDecrypt(crypt,ParseHex("de096f4a8f9bd97db012aa9d90d74de8cdea779c3ee8bc7633d8b5d6da703486"));
    TestCrypter::TestDecrypt(crypt,ParseHex("32d0a8974e3afd9c6c3ebf4d66aa4e6419f8c173de25947f98cf8b7ace49449c"));
    TestCrypter::TestDecrypt(crypt,ParseHex("e7c055cca2faa78cb9ac22c9357a90b4778ded9b2cc220a14cea49f931e596ea"));
    TestCrypter::TestDecrypt(crypt,ParseHex("b88efddd668a6801d19516d6830da4ae9811988ccbaf40df8fbb72f3f4d335fd"));
    TestCrypter::TestDecrypt(crypt,ParseHex("8cae76aa6a43694e961ebcb28c8ca8f8540b84153d72865e8561ddd93fa7bfa9"));

    for (int i = 0; i != 100; i++)
    {
        uint256 hash(GetRandHash());
        TestCrypter::TestDecrypt(crypt, std::vector<unsigned char>(hash.begin(), hash.end()));
    }
}

// Verify only live objects; never read freed memory in a unit test.
class TestCryptoKeyStore : public CCryptoKeyStore
{
public:
    using CCryptoKeyStore::EncryptKeys;
    using CCryptoKeyStore::Unlock;
    using CCryptoKeyStore::DerivePQSeed;
    static void CheckReleased(const TestCryptoKeyStore& store)
    {
        BOOST_CHECK(store.vMasterKey.empty());
        BOOST_CHECK_EQUAL(store.vMasterKey.capacity(), 0);
    }
};

BOOST_AUTO_TEST_CASE(secret_memory_cleanup)
{
    CCrypter crypt;
    CKeyingMaterial master(32, 0x31), plaintext(32, 0x42), decoded(64, 0x55);
    std::vector<unsigned char> iv(16, 0x23), ciphertext;
    BOOST_REQUIRE(crypt.SetKey(master, iv));
    BOOST_REQUIRE(crypt.Encrypt(plaintext, ciphertext));
    BOOST_REQUIRE(crypt.Decrypt(ciphertext, decoded));
    BOOST_CHECK(decoded == plaintext);
    // Invalid block length, and valid-length ciphertext with deliberately
    // corrupted padding. The CBC previous block controls the final pad byte.
    auto bad = ciphertext;
    bad[bad.size() - 17] ^= 0x10;
    BOOST_CHECK(!crypt.Decrypt(bad, decoded));
    BOOST_CHECK(decoded.empty());
    BOOST_CHECK_EQUAL(decoded.capacity(), 0);
    decoded.assign(32, 0x55);
    bad.pop_back();
    BOOST_CHECK(!crypt.Decrypt(bad, decoded));
    BOOST_CHECK(decoded.empty());
    BOOST_CHECK_EQUAL(decoded.capacity(), 0);

    BOOST_CHECK(!crypt.SetKey(CKeyingMaterial(31, 1), iv));
    TestCrypter::CheckCleared(crypt);
    decoded.assign(32, 0x55);
    BOOST_CHECK(!crypt.Decrypt(ciphertext, decoded));
    BOOST_CHECK(decoded.empty());
    BOOST_CHECK_EQUAL(decoded.capacity(), 0);

    const std::vector<unsigned char> salt(8, 0x17);
    BOOST_REQUIRE(crypt.SetKeyFromPassphrase("test", salt, 1, 0));
    BOOST_CHECK(!crypt.SetKeyFromPassphrase("test", salt, 0, 0));
    TestCrypter::CheckCleared(crypt);
    BOOST_REQUIRE(crypt.SetKeyFromPassphrase("test", salt, 1, 0));
    BOOST_CHECK(!crypt.SetKeyFromPassphrase("test", salt, 1, 99));
    TestCrypter::CheckCleared(crypt);

    TestCryptoKeyStore store;
    CKey legacy;
    legacy.MakeNewKey(true);
    BOOST_REQUIRE(store.AddKeyPubKey(legacy, legacy.GetPubKey()));
    BOOST_REQUIRE(store.EncryptKeys(master));
    for (int i = 0; i < 3; ++i) {
        BOOST_REQUIRE(store.Unlock(master));
        BOOST_REQUIRE(store.DerivePQSeed(0, decoded));
        BOOST_REQUIRE(store.Lock());
        TestCryptoKeyStore::CheckReleased(store);
        BOOST_CHECK(!store.DerivePQSeed(0, decoded));
        BOOST_CHECK(decoded.empty());
        BOOST_CHECK_EQUAL(decoded.capacity(), 0);
        BOOST_CHECK(!store.Unlock(CKeyingMaterial(32, 0x99)));
        TestCryptoKeyStore::CheckReleased(store);
    }
}

BOOST_AUTO_TEST_CASE(pq_seed_authenticated_encryption)
{
    struct PQTestStore : CCryptoKeyStore {
        using CCryptoKeyStore::EncryptKeys;
        using CCryptoKeyStore::Unlock;
        using CCryptoKeyStore::DerivePQSeed;
        using CCryptoKeyStore::WrapPQSeed;
        using CCryptoKeyStore::PQChildTag;
        using CCryptoKeyStore::UnwrapPQSeed;
    } store;
    CKey legacy;
    legacy.MakeNewKey(true);
    BOOST_REQUIRE(store.AddKeyPubKey(legacy, legacy.GetPubKey()));
    CKeyingMaterial master(32, 0x31), seed(32, 0x42), decoded;
    const uint256 id = GetRandHash();
    std::vector<unsigned char> record, second;
    BOOST_CHECK(!store.WrapPQSeed(id, seed, record));
    BOOST_REQUIRE(store.EncryptKeys(master));
    BOOST_REQUIRE(store.Unlock(master));
    CKeyingMaterial derived;
    BOOST_REQUIRE(store.DerivePQSeed(0, derived));
    BOOST_CHECK(HexStr(derived.begin(), derived.end()) == "efa6ea76d0269243a9e1723cccf57cfb566d249fbfc7251f66191ce64e036461");
    CKeyingMaterial mainnetSeed;
    BOOST_REQUIRE(store.DerivePQSeed(0, mainnetSeed, true));
    BOOST_CHECK(mainnetSeed != derived);
    CKeyingMaterial repeated;
    BOOST_REQUIRE(store.DerivePQSeed(0, repeated, true));
    BOOST_CHECK(mainnetSeed == repeated);
    uint256 regtestTag, mainnetTag, repeatedTag;
    BOOST_REQUIRE(store.PQChildTag(0, id, regtestTag));
    BOOST_REQUIRE(store.PQChildTag(0, id, mainnetTag, true));
    BOOST_REQUIRE(store.PQChildTag(0, id, repeatedTag, true));
    BOOST_CHECK(mainnetTag != regtestTag);
    BOOST_CHECK(mainnetTag == repeatedTag);
    BOOST_REQUIRE(store.DerivePQSeed(1, derived));
    BOOST_CHECK(HexStr(derived.begin(), derived.end()) == "a04a62c809017474acfc4641951f9476a8bf839ab2360d5f72e5c7e6a45d4f91");
    BOOST_REQUIRE(store.DerivePQSeed(256, derived));
    BOOST_CHECK(HexStr(derived.begin(), derived.end()) == "3f9a36cc5d3bbbf07589e4b919d861890cefca6a9b2d470343efc0fcd75f34cb");
    BOOST_REQUIRE(store.WrapPQSeed(id, seed, record));
    BOOST_REQUIRE_EQUAL(record.size(), 60);
    BOOST_REQUIRE(store.WrapPQSeed(id, seed, second));
    BOOST_CHECK(record != second);
    BOOST_REQUIRE(store.UnwrapPQSeed(id, record, decoded));
    BOOST_CHECK(decoded == seed);
    for (std::size_t i = 0; i < record.size(); ++i) {
        auto changed = record;
        changed[i] ^= 1;
        BOOST_CHECK(!store.UnwrapPQSeed(id, changed, decoded));
        BOOST_CHECK(decoded.empty());
    }
    auto wrong = id;
    wrong.begin()[0] ^= 1;
    BOOST_CHECK(!store.UnwrapPQSeed(wrong, record, decoded));
    auto short_record = record;
    short_record.pop_back();
    BOOST_CHECK(!store.UnwrapPQSeed(id, short_record, decoded));
    BOOST_REQUIRE(store.Lock());
    BOOST_CHECK(!store.DerivePQSeed(0, derived));
    BOOST_CHECK(derived.empty());
    BOOST_CHECK(!store.UnwrapPQSeed(id, record, decoded));
    BOOST_CHECK(!store.WrapPQSeed(id, seed, second));
    BOOST_REQUIRE(store.Unlock(master));
    BOOST_REQUIRE(store.UnwrapPQSeed(id, record, decoded));
    BOOST_CHECK(decoded == seed);
}

BOOST_AUTO_TEST_SUITE_END()
