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

An existing chainstate that crosses activation without persisted 0.18.7 PQ
validation evidence is refused at startup, including after an old-client
downgrade or interrupted database flush. Full nodes can restart with
`-reindex-chainstate` to validate locally stored blocks; if block history
has been pruned, use `-reindex` to redownload and validate the blockchain.
Nodes upgraded before activation and continuously enforcing the new rules
do not need this rebuild, including normally operating pruned nodes.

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
