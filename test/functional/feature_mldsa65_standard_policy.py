#!/usr/bin/env python3
# Copyright (c) 2026 The Garlicoin Core developers
# Distributed under the MIT software license, see COPYING.
"""Exercise PQ relay under strict mainnet-like standardness on regtest."""
import copy
from decimal import Decimal
import os
import time

from feature_mldsa65_regtest import HEIGHT, BLOCK_SPACING, next_bits, solve_garlicoin
from test_framework.blocktools import create_block, create_coinbase, add_witness_commitment
from test_framework.messages import CTransaction, FromHex
from test_framework.script import CScript, OP_1, OP_2
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes, sync_blocks, wait_until


class MLDSA65StandardPolicy(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        self.extra_args = [["-regtestmldsaheight=105", "-acceptnonstdtxn=0",
                            "-dustrelayfee=0.003", "-bytespersigop=20",
                            "-assumevalid=0", "-par=1", "-keypool=80"]
                           for _ in range(self.num_nodes)]

    def setup_network(self):
        self.setup_nodes()

    def run_test(self):
        sender, receiver = self.nodes
        legacy = sender.getnewaddress("", "legacy")
        legacy_script = bytes.fromhex(sender.validateaddress(legacy)["scriptPubKey"])
        headers = {}
        chain = {}
        clock = int(time.time()) - (HEIGHT + 20) * BLOCK_SPACING
        parent = sender.getbestblockhash()
        first = None

        def cleanup_count(node):
            # The framework enables debug logging. Count the actual extra
            # PQ scan, not the existing generic removeForReorg pass.
            path = os.path.join(node.datadir, "regtest", "debug.log")
            with open(path, "r", encoding="utf-8", errors="replace") as log:
                return log.read().count("PQ mempool cleanup: next-block activation lost")

        def block(parent_hash, height, txs=()):
            coinbase = create_coinbase(height)
            if height == 1:
                coinbase.vout[0].scriptPubKey = CScript(legacy_script)
                coinbase.rehash()
            b = create_block(int(parent_hash, 16), coinbase, clock + height * BLOCK_SPACING)
            b.nBits = next_bits(height, parent_hash, headers)
            b.nVersion = 0x20000000
            b.vtx.extend(txs)
            add_witness_commitment(b)
            solve_garlicoin(b)
            headers[b.hash] = b
            return b

        def accept(node, b):
            assert_equal(node.submitblock(b.serialize(with_witness=True).hex()), None)
            assert_equal(node.getbestblockhash(), b.hash)

        for height in range(1, HEIGHT + 1):
            b = block(parent, height)
            accept(sender, b)
            accept(receiver, b)
            chain[height] = b.hash
            parent = b.hash
            if height == 1:
                first = b.vtx[0].hash
            if height == HEIGHT - 2:
                # A raw candidate is rejected by output standardness before
                # input signature checking, even if a mature input exists.
                raw = sender.createrawtransaction([{"txid": first, "vout": 0}], {legacy: 20})
                tx = FromHex(CTransaction(), raw)
                tx.vout[0].scriptPubKey = CScript([OP_1, bytes([1]) * 32])
                assert_raises_rpc_error(-26, "scriptpubkey", sender.sendrawtransaction,
                                        tx.serialize().hex(), True)
                # Reorganize wholly below activation. No PQ-specific full
                # scan is needed; re-admission still uses current policy.
                for node in (sender, receiver):
                    scans = cleanup_count(node)
                    node.invalidateblock(b.hash)
                    assert_equal(node.getblockcount(), HEIGHT - 3)
                    assert_equal(cleanup_count(node), scans)
                    node.reconsiderblock(b.hash)
                    assert_equal(node.getbestblockhash(), b.hash)
                    assert_equal(cleanup_count(node), scans)

        assert_equal(sender.getbalance(), 50)
        passphrase = "strict-policy-disposable-wallet"
        receiver.node_encrypt_wallet(passphrase)
        self.start_node(1)
        receiver.walletpassphrase(passphrase, 600)
        destination = receiver.getnewaddress("", "mldsa65")
        receiver.settxfee(Decimal("0.001"))
        sender.settxfee(Decimal("0.001"))
        connect_nodes(sender, 1)
        wait_until(lambda: any(p["version"] != 0 for p in sender.getpeerinfo()), timeout=30)

        # Strict policy still rejects other versions and lengths. Native PQ
        # dust must be rejected even when above the legacy witness dust floor.
        raw = sender.createrawtransaction([{"txid": first, "vout": 0}], {destination: 20})
        candidate = FromHex(CTransaction(), raw)
        for script in (CScript([OP_2, bytes([1]) * 32]), CScript([OP_1, bytes([1]) * 20])):
            unknown = copy.deepcopy(candidate)
            unknown.vout[0].scriptPubKey = script
            assert_raises_rpc_error(-26, "scriptpubkey", sender.sendrawtransaction,
                                    unknown.serialize().hex(), True)
        dust = copy.deepcopy(candidate)
        dust.vout[0].nValue = 100000  # 0.001 GRLC, below PQ floor 0.015129.
        assert_raises_rpc_error(-26, "dust", sender.sendrawtransaction, dust.serialize().hex(), True)
        assert_equal(sender.getrawmempool(), [])

        # Use a signed, final funding transaction, not sendtoaddress:
        # the latter sets a height-based anti-fee-sniping locktime which
        # can independently evict the tx when tip 105 rewinds to 104.
        # Keep the ordinary legacy change and a realistic explicit fee.
        raw = sender.createrawtransaction([{"txid": first, "vout": 0}],
                                         {destination: 20, legacy: Decimal("29.99")}, 0)
        signed = sender.signrawtransaction(raw)
        assert_equal(signed["complete"], True)
        funding_hex = signed["hex"]
        assert_equal(sender.decoderawtransaction(funding_hex)["locktime"], 0)
        funding_id = sender.sendrawtransaction(funding_hex)
        assert funding_id in sender.getrawmempool()
        wait_until(lambda: funding_id in receiver.getrawmempool(), timeout=60)
        # Rewind across the activation boundary: next-block policy remains
        # active at tip 104, but both mempools must evict funding at tip 103.
        for node in (sender, receiver):
            scans = cleanup_count(node)
            node.invalidateblock(chain[HEIGHT])
            assert_equal(node.getblockcount(), HEIGHT - 1)
            assert funding_id in node.getrawmempool()
            assert_equal(cleanup_count(node), scans)
            node.invalidateblock(chain[HEIGHT - 1])
            assert_equal(node.getblockcount(), HEIGHT - 2)
            assert_equal(node.getrawmempool(), [])
            assert_equal(cleanup_count(node), scans + 1)
            assert_raises_rpc_error(-26, "scriptpubkey", node.sendrawtransaction, funding_hex, True)
            # A second rewind after deactivation must not scan again.
            node.invalidateblock(chain[HEIGHT - 2])
            assert_equal(node.getblockcount(), HEIGHT - 3)
            assert_equal(cleanup_count(node), scans + 1)
        for node in (sender, receiver):
            scans = cleanup_count(node)
            node.reconsiderblock(chain[HEIGHT - 2])
            node.reconsiderblock(chain[HEIGHT - 1])
            node.reconsiderblock(chain[HEIGHT])
            assert_equal(node.getblockcount(), HEIGHT)
            assert_equal(cleanup_count(node), scans)
        if funding_id not in sender.getrawmempool():
            assert_equal(sender.sendrawtransaction(funding_hex, True), funding_id)
        if funding_id not in receiver.getrawmempool():
            assert_equal(receiver.sendrawtransaction(funding_hex, True), funding_id)
        funding = FromHex(CTransaction(), funding_hex)
        b = block(chain[HEIGHT], HEIGHT + 1, [funding])
        accept(sender, b)
        sync_blocks([sender, receiver])
        assert_equal(receiver.getbalance(), 20)
        assert_equal(len(receiver.listunspent(1, 9999999, [destination])), 1)

        # Receiver has only the PQ UTXO: the wallet must sign it and
        # create native PQ change; a second strict node must relay it.
        receiver.walletpassphrase(passphrase, 600)
        payee = receiver.getnewaddress("", "mldsa65")
        spend_id = receiver.sendtoaddress(payee, 5)
        spend_hex = receiver.gettransaction(spend_id)["hex"]
        decoded = receiver.decoderawtransaction(spend_hex)
        assert_equal(len(decoded["vin"]), 1)
        assert_equal(decoded["vin"][0]["txid"], funding_id)
        assert_equal([len(x) for x in decoded["vin"][0]["txinwitness"]], [6618, 3904])
        assert_equal(len(decoded["vout"]), 2)
        assert all(o["scriptPubKey"]["hex"].startswith("5120") and
                   len(o["scriptPubKey"]["hex"]) == 68 for o in decoded["vout"])
        wait_until(lambda: spend_id in sender.getrawmempool(), timeout=60)
        assert_raises_rpc_error(-4, "bumpfee is not supported for transactions spending ML-DSA-65 inputs",
                                receiver.bumpfee, spend_id)
        assert spend_id in receiver.getrawmempool()
        spend = FromHex(CTransaction(), spend_hex)
        c = block(b.hash, HEIGHT + 2, [spend])
        accept(sender, c)
        sync_blocks([sender, receiver])
        assert_equal(receiver.getreceivedbyaddress(payee), 5)
        assert_equal(len(receiver.listunspent(1)), 2)
        assert_equal(sender.getrawmempool(), [])
        assert_equal(receiver.getrawmempool(), [])
        # AUD-02: simulate real BDB transaction aborts before the outgoing
        # record and after both record/counter writes, with and without
        # broadcast. Failed sends must not appear in history or spend UTXOs.
        def wallet_snapshot(node):
            info = node.getwalletinfo()
            return (info["balance"], info["txcount"],
                    sorted((o["txid"], o["vout"], o["amount"]) for o in node.listunspent(1)))

        for node_index, mode, broadcast in ((0, "abort-commit", 1),
                                             (1, "abort-tx", 1),
                                             (1, "abort-commit", 0)):
            node = self.nodes[node_index]
            snapshot = wallet_snapshot(node)
            self.restart_node(node_index, node.extra_args +
                              ["-regtestwalletwritefault=" + mode, "-walletbroadcast=" + str(broadcast)])
            connect_nodes(sender, 1)
            if node_index == 1:
                node.walletpassphrase(passphrase, 600)
            node.settxfee(Decimal("0.001"))
            recipient = destination if node_index == 0 else legacy
            assert_raises_rpc_error(-4, "Failed to persist wallet transaction",
                                    node.sendtoaddress, recipient, Decimal("0.1"))
            assert_equal(wallet_snapshot(node), snapshot)
            assert_equal(sender.getrawmempool(), [])
            assert_equal(receiver.getrawmempool(), [])
            if node_index == 1:
                assert_equal(node.getwalletinfo()["pq_recovery_required"], True)
            else:
                assert_raises_rpc_error(-4, "Previous wallet transaction write failed",
                                        node.sendtoaddress, recipient, Decimal("0.1"))
            self.restart_node(node_index)
            connect_nodes(sender, 1)
            if node_index == 1:
                node.walletpassphrase(passphrase, 600)
                assert_equal(node.getwalletinfo()["pq_recovery_required"], True)
                node.recoverpqkeys(80)
                assert_equal(node.getwalletinfo()["pq_recovery_required"], False)
            node.settxfee(Decimal("0.001"))
            assert_equal(wallet_snapshot(node), snapshot)
            assert_equal(sender.getrawmempool(), [])
            assert_equal(receiver.getrawmempool(), [])
            self.log.info("AUD-02 %s broadcast=%d: wallet state and relay unchanged across restart", mode, broadcast)

        # AUD-03: a mixed wallet must not auto-select the exact-match
        # 5 GRLC PQ coin when funding an unsigned ordinary transaction.
        ordinary_address = receiver.getnewaddress("", "legacy")
        ordinary_id = sender.sendtoaddress(ordinary_address, Decimal("8"))
        ordinary_tx = FromHex(CTransaction(), sender.gettransaction(ordinary_id)["hex"])
        mixed_block = block(c.hash, HEIGHT + 3, [ordinary_tx])
        accept(sender, mixed_block)
        sync_blocks([sender, receiver])
        assert_equal(receiver.getreceivedbyaddress(ordinary_address), 8)
        pq_coin = next(o for o in receiver.listunspent(1) if o["address"] == payee)
        raw = receiver.createrawtransaction([], {legacy: Decimal("5")})
        funded = receiver.fundrawtransaction(raw)
        funded_tx = receiver.decoderawtransaction(funded["hex"])
        assert_equal(len(funded_tx["vin"]), 1)
        assert_equal(funded_tx["vin"][0]["txid"], ordinary_id)
        preset = receiver.createrawtransaction(
            [{"txid": pq_coin["txid"], "vout": pq_coin["vout"]}], {legacy: Decimal("4")})
        assert_raises_rpc_error(-4, "fundrawtransaction does not support ML-DSA-65 inputs",
                                receiver.fundrawtransaction, preset)
        self.log.info("AUD-03 mixed unsigned funding and explicit PQ rejection passed")

        # Force selection of the confirmed 5 GRLC PQ output. With a
        # 0.001 GRLC/kB fee rate and a 5000-vbyte sigop-adjusted input,
        # provisional change 0.018 would become 0.013 after fees:
        # above legacy MIN_FINAL_CHANGE, but below PQ dust 0.015129.
        # The wallet must discard that change, not create a rejected tx.
        coins = receiver.listunspent(1)
        selected = next(o for o in coins if o["address"] == payee)
        assert_equal(selected["amount"], Decimal("5"))
        others = [{"txid": o["txid"], "vout": o["vout"]} for o in coins
                  if (o["txid"], o["vout"]) != (selected["txid"], selected["vout"])]
        assert others
        assert_equal(receiver.lockunspent(False, others), True)
        near_dust = receiver.sendtoaddress(legacy, Decimal("4.982"))
        near_dust_tx = receiver.decoderawtransaction(receiver.gettransaction(near_dust)["hex"])
        assert_equal(len(near_dust_tx["vin"]), 1)
        assert_equal(near_dust_tx["vin"][0]["txid"], selected["txid"])
        assert_equal(near_dust_tx["vin"][0]["vout"], selected["vout"])
        assert_equal(len(near_dust_tx["vout"]), 1)
        assert_equal(near_dust_tx["vout"][0]["value"], Decimal("4.982"))
        assert_equal(receiver.gettransaction(near_dust)["fee"], Decimal("-0.018"))
        wait_until(lambda: near_dust in sender.getrawmempool(), timeout=60)
        assert_equal(receiver.lockunspent(True, others), True)
        self.log.info("PQ near-dust change safely discarded; unsupported wallet bumpfee rejected")

        # A PQ coin exactly matches the payment amount before fees. At this
        # rate its fee alone is 0.075 GRLC, while the ordinary coin can pay.
        fee_cases = [(receiver.getnewaddress("", "mldsa65"), receiver.getnewaddress("", "legacy"))
                     for _ in range(2)]
        amounts = {}
        for pq_address, legacy_address in fee_cases:
            amounts[pq_address] = Decimal("0.02")
            amounts[legacy_address] = Decimal("0.04")
        fee_funding_id = sender.sendmany("", amounts)
        fee_funding = FromHex(CTransaction(), sender.gettransaction(fee_funding_id)["hex"])
        near_dust_block_tx = FromHex(CTransaction(), receiver.gettransaction(near_dust)["hex"])
        accept(sender, block(mixed_block.hash, HEIGHT + 4, [near_dust_block_tx, fee_funding]))
        sync_blocks([sender, receiver])
        receiver.settxfee(Decimal("0.015"))

        for (pq_address, legacy_address), subtract_fee in zip(fee_cases, (False, True)):
            coins = receiver.listunspent(1)
            ordinary = next(coin for coin in coins if coin["address"] == legacy_address)
            assert_equal(next(coin["amount"] for coin in coins if coin["address"] == pq_address), Decimal("0.02"))
            assert_equal(ordinary["amount"], Decimal("0.04"))
            others = [{"txid": coin["txid"], "vout": coin["vout"]} for coin in coins
                      if coin["address"] not in (pq_address, legacy_address)]
            assert_equal(receiver.lockunspent(False, others), True)
            txid = receiver.sendtoaddress(legacy, Decimal("0.02"), "", "", subtract_fee)
            tx = receiver.gettransaction(txid)
            inputs = receiver.decoderawtransaction(tx["hex"])["vin"]
            assert_equal([(i["txid"], i["vout"]) for i in inputs], [(ordinary["txid"], ordinary["vout"])])
            assert Decimal("0") < -tx["fee"] < Decimal("0.02")
            assert_equal(receiver.lockunspent(True, others), True)
        self.log.info("AUD-03 signed sends retry with a lower PQ budget when the first fee is unaffordable")
        self.log.info("Strict PQ standardness, dust, reorg, funding, P2P relay and wallet change passed")


if __name__ == "__main__":
    MLDSA65StandardPolicy().main()
