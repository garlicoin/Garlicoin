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

## Fourth increment — opt-in regtest block consensus prototype

Address validation passed in run 47313631581 on all five target platforms.
This experiment adds internal flag SCRIPT_VERIFY_MLDSA65, selected only
for a regtest chain explicitly started with -regtestmldsaheight=<height>
(default disabled). Use disposable isolated regtest datadirs and never
change this setting on an existing experimental chain. Mainnet and testnet
parameters stay disabled. Normal regtest remains unchanged by default.

Research specification (not a mainnet proposal):

- Native witness v1, exactly 32-byte SHA256(raw ML-DSA-65 public key).
- Empty scriptSig; exactly two witness items: raw signature (3309 bytes),
  then raw public key (1952 bytes). No appended sighash byte or optional
  fields. Verify the SHA256 commitment before verifying the signature.
- Fixed SIGHASH_ALL only. Inner digest is BIP143 double SHA256 using the
  actual native witness scriptPubKey as scriptCode and current prevout
  amount. Outer digest is double SHA256 of CompactSize-prefixed ASCII
  "Garlicoin/PQ/ML-DSA-65/regtest/v1" followed by the 32 raw inner digest
  bytes (not reversed display hex). Pure ML-DSA, empty context, signs the
  outer digest bytes. All input outpoints/sequences and outputs are bound
  via BIP143, as are the current input's amount/script and locktime.
  Other inputs' amounts/scripts are not separately committed; their
  outpoints commit to previous transactions. Review this design before
  production, including cross-network replay and signing-device concerns.
- Native-only: reject P2SH-wrapped v1/32 programs under the experiment flag.
  Other witness versions/program lengths and legacy rules stay unchanged.
- Preliminary conservative 1000 sigop cost units per v1/32 input under
  this flag, hence at most 80 per block before other sigops/weight.
  Benchmark before any production parameter selection. Legacy stack size
  and block weight remain unchanged. No PQ signature cache added; existing
  full-script cache keys already include the flag and witness hash.
- Block validation only. Experimental nodes retain the unknown-witness
  spend relay policy even when promiscuous mempool flags are specified.
  No wallet, RPC, Bech32m recipient acceptance, mining-template admission
  or public libbitcoinconsensus API changes. Raw synthetic blocks only.
- Script checks cannot be skipped by assumevalid for active blocks.

Automated tests: direct interpreter tests check valid and invalid spends,
amount/output/sequence/locktime mutation, key/signature mutation, witness
arity, old-vs-new flags and sigop accounting. Functional test constructs
independently serialized digests and submits real synthetic regtest blocks
to two isolated nodes (same build, one opt-in and one disabled). Checks
preactivation unsigned spend, activation at 105, rejection and acceptance
of blocks, and rewind across activation. This comparator is not an actual
0.18.6 binary. Linux x86_64 runs Core tests; standalone crypto/address tests
remain on all five platforms. This increment must pass CI before further
integration. Independent crypto implementation comparison, provider
configuration/isolation and secret memory review, benchmarks/fuzzing,
full mempool and real legacy-node compatibility, and third-party review
are still pending. No mainnet activation or version bump.

### Regtest PoW fixture correction

Run 47316312308 passed Core compilation and focused unit tests, but the
functional test failed with high-hash during initial block generation.
The inherited Litecoin solver uses scrypt N=1024, whereas Garlicoin's
regtest calls scrypt with Nfactor=10 and N=1<<(Nfactor+1)=2048.
Use a local hashlib.scrypt N=2048, r=1, p=1 solver for the PQ functional
test, retain SHA256d block IDs, and print combined test logs on failure.
No Core PoW or PQ consensus rule changes. Revalidate via new CI run.

### Regtest DGW fixture correction

Run 47317887152 confirmed the scrypt correction: both nodes accepted
heights 1 through 45, then rejected height 46 with bad-diffbits.
Garlicoin GetNextWorkRequired invokes DarkGravityWave even on regtest;
the inherited fixed nBits is therefore incorrect. The PQ test now
computes each candidate's DGW target from its 45 actual ancestor headers,
including Core's fixed-width uint256 truncation, timespan bounds and
compact encoding. The synthetic chain uses 120-second timestamp spacing
in the past to reduce test mining work; height 46 has an explicit nBits
fixture. No change to production PoW or PQ consensus. The fixed-width
intermediate overflow in the existing DGW implementation is a separate
research concern, not altered here. Revalidate the functional test.

## Fifth increment — experimental activation-aware mempool and mining

The preceding block-only milestone passed in run 47319119977 attempt 2.
On explicitly opted-in regtest, native v1/32 funding and spending are
rejected by relay policy until the next candidate block is subject to
the new rule (tip >= activation height - 1 and SegWit active).
Once eligible, mempool script verification enforces ML-DSA-65, and the
same 1000 sigop cost units per PQ input are included in fee/size and
package/mining accounting before expensive verification. Existing
MAX_STANDARD_TX_SIGOPS_COST (16000) bounds a single admitted transaction
to at most 16 PQ inputs before other sigops; existing 80000 block limit
bounds the block. Experimental nodes cannot override these checks using
promiscuousmempoolflags. This is a conservative provisional resource
policy, not a benchmark-derived production limit.

The existing full-script cache check is adjusted for the next-block PQ
boundary. Reorg handling evicts premature native PQ funding/spending and
all dependent mempool transactions if the next block is no longer active.
No change to the block-level rules, activation setting, wallet/RPC
address acceptance or mainnet/testnet. This research policy targets
regtest's default nonstandard transaction allowance; production
standardness/Dust/fee policy remains to be designed.

The functional test adds a third node (same build and opt-in setting),
keeps the unactivated comparator isolated, checks preactivation funding
and spend policy, resurrection and descendant eviction across the
activation boundary, rejection of invalid/missing signatures, actual P2P
relay, getblocktemplate sigop cost and native generatetoaddress inclusion.
Existing DGW and scrypt fixture fixes retained. Linux x86_64 integrated
tests only; standalone five-platform checks remain. No independent audit,
full cross-platform Core validation or production deployment yet.

