// Copyright (c) 2026 The Garlicoin Core developers
// Distributed under the MIT software license, see COPYING.
// Standalone research executable, deliberately not linked into Garlicoin Core.
#include "crypto/mldsa.h"
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/params.h>
#include <vector>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iomanip>
#include <random>
#include <thread>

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

// ACVP fixtures contain public synthetic test keys only. Deterministic
// signing and expanded private-key import are deliberately test-only.
using Bytes = std::vector<unsigned char>;
using PkeyCtx = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
using SigAlg = std::unique_ptr<EVP_SIGNATURE, decltype(&EVP_SIGNATURE_free)>;

static Bytes VariableHex(const std::string& str)
{
    if (str == "-") return {};
    Require(str.size() % 2 == 0, "even hex length");
    Bytes out(str.size()/2);
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = (Nibble(str[2*i]) << 4) | Nibble(str[2*i+1]);
    return out;
}

static unsigned char* Data(Bytes& bytes)
{
    static unsigned char empty = 0;
    return bytes.empty() ? &empty : bytes.data();
}

static Key FixtureKey(Bytes& pub, Bytes* priv)
{
    Key result(nullptr, EVP_PKEY_free);
    if (pub.size() != PUBLIC_KEY_SIZE) return result;
    PkeyCtx ctx(EVP_PKEY_CTX_new_from_name(nullptr, "ML-DSA-65", "provider=default"), EVP_PKEY_CTX_free);
    Require(bool(ctx) && EVP_PKEY_fromdata_init(ctx.get()) == 1, "fixture key init");
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, Data(pub), pub.size()),
        priv ? OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PRIV_KEY, Data(*priv), priv->size())
             : OSSL_PARAM_construct_end(),
        OSSL_PARAM_construct_end()
    };
    EVP_PKEY* raw = nullptr;
    const int ok = EVP_PKEY_fromdata(ctx.get(), &raw, priv ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, params);
    result.reset(raw);
    if (ok != 1) result.reset();
    return result;
}

static bool VerifyFixture(Bytes& pub, Bytes& msg, Bytes& context, Bytes& sig)
{
    if (pub.size() != PUBLIC_KEY_SIZE || sig.size() != SIGNATURE_SIZE || context.size() > 255) return false;
    Key key = FixtureKey(pub, nullptr);
    if (!key) return false;
    PkeyCtx ctx(EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), "provider=default"), EVP_PKEY_CTX_free);
    SigAlg alg(EVP_SIGNATURE_fetch(nullptr, "ML-DSA-65", "provider=default"), EVP_SIGNATURE_free);
    Require(bool(ctx) && bool(alg), "verification context");
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_SIGNATURE_PARAM_CONTEXT_STRING, Data(context), context.size()),
        OSSL_PARAM_construct_end()
    };
    Require(EVP_PKEY_verify_message_init(ctx.get(), alg.get(), params) == 1, "verification init");
    return EVP_PKEY_verify(ctx.get(), Data(sig), sig.size(), Data(msg), msg.size()) == 1;
}

