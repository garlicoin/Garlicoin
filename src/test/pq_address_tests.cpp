// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
#include "bech32.h"
#include "crypto/pq_address.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace {
void Check(bool ok, const std::string& label)
{
    if (!ok) {
        std::cerr << "FAIL: " << label << '\n';
        std::exit(1);
    }
}
std::string Lower(std::string s)
{
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}
std::string Hex(const std::vector<uint8_t>& bytes)
{
    const char* digits = "0123456789abcdef";
    std::string out;
    for (uint8_t c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

void CheckChecksumVectors()
{
    using bech32::Encoding;
    // BIP173 and BIP350 published checksum vectors.
    const std::string v0[] = {
        "A12UEL5L", "a12uel5l",
        "an83characterlonghumanreadablepartthatcontainsthenumber1andtheexcludedcharactersbio1tt5tgs",
        "abcdef1qpzry9x8gf2tvdw0s3jn54khce6mua7lmqqqxw",
        "11qqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqc8247j",
        "split1checkupstagehandshakeupstreamerranterredcaperred2y9e3w", "?1ezyfcl"
    };
    const std::string vm[] = {
        "A1LQFN3A", "a1lqfn3a",
        "an83characterlonghumanreadablepartthatcontainsthetheexcludedcharactersbioandnumber11sg7hg6",
        "abcdef1l7aum6echk45nj3s0wdvt2fg8x9yrzpqzd3ryx",
        "11llllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllllludsr8",
        "split1checkupstagehandshakeupstreamerranterredcaperredlc445v", "?1v759aa"
    };
    for (const auto& str : v0) {
        const auto d = bech32::DecodeAny(str);
        Check(d.encoding == Encoding::BECH32, str);
        Check(bech32::EncodeWithEncoding(d.encoding, d.hrp, d.data) == Lower(str), "BIP173 recode");
        auto old = bech32::Decode(str);
        Check(old.first == d.hrp && old.second == d.data &&
              bech32::Encode(old.first, old.second) == Lower(str), "legacy codec unchanged");
    }
    for (const auto& str : vm) {
        const auto d = bech32::DecodeAny(str);
        Check(d.encoding == Encoding::BECH32M, str);
        Check(bech32::EncodeWithEncoding(d.encoding, d.hrp, d.data) == Lower(str), "BIP350 recode");
        Check(bech32::Decode(str).first.empty(), "legacy rejects Bech32m");
    }
    const std::string invalid[] = {
        " 1xj0phk", "\x7f""1g6xzxy", "\x80""1vctc34",
        "an84characterslonghumanreadablepartthatcontainsthetheexcludedcharactersbioandnumber11d6pts4",
        "qyrz8wqd2c9m", "1qyrz8wqd2c9m", "y1b0jsk6g", "lt1igcx5c0", "in1muywd",
        "mm1crxm3i", "au1s5cgom", "M1VUXWEZ", "16plkw9", "1p2gdwpf",
        " 1nwldj5", "\x7f""1axkwrx", "\x80""1eym55h",
        "an84characterslonghumanreadablepartthatcontainsthenumber1andtheexcludedcharactersbio1569pvx",
        "pzry9x0s0muk", "1pzry9x0s0muk", "x1b4n0q5v", "li1dgmt3",
        "de1lg7wt\xff", "A1G7SGD8", "10a06t8", "1qzzfhee"
    };
    for (const auto& str : invalid) {
        Check(bech32::DecodeAny(str).encoding == Encoding::INVALID, "invalid checksum vector");
    }
    Check(bech32::EncodeWithEncoding(Encoding::INVALID, "grlc", {}).empty(), "invalid encoding");
    Check(bech32::EncodeWithEncoding(Encoding::BECH32M, "", {}).empty(), "empty HRP");
    Check(bech32::EncodeWithEncoding(Encoding::BECH32M, "GRLC", {}).empty(), "encoder requires lowercase HRP");
    Check(bech32::EncodeWithEncoding(Encoding::BECH32M, "grlc", {32}).empty(), "out of range data");
    Check(bech32::EncodeWithEncoding(Encoding::BECH32M, std::string(84, 'a'), {}).empty(), "overlong HRP");
    Check(bech32::EncodeWithEncoding(Encoding::BECH32M, "grlc", std::vector<uint8_t>(80, 0)).empty(), "overlong data");
}

void CheckWitnessVectors()
{
    // BIP350 valid addresses and scriptPubKey hex. These are encoding
    // fixtures, not a claim that the programs have spending rules on GRLC.
    const struct { const char* hrp; const char* address; const char* script; } good[] = {
        {"bc","BC1QW508D6QEJXTDG4Y5R3ZARVARY0C5XW7KV8F3T4","0014751e76e8199196d454941c45d1b3a323f1433bd6"},
        {"tb","tb1qrp33g0q5c5txsp9arysrx4k6zdkfs4nce4xj0gdcccefvpysxf3q0sl5k7","00201863143c14c5166804bd19203356da136c985678cd4d27a1b8c6329604903262"},
        {"bc","bc1pw508d6qejxtdg4y5r3zarvary0c5xw7kw508d6qejxtdg4y5r3zarvary0c5xw7kt5nd6y","5128751e76e8199196d454941c45d1b3a323f1433bd6751e76e8199196d454941c45d1b3a323f1433bd6"},
        {"bc","BC1SW50QGDZ25J","6002751e"},
        {"bc","bc1zw508d6qejxtdg4y5r3zarvaryvaxxpcs","5210751e76e8199196d454941c45d1b3a323"},
        {"tb","tb1qqqqqp399et2xygdj5xreqhjjvcmzhxw4aywxecjdzew6hylgvsesrxh6hy","0020000000c4a5cad46221b2a187905e5266362b99d5e91c6ce24d165dab93e86433"},
        {"tb","tb1pqqqqp399et2xygdj5xreqhjjvcmzhxw4aywxecjdzew6hylgvsesf3hn0c","5120000000c4a5cad46221b2a187905e5266362b99d5e91c6ce24d165dab93e86433"},
        {"bc","bc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vqzk5jj0","512079be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798"}
    };
    for (const auto& v : good) {
        unsigned version;
        std::vector<uint8_t> program;
        Check(pq_address::DecodeWitness(v.hrp, v.address, version, program), v.address);
        std::vector<uint8_t> script{static_cast<uint8_t>(version ? 0x50 + version : 0),
                                    static_cast<uint8_t>(program.size())};
        script.insert(script.end(), program.begin(), program.end());
        Check(Hex(script) == v.script, "BIP350 script bytes");
        Check(pq_address::EncodeWitness(v.hrp, version, program) == Lower(v.address), "BIP350 witness recode");
    }
    const std::string bad[] = {
        "tc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vq5zuyut",
        "bc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vqh2y7hd",
        "tb1z0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vqglt7rf",
        "BC1S0XLXVLHEMJA6C4DQV22UAPCTQUPFHLXM9H8Z3K2E72Q4K9HCZ7VQ54WELL",
        "bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kemeawh",
        "tb1q0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vq24jc47",
        "bc1p38j9r5y49hruaue7wxjce0updqjuyyx0kh56v8s25huc6995vvpql3jow4",
        "BC130XLXVLHEMJA6C4DQV22UAPCTQUPFHLXM9H8Z3K2E72Q4K9HCZ7VQ7ZWS8R",
        "bc1pw5dgrnzv",
        "bc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7v8n0nx0muaewav253zgeav",
        "BC1QR508D6QEJXTDG4Y5R3ZARVARYV98GJ9P",
        "tb1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vq47Zagq",
        "bc1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7v07qwwzcrf",
        "tb1p0xlxvlhemja6c4dqv22uapctqupfhlxm9h8z3k2e72q4k9hcz7vpggkg4j",
        "bc1gmk9yu"
    };
    for (const auto& addr : bad) {
        for (const auto* hrp : {"bc", "tb"}) {
            unsigned version = 99;
            std::vector<uint8_t> program{99};
            Check(!pq_address::DecodeWitness(hrp, addr, version, program) &&
                  version == 0 && program.empty(), "invalid witness vector: " + addr);
        }
    }
    for (unsigned v = 0; v <= 17; ++v) {
        for (std::size_t len = 0; len <= 41; ++len) {
            std::vector<uint8_t> bytes(len);
            for (std::size_t i = 0; i < len; ++i) bytes[i] = static_cast<uint8_t>(i * 73 + v);
            const auto addr = pq_address::EncodeWitness("rgrlc", v, bytes);
            const bool valid = v <= 16 && len >= 2 && len <= 40 && (v || len == 20 || len == 32);
            Check(addr.empty() != valid, "version/length matrix");
            if (valid) {
                unsigned decoded_v;
                std::vector<uint8_t> decoded;
                Check(pq_address::DecodeWitness("rgrlc", addr, decoded_v, decoded) &&
                      decoded_v == v && decoded == bytes, "version/length roundtrip");
            }
        }
    }
}

void CheckGarlicoin()
{
    std::vector<uint8_t> bytes(32);
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>(i);
    // Synthetic commitments, not funded addresses.
    Check(pq_address::EncodeWitness("rgrlc", 1, bytes) == "rgrlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0slekf58", "regtest fixture");
    Check(pq_address::EncodeWitness("grlc", 1, bytes) == "grlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0sp5hcr0", "mainnet syntax fixture");
    Check(pq_address::EncodeWitness("tgrlc", 1, bytes) == "tgrlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0s74rmyy", "testnet syntax fixture");
    Check(pq_address::EncodeWitness("grlc", 0, bytes) == "grlc1qqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0strh3mn", "legacy v0 fixture");
    mldsa65::KeyHash commitment{};
    Check(pq_address::DecodeRegtest("rgrlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0slekf58", commitment) &&
          std::equal(commitment.begin(), commitment.end(), bytes.begin()), "regtest fixture decode");
    Check(!pq_address::DecodeRegtest("grlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0sp5hcr0", commitment), "reject mainnet HRP");
    Check(!pq_address::DecodeRegtest("tgrlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0s74rmyy", commitment), "reject testnet HRP");
    Check(!pq_address::DecodeRegtest("rgrlc1pqqqsyqcyq5rqwzqfpg9scrgwpugpzysnzs23v9ccrydpk8qarc0s29x939", commitment), "reject legacy checksum for v1");
    Check(!pq_address::DecodeRegtest(pq_address::EncodeWitness("rgrlc", 2, bytes), commitment), "reject v2");
    Check(!pq_address::DecodeRegtest(pq_address::EncodeWitness("rgrlc", 1, std::vector<uint8_t>(20)), commitment), "reject short commitment");

    auto key = mldsa65::Generate();
    mldsa65::PublicKey pub{};
    mldsa65::KeyHash expected{};
    Check(bool(key) && mldsa65::ExportPublic(key, pub) &&
          mldsa65::PublicKeyHash(pub, expected), "generate public key for address");
    auto addr = pq_address::EncodeRegtest(pub);
    Check(addr.compare(0, 7, "rgrlc1p") == 0, "regtest-only ML-DSA address");
    Check(pq_address::DecodeRegtest(addr, commitment) && commitment == expected, "ML-DSA commitment roundtrip");
    Check(bech32::Decode(addr).first.empty(), "legacy decoder cannot accept experimental address");
    for (std::size_t i = 0; i < addr.size(); ++i) {
        auto changed = addr;
        changed[i] = changed[i] == 'q' ? 'p' : 'q';
        Check(!pq_address::DecodeRegtest(changed, commitment) &&
              std::all_of(commitment.begin(), commitment.end(), [](uint8_t x){return x == 0;}),
              "single-character mutation and cleared output");
    }
}
} // namespace

void RunAddressTests()
{
    CheckChecksumVectors();
    CheckWitnessVectors();
    CheckGarlicoin();
    std::cout << "PASS: BIP173/BIP350, witness boundary matrix, Garlicoin address and legacy compatibility tests\n";
}