## Sixth increment — encrypted PQ wallet research

After successful mempool validation (47324210770), add a separate encrypted
key store to the existing BDB wallet. Only an encrypted, unlocked wallet on
explicitly opted-in regtest, after the activation block, may generate keys
through the RPC. No plaintext seed records, PQ keypool, HD or WIF export.
Each record pqkey65v1 is keyed by the raw 32-byte public-key SHA256
commitment and contains 12-byte random nonce, 32-byte seed ciphertext,
16-byte AES-256-GCM authentication tag. Key derivation is HMAC-SHA256 of
the existing wallet master key with fixed PQ-specific domain; AAD is the
commitment. Decryption authenticates before use and regenerates the key
to check the commitment. Seed copies use secure allocator and scoped
cleansing; OpenSSL provider internal allocations still require review.
Existing wallet passphrase KDF and master key encryption are unchanged.

Atomically persist key and minimum wallet version 180700 with synchronous
BDB commit. Existing 0.18.6 must reject that wallet; opt-in research
loader accepts this one experimental marker without changing client
version. Normal wallets remain unchanged. Preserve marker/key record in
key-only salvage; actual salvage/old-binary tests remain pending.
Explicitly refuse dumpwallet if PQ keys exist, since its old text format
cannot back up these seeds. Use full backupwallet after each new key;
HD seed alone cannot restore them.

Research-only RPCs: getnewaddress "" "mldsa65", getpqaddressinfo address
(known key and scriptPubKey, not balance), signpqrawtransaction hex
(all inputs confirmed native v1/32, owned, unsigned; max 16; no broadcast).
The normal address decoder, wallet IsMine, coin selection, balances,
sendtoaddress, automatic change, transaction history and Qt remain
unchanged. Never fund experimental addresses except disposable regtest.
Tests generate encrypted keys, lock/restart, change passphrase, restore
full BDB backup and sign/spend through existing raw RPC/mempool/mining.
Linux x86_64 now builds wallet-enabled Core with pinned BDB; other
platforms retain standalone crypto/address validation. All new behavior
requires CI verification and independent security review. No release,
mainnet/testnet activation, or client version bump.

## Seventh increment — experimental standard wallet integration and Qt receive

Encrypted key storage/restore passed in run 47328396856. This increment
uses the existing WitnessUnknown destination for native v1/32 Bech32m
only when regtest is explicitly opted in. Decode/encode identity stays
stable during rewind for BDB loading; send/generation checks require the
activation block. Old-checksum v1/32 aliases are rejected on opted-in
regtest; ordinary networks and other legacy address types retain behavior.
No production address activation.

Wallet ownership recognizes only native owned PQ commitments, not
P2SH-wrapped programs. Normal balance, history and listunspent use the
existing wallet transaction bookkeeping; automatic spending requires
confirmed PQ outputs and an active opt-in chain. New receiving addresses
are saved to the address book. getrawchangeaddress supports mldsa65.
Normal sendtoaddress can sign native PQ inputs (including mixed legacy
inputs), with dummy fixed-size witnesses for fee estimation and actual
sigop-adjusted virtual size, policy limit checked before signing.
A selected PQ input requires PQ change: a size placeholder is replaced
with a freshly generated, durably stored key before signing. An explicit
non-PQ change destination is refused. No fundrawtransaction with PQ
inputs, no generic signrawtransaction integration or fee bump for PQ
inputs yet. No unconfirmed PQ input selection. Existing HD backups
cannot restore independently random PQ keys; full backupwallet after
new receive/change keys remains essential. Conservative production dust
policy, selection optimization, GUI coin-control estimation and robust
HD/keypool design remain open.

Qt Receive dialog adds opt-in-regtest-only ML-DSA-65 checkbox using
wallet unlock and persisted destination generation; existing send
dialog shares standard wallet transaction construction. Warn about backup.
Existing Qt CI now runs on research branch as a separate build workflow;
not an automated interactive Qt end-to-end test. Functional Linux test
adds normal wallet receive, ownership, balance, listunspent, fee, send,
PQ change, mining and restart. All results pending. Full cross-platform
integrated Core, independent security audit, production relay/dust
policy and old release compatibility still required. No mainnet
activation or version bump.

Wallet-side PQ dust estimation additionally uses the provisional sigop-adjusted spend size on opted-in regtest. Relay dust policy is unchanged. Ordinary non-opted-in wallet coin availability and wrapped-script ownership remain unchanged.

## Eighth increment — PQ-01 local verification error handling

Static review found a local OpenSSL error could be interpreted as a
consensus-invalid signature. VerifyDetailed now distinguishes VALID,
INVALID and INTERNAL_ERROR. This is specifically based on the pinned
OpenSSL 3.5.9 source (crypto/ml_dsa/ml_dsa_sign.c, ml_dsa_encoders.c,
crypto/evp/m_sigver.c): correct-length public key encodings are all
decodable, import/init failure is local; verification returns zero for
invalid signatures and some failures, so inspect the per-thread error
queue. A generic EVP_R_PROVIDER_SIGNATURE_FAILURE alone with return 0
is the pinned provider's normal invalid-signature indication; a specific
error or unexpected return is internal. OpenSSL error queue is cleared
at the verification boundary. Silent provider failures with identical
return/error semantics cannot be distinguished by this wrapper alone;
independent implementation and deeper allocation failure tests remain
release gates. See https://docs.openssl.org/3.5/man3/EVP_DigestVerifyInit/
and https://github.com/openssl/openssl/tree/openssl-3.5.9 .

Use a separate script error for local backend failure. Inline CheckInputs
maps it to MODE_ERROR, skips retry/classification as invalid; queued
checks communicate via a per-ConnectBlock atomic flag (lifetime exceeds
queue controller). Node initiates shutdown on a local error; queue
completion checks that flag before reporting a consensus-invalid block.
No success caching on failure; no change to signature format, digest,
activation height or valid-block rules. A block independently invalid
for some other reason may still be rejected. No mainnet change.