static void SignatureKats(const char* gen_path, const char* ver_path)
{
    std::ifstream gen(gen_path), ver(ver_path);
    Require(bool(gen) && bool(ver), "open signature fixtures");
    std::string id, pk, sk, message, context, signature;
    unsigned generated = 0, positive = 0, negative = 0, empty_context = 0;
    while (gen >> id) {
        Require(bool(gen >> pk >> sk >> message >> context >> signature), "complete sigGen fixture");
        auto pub = VariableHex(pk), priv = VariableHex(sk), msg = VariableHex(message);
        auto domain = VariableHex(context), expected = VariableHex(signature);
        Require(priv.size() == 4032 && expected.size() == SIGNATURE_SIZE && domain.size() <= 255, "sigGen lengths");
        Key key = FixtureKey(pub, &priv);
        OPENSSL_cleanse(priv.data(), priv.size());
        Require(bool(key), "expanded fixture key import");
        PkeyCtx ctx(EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), "provider=default"), EVP_PKEY_CTX_free);
        SigAlg alg(EVP_SIGNATURE_fetch(nullptr, "ML-DSA-65", "provider=default"), EVP_SIGNATURE_free);
        int deterministic = 1;
        OSSL_PARAM params[] = {
            OSSL_PARAM_construct_octet_string(OSSL_SIGNATURE_PARAM_CONTEXT_STRING, Data(domain), domain.size()),
            OSSL_PARAM_construct_int(OSSL_SIGNATURE_PARAM_DETERMINISTIC, &deterministic),
            OSSL_PARAM_construct_end()
        };
        Require(bool(ctx) && bool(alg) && EVP_PKEY_sign_message_init(ctx.get(), alg.get(), params) == 1, "deterministic test init");
        Bytes actual(SIGNATURE_SIZE);
        std::size_t len = actual.size();
        Require(EVP_PKEY_sign(ctx.get(), actual.data(), &len, Data(msg), msg.size()) == 1 &&
                len == actual.size() && actual == expected, "NIST deterministic signature");
        Require(VerifyFixture(pub, msg, domain, expected), "NIST signature verifies");
        if (domain.empty()) {
            Require(Verify(pub.data(), pub.size(), Data(msg), msg.size(), expected.data(), expected.size()),
                    "wrapper verifies external empty-context signature");
            ++empty_context;
        }
        // Exercise the production-style randomized wrapper with independent
        // NIST key material. The fixture verifier uses a different EVP path.
        Signature randomized{};
        Bytes empty;
        Require(Sign(key, Data(msg), msg.size(), randomized), "wrapper signs NIST key");
        Bytes rand_sig(randomized.begin(), randomized.end());
        Require(VerifyFixture(pub, msg, empty, rand_sig), "external EVP path verifies wrapper signature");
        ++generated;
    }
    Require(gen.eof() && generated > 0, "nonempty sigGen");
    unsigned passed;
    while (ver >> id) {
        Require(bool(ver >> passed >> pk >> message >> context >> signature) && passed <= 1, "complete sigVer fixture");
        auto pub = VariableHex(pk), msg = VariableHex(message), domain = VariableHex(context), sig = VariableHex(signature);
        const bool ok = VerifyFixture(pub, msg, domain, sig);
        if (ok != bool(passed)) std::cerr << "sigVer tcId=" << id << '\n';
        Require(ok == bool(passed), "NIST sigVer expected result");
        if (domain.empty()) {
            Require(Verify(Data(pub), pub.size(), Data(msg), msg.size(), Data(sig), sig.size()) == bool(passed),
                    "wrapper sigVer empty context");
            ++empty_context;
        }
        if (passed) ++positive; else ++negative;
    }
    Require(ver.eof() && positive && negative, "positive and negative sigVer cases");
    std::cout << "PASS: " << generated << " deterministic sigGen; " << positive
              << " positive and " << negative << " negative sigVer; "
              << empty_context << " external empty-context wrapper cases\n";
}

static void MalformedInputs()
{
    Key key = Generate();
    PublicKey pub{};
    Signature sig{};
    Bytes message(32, 7);
    Require(bool(key) && ExportPublic(key, pub) && Sign(key, Data(message), message.size(), sig), "malformed fixture");
    // Deterministic bit flips across signature regions, including hint encoding.
    for (std::size_t i = 0; i < sig.size(); i += 29) {
        auto changed = sig;
        changed[i] ^= 0x80;
        Require(VerifyDetailed(pub.data(), pub.size(), Data(message), message.size(), changed.data(), changed.size()) == VerifyResult::INVALID,
                "mutated signature must be INVALID, not INTERNAL_ERROR");
    }
    for (std::size_t i = 0; i < pub.size(); i += 43) {
        auto changed = pub;
        changed[i] ^= 1;
        Require(VerifyDetailed(changed.data(), changed.size(), Data(message), message.size(), sig.data(), sig.size()) == VerifyResult::INVALID,
                "mutated public key must be INVALID, not INTERNAL_ERROR");
    }
    Require(!Verify(pub.data(), pub.size(), nullptr, message.size(), sig.data(), sig.size()), "null message");
    Require(VerificationSelfTest(), "startup NIST known-answer verification");
    Require(EVP_set_default_properties(nullptr, "fips=yes") == 1, "set incompatible provider property");
    Require(VerifyDetailed(pub.data(), pub.size(), Data(message), message.size(), sig.data(), sig.size()) == VerifyResult::INTERNAL_ERROR,
            "backend unavailable classified as internal error");
    Require(!VerificationSelfTest(), "startup self-test fails without backend");
    Require(EVP_set_default_properties(nullptr, nullptr) == 1, "restore default properties");
    Require(VerificationSelfTest(), "startup self-test recovers");
    Require(VerifyDetailed(pub.data(), pub.size(), Data(message), message.size(), sig.data(), sig.size()) == VerifyResult::VALID,
            "backend restored");
    std::cout << "PASS: systematic malformed inputs, startup KAT and backend failure classification\n";
}

