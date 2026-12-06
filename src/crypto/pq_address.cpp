// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
#include "crypto/pq_address.h"
#include "bech32.h"
#include <algorithm>

namespace pq_address {
namespace {
// Bounded bit conversion as specified in BIP173/350. All input values
// are checked; decoding requires canonical zero padding.
bool Convert(const std::vector<uint8_t>& input, unsigned from, unsigned to,
             bool pad, std::vector<uint8_t>& output)
{
    uint32_t acc = 0;
    unsigned bits = 0;
    const uint32_t maxv = (1U << to) - 1;
    const uint32_t maxacc = (1U << (from + to - 1)) - 1;
    std::vector<uint8_t> result;
    for (uint8_t value : input) {
        if ((value >> from) != 0) return false;
        acc = ((acc << from) | value) & maxacc;
        bits += from;
        while (bits >= to) {
            bits -= to;
            result.push_back(static_cast<uint8_t>((acc >> bits) & maxv));
        }
    }
    if (pad) {
        if (bits) result.push_back(static_cast<uint8_t>((acc << (to - bits)) & maxv));
    } else if (bits >= from || ((acc << (to - bits)) & maxv) != 0) {
        return false;
    }
    output.swap(result);
    return true;
}

bool ValidProgram(unsigned version, std::size_t len)
{
    return version <= 16 && len >= 2 && len <= 40 &&
           (version != 0 || len == 20 || len == 32);
}
} // namespace

std::string EncodeWitness(const std::string& hrp, unsigned version,
                          const std::vector<uint8_t>& program)
{
    if (!ValidProgram(version, program.size())) return {};
    std::vector<uint8_t> words;
    if (!Convert(program, 8, 5, true, words)) return {};
    words.insert(words.begin(), static_cast<uint8_t>(version));
    return bech32::EncodeWithEncoding(version == 0 ? bech32::Encoding::BECH32 :
                                                   bech32::Encoding::BECH32M, hrp, words);
}

bool DecodeWitness(const std::string& hrp, const std::string& address,
                   unsigned& version, std::vector<uint8_t>& program)
{
    version = 0;
    program.clear();
    const auto decoded = bech32::DecodeAny(address);
    if (decoded.encoding == bech32::Encoding::INVALID || decoded.hrp != hrp ||
        decoded.data.empty()) return false;
    const unsigned v = decoded.data.front();
    if (v > 16 || decoded.encoding != (v == 0 ? bech32::Encoding::BECH32 :
                                                bech32::Encoding::BECH32M)) return false;
    const std::vector<uint8_t> words(decoded.data.begin() + 1, decoded.data.end());
    std::vector<uint8_t> bytes;
    if (!Convert(words, 5, 8, false, bytes) || !ValidProgram(v, bytes.size())) return false;
    version = v;
    program.swap(bytes);
    return true;
}

std::string EncodeRegtest(const mldsa65::PublicKey& pub)
{
    mldsa65::KeyHash commitment{};
    if (!mldsa65::PublicKeyHash(pub, commitment)) return {};
    return EncodeWitness("rgrlc", 1, {commitment.begin(), commitment.end()});
}

bool DecodeRegtest(const std::string& address, mldsa65::KeyHash& commitment)
{
    commitment.fill(0);
    unsigned version = 0;
    std::vector<uint8_t> program;
    if (!DecodeWitness("rgrlc", address, version, program) ||
        version != 1 || program.size() != commitment.size()) return false;
    std::copy(program.begin(), program.end(), commitment.begin());
    return true;
}
} // namespace pq_address