Opt-in startup known-answer test verifies embedded public NIST ACVP
ML-DSA-65 pure empty-context deterministic sigGen tcId 45, then rejects
modified message and signature. Public test data only, no private key.
Standalone native tests verify tri-state malformed results and actual
provider lookup failure with incompatible OpenSSL default properties,
then restore the backend. A hidden local regtest-only fault injection
argument simulates failure after successful PQ verification to test
parallel queue/shutdown and restart acceptance of the identical valid
block without reconsiderblock/reindex. This test is not a real provider
allocation failure test. Previous regtest functionality remains in CI.
Independent review, fault injection within provider operations, and
cross-platform integrated validation are still required.

Queued checks record local failure without requesting shutdown from worker
threads; the per-block guard requests shutdown after the queue controller
drains the jobs (including early returns). Inline checks stop directly.
Tests additionally exercise the synchronous mempool error path before the
parallel block path, and verify failure logs for each individual attempt.


## PQ-02 — deterministic encrypted-wallet recovery (research only)

New keys supersede random-only generation above. Derive a 32-byte seed
as HMAC-SHA256(master, ASCII "Garlicoin/wallet/ML-DSA-65/derive/regtest/v1"
|| uint32_be(index)), without a NUL delimiter. Master is the existing
random 32-byte wallet encryption master, not a passphrase or EC key.
One sequence covers receive and change. Domain differs from wrapping.
The master persists across passphrase changes. An encrypted backup
before the first PQ address can recover later deterministic keys;
a backup before encryption cannot. Compromise of the master compromises
all derived keys. Existing KDF and memory handling need release review.

Persist the existing AES-GCM record, next exclusive counter
(pqnext65v1), and experimental minimum wallet version 180701 in one
synchronous BDB commit. Existing 180700 wallets and random keys stay
readable without rewriting. Earlier binaries reject the new marker.
Old random keys cannot be reconstructed; preserve their original
backups. Basic counter integrity checks do not replace PQ-08 fault,
missing-record and salvage tests.

Restore encrypted wallet.dat, unlock with its backup-time passphrase,
call recoverpqkeys COUNT (exclusive prefix [0,COUNT)), then
rescanblockchain 0 with complete block data. Record pq_next_index from
getwalletinfo separately; include ALL issued keys, even unused receive
and change addresses. This is explicit range recovery, not automatic
gap discovery. Do not generate or spend before recovery and rescan,
or a restored counter may cause address reuse. Up to 1024 additional
keys per call, 10000 total in this experiment; retry resumes, lower or
equal count is idempotent and never rolls back. Pruned history may
require another node. Labels and off-chain metadata are not recovered.
Retain regular encrypted backups. No seed export or mainnet support.

Tests include HMAC vectors, locked-wallet refusal, pre-PQ encrypted
backup restore, later receive and automatic change, passphrase change,
batch/idempotence, rescan, UTXO and balance equality, restart and spend.
Production automatic discovery/keypool/GUI recovery, independent
review, fault injection and migration validation remain open.
No consensus, activation or client version change.


## PQ-02 follow-up — automatic recovery (supersedes manual procedure)

Opt-in active regtest only. Unlock through RPC or Qt automatically derives
all 10000 public commitments of the existing v1 sequence if not already
stored, then scans the complete active chain and current mempool. This
is exhaustive over the deliberately bounded research namespace, not a
gap-limit heuristic. A failure to read history, derive keys, reserve the
scan or commit the public pool prevents successful unlock/issuance.
The public pool and experimental minversion 180702 are written in one
synchronous BDB transaction after the scan. Future unlocks rederive and
verify the pool once per process; no repeated full historical scan for
a stored pool. The pool is available while locked, including during
normal startup catch-up. New private children are derived on demand;
old encrypted per-key records remain readable. The pool reveals address
linkage to anyone with the wallet file; protect backups.

Before issuing a new address, advance past both the durable counter
and all matching outputs in retained wallet history (spent, pending and
disconnected included). Durably reserve the next index before return.
An address issued but never seen on-chain or in retained records cannot
be distinguished from an unused index in an older backup: such addresses
may be reissued after restoration. All remain recognized within the
pool, including late deposits, and do not require a separate index file.
The optional recoverpqkeys count RPC now reserves an explicit prefix
for advanced users who know their old issuance high-water mark, not a
required recovery step. No old random seed can be reconstructed from a
backup lacking it. Backups made before encryption cannot recover this
root. No mainnet support, consensus change, or client version bump.

Functional test restores a pre-unlock encrypted backup after a gap of
64 unused addresses and funded receive/change, without any recovery
RPC or rescan command. It compares exact UTXOs and balance, then restores
a second backup containing the public pool and verifies a subsequent
receive while locked, new issuance and actual spend. Full-pool creation
and verification cost, GUI responsiveness and failure injection remain
release-validation requirements; this bounded experiment is not a
production wallet design.


## PQ-02 — dynamic HD-style keypool (supersedes fixed pool)

The previous finite 10000-entry design is replaced with independent
receive/change lookahead windows, default 1000 per branch, configured
via the existing -keypool and keypoolrefill. Keep v1 seed derivation:
external child i uses index 2*i, internal child i uses 2*i+1. This
preserves the original deterministic key namespace. The practical
index limit is 2^31-1 children per branch; lookahead is capped at
100000 per branch in research. Used keys remain known. No fixed
10000-address issuance ceiling.

Each public child commitment is stored as pqchild65v2(index) with a
domain-separated HMAC-SHA256 tag of index and commitment under the
wallet encryption master. pqstate65v2 stores two exclusive issuance
cursors, two derived high-water marks, and a pending recovery flag.
New records, state and minversion 180703 commit atomically. Ordinary
unlock authenticates stored public entries once per process without
regenerating their ML-DSA keys; issuance and spending independently
derive and check the actual key. Legacy 180700 random encrypted
records, 180701 deterministic records and 180702 fixed pools remain
readable; migration preserves old indices, commitments and cursors.
Older backups without legacy pool records are subject to lookahead
discovery. Actual migration and corruption tests remain required.

