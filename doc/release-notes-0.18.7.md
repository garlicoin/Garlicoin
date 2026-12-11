Garlicoin Core 0.18.7 release notes
==================================

ML-DSA-65 post-quantum signatures
--------------------------------

This release contains the implementation of native witness v1/32 ML-DSA-65
signatures, but does not activate the new consensus rules on mainnet or
testnet. No mainnet activation height is scheduled. Existing legacy and
SegWit addresses, ordinary RPC calls and the default address type remain
supported. Upgrading to 0.18.7 is not a vote for or activation of the PQ
soft fork. A future activation requires a separate release decision.

PQ address generation, PQ signing and recovery are available only in an
explicitly configured regtest after confirmed activation and witness
enforcement. Use a fresh isolated regtest data directory with
`-regtestmldsaheight=<height>`. The wallet must be encrypted and unlocked
for PQ key operations. Do not send real GRLC to experimental PQ addresses
or manually constructed v1/32 outputs: mainnet does not enforce ML-DSA-65
signatures in this release.

The implementation retains activation-aware chainstate validation and
wallet compatibility safeguards for regtest and a potential future
mainnet deployment. This release does not establish mainnet activation
readiness; miner and economic infrastructure adoption must be evaluated
separately.

Wallet and RPC
--------------

The following PQ-specific features are for opted-in regtest only in 0.18.7.
Ordinary wallet fixes also apply on mainnet.

- Optional mldsa65 address type for getnewaddress and getrawchangeaddress.
- New RPCs: getpqaddressinfo, recoverpqkeys and signpqrawtransaction.
- PQ address creation, unlock, signing and routine keypool refill do not
  scan blocks. Fresh PQ initialization works on pruned nodes. Explicit
  recoverpqkeys count scans from activation, including for a ready pool.
  If required blocks are missing, recovery fails. While recovery is pending,
  PQ issuance and spending are blocked; ordinary wallet operations remain
  available. Recovery releases chain/wallet locks between individual blocks.
  New blocks extend the scan rather than restarting it; expanding lookahead
  repeats the selected history. A reorg invalidating the scanned endpoint
  or cancellation requires retry.
  Unusual manually constructed pre-activation payments are not covered by
  default recovery and were not protected by PQ consensus before activation;
  recoverpqkeys count true explicitly scans from genesis with full history.
  Automatic PQ change is used for applicable transactions, including
  dust-safe final fee adjustment. Wallet bumpfee does not support
  transactions spending ML-DSA-65 inputs; legacy-funded transactions
  retain fee bump support with activation-aware change dust checks.
- Outgoing wallet transactions are synchronously persisted together with
  their transaction-order counter before spending state or relay is updated.
  A database failure is reported to RPC/GUI, including with walletbroadcast
  disabled. Restart and inspect transaction history before retrying a failed
  write; if the wallet has PQ records, explicit recovery may be required.
- Unsigned fundrawtransaction selects only ordinary inputs and rejects
  explicitly supplied ML-DSA-65 inputs. For manually constructed PQ-only
  transactions use signpqrawtransaction. Automatic signed coin selection
  accounts for the PQ input limit and retries with a smaller PQ budget if
  other scripts exhaust the standard sigop budget. Explicit selections
  are not silently replaced.
- Activation-aware relay, dust and signature validation. Other unknown
  witness versions and lengths remain nonstandard. The additional PQ mempool
  scan on reorganization is now limited to loss of next-block PQ activation;
  ordinary mempool revalidation and recursive eviction are unchanged.
- Back up wallet.dat before upgrading and keep recent encrypted backups.
  Wallets containing PQ records cannot be opened by 0.18.6. Recovery from
  old backups depends on the encrypted wallet master key, lookahead and
  available chain history, not the legacy HD seed alone. After restoring ANY
  older encrypted wallet backup, run recoverpqkeys 1000 (increase lookahead
  if necessary) before PQ use. The software cannot always detect a restored
  backup; skipping recovery may hide funds and reissue earlier addresses.
  Keep recent encrypted wallet.dat backups. PQ recovery requires the wallet
  to remain unlocked; if interrupted, unlock and repeat the command.
- The implicit `-upgradewallet` option now uses the supported wallet format
  ceiling on the configured network, including existing PQ wallets. Explicit
  lower version limits still fail; ordinary wallets are not converted to PQ
  by this option.
- PQ recovery derives keys in cancellable batches; `abortrescan` can stop it.
  A partially recovered pool stays pending across restart until a successful
  `recoverpqkeys`. Routine PQ lookahead is capped at 1024 per branch; use
  explicit `recoverpqkeys` for larger lookahead (up to 100000 per branch).
  The ordinary keypool and existing larger PQ pools are not reduced.

Library API compatibility
-------------------------

- The libbitcoinconsensus API version has increased from 1 to 2. Existing verification function signatures and the legacy VERIFY_ALL flag mask remain unchanged. Consumers requiring exactly API version 1 may need updating. See [shared libraries](shared-libraries.md).

Dependencies and packages
-------------------------

- OpenSSL 3.5.10 LTS security update.
- Linux x86_64 and ARM64, Windows x86_64, macOS Intel and Apple Silicon.
- Verify SHA256SUMS. macOS packages remain unsigned and unnotarized.

Validation
----------

The RC series included NIST vectors, mutation and resource-limit tests,
isolated regtest activation, strict relay/dust policy, mixed-version P2P
and 0.18.6 wallet migration tests. Final builds require their own successful
release validation and PQ regression runs. The tagged release publisher
requires both successful workflows for the exact tag and commit, including
all six PQ jobs (native Apple Silicon and Windows runtime included).
Skipped, failed, cancelled or incomplete required jobs prevent publication.
These tests are not independent cryptographic or consensus certification.

Source: https://github.com/garlicoin/Garlicoin

Post-publication record (11 December 2026)
----------------------------------------

The published stable tag points to `5962e4d45a0a53f3c29ed3a7f7457fcde10149b5`. All eight [release validation jobs](https://github.com/garlicoin/Garlicoin/actions/runs/48264880772), including Intel → ARM64 → Intel wallet interchange, and all six [PQ regression jobs](https://github.com/garlicoin/Garlicoin/actions/runs/48264905612) passed. The [publisher](https://github.com/garlicoin/Garlicoin/actions/runs/48721776572) published nine packages and SHA256SUMS. This documentation follow-up does not modify the published tag or assets.
