Garlicoin Core 0.18.7 release notes
==================================

ML-DSA-65 post-quantum signatures
--------------------------------

This release introduces a fixed-height soft fork for native witness v1/32
ML-DSA-65 signatures on Garlicoin mainnet at block 6,860,000 (approximately
1 January 2027; the actual date depends on block production).
Miners and validating node operators should upgrade before that height.
Existing legacy and SegWit addresses and ordinary RPC calls remain supported.
Older nodes can follow valid blocks but cannot independently enforce the new
signature rules. Upgrade for full validation.

Do not request or send payments to post-quantum addresses before the
activation block is confirmed and witness rules are active. Wallet creation,
sending and spending are gated on confirmed activation. The default address
type is unchanged. ML-DSA-65 addresses use Bech32m (grlc1p...); creating them
requires an encrypted, unlocked wallet. Testnet remains disabled.
Regtest retains its isolated opt-in height.

Wallet and RPC
--------------

- Optional mldsa65 address type for getnewaddress and getrawchangeaddress.
- New RPCs: getpqaddressinfo, recoverpqkeys and signpqrawtransaction.
- PQ receive/change keypools are initialized only on explicit PQ address
  creation or recovery. Existing PQ wallets recover automatically on unlock.
  If recovery fails, ordinary wallet operations remain available while PQ
  spending and address creation require successful recovery. PQ recovery
  normally scans from the activation block (inclusive), not genesis.
  Pruned nodes can initialize or recover PQ if every block from activation
  is still available. If required blocks are missing, recovery fails.
  Unusual manually constructed pre-activation payments are not covered by
  default recovery and were not protected by PQ consensus before activation;
  recoverpqkeys count true explicitly scans from genesis with full history.
  Automatic PQ change is used for applicable transactions.
- Activation-aware relay, dust and signature validation. Other unknown
  witness versions and lengths remain nonstandard.
- Back up wallet.dat before upgrading and keep recent encrypted backups.
  Wallets containing PQ records cannot be opened by 0.18.6. Recovery from
  old backups depends on the encrypted wallet master key, lookahead and
  available chain history, not the legacy HD seed alone. A backup without PQ
  records requires explicit recovery with recoverpqkeys or first PQ address
  creation. Keep recent encrypted wallet.dat backups.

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
release validation and PQ regression runs. These tests are not independent
cryptographic or consensus certification.

Source: https://github.com/garlicoin/Garlicoin
