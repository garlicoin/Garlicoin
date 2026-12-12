#!/usr/bin/env python3
# Copyright (c) 2026 The Garlicoin Core developers
# Distributed under the MIT software license, see COPYING.
"""Open a copy of a real published 0.18.7 encrypted ordinary wallet and spend."""
import os
import shutil
import time
from decimal import Decimal

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error


class Wallet0187Compatibility(BitcoinTestFramework):
    def set_test_params(self):
        self.num_nodes = 1
        self.setup_clean_chain = True
        self.extra_args = [["-assumevalid=0", "-par=1", "-keypool=8",
                            "-listen=0", "-dnsseed=0", "-connect=0"]]

    def setup_network(self):
        old = os.path.realpath(os.environ["GRLC_0187_DAEMON"])
        self.new = os.path.realpath(os.path.join(self.options.srcdir, "garlicoind"))
        assert os.path.isfile(old) and os.access(old, os.X_OK)
        assert not os.path.samefile(old, self.new)
        self.add_nodes(1, self.extra_args, binary=[old], timewait=120)
        self.start_nodes()

    def run_test(self):
        node = self.nodes[0]
        assert_equal(node.getnetworkinfo()["version"], 180700)
        assert_equal(node.getblockchaininfo()["chain"], "regtest")
        address = node.getnewaddress("", "legacy")
        receive = node.getnewaddress("", "legacy")
        clock = int(time.time()) - 105 * 120
        for _ in range(101):
            clock += 120
            node.setmocktime(clock)
            assert_equal(len(node.generatetoaddress(1, address, 1000000)), 1)
        passphrase = "disposable-0187-migration"
        node.node_encrypt_wallet(passphrase)
        self.start_node(0)
        info = node.getwalletinfo()
        version = info["walletversion"]
        assert_equal(info["unlocked_until"], 0)
        assert_equal(info["pq_keypoolsize"], 0)
        assert info["balance"] > 0
        coins = node.listunspent(1)
        assert coins
        coin = coins[0]
        tip = node.getbestblockhash()
        backup = os.path.join(self.options.tmpdir, "published-0187-encrypted.dat")
        node.backupwallet(backup)
        root = os.path.join(node.datadir, "regtest")
        candidates = [os.path.join(root, "wallet.dat"),
                      os.path.join(root, "wallets", "wallet.dat")]
        wallets = [path for path in candidates if os.path.isfile(path)]
        assert_equal(len(wallets), 1)
        self.stop_node(0)
        shutil.copyfile(backup, wallets[0])
        node.args[0] = self.new
        self.start_node(0)
        assert_equal(node.getbestblockhash(), tip)
        assert_equal(node.getwalletinfo()["balance"], info["balance"])
        assert_equal(node.getwalletinfo()["walletversion"], version)
        assert_equal(node.getwalletinfo()["unlocked_until"], 0)
        assert_equal(node.getwalletinfo()["pq_keypoolsize"], 0)
        assert_raises_rpc_error(-14, "incorrect", node.walletpassphrase, "wrong", 600)
        node.walletpassphrase(passphrase, 600)
        assert_equal(node.getwalletinfo()["walletversion"], version)
        assert_equal(node.getwalletinfo()["pq_keypoolsize"], 0)
        raw = node.createrawtransaction([{"txid": coin["txid"], "vout": coin["vout"]}],
                                        {receive: coin["amount"] - Decimal("0.01")})
        signed = node.signrawtransaction(raw)
        assert_equal(signed["complete"], True)
        txid = node.sendrawtransaction(signed["hex"], True)
        node.setmocktime(clock + 120)
        block = node.generatetoaddress(1, address, 1000000)[0]
        assert txid in node.getblock(block)["tx"]
        assert_equal(node.gettxout(coin["txid"], coin["vout"]), None)
        self.log.info("Published 0.18.7 encrypted ordinary wallet opened, unlocked and spent an original output")


if __name__ == "__main__":
    Wallet0187Compatibility().main()
