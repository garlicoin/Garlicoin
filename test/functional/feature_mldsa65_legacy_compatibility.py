#!/usr/bin/env python3
# Copyright (c) 2026 The Garlicoin Core developers
# Distributed under the MIT software license, see COPYING.
"""Mixed-version P2P compatibility using the actual published 0.18.6 daemon.

Run only on disposable regtest datadirs. The height switch is a research
fixture, not a deployment mechanism or authorization for mainnet.
"""
import os
import time
from decimal import Decimal

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, connect_nodes, wait_until

HEIGHT = 105
SPACING = 120


class MLDSA65LegacyCompatibility(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        common = ["-assumevalid=0", "-par=1", "-keypool=8",
                  "-listen=1", "-bind=127.0.0.1", "-dnsseed=0",
                  "-connect=0", "-whitelist=127.0.0.1"]
        self.extra_args = [common + ["-regtestmldsaheight=%d" % HEIGHT], list(common)]

    def setup_network(self):
        # Do not silently substitute the new daemon for the old binary.
        old = os.path.realpath(os.environ["GRLC_LEGACY_DAEMON"])
        new = os.path.realpath(os.path.join(self.options.srcdir, "garlicoind"))
        assert os.path.isfile(old) and os.access(old, os.X_OK)
        assert not os.path.samefile(old, new)
        self.add_nodes(2, self.extra_args, binary=[new, old], timewait=120)
        self.start_nodes()

    def run_test(self):
        new, old = self.nodes
        assert_equal(old.getnetworkinfo()["version"], 180600)
        assert_equal(new.getblockchaininfo()["chain"], "regtest")
        assert_equal(old.getblockchaininfo()["chain"], "regtest")
        assert_equal(new.getbestblockhash(), old.getbestblockhash())
        # Independent binary and RPC contract, not just another unactivated
        # research node (both clients intentionally still report 0.18.6).
        assert_raises_rpc_error(-32601, "Method not found", old.getpqaddressinfo, "invalid")
        self.log.info("Published Garlicoin 0.18.6 daemon and research daemon started")

        clock = int(time.time()) - (HEIGHT + 20) * SPACING

        def connect():
            # One actual bidirectional P2P connection, no submitblock relay.
            connect_nodes(new, 1)
            wait_until(lambda: any(p["version"] > 0 for p in new.getpeerinfo()) and
                       any(p["version"] > 0 for p in old.getpeerinfo()), timeout=60)

        def mine(miner, address, count=1, txid=None):
            nonlocal clock
            other = old if miner is new else new
            for _ in range(count):
                clock += SPACING
                for node in self.nodes:
                    node.setmocktime(clock)
                previous = miner.getblockcount()
                hashes = miner.generatetoaddress(1, address, 1000000)
                assert_equal(len(hashes), 1)
                tip = hashes[0]
                assert_equal(miner.getblockcount(), previous + 1)
                wait_until(lambda: other.getbestblockhash() == tip, timeout=90)
                assert_equal(other.getblockcount(), previous + 1)
                if txid is not None:
                    assert txid in miner.getblock(tip)["tx"], "transaction absent from mined block"
                    assert txid in other.getblock(tip)["tx"], "peer missing transaction"
            return tip

        def relay(sender, receiver, address, amount):
            sender.settxfee(Decimal("0.001"))
            txid = sender.sendtoaddress(address, amount)
            wait_until(lambda: txid in receiver.getrawmempool(), timeout=60)
            return txid

        connect()
        old_mining = old.getnewaddress("", "legacy")
        new_mining = new.getnewaddress("", "legacy")
        # Space timestamps apart because Garlicoin regtest still uses DGW.
        # Native old miner creates all funding blocks; each must arrive
        # through P2P at the new daemon, including the DGW boundary.
        mine(old, old_mining, 101)
        self.log.info("Old native miner: 101 blocks synchronized to research node")
        assert_raises_rpc_error(-4, "active opt-in regtest", new.getnewaddress, "", "mldsa65")

        new_legacy = new.getnewaddress("", "legacy")
        new_segwit = new.getnewaddress("", "bech32")
        assert_equal(old.validateaddress(new_segwit)["isvalid"], True)
        txid = relay(old, new, new_legacy, Decimal("5"))
        mine(new, new_mining, txid=txid)  # 102, new miner confirms old payment
        wait_until(lambda: new.getreceivedbyaddress(new_legacy) == Decimal("5"), timeout=30)
        txid = relay(old, new, new_segwit, Decimal("3"))
        mine(old, old_mining, txid=txid)  # 103
        wait_until(lambda: new.getreceivedbyaddress(new_segwit) == Decimal("3"), timeout=30)
        old_receive = old.getnewaddress("", "legacy")
        txid = relay(new, old, old_receive, Decimal("1"))
        mine(new, new_mining, txid=txid)  # 104
        wait_until(lambda: old.getreceivedbyaddress(old_receive) == Decimal("1"), timeout=30)
        assert_equal(new.getblockcount(), HEIGHT - 1)
        assert_raises_rpc_error(-4, "active opt-in regtest", new.getnewaddress, "", "mldsa65")
        self.log.info("Bidirectional legacy/SegWit payment relay and native mining passed before activation")

        # A block from the actual old miner can cross the experimental
        # boundary when it obeys the new rules; it has no PQ inputs.
        mine(old, old_mining)
        assert_equal(new.getblockcount(), HEIGHT)
        passphrase = "disposable-mixed-version-regtest"
        new.node_encrypt_wallet(passphrase)
        self.start_node(0)
        connect()
        new.walletpassphrase(passphrase, 600)
        new.settxfee(Decimal("0.001"))
        pq = new.getnewaddress("", "mldsa65")
        assert_equal(new.getpqaddressinfo(pq)["known"], True)
        assert_equal(old.validateaddress(pq)["isvalid"], False)

        # The old mempool is not required to relay unknown witness spends.
        # A valid PQ funding block and a valid signed PQ spend must still
        # synchronize through ordinary P2P block propagation.
        funding = new.sendtoaddress(pq, Decimal("2"))
        mine(new, new_mining, txid=funding)
        coins = [c for c in new.listunspent(1) if c["txid"] == funding and c["address"] == pq]
        assert_equal(len(coins), 1)
        coin = coins[0]
        assert_equal(coin["amount"], Decimal("2"))
        assert_equal(old.gettxout(funding, coin["vout"])["value"], coin["amount"])

        old_pq_payee = old.getnewaddress("", "legacy")
        raw = new.createrawtransaction([{"txid": funding, "vout": coin["vout"]}],
                                       {old_pq_payee: Decimal("1.99")})
        signed = new.signpqrawtransaction(raw)
        assert_equal(signed["complete"], True)
        spend = new.sendrawtransaction(signed["hex"], True)
        mine(new, new_mining, txid=spend)
        wait_until(lambda: old.getreceivedbyaddress(old_pq_payee) == Decimal("1.99"), timeout=30)
        assert_equal(old.gettxout(funding, coin["vout"]), None)
        assert_equal(new.gettxout(funding, coin["vout"]), None)
        self.log.info("Published 0.18.6 accepted valid PQ funding and spend blocks via P2P")

        # Verify the old miner remains usable after PQ blocks, and ordinary
        # wallet traffic still crosses the version boundary.
        final_address = new.getnewaddress("", "legacy")
        txid = relay(old, new, final_address, Decimal("0.5"))
        tip = mine(old, old_mining, txid=txid)
        wait_until(lambda: new.getreceivedbyaddress(final_address) == Decimal("0.5"), timeout=30)
        self.restart_node(0)
        connect()
        assert_equal(new.getbestblockhash(), tip)
        assert_equal(old.getbestblockhash(), tip)
        assert_equal(new.getreceivedbyaddress(final_address), Decimal("0.5"))
        self.log.info("Mixed-version P2P compatibility passed before and after experimental activation")


if __name__ == "__main__":
    MLDSA65LegacyCompatibility().main()
