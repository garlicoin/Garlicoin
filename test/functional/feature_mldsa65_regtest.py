#!/usr/bin/env python3
# Copyright (c) 2026 The Garlicoin Core developers
# Distributed under the MIT software license, see COPYING.
"""Opt-in block and mempool research: never use the public fixture key for real funds."""
import copy
from concurrent.futures import ThreadPoolExecutor
import ctypes
from decimal import Decimal
import hashlib
import http.client
import os
import shutil
import struct
import subprocess
import time

from test_framework.address import keyhash_to_p2pkh
from test_framework.authproxy import JSONRPCException
from test_framework.blocktools import create_block, create_coinbase, create_transaction, add_witness_commitment
from test_framework.messages import COIN, CBlockHeader, CTxInWitness, hash256, ser_string, uint256_from_compact
from test_framework.script import CScript, OP_1, OP_TRUE
from test_framework.segwit_addr import CHARSET, bech32_hrp_expand, bech32_polymod, convertbits
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes, get_rpc_proxy, sync_blocks, wait_until

DOMAIN = b"Garlicoin/PQ/ML-DSA-65/regtest/v1"
HEIGHT = 105
POW_LIMIT = (1 << 255) - 1
UINT256_MASK = (1 << 256) - 1
BLOCK_SPACING = 120

def fixture(*args):
    return bytes.fromhex(subprocess.check_output([os.environ["GRLC_PQ_FIXTURE_SIGNER"], *args], text=True).strip())

def digest(tx, i, script, amount, domain=DOMAIN):
    # Independent byte-level serialization of the experimental sighash.
    inner = hash256(
        struct.pack("<i", tx.nVersion)
        + hash256(b"".join(v.prevout.serialize() for v in tx.vin))
        + hash256(b"".join(struct.pack("<I", v.nSequence) for v in tx.vin))
        + tx.vin[i].prevout.serialize()
        + ser_string(bytes(script))
        + struct.pack("<qI", amount, tx.vin[i].nSequence)
        + hash256(b"".join(v.serialize() for v in tx.vout))
        + struct.pack("<II", tx.nLockTime, 1)
    )
    return hash256(ser_string(domain) + inner)

def check_consensus_api(script, amount, signed_tx, unsigned_tx, bad_signature, bad_output):
    # Test the actual exported shared library from a separate Python
    # process, not merely the daemon's statically linked implementation.
    path = os.environ.get("GRLC_PQ_CONSENSUS_LIB")
    if not path:
        return
    lib = ctypes.CDLL(path)
    uint = ctypes.c_uint
    errptr = ctypes.POINTER(ctypes.c_int)
    lib.bitcoinconsensus_version.argtypes = []
    lib.bitcoinconsensus_version.restype = uint
    assert_equal(lib.bitcoinconsensus_version(), 2)
    lib.bitcoinconsensus_verify_script_with_amount.argtypes = [
        ctypes.c_char_p, uint, ctypes.c_int64, ctypes.c_char_p, uint, uint, uint, errptr]
    lib.bitcoinconsensus_verify_script_with_amount.restype = ctypes.c_int
    lib.bitcoinconsensus_verify_script.argtypes = [
        ctypes.c_char_p, uint, ctypes.c_char_p, uint, uint, uint, errptr]
    lib.bitcoinconsensus_verify_script.restype = ctypes.c_int

    # API v1 flag values remain unchanged; new flag is explicitly opt-in.
    legacy = (1 << 0) | (1 << 2) | (1 << 4) | (1 << 9) | (1 << 10) | (1 << 11)
    active = legacy | (1 << 16)
    spk = bytes(script)
    raw = signed_tx.serialize_with_witness()

    def check(tx, value, flags, expected, code=0, index=0, script_bytes=spk):
        err = ctypes.c_int(-1)
        result = lib.bitcoinconsensus_verify_script_with_amount(
            script_bytes, len(script_bytes), value, tx, len(tx), index, flags, ctypes.byref(err))
        assert_equal((result, err.value), (expected, code))

    check(raw, amount, active, 1)
    mainnet_flags = active | (1 << 17)
    check(raw, amount, mainnet_flags, 0)
    check(raw, amount, legacy | (1 << 17), 0, 5)
    mainnet_tx = copy.deepcopy(signed_tx)
    mainnet_digest = digest(mainnet_tx, 0, script, amount, b"Garlicoin/PQ/ML-DSA-65/mainnet/v1")
    mainnet_tx.wit.vtxinwit[0].scriptWitness.stack[0] = fixture("--regtest-sign", mainnet_digest.hex())
    mainnet_raw = mainnet_tx.serialize_with_witness()
    check(mainnet_raw, amount, mainnet_flags, 1)
    check(mainnet_raw, amount, active, 0)
    check(raw, amount - 1, active, 0)
    check(unsigned_tx.serialize_with_witness(), amount, active, 0)
    check(unsigned_tx.serialize_with_witness(), amount, legacy, 1)
    check(bad_signature.serialize_with_witness(), amount, active, 0)
    check(bad_output.serialize_with_witness(), amount, active, 0)
    check(raw, amount, 1 << 16, 0, 5)
    check(raw, amount, 1 << 11, 0, 5)
    check(raw, amount, active | (1 << 31), 0, 5)
    check(raw, amount, active, 0, 1, index=1)
    check(raw + b"\x00", amount, active, 0, 2)
    check(raw[:4], amount, active, 0, 3)
    # A legacy script is still valid under both flag sets (no witness).
    legacy_tx = unsigned_tx.serialize_without_witness()
    check(legacy_tx, amount, legacy, 1, script_bytes=bytes(CScript([OP_TRUE])))
    check(legacy_tx, amount, active, 1, script_bytes=bytes(CScript([OP_TRUE])))
    err = ctypes.c_int(-1)
    assert_equal(lib.bitcoinconsensus_verify_script(
        spk, len(spk), raw, len(raw), 0, active, ctypes.byref(err)), 0)
    assert_equal(err.value, 4)
    assert_equal(lib.bitcoinconsensus_verify_script_with_amount(
        spk, len(spk), amount, raw, len(raw), 0, active | (1 << 31), None), 0)
    err.value = -1
    assert_equal(lib.bitcoinconsensus_verify_script_with_amount(
        None, 1, amount, raw, len(raw), 0, active, ctypes.byref(err)), 0)
    assert_equal(err.value, 7)


