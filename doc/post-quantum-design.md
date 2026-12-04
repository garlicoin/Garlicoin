# Garlicoin post-quantum research — ML-DSA-65

Status: experimental, not a consensus proposal for deployment. Research branch only.
Do not use these keys to hold real funds. No mainnet, testnet, wallet, address or
consensus behavior is modified by this first increment.

## First increment

- Use the existing pinned OpenSSL 3.5.9 depends build and its default provider.
- Raw FIPS 204 ML-DSA-65 public keys (1952 bytes), signatures (3309 bytes),
  and 32-byte private seed generation/import/export for research.
- Pure ML-DSA with empty context, randomized signing, exact input sizes.
  SHA256(public key) is a proposed commitment, not an activated address.
- Standalone executable checks key restoration, sign/verify, rejection of
  wrong keys/messages/signatures/sizes, and NIST ACVP key generation known
  answers for both the public and expanded secret key. The test corpus is
  public synthetic data from ACVP-Server revision
  65370b861b96efd30dfe0daae607bde26a78a5c8 (v1.1.0.35).
- CI first targets Linux x86_64 and ARM64, using the project's pinned
  static libcrypto rather than the runner's system OpenSSL.
- The module is deliberately not in the normal Core build or Automake
  test suite yet. No runtime use, no wallet persistence. Seed ownership
  and secure storage require further review; callers must cleanse secrets.
  The standalone test's hex strings contain only public test fixtures.

## Required before the next stage

- Confirm CI results for the exact research commit.
- Add independent signature generation and verification KATs (including
  malformed signatures), cross-implementation differential testing and
  Windows/macOS native runtime validation. Add sanitizer and fuzz coverage.
- Review provider initialization, configuration isolation, error behavior,
  secret memory handling and reproducible dependency builds.
- Only then integrate the module into Core's build and test system.

## Later design topics (not finalized)

- New versioned witness program, possibly v1 with a 32-byte key commitment;
  Bech32m, strict activation-aware policy, fixed canonical witness layout,
  domain-separated transaction digest committing to relevant inputs and
  outputs, bounded validation cost and conservative fee economics.
- Existing legacy rules, stack limits and chain parameters remain unchanged.
  Old nodes cannot enforce the proposed new witness rules.
- Regtest activation/compatibility/reorg tests before testnet. Wallet key
  derivation, encryption, backup, RPC, GUI and migration require a separate
  design. No mainnet activation or use before independent review and
  explicit approval.

## References

- https://csrc.nist.gov/pubs/fips/204/final
- https://github.com/usnistgov/ACVP-Server/tree/65370b861b96efd30dfe0daae607bde26a78a5c8/gen-val/json-files/ML-DSA-keyGen-FIPS204
- https://docs.openssl.org/3.5/man7/EVP_PKEY-ML-DSA/
- https://docs.openssl.org/3.5/man7/EVP_SIGNATURE-ML-DSA/
- https://github.com/bitcoin/bips/blob/master/bip-0141.mediawiki
- https://github.com/bitcoin/bips/blob/master/bip-0350.mediawiki

## Second increment — expanded validation

The initial Linux x86_64 and ARM64 run 47309556297 passed. This increment
adds deterministic external pure ML-DSA-65 sigGen KATs and positive/negative
sigVer cases from the pinned NIST ACVP-Server revision
c719d09ba78c58c8a2083f0967c23fafb2e088bc. Test-only EVP operations support
the ACVP context and deterministic signing without exposing either in the
research wrapper. Randomized wrapper signatures are also checked via the
alternate EVP message interface; this is not an independent implementation.
Systematic malformed input tests and Linux ASan/UBSan cover the wrapper
and test code (the pinned libcrypto archive itself is not instrumented).

CI now attempts Linux x86_64/ARM64, macOS Intel/ARM64 native builds and
Windows cross-build with native execution of the same-run executable.
All use the pinned depends libcrypto. Results must be checked before the
next stage. This is not a FIPS certification, full fuzz campaign,
independent security audit or Core/consensus validation. No mainnet changes.

## Third increment — isolated BIP350 address codec

Expanded crypto validation passed in run 47311008451 on all five target
platforms. The next increment adds explicit Bech32/Bech32m encoding and
decoding to the existing bech32 module, preserving legacy API behavior
for valid Bech32 strings. The old Decode intentionally rejects Bech32m.
No changes to base58.cpp, wallet/RPC address acceptance, script execution,
mempool policy, consensus flags or chain parameters.

Research-only pq_address codec implements BIP350 version/checksum binding,
canonical bit conversion, program bounds and network HRP checking.
The high-level ML-DSA-65 encoder emits only rgrlc1p... using a 32-byte
SHA256(raw public key) commitment. The generic syntax codec may encode
other HRPs for tests; it does not confer any spending protection. Witness
v1 is not enforced yet, including on regtest. Do not fund these outputs.
The pre-existing legacy unknown-witness Bech32 behavior is deliberately
unchanged at this stage and must be addressed with activation-aware policy
in a later increment.

Tests cover BIP173/BIP350 checksum and witness vectors, wrong checksum
family, invalid padding/length/version, complete version/length matrix,
GRLC network prefixes, commitment roundtrip and single-character errors.
The existing five-platform research CI also runs these tests, and Linux
x86_64 additionally builds Core and runs existing Bech32/Base58 suites
plus a regression that rejects the new Bech32m recipients before activation.
The standalone address module is not linked into the normal Core build.

Before consensus implementation: inspect CI results; complete independent
ML-DSA differential verification and review provider/secret-memory handling;
specify canonical witness structure, transaction digest and validation
cost rules. No activation or release approved.