// All benchmark keys are public disposable fixtures. No wallet access.
struct PQSample {
    PublicKey pub{};
    Signature sig{};
    std::array<unsigned char, 32> msg{};
};

static std::vector<PQSample> Samples(std::size_t count)
{
    std::vector<PQSample> samples(count);
    for (std::size_t i = 0; i < count; ++i) {
        Seed seed{};
        seed[0] = 0x71;
        seed[1] = static_cast<unsigned char>(i);
        seed[2] = static_cast<unsigned char>(i >> 8);
        auto key = FromSeed(seed);
        OPENSSL_cleanse(seed.data(), seed.size());
        samples[i].msg[0] = static_cast<unsigned char>(i);
        Require(bool(key) && ExportPublic(key, samples[i].pub) &&
                Sign(key, samples[i].msg.data(), samples[i].msg.size(), samples[i].sig), "benchmark fixture");
    }
    return samples;
}

static VerifyResult CheckSample(const PQSample& x)
{
    return VerifyDetailed(x.pub.data(), x.pub.size(), x.msg.data(), x.msg.size(), x.sig.data(), x.sig.size());
}

// Bounded reproducible mutation campaign, not an exhaustive fuzzer.
static void MutationStress()
{
    auto samples = Samples(8);
    std::mt19937 rng(0x47524c43U);
    for (unsigned i = 0; i < 2048; ++i) {
        auto x = samples[i % samples.size()];
        const unsigned mode = i % 8;
        std::size_t pklen = x.pub.size(), siglen = x.sig.size();
        switch (mode) {
        case 0: x.sig[rng() % x.sig.size()] ^= (1U << (rng() % 8)); break;
        case 1: x.pub[rng() % x.pub.size()] ^= (1U << (rng() % 8)); break;
        case 2: x.msg[rng() % x.msg.size()] ^= (1U << (rng() % 8)); break;
        case 3: pklen = rng() % x.pub.size(); break;
        case 4: siglen = rng() % x.sig.size(); break;
        case 5: siglen += 1 + rng() % 32; break;
        case 6: pklen += 1 + rng() % 32; break;
        case 7: for (auto& b : x.sig) b = static_cast<unsigned char>(rng()); break;
        }
        Require(VerifyDetailed(x.pub.data(), pklen, x.msg.data(), x.msg.size(), x.sig.data(), siglen) ==
                VerifyResult::INVALID, "mutated input is invalid, not a local failure");
        if (i % 64 == 0) Require(CheckSample(samples[i % samples.size()]) == VerifyResult::VALID, "valid control after mutation");
    }
    // Real concurrent provider calls, each with its own local EVP context
    // and error queue. No property changes while workers are running.
    std::atomic<bool> ok{true};
    std::vector<std::thread> workers;
    for (unsigned thread = 0; thread < 4; ++thread) {
        workers.emplace_back([&, thread] {
            for (unsigned i = 0; i < 256; ++i) {
                auto x = samples[(i + thread) % samples.size()];
                if (CheckSample(x) != VerifyResult::VALID) ok.store(false);
                x.msg[0] ^= 1;
                if (CheckSample(x) != VerifyResult::INVALID) ok.store(false);
            }
        });
    }
    for (auto& worker : workers) worker.join();
    Require(ok.load(), "parallel valid/invalid verification");
    std::cout << "PASS: 2048 deterministic mutations and 2048 concurrent verification calls\n";
}

