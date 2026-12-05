Garlicoin Core 0.18.7-rc2 release notes
=====================================

**Experimental release candidate — not a stable release.**

This candidate includes the research implementation of ML-DSA-65
post-quantum signatures, developed on research/ml-dsa-65. Its purpose
is practical compatibility testing of the existing Garlicoin mainnet.

Mainnet activation is explicitly disabled (MLDSA65Height = -1).
No activation height has been selected. Existing mainnet consensus rules
remain in force. New post-quantum addresses and spending are not enabled
on mainnet. Do not send funds to experimental witness outputs.

Changes since RC1
-----------------

- Recognizes native witness v1/32 ML-DSA-65 outputs as standard only
  when the next block enforces the new signature rules. Other unknown
  witness versions and lengths remain nonstandard.
- Uses a shared conservative PQ dust calculation in relay and wallet
  policy, including the relay dust floor for automatic PQ change.
- Adds strict-standardness two-node regtest coverage for funding,
  P2P relay, dust rejection, activation-boundary reorgs, signed spending
  and automatic PQ change. Research CI passed all five jobs for the
  policy follow-up (run 47532444913).
- Includes the release publisher fix from master (#88).
- No changes to the ML-DSA-65 consensus rules or activation height.

Changes inherited from RC1
--------------------------

- Adds ML-DSA-65 research support using the pinned OpenSSL 3.5.9 dependency,
  Bech32m witness address handling and opt-in regtest validation.
- Adds separate mainnet and regtest signature and wallet derivation domains.
- Adds automated NIST vector, negative, resource-limit, wallet recovery,
  legacy compatibility and wallet migration tests.
- Leaves existing mainnet address generation and normal spending unchanged
  by design; real mainnet compatibility testing is the purpose of this RC.

Testing precautions
-------------------

- Back up wallet.dat with the current stable 0.18.6 client before testing.
- Use a separate data directory and a disposable copy of any wallet.
  Do not point the candidate at a running production node's data directory.
- Test synchronization, restart, GUI, legacy addresses and ordinary wallet
  operations; do not use real funds to test experimental PQ functionality.
- Experimental PQ wallet records on regtest are not compatible with 0.18.6.
- This candidate is not a recommendation for miners, exchanges or production
  wallets to upgrade. Stable 0.18.6 remains the recommended production release.
- Green research CI is not independent cryptographic or consensus certification.
  Activated-mainnet testing, independent review, historical witness-output
  review and miner readiness remain outstanding.

Packages
--------

Linux x86_64 and ARM64, Windows x86_64, macOS Intel and Apple Silicon.
Verify SHA256SUMS. macOS packages remain unsigned and unnotarized.
Publication is conditional on the existing exact-tag release validation.

Source: https://github.com/garlicoin/Garlicoin