Ordinary receive issuance and change issuance reserve their own
branch cursor and refill only missing keys before returning. Wallet
transaction discovery advances observed cursors and persists a
pending flag; refill while unlocked, or defer to unlock while locked.
On initial creation, migration, expanded lookahead or pending
recovery, scan complete history and mempool, repeating if discovery
extends the pool (including out-of-order historical payments).
Ordinary unlock with complete state does not rescan. A larger gap
than lookahead can hide addresses, as in the legacy HD wallet;
increase -keypool/keypoolrefill or optional recoverpqkeys lookahead
and keep recent encrypted backups. Never reissue observed addresses;
unobserved, previously issued addresses absent from an old backup
cannot be identified. Old random keys still need their original
backups. Current experiment continues to require unlocked issuance.
No consensus, activation or client version change.

Functional test uses a small 80-key window per branch to verify
dynamic refill across multiple windows, separate branch counters,
automatic backup restoration, exact UTXOs and late locked receipt.
Initial recovery still holds chain/wallet locks during complete
scan; GUI responsiveness, fault injection, real migration and
performance validation remain open.


## PQ-03 — persistent experimental activation configuration

Regtest directories are bound on startup to an explicit local ruleset
record, even when ML-DSA-65 is disabled (height -1). The canonical
record includes the genesis hash, schema version and configured height;
when opted in it also includes the ML-DSA-65 native-v1 ruleset identifier,
versionbits window/threshold and effective deployment parameters (after
-vbparams processing). Changing the height, omitting the opt-in flag,
enabling a previously bound disabled directory or changing those
deployment settings is a fatal startup error.

The independent LevelDB database regtest/pq-activation is synced before
initialization of the block index. A second identical record is synced
in blocks/index before any block processing. The independent database
is not wiped by -reindex, -reindex-chainstate or pruning; the old index
mirror is checked before any wipe. A mismatch fails directly, not via
the GUI's automatic database-rebuild prompt. Missing independent
metadata with an existing index mirror, unreadable metadata and an
unbound nonempty active index are rejected. Keep the independent
database with the chain data when copying or restoring a datadir.
A deliberate change of rules requires a fresh isolated regtest
directory. To recover a damaged index, retain the original independent
binding and verified block files; do not delete the activation record.

Opt-in on a pre-PQ-03 unbound existing regtest directory is refused,
even with -reindex; start fresh and validate/import blocks under the
chosen rules if needed. Ordinary unmarked legacy regtest data may be
bound with PQ disabled for backward compatibility, with a warning.
There is no reliable way to distinguish a historical unmarked
experimental chain from an ordinary one when both records are absent.
Never open those old experimental datadirs with PQ omitted. This is
protection against accidental configuration changes in this software,
not protection against arbitrary manual metadata replacement/deletion
or running an older binary which does not understand the records.
Future incompatible PQ rules must use a new ruleset identifier.
Mainnet/testnet, network activation, wallet format and client version
are unchanged.

Integrated regression covers disabled-to-enabled and enabled-to-disabled
startup, height and versionbits mismatch before and after activation,
mismatch with both reindex modes and prune settings, missing independent
record, unbound old block data and successful restart/reindex/prune-mode
startup under unchanged rules. Actual deletion of historical pruned
block files and crash/power-loss tests remain separate validation gates.


## PQ-04 — wallet secret lifetime and cleanup

Explicitly wipe the live wallet encryption master before releasing its
entire secure-allocator allocation on lock, replacement and teardown.
CBC decryption uses a secure temporary and never leaves old or
failed-decryption plaintext in the caller's output; removed padding
and unused PQ GCM plaintext tail are wiped before resize. Failed key
or passphrase setup invalidates the previous crypter context. KDF
scratch and SHA512 state, HMAC-SHA256/SHA512 key pads, intermediate
digests and hash states, AES key schedules and CBC scratch, and the
ML-DSA wrapper seed copy are explicitly cleansed. Existing PQ wallet
ScopedPQSeed and EVP key/context RAII remain in use. No derivation,
encryption, signature, wallet format or consensus change.

Passphrase change now relocks on failed temporary unlock paths,
checks the new KDF setup and database write, and stages the master
record before replacing the in-memory encrypted copy. Wallet encryption
relocks on error during HD/keypool regeneration. Qt wipes the owned
UTF-8 conversion buffer instead of creating a temporary std::string.
The original Qt text buffers and RPC/JSON parser request memory are
not guaranteed to be securely allocated or scrubbed.

Reviewed pinned OpenSSL 3.5.9 ml_dsa_key.c (key reset wipes private
polynomials, K, encoded secret and seed), ml_dsa_sign.c (clear_free
signing scratch, cleanse rho_prime), ml_dsa_kmgmt.c (generation
context entropy cleanup), ml_dsa_sig.c (signing randomness cleanup).
This is a source review of selected paths, not proof of complete
provider memory erasure. Compiler spills, stack/register copies,
provider internals and OS swapping/core dumps remain outside the
guarantee; encrypted wallet is not protection against arbitrary
process-memory access. No global OpenSSL secure-heap policy change.

Added wallet_crypto/secret_memory_cleanup to the integrated CI:
repeat unlock/lock, verify released master capacity, locked seed
derivation and wrong master rejection, invalid CBC padding/length,
stale output clearing and failed KDF/key initialization. Tests do not
read freed memory. Existing KATs and regtest passphrase-change/recovery
remain regression gates; deeper allocator instrumentation, optimized
binary analysis and crash/fault tests are still required.


## PQ-05 — external consensus library contract