template<typename F>
static void Measure(const char* label, unsigned count, F operation)
{
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    operation(); // warmup
    for (unsigned round = 0; round < 21; ++round) {
        const auto start = Clock::now();
        operation();
        const auto stop = Clock::now();
        times.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
    }
    std::sort(times.begin(), times.end());
    const double median = times[10];
    // nearest-rank p95 of 21 samples = 20th sorted observation.
    std::cout << "BENCH," << label << ',' << count << ',' << std::fixed << std::setprecision(3)
              << median << ',' << times[19] << ',' << times.back() << ','
              << median / count << ',' << (count * 1e6 / median) << '\n';
}

static void Benchmarks()
{
    auto samples = Samples(80);
    auto wrong = samples;
    for (auto& x : wrong) x.msg[0] ^= 1;
    std::cout << "BENCH_HEADER,case,operations_per_batch,p50_batch_us,p95_batch_us,max_batch_us,p50_amortized_us,operations_per_second\n";
    Measure("keygen_public_commitment", 80, [&] {
        for (unsigned i = 0; i < 80; ++i) {
            Seed seed{};
            seed[0] = static_cast<unsigned char>(i);
            auto key = FromSeed(seed);
            OPENSSL_cleanse(seed.data(), seed.size());
            PublicKey pub{};
            KeyHash hash{};
            Require(bool(key) && ExportPublic(key, pub) && PublicKeyHash(pub, hash), "bench keygen");
        }
    });
    Seed seed{};
    auto key = FromSeed(seed);
    OPENSSL_cleanse(seed.data(), seed.size());
    Require(bool(key), "bench signing key");
    Measure("sign", 80, [&] {
        for (const auto& x : samples) {
            Signature signature{};
            Require(Sign(key, x.msg.data(), x.msg.size(), signature), "bench sign");
        }
    });
    Measure("verify_valid_80_serial", 80, [&] {
        for (const auto& x : samples) Require(CheckSample(x) == VerifyResult::VALID, "bench valid");
    });
    Measure("verify_wrong_message_80_serial", 80, [&] {
        for (const auto& x : wrong) Require(CheckSample(x) == VerifyResult::INVALID, "bench wrong message");
    });
    Measure("verify_bad_length_80_serial", 80, [&] {
        for (const auto& x : samples)
            Require(VerifyDetailed(x.pub.data(), x.pub.size(), x.msg.data(), x.msg.size(), x.sig.data(), x.sig.size()-1) == VerifyResult::INVALID, "bench length");
    });
    for (unsigned count : {2U, 4U}) {
        Measure(count == 2 ? "verify_valid_80_threads2" : "verify_valid_80_threads4", 80, [&] {
            std::atomic<bool> ok{true};
            std::vector<std::thread> workers;
            for (unsigned thread = 0; thread < count; ++thread) {
                workers.emplace_back([&, thread] {
                    for (std::size_t i = thread; i < samples.size(); i += count)
                        if (CheckSample(samples[i]) != VerifyResult::VALID) ok.store(false);
                });
            }
            for (auto& worker : workers) worker.join();
            Require(ok.load(), "bench threaded verify");
        });
    }
    std::cout << "PASS: benchmark batches (timings informational, no hardware-dependent threshold)\n";
}

void RunAddressTests();

