// Copyright (c) 2017 Pieter Wuille
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Bech32 is a string encoding format used in newer address types.
// The output consists of a human-readable part (alphanumeric), a
// separator character (1), and a base32 data section, the last
// 6 characters of which are a checksum.
//
// For more information, see BIP 173.

#ifndef GARLICOIN_BECH32_H
#define GARLICOIN_BECH32_H

#include <stdint.h>
#include <utility>
#include <string>
#include <vector>

namespace bech32
{

/** Encode a Bech32 string. Returns the empty string in case of failure. */
std::string Encode(const std::string& hrp, const std::vector<uint8_t>& values);

/** Decode a Bech32 string. Returns (hrp, data). Empty hrp means failure. */
std::pair<std::string, std::vector<uint8_t>> Decode(const std::string& str);

// Explicit BIP350 API. The legacy two-argument Encode and Decode above
// remain Bech32-only until destination policy and consensus are reviewed.
enum class Encoding { INVALID, BECH32, BECH32M };

struct Decoded {
    Encoding encoding = Encoding::INVALID;
    std::string hrp;
    std::vector<uint8_t> data;
};

std::string EncodeWithEncoding(Encoding encoding, const std::string& hrp,
                               const std::vector<uint8_t>& values);
Decoded DecodeAny(const std::string& str);

} // namespace bech32

#endif // GARLICOIN_BECH32_H