The C API version is 2. Existing symbol names, argument layouts and
error numbers 0–5 are unchanged; two new errors distinguish local
verification/backend failure (6) and invalid buffer arguments (7).
The API returns exactly 1 for a valid script and 0 otherwise, including
unknown flags; previously unknown flags returned the nonzero enum value.
WITNESS requires P2SH; MLDSA65 requires WITNESS and P2SH, and the
amount-aware entry point. These invalid combinations are rejected
before script execution, rather than reaching an interpreter assertion
or silently omitting PQ validation.

Explicit VERIFY_MLDSA65 (1U << 16) selects the experimental native
v1/32 rule. Legacy VERIFY_ALL retains its API v1 numeric value and
pre-PQ semantics; VERIFY_ALL_MLDSA65 adds the new flag. The library
has no chain height, activation state or UTXO view. It is the caller's
responsibility to supply correct prevout amount/script and appropriate
flags, and to check API version before opting in. It does not validate
entire transactions, block limits, activation, policy or chain state.
Without the new flag the original future-witness semantics still
apply (including accepting an unsigned v1 program). No mainnet
activation or daemon consensus rule change.

API returns ERR_OK for invalid signatures/scripts, INTERNAL_ERROR
for SCRIPT_ERR_MLDSA65_INTERNAL or verification exceptions, and the
existing API error codes for invalid serialization/index/amount/flags.
Tests cover valid and mutated signatures/amount, legacy behavior,
flag dependencies, missing amount, bad serialization/index, null
buffers, null error pointer and real provider selection failure in
the statically linked unit test. Linux integrated CI also requires
an actual shared libbitcoinconsensus and loads its exported C ABI
via ctypes using independently serialized/signed functional fixtures.
Native external-library ABI testing on macOS/Windows/ARM and
comparison with an actual previously released library remain open.


## PQ-06 — pre-activation payment safety (local policy)

Keep address decoding, ownership and historical accounting independent
of height. User-facing payments use IsMLDSA65PaymentActive: the current
tip itself must have reached the configured PQ height and witness
enforcement must be active for both that tip and the next block.
This deliberately waits one block longer than next-block mempool
admission at the activation boundary. No activation/consensus rule,
mempool rule, or legacy non-opted-in future-witness behavior changes.

Guard native PQ output construction in createrawtransaction,
signrawtransaction, combinerawtransaction, wallet send/sendmany,
fundrawtransaction (including explicit change), fee bump creation
and local mining. Generic signing/combining of native PQ inputs
explicitly requires signpqrawtransaction instead. Local
generatetoaddress checks before entering the mining loop and checks
each candidate while holding the same chain lock used for its parent.
Wallet commit rechecks native outputs and wallet-known native inputs
before retaining the reserved change key, recording or broadcasting a
transaction, including if walletbroadcast is disabled. A reorg can
invalidate a previously prepared GUI transaction. Existing receive,
change and dedicated signing gates share the same activation predicate.
Qt checks payment preparation and refuses reopening a saved PQ payment
request while inactive. validateaddress and getpqaddressinfo retain
identity/ownership on opted-in chains and expose pq_payment_allowed
plus a warning when false. Generic address validation remains
syntactic, not a payment safety guarantee.

This is protection against accidental funding by the supported
client. It is not consensus enforcement of funding restrictions:
manually constructed blocks may still contain preactivation native
v1/32 outputs and their spends are not protected by ML-DSA before
activation. Existing raw relay policy uses next candidate block
rules; it intentionally still permits a valid signed raw transaction
at tip height activation-1. External miners, signers and old clients
must not fund PQ outputs before activation. P2SH wrapping remains
unsupported; arbitrary scripts that conceal a redeem script cannot
be identified from the output alone. No mainnet activation.

Integrated tests cover native address decoding/warnings while inactive,
rejection of receive/change, raw creation/signing/funding, wallet
send/sendmany and local mining before activation and at the boundary,
rejection again on rewind, legacy raw creation, active raw creation,
and actual active PQ coinbase. Existing synthetic block/mempool
boundary tests retained. Commit-time reorg, Qt interactive flows
and deeper external miner/old-binary tests remain release validation
items.


## PQ-07 — resource benchmarks and bounded adversarial regression

Standalone research executable supports --benchmark and --stress.
Benchmarks use 80 distinct disposable fixtures and 21 measured batches
after warmup: deterministic keygen plus public export/commitment,
randomized signing, valid verification, canonical signature with wrong
message (full verification path), short signature early reject, and
valid verification split over 2/4 threads (includes thread creation).
CSV-like log lines report p50/p95/max batch wall time, amortized
microseconds per operation and throughput. These are batch statistics,
not individual-request tail latency. Timings are informational, no
arbitrary runner-specific pass threshold. Native Linux x86_64/ARM64,
macOS Intel and Windows x86_64 report results; macOS ARM64 still
temporarily omitted due to runner availability.

Stress tests exercise 2048 reproducible mutations of public keys,
signatures, messages and lengths (including oversized lengths rejected
before access), interleaved valid controls, and 2048 valid/invalid
verification calls across four threads. Linux ASan/UBSan runs stress
as well as KATs; the pinned libcrypto archive itself is not instrumented.
This bounded mutation campaign is not continuous coverage-guided fuzzing.

Core unit tests exercise the real whole-transaction script execution
cache: preactivation success cannot authorize active unsigned spends,
valid witness cache hit, same txid with altered witness cannot hit,
partial failure not cached, lazy discard marking and no-store verification. PQ does not use the
ECDSA signature cache. Integrated regtest uses actual signed native
inputs to reject 17 vs accept 16 at the mempool boundary and reject
81 vs accept 80 at the block boundary, with elapsed RPC wall times.
The single 80-input block transaction is intentionally nonstandard;
its reorg must not repopulate the mempool. Existing 1000 sigop cost
and 80000/16000 block/standard transaction limits remain unchanged.

