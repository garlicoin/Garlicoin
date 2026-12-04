// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
// Experimental encoding only. These outputs are NOT protected by consensus.
#ifndef GARLICOIN_CRYPTO_PQ_ADDRESS_H
#define GARLICOIN_CRYPTO_PQ_ADDRESS_H

#include "crypto/mldsa.h"
#include <cstdint>
#include <string>
#include <vector>

namespace pq_address {
// Research-only BIP350 witness codec, including v0 for regression tests.
// The generic codec checks syntax, NOT whether spending rules are active.
std::string EncodeWitness(const std::string& hrp, unsigned version,
                          const std::vector<uint8_t>& program);
bool DecodeWitness(const std::string& hrp, const std::string& address,
                   unsigned& version, std::vector<uint8_t>& program);

// Only regtest HRP is available from the experimental ML-DSA address API.
// Never fund these outputs: witness v1 is not yet enforced even on regtest.
std::string EncodeRegtest(const mldsa65::PublicKey& pub);
bool DecodeRegtest(const std::string& address, mldsa65::KeyHash& commitment);
} // namespace pq_address
#endif
