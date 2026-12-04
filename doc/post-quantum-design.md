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
