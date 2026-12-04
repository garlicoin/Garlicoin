// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
// Standalone research executable, deliberately not linked into Garlicoin Core.
#include "crypto/mldsa.h"
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

using namespace mldsa65;

static void Require(bool ok, const char* message)
{
    if (!ok) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

static unsigned char Nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    Require(false, "invalid hex in fixture");
    return 0;
}

template <std::size_t N>
static std::array<unsigned char, N> Hex(const std::string& str)
{
    Require(str.size() == 2 * N, "fixture length");
    std::array<unsigned char, N> out{};
    for (std::size_t i = 0; i < N; ++i) out[i] = (Nibble(str[2*i]) << 4) | Nibble(str[2*i+1]);
    return out;
}

static void Smoke()
{
    Key key = Generate();
    Require(bool(key), "random key generation");
    Seed seed{};
    PublicKey pub{}, recovered{}, other_pub{};
    KeyHash hash{}, recovered_hash{};
    Signature sig{};
    Require(ExportSeed(key, seed), "seed export");
    Require(ExportPublic(key, pub), "public export");
    Key restored = FromSeed(seed);
    OPENSSL_cleanse(seed.data(), seed.size());
    Require(bool(restored) && ExportPublic(restored, recovered) && recovered == pub, "seed roundtrip");
    Require(PublicKeyHash(pub, hash) && PublicKeyHash(recovered, recovered_hash) && hash == recovered_hash,
            "public key commitment roundtrip");
    Key other = Generate();
    Require(bool(other) && ExportPublic(other, other_pub) && pub != other_pub, "independent keys");
    std::array<unsigned char, 32> msg{};
    msg[0] = 42;
    Require(Sign(restored, msg.data(), msg.size(), sig), "sign");
    auto verify = [&](const PublicKey& p, const Signature& s) {
        return Verify(p.data(), p.size(), msg.data(), msg.size(), s.data(), s.size());
    };
    Require(verify(pub, sig), "verify original");
    Require(!verify(other_pub, sig), "wrong public key");
    auto tampered = sig;
    tampered[0] ^= 1;
    Require(!verify(pub, tampered), "modified signature");
    msg[0] ^= 1;
    Require(!verify(pub, sig), "modified message");
    msg[0] ^= 1;
    Require(!Verify(pub.data(), pub.size()-1, msg.data(), msg.size(), sig.data(), sig.size()), "short public key");
    Require(!Verify(pub.data(), pub.size()+1, msg.data(), msg.size(), sig.data(), sig.size()), "oversize public key");
    Require(!Verify(pub.data(), pub.size(), msg.data(), msg.size(), sig.data(), sig.size()-1), "short signature");
    Require(!Verify(pub.data(), pub.size(), msg.data(), msg.size(), sig.data(), sig.size()+1), "oversize signature");
    Require(!Verify(nullptr, pub.size(), msg.data(), msg.size(), sig.data(), sig.size()), "null public key");
    Require(!Verify(pub.data(), pub.size(), msg.data(), msg.size(), nullptr, sig.size()), "null signature");
    Signature zero{};
    Require(!verify(pub, zero), "zero signature");
    Require(Sign(key, msg.data(), 0, sig), "sign empty message");
    Require(Verify(pub.data(), pub.size(), msg.data(), 0, sig.data(), sig.size()), "verify empty message");
    std::cout << "PASS: ML-DSA-65 smoke and negative tests\n";
}

static void KeygenKats(const char* path)
{
    std::ifstream in(path);
    Require(bool(in), "open NIST fixture");
    std::string id, seed_hex, pub_hex, priv_hex, hash_hex;
    unsigned count = 0;
    while (in >> id) {
        Require(bool(in >> seed_hex >> pub_hex >> priv_hex >> hash_hex), "complete NIST fixture");
        auto seed = Hex<SEED_SIZE>(seed_hex);
        const auto expected_pub = Hex<PUBLIC_KEY_SIZE>(pub_hex);
        auto expected_priv = Hex<4032>(priv_hex);
        const auto expected_hash = Hex<32>(hash_hex);
        Key key = FromSeed(seed);
        OPENSSL_cleanse(seed.data(), seed.size());
        Require(bool(key), "NIST seed import");
        PublicKey pub{};
        KeyHash hash{};
        Require(ExportPublic(key, pub) && pub == expected_pub, "NIST public key");
        std::array<unsigned char, 4032> priv{};
        std::size_t len = 0;
        Require(EVP_PKEY_get_octet_string_param(key.get(), OSSL_PKEY_PARAM_PRIV_KEY,
                    priv.data(), priv.size(), &len) == 1 && len == priv.size() && priv == expected_priv,
                "NIST expanded private key");
        OPENSSL_cleanse(priv.data(), priv.size());
        OPENSSL_cleanse(expected_priv.data(), expected_priv.size());
        Require(PublicKeyHash(pub, hash) && hash == expected_hash, "SHA256 public key commitment");
        ++count;
    }
    Require(in.eof() && count > 0, "nonempty NIST keygen set");
    std::cout << "PASS: " << count << " NIST ACVP ML-DSA-65 key generation vectors\n";
}

int main(int argc, char** argv)
{
    Require(argc == 2, "usage: mldsa_tests NIST_KEYGEN_FIXTURE");
    Smoke();
    KeygenKats(argv[1]);
    return 0;
}