Benchmarks of isolated verification are not whole-node throughput or
DoS proofs. Actual slow/low-memory hardware, sustained adversarial
P2P load, provider-internal instrumentation, coverage-guided fuzzing,
full-script-cache pressure, and a real assumevalid-enabled deep-chain
test remain release validation items. Source review confirms enforcing
blocks force fScriptChecks=true despite assumevalid; existing functional
runs use -assumevalid=0 and do not exercise that optimization.
Do not reduce resource costs based on fast CI runners. No mainnet,
wallet format, activation or consensus changes.


## PQ-08 — wallet write failures and database recovery

PQ keypool state write failure latches the wallet against further PQ
issuance/signing until restart; this includes an uncertain commit result.
A failed transaction record write in a PQ wallet latches the same error,
marks recovery pending in memory and attempts to persist the pending
marker. Scanning stops and reports failure instead of clearing a
pending recovery when a wallet transaction was not persisted. If the
database cannot persist even that marker, explicit restore/rescan is
required; these changes cannot guarantee recovery from arbitrary disk
failure or deletion of data.

The hidden -regtestpqdbfault argument is accepted only in opted-in
regtest, with modes abort-state, abort-child, crash-before-commit,
crash-after-commit. It targets a nonpending state write with new child
records, not initialization. The first two abort an actual BDB
transaction after writing state or the first child. The latter two
abruptly exit the process with distinct nonzero statuses before/after
the synchronous commit, with no clean shutdown. These are isolated
test hooks, not simulated power loss or hardware corruption.

Functional CI verifies rejection without exposing an address, latch,
restart, unchanged committed cursors before commit, increment after
successful commit without returning an address, unchanged balance
and exact UTXO set, and real spending after recovery. Mock BDB unit
test forces duplicate child insertion after a preceding successful
write, verifies rollback and successful retry; structural loader tests
cover missing children, duplicate commitments, invalid counters and
missing downgrade marker. Existing old backup and passphrase recovery
regressions remain enabled.

Outstanding: actual older-release binary downgrade and salvage,
on-disk missing/altered-record fixtures, migration of 180700/1/2,
authenticated cursor rollback resistance, failure to persist the
recovery marker, physical storage faults and external security audit.
No wallet schema, derivation or consensus change. No mainnet activation.


## Published 0.18.6 mixed-version compatibility

The Linux x86_64 CI additionally downloads the actual published
0.18.6 release archive, pins its SHA-256 (d57049f6929c4927a1819344abe717fa083ec74a1bfd2c4f6e1345273711bfbf),
and launches its daemon alongside the research daemon on fresh
isolated regtest datadirs. No same-binary substitution. Native old
and new mining, P2P block synchronization, bidirectional legacy and
SegWit payment relay, old-mined activation block, new-mined PQ
funding/spend blocks, old mining after PQ blocks, restart and balance
persistence are asserted. The old daemon does not understand PQ
addresses or enforce PQ signatures; it is not required to relay PQ
transactions in its mempool. This tests valid-chain compatibility,
not deployment signaling or mainnet activation. Actual old wallet
file migration/downgrade and independent security audit remain
separate. No production source changes.


### Published 0.18.6 wallet migration

The same mixed-version regtest reuses its synchronized chain to migrate
actual plaintext and encrypted wallet.dat backups from the published
0.18.6 binary into the stopped research daemon. Exact confirmed,
unconfirmed and immature balance, UTXOs, transaction history, address
labels, ownership and legacy HD identity are compared at a fixed tip.
Legacy private-key possession is tested via message signatures, without
private-key export. The encrypted case verifies locked state, wrong
passphrase rejection, original passphrase, automatic PQ initialization
and preserved legacy state; it spends two specific old wallet nested/native SegWit UTXOs into
PQ, restarts, then spends the PQ output. Finally the actual published
0.18.6 binary must reject a copy of the migrated PQ wallet with the
newer-wallet diagnostic; the original old wallet is restored.

This covers normal HD BDB wallet migration, not arbitrary corrupt
wallet salvage, all historical formats, GUI migration, or mainnet
activation. Tests only; no production source change.


## Mainnet preparation (disabled, no activation decision)

Mainnet explicitly sets MLDSA65Height=-1; testnet remains disabled and
regtest keeps its existing bound opt-in height. There is no mainnet
height CLI override. Mainnet and regtest signature domains are distinct:
Garlicoin/PQ/ML-DSA-65/mainnet/v1 versus the unchanged regtest/v1.
Script flag bit 16 selects PQ verification, bit 17 selects the mainnet
domain and requires bit 16. The verification cache includes both flags.
The external consensus API keeps its legacy and regtest masks unchanged
and adds an explicit mainnet mask; the caller must select rules from the
chain, not infer activation from a flag. Independent Python digest tests
and C++ tests verify cross-domain rejection in both directions.

Mainnet deterministic seed and child-tag domains use mainnet/v1 and
mainnet/v2, respectively; regtest retains its original HMAC domains.
Mainnet HD PQ wallet format marker 180704 is distinct from research
180700–180703, which are rejected on mainnet even if activated later.
The existing legacy wallet format and all client version numbers remain
unchanged. Native address introspection uses the selected chain HRP;
mainnet PQ Bech32m remains unavailable while height=-1. No existing
regtest signature or wallet derivation is reinterpreted.

Before any activation commit: review historical mainnet v1/32 UTXOs
and witness activation, finalize the domain/format and consensus review,
measure actual miner readiness and agree a common height with adequate
lead time. Test the final activated rules and disabled-client upgrade
on disposable data. The mainnet deployment, actual mainnet wallet
migration and production security validation are NOT approved or proven
by this preparation. No change to master or release version.

## Activation-aware standard relay follow-up (mainnet remains disabled)

Strict policy admits only native witness v1/32 outputs when witness and the
next-block ML-DSA-65 rules are active. Other unknown witness programs remain
nonstandard. The wallet still requires confirmed activation before creating
PQ payments. PQ dust uses the existing conservative 1000-sigop spend-cost
estimate in both wallet and relay; legacy thresholds are unchanged. Wallet
PQ change must satisfy the relay dust floor as well as the discard rate.
The strict-policy regtest uses -acceptnonstdtxn=0 on both nodes, with native
funding, relay, boundary rewind, dust, signed spend and automatic change.
No activation height or consensus semantics are changed. This does not
establish full production readiness; final activation and resource review
remain required.

