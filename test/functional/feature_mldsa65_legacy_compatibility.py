#!/usr/bin/env python3
# Copyright (c) 2026 The Garlicoin Core developers
# Distributed under the MIT software license, see COPYING.
"""Mixed-version P2P compatibility using the actual published 0.18.6 daemon.

Run only on disposable regtest datadirs. The height switch is a research
fixture, not a deployment mechanism or authorization for mainnet.
"""
import os
import shutil
import subprocess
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

        # Simulate a late upgrade using an actual old binary on the
        # same disposable, pre-activation datadir. The old client can
        # follow the activation block, but cannot record PQ validation.
        self.stop_node(0)
        new_binary = new.args[0]
        new.args[0] = old.args[0]
        self.start_node(0, old.extra_args)
        connect()
        assert_equal(new.getnetworkinfo()["version"], 180600)
        assert_equal(new.getblockcount(), HEIGHT - 1)
        tip = mine(old, old_mining)
        self.stop_node(0)
        new.args[0] = new_binary

        for extra in ([], ["-prune=550"]):
            result = subprocess.run(new.args + new.extra_args + extra,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
            assert result.returncode != 0, result.stdout
            assert b"Missing ML-DSA-65 validation evidence" in result.stderr, result.stderr.decode(errors="replace")
        # A local rebuild must validate the stored blocks rather than
        # accepting the previously unmarked chainstate. No network download
        # is needed for this full-history test datadir.
        self.start_node(0, new.extra_args + ["-reindex-chainstate"])
        wait_until(lambda: new.getbestblockhash() == tip, timeout=120)
        assert_equal(new.getblockcount(), HEIGHT)
        self.restart_node(0)
        assert_equal(new.getbestblockhash(), tip)
        connect()
        self.log.info("Actual 0.18.6 chainstate across activation rejected; local rebuild and restart passed")

        passphrase = "disposable-mixed-version-regtest"
        new.node_encrypt_wallet(passphrase)
        self.start_node(0)
        connect()
        ordinary_version = new.getwalletinfo()["walletversion"]
        new.walletpassphrase(passphrase, 600)
        new.settxfee(Decimal("0.001"))
        assert_equal(new.getwalletinfo()["walletversion"], ordinary_version)
        assert_equal(new.getwalletinfo()["pq_keypoolsize"], 0)
        ordinary_txid = new.sendtoaddress(old_receive, Decimal("0.1"))
        mine(new, new_mining, txid=ordinary_txid)
        assert_equal(new.getwalletinfo()["walletversion"], ordinary_version)
        assert_equal(new.getwalletinfo()["pq_keypoolsize"], 0)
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

        # Migration uses real wallet.dat files produced by the published
        # release. Keep the chain fixed while comparing snapshots. The
        # two original wallets are disposable; never use real funds.
        def wallet_file(node):
            root = os.path.join(node.datadir, "regtest")
            candidates = [os.path.join(root, "wallet.dat"),
                          os.path.join(root, "wallets", "wallet.dat")]
            files = [path for path in candidates if os.path.isfile(path)]
            assert_equal(len(files), 1)
            return files[0]

        def snapshot(node):
            info = node.getwalletinfo()
            fields = ("balance", "unconfirmed_balance", "immature_balance",
                      "txcount", "hdmasterkeyid")
            coins = sorted((o["txid"], o["vout"], o["amount"],
                            o.get("address", ""), o["scriptPubKey"], o["spendable"])
                           for o in node.listunspent(1))
            history = sorted((e.get("txid", ""), e.get("vout", -1),
                              e["category"], e["amount"], e.get("address", ""),
                              e.get("account", ""), e.get("confirmations", 0),
                              e.get("blockhash", ""))
                             for e in node.listtransactions("*", 1000, 0, True))
            return ({field: info.get(field) for field in fields}, coins, history)

        def address_snapshot(node, addresses):
            result = {}
            for address in addresses:
                info = node.validateaddress(address)
                assert_equal(info["isvalid"], True)
                assert_equal(info["ismine"], True)
                result[address] = {field: info.get(field) for field in
                                   ("scriptPubKey", "account", "pubkey",
                                    "hdkeypath", "hdmasterkeyid", "iswatchonly")}
            return result

        # Create actual funded legacy, nested SegWit and native SegWit
        # addresses and preserve nonempty labels in the old wallet.
        nested = old.getnewaddress("migration-nested", "p2sh-segwit")
        segwit = old.getnewaddress("migration-segwit", "bech32")
        old.setaccount(old_pq_payee, "migration-legacy")
        txid = old.sendmany("", {nested: Decimal("0.25"), segwit: Decimal("0.25")})
        wait_until(lambda: txid in new.getrawmempool(), timeout=60)
        mine(new, new_mining, txid=txid)
        wait_until(lambda: old.getreceivedbyaddress(segwit) == Decimal("0.25") and
                   old.getreceivedbyaddress(nested) == Decimal("0.25"), timeout=30)
        addresses = (old_mining, old_receive, old_pq_payee, nested, segwit)
        message = "Garlicoin disposable migration regression"
        original_signature = old.signmessage(old_pq_payee, message)
        old_plain = os.path.join(self.options.tmpdir, "published-0186-plain.dat")
        plain_snapshot = snapshot(old)
        plain_addresses = address_snapshot(old, addresses)
        plain_version = old.getwalletinfo()["walletversion"]
        assert plain_snapshot[0]["balance"] > 0
        assert plain_snapshot[0]["hdmasterkeyid"]
        assert plain_snapshot[1] and plain_snapshot[2]
        old.backupwallet(old_plain)

        # Replace only the stopped research wallet, not the chain or
        # activation metadata. The published wallet file is unchanged.
        new_wallet_path = wallet_file(new)
        self.stop_node(0)
        shutil.copyfile(old_plain, new_wallet_path)
        self.start_node(0)
        connect()
        assert_equal(new.getbestblockhash(), old.getbestblockhash())
        assert_equal(snapshot(new), plain_snapshot)
        assert_equal(address_snapshot(new, addresses), plain_addresses)
        assert_equal(new.getwalletinfo()["walletversion"], plain_version)
        assert "unlocked_until" not in new.getwalletinfo()
        assert_equal(new.getwalletinfo()["pq_next_index"], 0)
        signature = new.signmessage(old_pq_payee, message)
        assert old.verifymessage(old_pq_payee, signature, message)
        assert new.verifymessage(old_pq_payee, original_signature, message)
        self.log.info("Published 0.18.6 plaintext wallet: exact balance, UTXOs, history, labels, HD root and private key preserved")

        # Encrypt the source wallet using the actual old binary. Its
        # normal encryption operation can rotate the legacy HD master;
        # compare against the encrypted source, not the plaintext root.
        migration_pass = "disposable-0186-encrypted-migration"
        old.node_encrypt_wallet(migration_pass)
        self.start_node(1)
        connect()
        old.walletpassphrase(migration_pass, 600)
        assert old.verifymessage(old_pq_payee, old.signmessage(old_pq_payee, message), message)
        old.walletlock()
        encrypted_snapshot = snapshot(old)
        encrypted_addresses = address_snapshot(old, addresses)
        encrypted_version = old.getwalletinfo()["walletversion"]
        old_encrypted = os.path.join(self.options.tmpdir, "published-0186-encrypted.dat")
        old.backupwallet(old_encrypted)

        self.stop_node(0)
        shutil.copyfile(old_encrypted, new_wallet_path)
        self.start_node(0)
        connect()
        assert_equal(snapshot(new), encrypted_snapshot)
        assert_equal(address_snapshot(new, addresses), encrypted_addresses)
        assert_equal(new.getwalletinfo()["walletversion"], encrypted_version)
        assert_equal(new.getwalletinfo()["unlocked_until"], 0)
        assert_raises_rpc_error(-13, "walletpassphrase", new.signmessage, old_pq_payee, message)
        assert_raises_rpc_error(-14, "incorrect", new.walletpassphrase, "wrong", 600)
        new.walletpassphrase(migration_pass, 600)
        # A normal unlock preserves the original encrypted wallet format.
        assert_equal(new.getwalletinfo()["walletversion"], encrypted_version)
        assert_equal(new.getwalletinfo()["pq_keypoolsize"], 0)
        assert_equal(snapshot(new), encrypted_snapshot)
        assert_equal(address_snapshot(new, addresses), encrypted_addresses)
        assert old.verifymessage(old_pq_payee, new.signmessage(old_pq_payee, message), message)
        assert_equal(new.getwalletinfo()["pq_next_index"], 0)
        migrated_pq = new.getnewaddress("migrated-pq", "mldsa65")
        assert_equal(new.getwalletinfo()["walletversion"], 180703)
        assert_equal(new.getpqaddressinfo(migrated_pq)["known"], True)
        self.log.info("Published 0.18.6 encrypted wallet: original passphrase, keys, HD root, UTXOs and history preserved after PQ initialization")

        # Spend specific outputs belonging to the original old wallet,
        # not a newly created research wallet coin. Fund and spend PQ.
        # Use the two explicitly funded old-wallet SegWit outputs, not
        # an earlier output that the old wallet's coin selection might
        # have consumed during the final self-payment.
        original_coins = [o for o in new.listunspent(1)
                          if o["txid"] == txid and o["address"] in (nested, segwit)]
        assert_equal(len(original_coins), 2)
        assert_equal({o["address"] for o in original_coins}, {nested, segwit})
        assert all(o["amount"] == Decimal("0.25") for o in original_coins)
        raw = new.createrawtransaction([{"txid": o["txid"], "vout": o["vout"]}
                                        for o in original_coins],
                                       {migrated_pq: Decimal("0.49")})
        signed_legacy = new.signrawtransaction(raw)
        assert_equal(signed_legacy["complete"], True)
        migrated_funding = new.sendrawtransaction(signed_legacy["hex"], True)
        # Mine to an independent address from the original research
        # wallet, avoiding any concurrent issuance from cloned HD pools.
        mine(new, new_mining, txid=migrated_funding)
        for original in original_coins:
            assert_equal(new.gettxout(original["txid"], original["vout"]), None)
        assert_equal(new.gettxout(migrated_funding, 0)["value"], Decimal("0.49"))
        new.walletlock()
        self.restart_node(0)
        connect()
        assert_equal(new.getwalletinfo()["unlocked_until"], 0)
        assert_equal(new.getpqaddressinfo(migrated_pq)["known"], True)
        new.walletpassphrase(migration_pass, 600)
        raw = new.createrawtransaction([{"txid": migrated_funding, "vout": 0}],
                                       {new_legacy: Decimal("0.48")})
        signed_pq = new.signpqrawtransaction(raw)
        assert_equal(signed_pq["complete"], True)
        migrated_spend = new.sendrawtransaction(signed_pq["hex"], True)
        mine(new, new_mining, txid=migrated_spend)
        assert_equal(new.gettxout(migrated_funding, 0), None)
        assert_equal(old.gettxout(migrated_spend, 0)["value"], Decimal("0.48"))
        self.log.info("Migrated old wallet spent original nested/native SegWit UTXOs into PQ and spent PQ after restart")

        # A PQ wallet must never be silently downgraded. Try the actual
        # published binary against a COPY of the migrated wallet, then
        # restore the original old wallet regardless of the outcome.
        new.walletlock()
        pq_backup = os.path.join(self.options.tmpdir, "migrated-pq-wallet.dat")
        new.backupwallet(pq_backup)
        old_backup = os.path.join(self.options.tmpdir, "old-wallet-before-downgrade.dat")
        old.backupwallet(old_backup)
        old_wallet_path = wallet_file(old)
        self.stop_node(1)
        try:
            shutil.copyfile(pq_backup, old_wallet_path)
            result = subprocess.run(old.args + old.extra_args, stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, timeout=60)
            assert result.returncode != 0, "old client accepted PQ wallet"
            assert b"Wallet requires newer version" in result.stderr, result.stderr.decode(errors="replace")
        finally:
            shutil.copyfile(old_backup, old_wallet_path)
        self.start_node(1)
        connect()
        assert_equal(old.getbestblockhash(), new.getbestblockhash())
        self.log.info("Published 0.18.6 refused downgrade of migrated PQ wallet; original old wallet restored")
        self.log.info("Published 0.18.6 wallet migration and downgrade protection passed")



if __name__ == "__main__":
    MLDSA65LegacyCompatibility().main()