def compact_target(target):
    """Match arith_uint256::GetCompact for a positive target."""
    size = (target.bit_length() + 7) // 8
    word = target >> (8 * (size - 3)) if size > 3 else target << (8 * (3 - size))
    if word & 0x00800000:
        word >>= 8
        size += 1
    return (size << 24) | word


def next_bits(height, parent, headers):
    """Match Garlicoin DarkGravityWave, including fixed-width arithmetic.

    Unlike Bitcoin's regtest, GetNextWorkRequired calls DGW unconditionally.
    Use the candidate's actual ancestry, not a global height-indexed list.
    """
    if height <= 45:
        return compact_target(POW_LIMIT)
    targets = []
    cursor = parent
    for _ in range(45):
        header = headers[cursor]
        targets.append(header)
        cursor = "%064x" % header.hashPrevBlock
    avg = 0
    for count, header in enumerate(targets, 1):
        target = uint256_from_compact(header.nBits)
        # arith_uint256 multiplication and addition truncate at 256 bits.
        avg = target if count == 1 else ((avg * count + target) & UINT256_MASK) // (count + 1)
    elapsed = max(600, min(5400, targets[0].nTime - targets[-1].nTime))
    target = min(POW_LIMIT, ((avg * elapsed) & UINT256_MASK) // 1800)
    assert target > 0, "zero DGW target"
    return compact_target(target)


def solve_garlicoin(block):
    # Core's regtest GetPoWHash calls scrypt_N_1_1_256(..., 10),
    # and scrypt.cpp derives N = 1 << (Nfactor + 1) = 2048.
    # Inherited Litecoin CBlock.solve() instead uses scrypt N=1024.
    target = uint256_from_compact(block.nBits)
    while True:
        header = CBlockHeader.serialize(block)
        pow_hash = hashlib.scrypt(header, salt=header, n=2048, r=1, p=1, dklen=32)
        value = int.from_bytes(pow_hash, "little")
        if value <= target:
            # Preserve the ordinary SHA256d block identifier, not the PoW hash.
            block.rehash()
            block.scrypt256 = value
            return
        block.nNonce += 1
        assert block.nNonce <= 0xffffffff, "regtest nonce exhausted"


class MLDSA65Regtest(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 3
        self.setup_clean_chain = True
        self.extra_args = [["-regtestmldsaheight=105", "-assumevalid=0", "-par=1", "-keypool=80"],
                           ["-assumevalid=0", "-par=1"],
                           ["-regtestmldsaheight=105", "-assumevalid=0", "-par=1"]]

    def setup_network(self):
        # Initially isolate all nodes. Node 1 is an unactivated comparator.
        self.setup_nodes()

    def run_test(self):
        activated, legacy, peer = self.nodes

        def reject_start(node, args, expected):
            assert not node.running
            # The inherited framework helper expects "litecoind exited"
            # although this fork prints "garlicoind exited". Use a real
            # subprocess and require the specific fatal startup diagnostic.
            result = subprocess.run(node.args + args, stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, timeout=60)
            assert result.returncode != 0, result.stdout
            assert expected.encode() in result.stderr, result.stderr.decode(errors="replace")

        def without_pq(node):
            return [arg for arg in node.extra_args if not arg.startswith("-regtestmldsaheight=")]

        mismatch = "Regtest PQ activation configuration mismatch"
        # Binding is immutable even before reaching the activation height.
        self.stop_node(0)
        disabled_args = without_pq(activated)
        reject_start(activated, disabled_args, mismatch)
        reject_start(activated, disabled_args + ["-regtestmldsaheight=106"], mismatch)
        reject_start(activated, disabled_args + ["-reindex"], mismatch)
        reject_start(activated, disabled_args + ["-regtestmldsaheight=106", "-reindex-chainstate"], mismatch)
        reject_start(activated, activated.extra_args + ["-vbparams=segwit:0:999999999999"], mismatch)
        self.start_node(0)
        assert_equal(activated.getblockcount(), 0)

        # A bound disabled chain cannot later opt in, even with -reindex.
        self.stop_node(1)
        reject_start(legacy, legacy.extra_args + ["-regtestmldsaheight=105", "-reindex"], mismatch)
        self.start_node(1)
        assert_equal(legacy.getblockcount(), 0)
        self.log.info("PQ activation binding rejects pre-activation changes, disable, enable and changed versionbits")

        pub = fixture("--regtest-pubkey")
        assert_equal(len(pub), 1952)
        commitment = hashlib.sha256(pub).digest()
        script = CScript([OP_1, commitment])
        # Independently encode the public fixture using Bech32m.
        data = [1] + convertbits(commitment, 8, 5)
        check = bech32_polymod(bech32_hrp_expand("rgrlc") + data + [0] * 6) ^ 0x2bc830a3
        pq_address = "rgrlc1" + "".join(CHARSET[d] for d in data + [(check >> (5 * (5 - i))) & 31 for i in range(6)])
        legacy_payee = activated.getnewaddress("", "legacy")
        reason = "ML-DSA-65 payment requires confirmed activation"

        def check_payment_guard():
            tip = activated.getbestblockhash()
            info = activated.validateaddress(pq_address)
            assert_equal(info["isvalid"], True)
            assert_equal(info["pq_payment_allowed"], False)
            assert "pq_warning" in info
            assert_equal(activated.getpqaddressinfo(pq_address)["pq_payment_allowed"], False)
            assert_equal(legacy.validateaddress(pq_address)["isvalid"], False)
            assert_raises_rpc_error(-8, reason, activated.generatetoaddress, 1, pq_address)
            assert_raises_rpc_error(-8, reason, activated.createrawtransaction, [], {pq_address: 1})
            assert_raises_rpc_error(-4, reason, activated.sendtoaddress, pq_address, 1)
            assert_raises_rpc_error(-4, reason, activated.sendmany, "", {pq_address: 1})
            assert_raises_rpc_error(-4, "active opt-in regtest", activated.getnewaddress, "", "mldsa65")
            assert_raises_rpc_error(-4, "active opt-in regtest", activated.getrawchangeaddress, "mldsa65")
            assert_equal(activated.getbestblockhash(), tip)
            # Ordinary construction and address validation are unaffected.
            assert activated.createrawtransaction([], {legacy_payee: 1})
            assert activated.validateaddress(legacy_payee)["isvalid"]

        check_payment_guard()
        # Keep the entire synthetic chain in the past, with enough spacing
        # to limit unnecessary DGW difficulty increases.
        clock = int(time.time()) - (HEIGHT + 10) * BLOCK_SPACING
        headers = {}

        def block(parent, height, txs=(), nonce=0):
            b = create_block(int(parent, 16), create_coinbase(height), clock + height * BLOCK_SPACING)
            b.nBits = next_bits(height, parent, headers)
            b.nVersion = 0x20000000
            # This fixed synthetic history is an explicit DGW boundary check.
            if height == 46:
                assert_equal(b.nBits, 0x1f1c7b82)
            b.vtx.extend(txs)
            add_witness_commitment(b, nonce)
            solve_garlicoin(b)
            headers[b.hash] = b
            return b

        def accept(node, b):
            result = node.submitblock(b.serialize(with_witness=True).hex())
            assert result is None, "block %s rejected: %s" % (b.hash, result)
            assert_equal(node.getbestblockhash(), b.hash)

        def reject(node, b):
            before = node.getbestblockhash()
            result = node.submitblock(b.serialize(with_witness=True).hex())
            assert result is not None, "invalid PQ spend accepted"
            assert_equal(node.getbestblockhash(), before)
            assert "script" in result.lower() or "checksig" in result.lower(), result

        parent = activated.getbestblockhash()
        assert_equal(parent, legacy.getbestblockhash())
        first = None
        for height in range(1, 102):
            if height in (1, 45, 46, 60, 80, 101):
                self.log.info("Building funding chain at height %d", height)
            b = block(parent, height)
            accept(activated, b)
            accept(legacy, b)
            accept(peer, b)
            if height == 1:
                first = b.vtx[0]
            parent = b.hash

        # Mature synthetic coinbase, two v1/32 outputs, block-only funding.
        funding = create_transaction(first, 0, b"", 24 * COIN, script)
        funding.vout.append(copy.deepcopy(funding.vout[0]))
        # Reserve 81 independent small PQ UTXOs for exact resource boundaries.
        # 48 + 81*0.02 = 49.62 GRLC, within the mature 50 GRLC coinbase.
        for _ in range(81):
            out = copy.deepcopy(funding.vout[0])
            out.nValue = 2 * COIN // 100
            funding.vout.append(out)
        funding.rehash()
        assert_raises_rpc_error(-4, reason, activated.fundrawtransaction, funding.serialize().hex())
        assert_raises_rpc_error(-8, reason, activated.signrawtransaction, funding.serialize().hex())
        # Raw funding before activation is rejected by policy, not consensus.
        assert_raises_rpc_error(-26, "pq-premature", activated.sendrawtransaction,
                                funding.serialize_with_witness().hex(), True)
        b = block(parent, 102, [funding])
        accept(activated, b)
        accept(legacy, b)
        accept(peer, b)
        parent = b.hash
        b = block(parent, 103)
        accept(activated, b)
        accept(legacy, b)
        accept(peer, b)
        before_boundary = b.hash

        def spend(index, signed):
            tx = create_transaction(funding, index, b"", 23 * COIN, CScript([OP_TRUE]))
            if signed:
                signature = fixture("--regtest-sign", digest(tx, 0, script, 24 * COIN).hex())
                assert_equal(len(signature), 3309)
                tx.wit.vtxinwit = [CTxInWitness()]
                tx.wit.vtxinwit[0].scriptWitness.stack = [signature, pub]
            return tx

        # At tip 103, candidate block 104 is still pre-activation.
        premature = spend(1, True)
        assert_raises_rpc_error(-26, "pq-premature", activated.sendrawtransaction,
                                premature.serialize_with_witness().hex(), True)
        assert_equal(activated.getrawmempool(), [])
        pre = block(before_boundary, HEIGHT - 1, [spend(0, False)])
        accept(activated, pre)
        accept(legacy, pre)
        # Even when the next block enforces PQ, user-facing funding waits
        # until the activation block is in the active chain.
        check_payment_guard()
        unsigned = block(pre.hash, HEIGHT, [spend(1, False)], 1)
        reject(activated, unsigned)
        accept(legacy, unsigned)
        legacy.invalidateblock(unsigned.hash)

        valid_tx = spend(1, True)
        bad_sig = copy.deepcopy(valid_tx)
        sig = bad_sig.wit.vtxinwit[0].scriptWitness.stack[0]
        bad_sig.wit.vtxinwit[0].scriptWitness.stack[0] = bytes([sig[0] ^ 1]) + sig[1:]
        reject(activated, block(pre.hash, HEIGHT, [bad_sig], 2))
        bad_output = copy.deepcopy(valid_tx)
        bad_output.vout[0].nValue -= 1
        bad_output.rehash()
        check_consensus_api(script, 24 * COIN, valid_tx, spend(1, False), bad_sig, bad_output)
        reject(activated, block(pre.hash, HEIGHT, [bad_output], 3))
        valid = block(pre.hash, HEIGHT, [valid_tx], 4)
        accept(activated, valid)
        accept(legacy, valid)
        assert_equal(activated.validateaddress(pq_address)["pq_payment_allowed"], True)
        assert_equal(activated.getpqaddressinfo(pq_address)["pq_payment_allowed"], True)
        assert activated.createrawtransaction([], {pq_address: 1})

        # The third node has not seen this block or transaction before.
        # Inject a local verification failure on a valid block with the
        # parallel check queue enabled. It must shut down, not persist
        # BLOCK_FAILED_VALID. Restart and accept the very same block
        # without reconsiderblock, reindex or changing the activation.
        accept(peer, pre)

        def inject_failure(threads, action, block_submission=False):
            fault_args = ["-regtestmldsaheight=105", "-assumevalid=0", "-par=%d" % threads,
                          "-regtestmldsafailverify=1"]
            self.restart_node(2, fault_args)
            log_path = os.path.join(peer.datadir, "regtest", "debug.log")
            # Check this particular failure, not a stale log from a prior attempt.
            with open(log_path, "rb") as log:
                log.seek(0, os.SEEK_END)
                offset = log.tell()
            try:
                result = action()
                assert block_submission and result == "inconclusive", (
                    "local error must not reject or accept: %r" % result)
            except JSONRPCException as exc:
                assert exc.error["code"] == -25, exc.error
                assert "local-mldsa65-verification-error" in exc.error["message"], exc.error
            except (http.client.RemoteDisconnected, ConnectionError):
                pass  # shutdown can close the RPC connection before replying
            peer.wait_until_stopped(timeout=60)
            with open(log_path, "rb") as log:
                log.seek(offset)
                assert b"Fatal local ML-DSA-65 verification failure" in log.read()
            self.start_node(2)

        # Synchronous mempool path must report a local error, not -26 or
        # cache/admit the valid transaction while the backend is unavailable.
        inject_failure(1, lambda: peer.sendrawtransaction(valid_tx.serialize_with_witness().hex(), True))
        assert_equal(peer.getbestblockhash(), pre.hash)
        assert_equal(peer.getrawmempool(), [])
        # Parallel ConnectBlock path. No reconsiderblock or reindex.
        inject_failure(2, lambda: peer.submitblock(valid.serialize(with_witness=True).hex()), True)
        if peer.getbestblockhash() != valid.hash:
            result = peer.submitblock(valid.serialize(with_witness=True).hex())
            assert result in (None, "duplicate"), result
        assert_equal(peer.getbestblockhash(), valid.hash)
        assert not any(t["hash"] == valid.hash and t["status"] == "invalid" for t in peer.getchaintips())

        # Refuse incompatible starts on a chain with an enforcing block.
        # Neither reindex variant nor prune mode may bypass the binding.
        self.stop_node(2)
        reject_start(peer, without_pq(peer) + ["-reindex-chainstate"], mismatch)
        reject_start(peer, without_pq(peer) + ["-regtestmldsaheight=106", "-reindex", "-prune=550"], mismatch)
        reject_start(peer, without_pq(peer) + ["-prune=550"], mismatch)

        # The independent record must not be reconstructed from user args
        # when its mirror is still present in the block index.
        datadir = os.path.join(peer.datadir, "regtest")
        binding = os.path.join(datadir, "pq-activation")
        saved_binding = binding + ".test-saved"
        os.rename(binding, saved_binding)
        try:
            reject_start(peer, peer.extra_args + ["-reindex"], "Missing regtest PQ activation binding")
            # Simulate unmarked historical data: both records absent but
            # existing block files and chainstate. Never opt in silently.
            index = os.path.join(datadir, "blocks", "index")
            saved_index = index + ".test-saved"
            os.rename(index, saved_index)
            try:
                reject_start(peer, peer.extra_args + ["-reindex"], "unbound existing regtest data directory")
            finally:
                os.rename(saved_index, index)
        finally:
            os.rename(saved_binding, binding)

        self.start_node(2)
        assert_equal(peer.getbestblockhash(), valid.hash)
        for option in ("-reindex-chainstate", "-reindex", "-prune=550"):
            self.restart_node(2, peer.extra_args + [option])
            wait_until(lambda: peer.getbestblockhash() == valid.hash, timeout=60)
            assert_equal(peer.getblockcount(), HEIGHT)
            assert_equal(peer.getblock(valid.hash)["tx"][-1], valid_tx.hash)
        self.restart_node(2)
        assert_equal(peer.getbestblockhash(), valid.hash)
        self.log.info("PQ activation binding survives matching restart, reindex-chainstate, reindex and prune mode; mismatch and missing metadata rejected")
        def budget_spend(count):
            tx = create_transaction(funding, 2, b"", count * COIN // 100, CScript([OP_TRUE]))
            for index in range(3, count + 2):
                vin = copy.deepcopy(tx.vin[0])
                vin.prevout.n = index
                tx.vin.append(vin)
            tx.wit.vtxinwit = [CTxInWitness() for _ in tx.vin]
            for i, wit in enumerate(tx.wit.vtxinwit):
                sig = fixture("--regtest-sign", digest(tx, i, script, 2 * COIN // 100).hex())
                wit.scriptWitness.stack = [sig, pub]
            tx.rehash()
            return tx

        # Exact mempool boundary, real valid signatures on both cases.
        # Run after reindex, on top of the unique verified activation block.
        # A manually invalidated but consensus-valid competing block can
        # become eligible again when the block index is rebuilt.
        tx16 = budget_spend(16)
        tx17 = budget_spend(17)
        assert_raises_rpc_error(-26, "bad-txns-too-many-sigops", peer.sendrawtransaction,
                                tx17.serialize_with_witness().hex(), True)
        started = time.monotonic()
        assert_equal(peer.sendrawtransaction(tx16.serialize_with_witness().hex(), True), tx16.hash)
        self.log.info("PQ budget: 16-input mempool admission %.3f ms", (time.monotonic() - started) * 1000)

        # 81 inputs exceed the block sigop limit even though their weight fits.
        # Submit valid signatures, so failure must be the resource limit.
        excessive = block(valid.hash, HEIGHT + 1, [budget_spend(81)], 31)
        before = peer.getbestblockhash()
        assert_equal(peer.submitblock(excessive.serialize(with_witness=True).hex()), "bad-blk-sigops")
        assert_equal(peer.getbestblockhash(), before)
        # One 80-input transaction is block-valid but not standard/mempool
        # eligible; it also conflicts with and removes the 16-input tx.
        saturated = block(valid.hash, HEIGHT + 1, [budget_spend(80)], 32)
        started = time.monotonic()
        accept(peer, saturated)
        self.log.info("PQ budget: 80-input block submission %.3f ms", (time.monotonic() - started) * 1000)
        peer.invalidateblock(saturated.hash)
        assert_equal(peer.getbestblockhash(), valid.hash)
        assert_equal(peer.getrawmempool(), [])
        self.log.info("PQ exact 16/17 mempool and 80/81 block signature budget boundaries passed")

        peer.invalidateblock(pre.hash)
        assert_equal(peer.getbestblockhash(), before_boundary)
        self.log.info("ML-DSA-65 synchronous mempool and parallel block local failure, safe shutdown and same-block recovery passed")

        # At tip 104 the signed transaction is eligible for the next block.
        # Disconnecting block 105 must resurrect it, including correct cost.
        valid_tx.rehash()
        activated.invalidateblock(valid.hash)
        check_payment_guard()
        assert_equal(activated.getrawmempool(), [valid_tx.hash])
        child = create_transaction(valid_tx, 0, b"", 22 * COIN, CScript([OP_TRUE]))
        child.rehash()
        assert_equal(activated.sendrawtransaction(child.serialize_with_witness().hex(), True), child.hash)
        assert_equal(set(activated.getrawmempool()), {valid_tx.hash, child.hash})
        activated.invalidateblock(pre.hash)
        assert_equal(activated.getbestblockhash(), before_boundary)
        assert_equal(activated.getrawmempool(), [])
        assert_raises_rpc_error(-26, "pq-premature", activated.sendrawtransaction,
                                valid_tx.serialize_with_witness().hex(), True)

        alt = block(before_boundary, HEIGHT - 1, [spend(1, False)], 5)
        accept(activated, alt)
        accept(peer, alt)
        reject(activated, block(alt.hash, HEIGHT, [spend(0, False)], 6))
        self.log.info("ML-DSA-65 block activation, valid spend, invalid spends and activation-boundary rewind passed")

        # Verify admission at the first enforcing block, invalid-signature
        # rejection, P2P relay, actual template cost and normal block assembly.
        candidate = spend(0, True)
        candidate.rehash()
        invalid = copy.deepcopy(candidate)
        signature = invalid.wit.vtxinwit[0].scriptWitness.stack[0]
        invalid.wit.vtxinwit[0].scriptWitness.stack[0] = bytes([signature[0] ^ 1]) + signature[1:]
        assert_raises_rpc_error(-26, "script-verify-flag", activated.sendrawtransaction,
                                invalid.serialize_with_witness().hex(), True)
        assert_raises_rpc_error(-26, "script-verify-flag", activated.sendrawtransaction,
                                spend(0, False).serialize_with_witness().hex(), True)
        assert_equal(activated.getrawmempool(), [])
        connect_nodes(activated, 2)
        wait_until(lambda: any(p["version"] != 0 for p in activated.getpeerinfo()), timeout=30)
        assert_equal(activated.sendrawtransaction(candidate.serialize_with_witness().hex(), True), candidate.hash)
        wait_until(lambda: candidate.hash in peer.getrawmempool(), timeout=60)
        template = activated.getblocktemplate({"rules": ["segwit"]})
        entry = next(t for t in template["transactions"] if t["txid"] == candidate.hash)
        assert_equal(entry["sigops"], 1000)
        assert_equal(template["height"], HEIGHT)
        # Native miner, not a hand-assembled block.
        mined = activated.generatetoaddress(1, keyhash_to_p2pkh(bytes([1]) * 20), 1000000)
        assert_equal(len(mined), 1)
        assert candidate.hash in activated.getblock(mined[0])["tx"]
        sync_blocks([activated, peer])
        assert_equal(activated.getrawmempool(), [])
        assert_equal(peer.getrawmempool(), [])
        self.log.info("ML-DSA-65 mempool admission, reorg eviction, P2P relay, sigop accounting and native mining passed")

        # Explicit wallet research RPCs. Normal destinations remain unchanged;
        # use scriptPubKey for synthetic funding, not the normal address decoder.
        assert_raises_rpc_error(-4, "active opt-in regtest", legacy.getnewaddress, "", "mldsa65")
        assert_raises_rpc_error(-15, "encrypted wallet", activated.getnewaddress, "", "mldsa65")
        legacy_address = activated.getnewaddress("", "legacy")
        passphrase = "synthetic-regtest-wallet-only"
        activated.node_encrypt_wallet(passphrase)
        self.start_node(0)
        assert_raises_rpc_error(-13, "walletpassphrase", activated.getnewaddress, "", "mldsa65")
        early_backup = os.path.join(self.options.tmpdir, "pq-before-first-key.dat")
        activated.backupwallet(early_backup)
        ordinary_version = activated.getwalletinfo()["walletversion"]
        activated.walletpassphrase(passphrase, 600)
        assert_equal(activated.getwalletinfo()["walletversion"], ordinary_version)
        assert_equal(activated.getwalletinfo()["pq_next_index"], 0)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize"], 0)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize_hd_internal"], 0)
        activated.keypoolrefill(80)
        assert_equal(activated.getwalletinfo()["walletversion"], ordinary_version)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize"], 0)
        debug_log = os.path.join(self.options.tmpdir, "node0", "regtest", "debug.log")
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(0, os.SEEK_END)
            log_offset = log.tell()
        address = activated.getnewaddress("", "mldsa65")
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(log_offset)
            scan_log = log.read()
        assert "ML-DSA-65 recovery scan:" not in scan_log
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], False)
        assert address.startswith("rgrlc1p")
        assert_equal(activated.getpqaddressinfo(address)["known"], True)
        assert_equal(activated.validateaddress(address)["isvalid"], True)
        assert_equal(activated.validateaddress(address)["ismine"], True)
        assert_equal(legacy.validateaddress(address)["isvalid"], False)
        scriptpq = bytes.fromhex(activated.getpqaddressinfo(address)["scriptPubKey"])
        assert_equal(len(scriptpq), 34)
        assert_equal(activated.getwalletinfo()["walletversion"], 180703)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize"], 80)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize_hd_internal"], 80)
        assert_equal(activated.getwalletinfo()["pq_next_external"], 1)
        assert_equal(activated.getwalletinfo()["pq_next_internal"], 0)
        assert_equal(activated.getwalletinfo()["pq_next_index"], 1)
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(0, os.SEEK_END)
            log_offset = log.tell()
        activated.walletlock()
        activated.walletpassphrase(passphrase, 600)
        activated.keypoolrefill(80)
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(log_offset)
            scan_log = log.read()
        assert "ML-DSA-65 recovery scan:" not in scan_log
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], False)
        assert_raises_rpc_error(-4, "backupwallet", activated.dumpwallet,
                                os.path.join(self.options.tmpdir, "unsupported-pq-dump.txt"))
        assert activated.validateaddress(legacy_address)["isvalid"]
        fundingpq = create_transaction(candidate, 0, b"", 22 * COIN, CScript(scriptpq))
        fundingpq.rehash()
        assert_equal(activated.sendrawtransaction(fundingpq.serialize_with_witness().hex(), True), fundingpq.hash)
        assert_equal(len(activated.generatetoaddress(1, legacy_address, 1000000)), 1)
        unsignedpq = create_transaction(fundingpq, 0, b"", 21 * COIN, CScript([OP_TRUE]))
        raw = unsignedpq.serialize().hex()
        assert_equal(activated.signpqrawtransaction(raw)["complete"], True)
        activated.walletlock()
        assert_raises_rpc_error(-13, "walletpassphrase", activated.signpqrawtransaction, raw)
        backup = os.path.join(self.options.tmpdir, "pq-wallet-backup.dat")
        activated.backupwallet(backup)

        # AUD-07: explicit downgrade is still forbidden; an exact version
        # limit and the implicit -upgradewallet both reopen the real PQ wallet.
        self.stop_node(0)
        reject_start(activated, activated.extra_args + ["-upgradewallet=180702"],
                     "Cannot downgrade wallet")
        self.start_node(0, activated.extra_args + ["-upgradewallet=180703"])
        assert_equal(activated.getwalletinfo()["walletversion"], 180703)
        self.restart_node(0, activated.extra_args + ["-upgradewallet"])
        assert_equal(activated.getwalletinfo()["walletversion"], 180703)
        assert_equal(activated.getwalletinfo()["pq_next_index"], 1)
        assert_equal(activated.getpqaddressinfo(address)["known"], True)
        assert_raises_rpc_error(-13, "walletpassphrase", activated.signpqrawtransaction, raw)
        activated.walletpassphrase(passphrase, 600)
        assert_equal(activated.signpqrawtransaction(raw)["complete"], True)
        activated.walletpassphrasechange(passphrase, "synthetic-new-passphrase")
        activated.walletlock()
        assert_raises_rpc_error(-14, "incorrect", activated.walletpassphrase, passphrase, 600)
        activated.walletpassphrase("synthetic-new-passphrase", 600)
        assert_equal(activated.signpqrawtransaction(raw)["complete"], True)

        # Restore the actual BDB backup, including the original master key
        # and experimental format marker. No private-key export is used.
        self.stop_node(0)
        wallet_path = os.path.join(self.options.tmpdir, "node0", "regtest", "wallets", "wallet.dat")
        shutil.copyfile(backup, wallet_path)
        self.start_node(0)
        assert_equal(activated.getpqaddressinfo(address)["known"], True)
        activated.walletpassphrase(passphrase, 600)
        signed = activated.signpqrawtransaction(raw)
        assert_equal(signed["complete"], True)
        txid = activated.sendrawtransaction(signed["hex"], True)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert_equal(len(mined), 1)
        assert txid in activated.getblock(mined[0])["tx"]
        self.log.info("Encrypted PQ wallet generation, lock, restart, passphrase change, backup restore and spend passed")

        # Fund a newly generated owned destination from the raw spend's
        # OP_TRUE output, then exercise the normal wallet's balance and
        # coin selection rather than the research signing RPC.
        from test_framework.messages import CTransaction, FromHex
        parent_tx = FromHex(CTransaction(), signed["hex"])
        parent_tx.rehash()
        receive = activated.getnewaddress("pq-receive", "mldsa65")
        change_rpc = activated.getrawchangeaddress("mldsa65")
        assert change_rpc.startswith("rgrlc1p") and change_rpc != receive
        assert_equal(activated.validateaddress(change_rpc)["ismine"], True)
        assert_equal(activated.getwalletinfo()["pq_next_internal"], 1)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize_hd_internal"], 80)
        receive_script = bytes.fromhex(activated.getpqaddressinfo(receive)["scriptPubKey"])
        wallet_funding = create_transaction(parent_tx, 0, b"", 20 * COIN, CScript(receive_script))
        wallet_funding.rehash()
        assert_equal(activated.sendrawtransaction(wallet_funding.serialize_with_witness().hex(), True), wallet_funding.hash)
        assert_equal(len(activated.generatetoaddress(1, legacy_address, 1000000)), 1)
        assert_equal(activated.getreceivedbyaddress(receive), 20)
        assert_equal(activated.getbalance(), 20)
        coins = activated.listunspent(1, 9999999, [receive])
        assert_equal(len(coins), 1)
        assert_equal(coins[0]["spendable"], True)
        assert_equal(coins[0]["address"], receive)

        destination = activated.getnewaddress("pq-destination", "mldsa65")
        activated.settxfee(Decimal("0.001"))
        normal_txid = activated.sendtoaddress(destination, 5)
        decoded = activated.decoderawtransaction(activated.gettransaction(normal_txid)["hex"])
        assert_equal(len(decoded["vin"]), 1)
        assert_equal(decoded["vin"][0]["txid"], wallet_funding.hash)
        assert_equal(len(decoded["vin"][0]["txinwitness"][0]), 3309 * 2)
        assert_equal(len(decoded["vin"][0]["txinwitness"][1]), 1952 * 2)
        outs = [o["scriptPubKey"]["hex"] for o in decoded["vout"]]
        assert_equal(len(outs), 2)
        assert all(s.startswith("5120") and len(s) == 68 for s in outs)
        assert receive_script.hex() not in outs
        assert bytes.fromhex(activated.getpqaddressinfo(destination)["scriptPubKey"]).hex() in outs
        assert -activated.gettransaction(normal_txid)["fee"] >= Decimal("0.005")
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert normal_txid in activated.getblock(mined[0])["tx"]
        assert_equal(activated.getreceivedbyaddress(destination), 5)
        assert_equal(len(activated.listunspent(1)), 2)
        assert all(o["address"].startswith("rgrlc1p") for o in activated.listunspent(1))
        assert_equal(activated.getbalance(), 20 + activated.gettransaction(normal_txid)["fee"])
        self.restart_node(0)
        assert_equal(activated.getreceivedbyaddress(destination), 5)
        assert_equal(len(activated.listunspent(1)), 2)
        assert_equal(activated.validateaddress(receive)["ismine"], True)
        self.log.info("ML-DSA-65 standard receive, balance, listunspent, sendtoaddress, PQ change, fee and restart passed")

        # Exercise two lookahead windows. Each funded anchor is within 80
        # indices of the previous one, but the second lies beyond the
        # initial pool restored from the old backup.
        activated.walletpassphrase(passphrase, 600)
        for _ in range(64):
            activated.getnewaddress("", "mldsa65")
        gap_target = activated.getnewaddress("", "mldsa65")
        activated.settxfee(Decimal("0.001"))
        gap_txid = activated.sendtoaddress(gap_target, 1)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert gap_txid in activated.getblock(mined[0])["tx"]
        for _ in range(64):
            activated.getnewaddress("", "mldsa65")
        far_target = activated.getnewaddress("", "mldsa65")
        far_txid = activated.sendtoaddress(far_target, 1)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert far_txid in activated.getblock(mined[0])["tx"]
        assert activated.getwalletinfo()["pq_next_external"] > 80
        assert_equal(activated.getwalletinfo()["pq_keypoolsize"], 80)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize_hd_internal"], 80)
        expected_coins = sorted((o["txid"], o["vout"], o["amount"], o["address"])
                                for o in activated.listunspent(1))
        expected_balance = activated.getbalance()
        funded_next = activated.getwalletinfo()["pq_next_index"]
        assert funded_next > 64

        # A later unused address must be recognized too. Prepare a signed
        # external-to-the-restored-wallet transaction to deliver while locked.
        activated.walletpassphrasechange(passphrase, "pq-recovery-new-passphrase")
        future_address = activated.getnewaddress("", "mldsa65")
        source = activated.listunspent(1)[0]
        late_raw = activated.createrawtransaction(
            [{"txid": source["txid"], "vout": source["vout"]}],
            {future_address: source["amount"] - Decimal("0.01")})
        late_signed = activated.signpqrawtransaction(late_raw)
        assert_equal(late_signed["complete"], True)

        # A pre-PQ backup cannot signal previous use. Ordinary unlock
        # leaves it unchanged; explicit recovery discovers the old keys.
        self.stop_node(0)
        shutil.copyfile(early_backup, wallet_path)
        self.start_node(0)
        assert_equal(activated.getwalletinfo()["pq_next_index"], 0)
        assert_equal(activated.getpqaddressinfo(address)["known"], False)
        activated.walletpassphrase(passphrase, 600)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize"], 0)
        assert_equal(activated.getpqaddressinfo(address)["known"], False)

        # AUD-06: use an isolated RPC connection to interrupt large recovery
        # after at least one durable batch, before the whole pool is ready.
        # Check responsiveness without a hardware-specific latency threshold.
        recovery_rpc = get_rpc_proxy(activated.url, activated.index, timeout=300)
        large_target = 20000
        start_time = time.monotonic()
        def partial_pool():
            info = activated.getwalletinfo()
            derived = (info["pq_next_external"] + info["pq_keypoolsize"] +
                       info["pq_next_internal"] + info["pq_keypoolsize_hd_internal"])
            return info["pq_recovery_required"] and 0 < derived < 2 * large_target
        with ThreadPoolExecutor(max_workers=1) as executor:
            job = executor.submit(recovery_rpc.recoverpqkeys, large_target)
            wait_until(partial_pool, timeout=60)
            assert activated.getblockcount() >= HEIGHT
            assert_equal(activated.abortrescan(), True)
            try:
                job.result(timeout=60)
                raise AssertionError("interrupted PQ recovery unexpectedly succeeded")
            except JSONRPCException as exc:
                assert_equal(exc.error["code"], -4)
        self.log.info("AUD-06 large recovery interrupted after %.3fs", time.monotonic() - start_time)
        interrupted = activated.getwalletinfo()
        assert_equal(interrupted["pq_recovery_required"], True)
        derived = (interrupted["pq_next_external"] + interrupted["pq_keypoolsize"],
                   interrupted["pq_next_internal"] + interrupted["pq_keypoolsize_hd_internal"])
        assert 0 < sum(derived) < 2 * large_target
        assert_raises_rpc_error(-4, "Failed to persist", activated.getnewaddress, "", "mldsa65")
        self.restart_node(0)
        reopened = activated.getwalletinfo()
        assert_equal(reopened["pq_recovery_required"], True)
        assert_equal((reopened["pq_next_external"] + reopened["pq_keypoolsize"],
                      reopened["pq_next_internal"] + reopened["pq_keypoolsize_hd_internal"]), derived)
        activated.walletpassphrase(passphrase, 600)
        resumed = time.monotonic()
        activated.recoverpqkeys(2048)
        self.log.info("AUD-06 resumed recovery completed in %.3fs", time.monotonic() - resumed)
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], False)
        assert activated.getwalletinfo()["pq_keypoolsize"] >= 2048
        assert_equal(activated.getpqaddressinfo(address)["known"], True)
        assert_equal(activated.getbalance(), expected_balance)

        # Restore the same disposable backup again so the original recovery
        # and later single-key persistence fault scenarios retain their sizes.
        self.stop_node(0)
        shutil.copyfile(early_backup, wallet_path)
        self.start_node(0)
        activated.walletpassphrase(passphrase, 600)
        assert_equal(activated.getwalletinfo()["pq_keypoolsize"], 0)
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(0, os.SEEK_END)
            log_offset = log.tell()
        activated.recoverpqkeys(80)
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(log_offset)
            scan_log = log.read()
        assert "ML-DSA-65 recovery scan: blocks %d through %d (full history: 0)" % (HEIGHT, activated.getblockcount()) in scan_log
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], False)
        # Explicit historical recovery forces a genesis scan, even with
        # a fully initialized pool. Verify the range and unchanged cursors.
        recovered_index = activated.getwalletinfo()["pq_next_index"]
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(0, os.SEEK_END)
            log_offset = log.tell()
        activated.recoverpqkeys(80, True)
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(log_offset)
            scan_log = log.read()
        assert "ML-DSA-65 recovery scan: blocks 0 through %d (full history: 1)" % activated.getblockcount() in scan_log
        assert_equal(activated.getwalletinfo()["pq_next_index"], recovered_index)
        self.log.info("PQ recovery scans from activation by default, full history only on explicit request")
        # The old backup cannot infer the unused change_rpc issuance if
        # no later change was used; the funded high-water marks are sufficient.
        assert activated.getwalletinfo()["pq_next_index"] <= funded_next
        assert activated.getwalletinfo()["pq_next_external"] > 80
        for recovered in (address, receive, change_rpc, destination, gap_target, far_target, future_address):
            assert_equal(activated.getpqaddressinfo(recovered)["known"], True)
        assert_equal(activated.getbalance(), expected_balance)
        assert_equal(sorted((o["txid"], o["vout"], o["amount"], o["address"])
                            for o in activated.listunspent(1)), expected_coins)

        # A second restore from a backup already containing the public
        # pool must recognize newly funded keys even before unlocking.
        pool_backup = os.path.join(self.options.tmpdir, "pq-public-pool-backup.dat")
        activated.backupwallet(pool_backup)
        activated.walletlock()
        late_txid = activated.sendrawtransaction(late_signed["hex"], True)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert late_txid in activated.getblock(mined[0])["tx"]
        self.stop_node(0)
        shutil.copyfile(pool_backup, wallet_path)
        self.start_node(0)
        assert_equal(activated.getpqaddressinfo(future_address)["known"], True)
        assert_equal(activated.getreceivedbyaddress(future_address), source["amount"] - Decimal("0.01"))
        assert activated.getwalletinfo()["pq_next_index"] > funded_next
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], True)
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(0, os.SEEK_END)
            log_offset = log.tell()
        activated.walletpassphrase(passphrase, 600)
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], True)
        assert_raises_rpc_error(-4, "Failed to persist", activated.getnewaddress, "", "mldsa65")
        with open(debug_log, "r", encoding="utf-8", errors="replace") as log:
            log.seek(log_offset)
            scan_log = log.read()
        assert "ML-DSA-65 recovery scan:" not in scan_log
        activated.recoverpqkeys(80)
        assert_equal(activated.getwalletinfo()["pq_recovery_required"], False)
        next_address = activated.getnewaddress("", "mldsa65")
        assert next_address not in (address, receive, change_rpc, destination, gap_target, far_target, future_address)
        activated.settxfee(Decimal("0.001"))
        recovered_spend = activated.sendtoaddress(next_address, 1)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert recovered_spend in activated.getblock(mined[0])["tx"]
        self.log.info("ML-DSA-65 explicit pre-PQ backup recovery, large gap, locked late receive, explicit pool backup restore and spend passed")

        # Once the chain is active, local mining to a native PQ address is
        # allowed. Verify the actual coinbase output, not merely the RPC.
        mined = activated.generatetoaddress(1, next_address, 1000000)
        coinbase = activated.getblock(mined[0])["tx"][0]
        tx = activated.getrawtransaction(coinbase, True, mined[0])
        assert_equal(tx["vout"][0]["scriptPubKey"]["hex"],
                     activated.getpqaddressinfo(next_address)["scriptPubKey"])
        self.log.info("PQ-06 pre-activation and rewind payment guards, legacy compatibility, active coinbase passed")

        # PQ-08: real on-disk BDB transaction failures at issuance. Use
        # only this disposable wallet. A successful commit before a crash
        # may burn one unused index, but must never reissue it.
        activated.walletpassphrase(passphrase, 600)
        # Prepare independent ordinary funds to prove that a latched PQ
        # database failure cannot prevent an ordinary wallet spend.
        legacy_source = max((coin for coin in activated.listunspent(1)
                             if coin["address"].startswith("rgrlc1p")),
                            key=lambda coin: coin["amount"])
        assert legacy_source["amount"] > Decimal("0.3")
        legacy_funding = activated.createrawtransaction(
            [{"txid": legacy_source["txid"], "vout": legacy_source["vout"]}],
            {legacy_address: legacy_source["amount"] - Decimal("0.01")})
        legacy_signed = activated.signpqrawtransaction(legacy_funding)
        assert_equal(legacy_signed["complete"], True)
        legacy_funding_id = activated.sendrawtransaction(legacy_signed["hex"], True)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert legacy_funding_id in activated.getblock(mined[0])["tx"]
        expected = activated.getwalletinfo()["pq_next_external"]
        balance = activated.getbalance()
        coins = sorted((o["txid"], o["vout"], o["amount"]) for o in activated.listunspent(1))
        for mode in ("abort-state", "abort-child", "crash-before-commit", "crash-after-commit"):
            self.restart_node(0, activated.extra_args + ["-regtestpqdbfault=" + mode])
            activated.walletpassphrase(passphrase, 600)
            assert_equal(activated.getwalletinfo()["pq_next_external"], expected)
            if mode.startswith("abort"):
                assert_raises_rpc_error(-4, "Failed to persist", activated.getnewaddress, "", "mldsa65")
                assert_equal(activated.getwalletinfo()["pq_next_external"], expected)
                # The failure latches PQ until restart, not ordinary unlock.
                assert_raises_rpc_error(-4, "Failed to persist", activated.getnewaddress, "", "mldsa65")
                activated.walletlock()
                activated.walletpassphrase(passphrase, 600)
                activated.keypoolrefill(80)
                assert_raises_rpc_error(-4, "Failed to persist", activated.getnewaddress, "", "mldsa65")
                assert_raises_rpc_error(-4, "PQ recovery failed", activated.recoverpqkeys, 80)
                activated.settxfee(Decimal("0.001"))
                ordinary_txid = activated.sendtoaddress(activated.getnewaddress("", "legacy"), Decimal("0.1"))
                ordinary = activated.decoderawtransaction(activated.gettransaction(ordinary_txid)["hex"])
                assert all(not output["scriptPubKey"]["hex"].startswith("5120") for output in ordinary["vout"])
                for txin in ordinary["vin"]:
                    previous = activated.decoderawtransaction(activated.gettransaction(txin["txid"])["hex"])
                    assert not previous["vout"][txin["vout"]]["scriptPubKey"]["hex"].startswith("5120")
                mined = activated.generatetoaddress(1, legacy_address, 1000000)
                assert ordinary_txid in activated.getblock(mined[0])["tx"]
                balance = activated.getbalance()
                coins = sorted((o["txid"], o["vout"], o["amount"]) for o in activated.listunspent(1))
                self.stop_node(0)
            else:
                try:
                    activated.getnewaddress("", "mldsa65")
                    raise AssertionError("fault injection returned an address")
                except (http.client.RemoteDisconnected, ConnectionError):
                    pass
                # Unlike normal shutdown, an injected process exit is
                # required to be nonzero. Reset the framework bookkeeping.
                assert_equal(activated.process.wait(timeout=60),
                             86 if mode == "crash-before-commit" else 87)
                activated.running = False
                activated.process = None
                activated.rpc_connected = False
                activated.rpc = None
                if mode == "crash-after-commit":
                    expected += 1
            self.start_node(0)
            activated.walletpassphrase(passphrase, 600)
            assert_equal(activated.getwalletinfo()["pq_next_external"], expected)
            assert_equal(activated.getbalance(), balance)
            assert_equal(sorted((o["txid"], o["vout"], o["amount"]) for o in activated.listunspent(1)), coins)
            self.log.info("PQ-08 %s preserved committed counter and UTXOs", mode)
        fresh = activated.getnewaddress("", "mldsa65")
        assert fresh != next_address
        assert_equal(activated.getwalletinfo()["pq_next_external"], expected + 1)
        activated.settxfee(Decimal("0.001"))
        # Exercise PQ signing after crash recovery even though ordinary
        # coins are also available for automatic selection.
        pq_source = max((coin for coin in activated.listunspent(1)
                         if coin["address"].startswith("rgrlc1p")),
                        key=lambda coin: coin["amount"])
        raw = activated.createrawtransaction(
            [{"txid": pq_source["txid"], "vout": pq_source["vout"]}],
            {fresh: pq_source["amount"] - Decimal("0.01")})
        signed = activated.signpqrawtransaction(raw)
        assert_equal(signed["complete"], True)
        txid = activated.sendrawtransaction(signed["hex"], True)
        mined = activated.generatetoaddress(1, legacy_address, 1000000)
        assert txid in activated.getblock(mined[0])["tx"]
        self.log.info("PQ-08 real BDB abort/crash recovery and post-recovery spend passed")

if __name__ == "__main__":
    MLDSA65Regtest().main()