## 0.18.7 release preparation (2026-12-06)

The preparation branch initially proposed mainnet activation at height
6860000. On 2026-12-07 the maintainer decided to defer activation and ship
0.18.7 with mainnet MLDSA65Height=-1. Testnet remains disabled; regtest
retains its bound explicit opt-in height. The former height is historical,
not scheduled. Mainnet signature and wallet derivation domains are retained
for a future release. Wallet PQ payments require confirmed activation and
witness enforcement; disabled networks retain legacy future-witness
consensus semantics. Do not fund native v1/32 outputs on mainnet.

The staged rollout separates software adoption from consensus activation.
Legacy validators cannot enforce PQ signatures; hostile mining and local
block finalization may create persistent divergent views. Evaluate miner
enforcement readiness, exchange/node adoption and operational recovery
before a separate activation decision. The pinned dependency remains
OpenSSL 3.5.10. The existing conservative 1000-sigop charge per PQ input
is retained for activated regtest. Publication required exact-tag release and PQ validation. No independent certification is claimed.

## Final wallet compatibility — explicit PQ initialization

Ordinary unlock, legacy keypool refill and legacy transaction creation must
not initialize PQ keys or migrate the wallet format. Existing wallets with
PQ records attempt recovery on unlock; a recovery failure is logged and
shown as a GUI warning, not treated as an incorrect passphrase. PQ inputs
are excluded from automatic transaction selection until recovery succeeds;
explicit PQ input selection, signing and issuance fail closed. Legacy
payments, including payments to an already active external PQ address,
do not require the sender to initialize PQ. A backup with no PQ records
requires an explicit recoverpqkeys call or first PQ address request to
recover old PQ outputs. The derivation root is the wallet encryption
master key, not the legacy HD seed. Initial PQ recovery needs the
activation-era block history; refuse initialization before persisting new PQ
records when required pruned blocks are missing. Previously initialized
wallets retain the existing recovery and durable-counter rules.

## Final PQ recovery scan range

Normal initial recovery, pool expansion and backup discovery scan from the
configured activation block (inclusive) to the current tip, plus mempool,
repeating if the lookahead grows. The native PQ address issuance/payment
guards require confirmed activation. Earlier manually constructed v1/32
outputs can exist by consensus and were not protected by ML-DSA-65 before
activation; do not assume there are no such outputs. Ordinary recovery
does not discover them unless already recorded by the wallet. For this
unsupported early-payment case, recoverpqkeys count true explicitly scans
from genesis, even if the pool has no pending recovery. It requires the
complete chain and should be repeated if interrupted. Ordinary recovery
requires only activation-era blocks. A pruned node that has retained those
blocks can initialize PQ; once required activation-era blocks are pruned,
a wallet requiring historical recovery needs the missing history restored.
This changes wallet scan scope only, not consensus or the signature domain.

## Final explicit recovery only (supersedes automatic scan behavior above)

First PQ use initializes the deterministic pool without scanning blocks.
Ordinary unlock authenticates metadata and refills locally; routine issuance,
change and signing never rescan. Existing pending recovery is not cleared by
unlock or refill. A detected payment beyond the stored issuance cursor marks
recovery pending. After restoring ANY older encrypted backup, run
recoverpqkeys count before requesting addresses or spending PQ funds; an
undetectably old backup can otherwise hide funds or reissue addresses. The
normal scan range is activation through tip; optional full_history=true
includes genesis. The command always scans, even with an initialized pool.
Explicit recovery reserves the wallet rescan, persists pending state before
scanning, releases outer chain/wallet locks during the disk scan, and checks
for interruption, reorg, lock timeout and pool expansion before clearing the
pending state. If only the tip advances, retain the completed endpoint and
scan just the appended blocks. Expanding the lookahead resets the endpoint
to scan the full selected range. A reorg of the scanned anchor or a bounded
endpoint aborts recovery with pending state retained; rerun the command.
Cancellation remains set across all passes until a new scan is reserved.
Ordinary wallet operations remain available during recovery;
PQ issuance/signing wait for successful recovery. Keep current encrypted
backups; lookahead limits still apply. No new key derivation or consensus
rules.

## Audit follow-up: chainstate validation on upgrade (AUD-01)

A post-activation UTXO database must have durable evidence of validation
under the configured ML-DSA-65 rules. A new block-index bit is recorded
only after successful ConnectBlock, not merely receipt of block data or
template checks. The index is synced before the UTXO flush. Startup checks
every post-activation ancestor of the stored best block, or both heads of
an interrupted flush, before ReplayBlocks can apply UTXO changes without
script checks. Existing regtest activation binding remains mandatory.
An older binary can preserve this bit for already verified blocks but
cannot set it for newly connected blocks; missing evidence fails closed.
Full-history nodes can explicitly rebuild via -reindex-chainstate; pruned
history requires -reindex. A fresh database or a tip below activation
requires no PQ evidence. No consensus rules, activation height or wire
format change. The per-block bit represents this fixed rule configuration,
not proof for a future change in the activation schedule or domain.

## Audit follow-up: outgoing wallet transaction durability (AUD-02)

Outgoing CommitTransaction stages the record and equivalent-transaction
metadata without publishing the wallet's spend indexes. The BDB transaction
record and next order position commit together with DB_TXN_SYNC. Only then
are the wallet indexes, notifications and relay updated. An unsuccessful
write latches outgoing sends until restart, returns a wallet error and
does not submit the transaction to the mempool, even with walletbroadcast
disabled. The existing PQ recovery marker is retained on write errors.
Reserved change keys remain consumed conservatively. If the result of an
actual storage failure is uncertain, inspect transaction history after
restart before retrying; a durable record might already exist. Ordinary
incoming/block notification handling and consensus are unchanged.
The strict regtest suite injects outgoing BDB aborts before the record and
before commit and checks history, UTXOs, mempool and restart with broadcast
enabled and disabled.