// Synthetic key for the isolated functional test only; never use for funds.
static int RegtestFixture(const std::string& command, const char* message)
{
    Seed seed{};
    seed.fill(0x42);
    Key key = FromSeed(seed);
    Require(bool(key), "regtest fixture key");
    auto print = [](const unsigned char* bytes, std::size_t len) {
        const char* hex = "0123456789abcdef";
        for (std::size_t i = 0; i < len; ++i)
            std::cout << hex[bytes[i] >> 4] << hex[bytes[i] & 15];
        std::cout << '\n';
    };
    if (command == "--regtest-pubkey") {
        PublicKey pub{};
        Require(ExportPublic(key, pub), "fixture pubkey");
        print(pub.data(), pub.size());
    } else {
        const auto digest = Hex<32>(message);
        Signature sig{};
        Require(Sign(key, digest.data(), digest.size(), sig), "fixture signature");
        print(sig.data(), sig.size());
    }
    return 0;
}

// Run in a fresh process: OpenSSL memory hooks must be installed before
// its first allocation. No test hooks are linked into the node.
static bool fault_armed = false;
static bool fault_hit = false;
static std::size_t largest_allocation = 0;
static std::size_t fail_size = 0;

static bool AllocationFails(std::size_t size)
{
    if (!fault_armed) return false;
    if (size > largest_allocation) largest_allocation = size;
    if (fail_size && size == fail_size && !fault_hit) {
        fault_hit = true;
        return true;
    }
    return false;
}

static void* FaultMalloc(std::size_t size, const char*, int)
{
    return AllocationFails(size) ? nullptr : std::malloc(size);
}

static void* FaultRealloc(void* ptr, std::size_t size, const char*, int)
{
    return AllocationFails(size) ? nullptr : std::realloc(ptr, size);
}

static void FaultFree(void* ptr, const char*, int)
{
    std::free(ptr);
}

static void BackendAllocationFault()
{
    Require(CRYPTO_set_mem_functions(FaultMalloc, FaultRealloc, FaultFree) == 1,
            "install isolated allocation hooks before OpenSSL initialization");
    Key key = Generate();
    PublicKey pub{};
    Signature sig{};
    Bytes msg(32, 7);
    Require(bool(key) && ExportPublic(key, pub) &&
            Sign(key, Data(msg), msg.size(), sig), "allocation fault fixture");
    auto verify = [&]() {
        return VerifyDetailed(pub.data(), pub.size(), Data(msg), msg.size(),
                              sig.data(), sig.size());
    };
    Require(verify() == VerifyResult::VALID, "warm verification");
    fault_armed = true;
    const auto baseline = verify();
    fault_armed = false;
    Require(baseline == VerifyResult::VALID, "baseline verification");
    // OpenSSL 3.5.10 ml_dsa_verify_internal allocates the temporary
    // polynomial workspace in a single large allocation (ML-DSA-65).
    const std::size_t workspace = 6 * 128 + 1024 * (1 + 2 * 6 + 5 + 6 * 5 + 6 + 5);
    Require(largest_allocation == workspace, "observed pinned provider workspace allocation");
    fail_size = workspace;
    fault_armed = true;
    const auto failed = verify();
    fault_armed = false;
    Require(fault_hit, "real provider allocation was failed");
    Require(failed == VerifyResult::INTERNAL_ERROR, "provider allocation failure is not a negative verdict");
    Require(verify() == VerifyResult::VALID, "verification recovers after failure");
    sig[0] ^= 1;
    Require(verify() == VerifyResult::INVALID, "ordinary negative verdict remains invalid");
    Require(VerificationSelfTest(), "provider contract self-test after failure");
    std::cout << "PASS: actual provider allocation fault and recovery\n";
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string(argv[1]) == "--backend-faults") {
        BackendAllocationFault();
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--stress") {
        MutationStress();
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--benchmark") {
        Benchmarks();
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--regtest-pubkey")
        return RegtestFixture(argv[1], nullptr);
    if (argc == 3 && std::string(argv[1]) == "--regtest-sign")
        return RegtestFixture(argv[1], argv[2]);
    Require(argc == 4, "usage: mldsa_tests KEYGEN SIGGEN SIGVER");
    Smoke();
    KeygenKats(argv[1]);
    SignatureKats(argv[2], argv[3]);
    MalformedInputs();
    RunAddressTests();
    return 0;
}