## Audit follow-up: bounded coin selection (AUD-03)

Unsigned funding excludes PQ inputs before selection and does not prepare
the PQ keypool. Explicit PQ inputs in fundrawtransaction are rejected with
a dedicated diagnostic; manually constructed PQ-only transactions can use
signpqrawtransaction. Signed selection retains at most the allowed number
of eligible PQ candidates per confirmation/ancestor-policy pass, prioritizing
larger values when limiting the candidate pool. Caller-selected inputs count
against the same budget and are not silently replaced. If mixed scripts
exceed the actual sigop budget, automatic selection retries with strictly
fewer PQ inputs and recalculates fees. This bounded heuristic is not an
exhaustive search over all possible UTXO sets. The standard and consensus
limits remain unchanged. Unit tests cover the count boundary, eligible
alternatives and zero/reduced budgets; strict regtest covers a mixed-wallet
unsigned funding and explicit PQ rejection.

## Audit follow-up: exact-tag release gate (AUD-04)

The tagged publisher dispatches release-validation-ci.yml and
post-quantum-ci.yml against the release tag before waiting for results.
Manual reuse accepts validation_run_id and pq_run_id only for a matching
workflow_dispatch run, same repository, exact tag and commit. Both runs
must conclude successfully. Immediately before publication, recheck their
identity, conclusion and attempt numbers, all six mandatory PQ jobs and
the remote tag's commit. The native macOS ARM64 PQ matrix entry is restored
using macos-15 and deployment target 11.0; Windows requires the cross-build
and native runtime jobs. Missing/skipped jobs block publication, even if the
overall workflow says success. Reuse a complete successful attempt; rerun
all jobs if a partial rerun does not contain every required PQ job. The
release branch trigger may create a tag before tests finish, but no release
assets are published before these gates pass.


## AUD-05 — explicit negative verification verdicts (release audit)

The pinned OpenSSL 3.5.10 depends build applies
`mldsa-negative-verdict.patch`. The allocation-free signature decoder and
final mathematical verification comparison explicitly mark a negative verdict
with the project-private ERR_LIB_USER reason 0x4d65. Other provider failures
are never inferred to mean an invalid signature from a generic EVP failure.
The wrapper requires the explicit marker and no unexpected errors for INVALID;
unmarked failures are INTERNAL_ERROR, even if the error queue is empty.
Unpatched system OpenSSL is not a supported PQ consensus backend; the startup
known-answer self-test must reject it. Build with the project's pinned depends.
This changes the error-reporting contract, not the signature format, cryptographic
algorithm, address encoding, or activation height.

The isolated native test executable's --backend-faults mode installs OpenSSL
allocation hooks in a fresh process, fails the actual provider polynomial
workspace allocation once, checks INTERNAL_ERROR, and verifies recovery and a
normal negative verdict. This exercises an actual backend allocation failure,
not the node's post-verification regtest simulation. Native CI results and
additional cryptographic-operation fault coverage remain release review gates.


## AUD-06 — bounded, cancellable PQ recovery

Explicit recoverpqkeys still accepts up to 100000 lookahead children per
branch. It persists a pending v2 state before extending a fresh or existing
pool. Derivation takes only the wallet lock for a single child, never cs_main;
private key material is released before the wallet lock is released. Each
ordinary batch contains at most 128 children in total, rechecks activation,
unlock, cancellation, derived bounds and authenticated records under the
normal lock order, preserves any live cursor advances, and synchronously
commits child records and pending state. Old experimental v1 migration needs
one atomic initial conversion of its original indices; its derivation also
releases the wallet lock per child. A cancelled legacy migration still
requires explicit recovery. A restart can reuse committed children but must
rescan history. Pending clears only after full coverage and a successful
active-chain scan; no PQ issuance/signing while recovery is running.

Routine PQ lookahead from -keypool/keypoolrefill is capped at 1024 per branch
(the ordinary EC keypool is unchanged). Large PQ extension uses recoverpqkeys
instead; existing larger pools are never truncated. Batch commits add fsync
cost; total recovery latency is not necessarily lower. Historical range
checks, wallet history and mempool processing can still take locks; this is
not a claim of a hard real-time latency bound. Functional regression includes
concurrent RPC, cancellation after a durable batch, restart and successful
recovery; real timings on slow hardware remain to be measured.


## AUD-08 — activation-transition-only PQ mempool cleanup

Capture next-block ML-DSA-65 policy under cs_main before disconnection in
ActivateBestChainStep and InvalidateBlock. Pass it to UpdateMempoolForReorg
on all success and error paths. Only run the additional full PQ mempool
scan when that policy was active and is inactive at the resulting tip,
including loss of witness activation. No extra scan on inactive-to-inactive,
active-to-active, or inactive-to-active transitions. The ordinary generic
removeForReorg, re-admission under current policy, size/expiry handling,
and recursive descendant eviction are unchanged. Strict-policy regtest
checks the actual cleanup log count around the boundary and ordinary
rewinds; existing permissive tests cover PQ spending and legacy descendants.
No consensus changes or measured performance claims.

## Stable 0.18.7 publication (2026-12-11)

The stable release was published with mainnet and testnet activation disabled. All eight exact-tag release-validation jobs and all six PQ jobs passed for commit `5962e4d45a0a53f3c29ed3a7f7457fcde10149b5`: [release validation](https://github.com/garlicoin/Garlicoin/actions/runs/48264880772), [PQ regression](https://github.com/garlicoin/Garlicoin/actions/runs/48264905612), [publisher](https://github.com/garlicoin/Garlicoin/actions/runs/48721776572). The released dependency is OpenSSL 3.5.10 with the pinned provider patch; references to 3.5.9 above document earlier research and source reviews. These results do not authorize mainnet activation or establish independent cryptographic certification. See [release notes](release-notes-0.18.7.md) for operational limitations.
