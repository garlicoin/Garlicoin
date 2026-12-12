// Copyright (c) 2012-2017 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <wallet/wallet.h>

#include <set>
#include <stdint.h>
#include <utility>
#include <vector>

#include <chain.h>
#include <chainparams.h>
#include <consensus/validation.h>
#include <rpc/server.h>
#include <script/standard.h>
#include <test/test_bitcoin.h>
#include <validation.h>
#include <wallet/coincontrol.h>
#include <wallet/db.h>
#include <wallet/walletdb.h>
#include <wallet/test/wallet_test_fixture.h>

#include <boost/test/unit_test.hpp>
#include <univalue.h>

extern UniValue importmulti(const JSONRPCRequest& request);
extern UniValue dumpwallet(const JSONRPCRequest& request);
extern UniValue importwallet(const JSONRPCRequest& request);

// how many times to run all the tests to have a chance to catch errors that only show up with particular random shuffles
#define RUN_TESTS 100

// some tests fail 1% of the time due to bad luck.
// we repeat those tests this many times and only complain if all iterations of the test fail
#define RANDOM_REPEATS 5

std::vector<std::unique_ptr<CWalletTx>> wtxn;

typedef std::set<CInputCoin> CoinSet;

BOOST_FIXTURE_TEST_SUITE(wallet_tests, WalletTestingSetup)

static const CWallet testWallet;
static std::vector<COutput> vCoins;

static void add_coin(const CAmount& nValue, int nAge = 6*24, bool fIsFromMe = false, int nInput=0, bool pq=false)
{
    static int nextLockTime = 0;
    CMutableTransaction tx;
    tx.nLockTime = nextLockTime++;        // so all transactions get different hashes
    tx.vout.resize(nInput+1);
    tx.vout[nInput].nValue = nValue;
    if (pq) tx.vout[nInput].scriptPubKey = CScript() << OP_1 << std::vector<unsigned char>(32, 1);
    if (fIsFromMe) {
        // IsFromMe() returns (GetDebit() > 0), and GetDebit() is 0 if vin.empty(),
        // so stop vin being empty, and cache a non-zero Debit to fake out IsFromMe()
        tx.vin.resize(1);
    }
    std::unique_ptr<CWalletTx> wtx(new CWalletTx(&testWallet, MakeTransactionRef(std::move(tx))));
    if (fIsFromMe)
    {
        wtx->fDebitCached = true;
        wtx->nDebitCached = 1;
    }
    COutput output(wtx.get(), nInput, nAge, true /* spendable */, true /* solvable */, true /* safe */);
    vCoins.push_back(output);
    wtxn.emplace_back(std::move(wtx));
}

static void empty_wallet(void)
{
    vCoins.clear();
    wtxn.clear();
}

static bool equal_sets(CoinSet a, CoinSet b)
{
    std::pair<CoinSet::iterator, CoinSet::iterator> ret = mismatch(a.begin(), a.end(), b.begin());
    return ret.first == a.end() && ret.second == b.end();
}

BOOST_AUTO_TEST_CASE(pq_bounded_coin_selection)
{
    LOCK2(cs_main, testWallet.cs_wallet);
    empty_wallet();
    CoinSet coins;
    CAmount value = 0;
    for (int i = 0; i < 17; ++i) add_coin(COIN, 10, false, 0, true);
    // Without a budget the existing exact-match path takes all 17.
    BOOST_REQUIRE(testWallet.SelectCoinsMinConf(17 * COIN, 1, 1, 0, vCoins, coins, value));
    BOOST_CHECK_EQUAL(coins.size(), 17);
    BOOST_CHECK(!testWallet.SelectCoinsMinConf(17 * COIN, 1, 1, 0, vCoins, coins, value, 16));
    // A larger PQ coin makes the same payment feasible within the limit.
    add_coin(2 * COIN, 10, false, 0, true);
    BOOST_REQUIRE(testWallet.SelectCoinsMinConf(17 * COIN, 1, 1, 0, vCoins, coins, value, 16));
    BOOST_CHECK_EQUAL(coins.size(), 16);
    BOOST_CHECK_EQUAL(value, 17 * COIN);
    // An ineligible larger coin must not displace a confirmed one.
    add_coin(100 * COIN, 0, false, 0, true);
    BOOST_REQUIRE(testWallet.SelectCoinsMinConf(17 * COIN, 1, 1, 0, vCoins, coins, value, 16));
    BOOST_CHECK_EQUAL(value, 17 * COIN);
    // A zero budget still permits legacy funding, even if a PQ exact
    // match exists. A reduced budget permits a mixed alternative.
    add_coin(20 * COIN, 10);
    BOOST_REQUIRE(testWallet.SelectCoinsMinConf(17 * COIN, 1, 1, 0, vCoins, coins, value, 0));
    BOOST_CHECK_EQUAL(coins.size(), 1);
    BOOST_CHECK_EQUAL(value, 20 * COIN);
    BOOST_CHECK(!IsMLDSA65Script(coins.begin()->txout.scriptPubKey));
    BOOST_REQUIRE(testWallet.SelectCoinsMinConf(21 * COIN, 1, 1, 0, vCoins, coins, value, 1));
    BOOST_CHECK_EQUAL(coins.size(), 2);
    BOOST_CHECK_EQUAL(value, 22 * COIN);
    empty_wallet();
}

BOOST_AUTO_TEST_CASE(coin_selection_tests)
{
    CoinSet setCoinsRet, setCoinsRet2;
    CAmount nValueRet;

    LOCK(testWallet.cs_wallet);

    // test multiple times to allow for differences in the shuffle order
    for (int i = 0; i < RUN_TESTS; i++)
    {
        empty_wallet();

        // with an empty wallet we can't even pay one cent
        BOOST_CHECK(!testWallet.SelectCoinsMinConf( 1 * CENT, 1, 6, 0, vCoins, setCoinsRet, nValueRet));

        add_coin(1*CENT, 4);        // add a new 1 cent coin

        // with a new 1 cent coin, we still can't find a mature 1 cent
        BOOST_CHECK(!testWallet.SelectCoinsMinConf( 1 * CENT, 1, 6, 0, vCoins, setCoinsRet, nValueRet));

        // but we can find a new 1 cent
        BOOST_CHECK( testWallet.SelectCoinsMinConf( 1 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 1 * CENT);

        add_coin(2*CENT);           // add a mature 2 cent coin

        // we can't make 3 cents of mature coins
        BOOST_CHECK(!testWallet.SelectCoinsMinConf( 3 * CENT, 1, 6, 0, vCoins, setCoinsRet, nValueRet));

        // we can make 3 cents of new  coins
        BOOST_CHECK( testWallet.SelectCoinsMinConf( 3 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 3 * CENT);

        add_coin(5*CENT);           // add a mature 5 cent coin,
        add_coin(10*CENT, 3, true); // a new 10 cent coin sent from one of our own addresses
        add_coin(20*CENT);          // and a mature 20 cent coin

        // now we have new: 1+10=11 (of which 10 was self-sent), and mature: 2+5+20=27.  total = 38

        // we can't make 38 cents only if we disallow new coins:
        BOOST_CHECK(!testWallet.SelectCoinsMinConf(38 * CENT, 1, 6, 0, vCoins, setCoinsRet, nValueRet));
        // we can't even make 37 cents if we don't allow new coins even if they're from us
        BOOST_CHECK(!testWallet.SelectCoinsMinConf(38 * CENT, 6, 6, 0, vCoins, setCoinsRet, nValueRet));
        // but we can make 37 cents if we accept new coins from ourself
        BOOST_CHECK( testWallet.SelectCoinsMinConf(37 * CENT, 1, 6, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 37 * CENT);
        // and we can make 38 cents if we accept all new coins
        BOOST_CHECK( testWallet.SelectCoinsMinConf(38 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 38 * CENT);

        // try making 34 cents from 1,2,5,10,20 - we can't do it exactly
        BOOST_CHECK( testWallet.SelectCoinsMinConf(34 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 35 * CENT);       // but 35 cents is closest
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 3U);     // the best should be 20+10+5.  it's incredibly unlikely the 1 or 2 got included (but possible)

        // when we try making 7 cents, the smaller coins (1,2,5) are enough.  We should see just 2+5
        BOOST_CHECK( testWallet.SelectCoinsMinConf( 7 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 7 * CENT);
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 2U);

        // when we try making 8 cents, the smaller coins (1,2,5) are exactly enough.
        BOOST_CHECK( testWallet.SelectCoinsMinConf( 8 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK(nValueRet == 8 * CENT);
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 3U);

        // when we try making 9 cents, no subset of smaller coins is enough, and we get the next bigger coin (10)
        BOOST_CHECK( testWallet.SelectCoinsMinConf( 9 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 10 * CENT);
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U);

        // now clear out the wallet and start again to test choosing between subsets of smaller coins and the next biggest coin
        empty_wallet();

        add_coin( 6*CENT);
        add_coin( 7*CENT);
        add_coin( 8*CENT);
        add_coin(20*CENT);
        add_coin(30*CENT); // now we have 6+7+8+20+30 = 71 cents total

        // check that we have 71 and not 72
        BOOST_CHECK( testWallet.SelectCoinsMinConf(71 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK(!testWallet.SelectCoinsMinConf(72 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));

        // now try making 16 cents.  the best smaller coins can do is 6+7+8 = 21; not as good at the next biggest coin, 20
        BOOST_CHECK( testWallet.SelectCoinsMinConf(16 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 20 * CENT); // we should get 20 in one coin
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U);

        add_coin( 5*CENT); // now we have 5+6+7+8+20+30 = 75 cents total

        // now if we try making 16 cents again, the smaller coins can make 5+6+7 = 18 cents, better than the next biggest coin, 20
        BOOST_CHECK( testWallet.SelectCoinsMinConf(16 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 18 * CENT); // we should get 18 in 3 coins
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 3U);

        add_coin( 18*CENT); // now we have 5+6+7+8+18+20+30

        // and now if we try making 16 cents again, the smaller coins can make 5+6+7 = 18 cents, the same as the next biggest coin, 18
        BOOST_CHECK( testWallet.SelectCoinsMinConf(16 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 18 * CENT);  // we should get 18 in 1 coin
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U); // because in the event of a tie, the biggest coin wins

        // now try making 11 cents.  we should get 5+6
        BOOST_CHECK( testWallet.SelectCoinsMinConf(11 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 11 * CENT);
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 2U);

        // check that the smallest bigger coin is used
        add_coin( 1*COIN);
        add_coin( 2*COIN);
        add_coin( 3*COIN);
        add_coin( 4*COIN); // now we have 5+6+7+8+18+20+30+100+200+300+400 = 1094 cents
        BOOST_CHECK( testWallet.SelectCoinsMinConf(95 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 1 * COIN);  // we should get 1 BTC in 1 coin
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U);

        BOOST_CHECK( testWallet.SelectCoinsMinConf(195 * CENT, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 2 * COIN);  // we should get 2 BTC in 1 coin
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U);

        // empty the wallet and start again, now with fractions of a cent, to test small change avoidance

        empty_wallet();
        add_coin(MIN_CHANGE * 1 / 10);
        add_coin(MIN_CHANGE * 2 / 10);
        add_coin(MIN_CHANGE * 3 / 10);
        add_coin(MIN_CHANGE * 4 / 10);
        add_coin(MIN_CHANGE * 5 / 10);

        // try making 1 * MIN_CHANGE from the 1.5 * MIN_CHANGE
        // we'll get change smaller than MIN_CHANGE whatever happens, so can expect MIN_CHANGE exactly
        BOOST_CHECK( testWallet.SelectCoinsMinConf(MIN_CHANGE, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, MIN_CHANGE);

        // but if we add a bigger coin, small change is avoided
        add_coin(1111*MIN_CHANGE);

        // try making 1 from 0.1 + 0.2 + 0.3 + 0.4 + 0.5 + 1111 = 1112.5
        BOOST_CHECK( testWallet.SelectCoinsMinConf(1 * MIN_CHANGE, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 1 * MIN_CHANGE); // we should get the exact amount

        // if we add more small coins:
        add_coin(MIN_CHANGE * 6 / 10);
        add_coin(MIN_CHANGE * 7 / 10);

        // and try again to make 1.0 * MIN_CHANGE
        BOOST_CHECK( testWallet.SelectCoinsMinConf(1 * MIN_CHANGE, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 1 * MIN_CHANGE); // we should get the exact amount

        // Scaled-down Mt. Gox consolidation regression: twenty 50-GRLC
        // outputs contain 1000 GRLC. Select exactly ten without change.
        empty_wallet();
        for (int j = 0; j < 20; j++)
            add_coin(50 * COIN);

        BOOST_REQUIRE(testWallet.SelectCoinsMinConf(500 * COIN, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 500 * COIN);
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 10U);
        // The original unscaled target exceeds all available funds.
        BOOST_CHECK(!testWallet.SelectCoinsMinConf(500000 * COIN, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK(setCoinsRet.empty());
        BOOST_CHECK_EQUAL(nValueRet, 0);

        // if there's not enough in the smaller coins to make at least 1 * MIN_CHANGE change (0.5+0.6+0.7 < 1.0+1.0),
        // we need to try finding an exact subset anyway

        // sometimes it will fail, and so we use the next biggest coin:
        empty_wallet();
        add_coin(MIN_CHANGE * 5 / 10);
        add_coin(MIN_CHANGE * 6 / 10);
        add_coin(MIN_CHANGE * 7 / 10);
        add_coin(1111 * MIN_CHANGE);
        BOOST_CHECK( testWallet.SelectCoinsMinConf(1 * MIN_CHANGE, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 1111 * MIN_CHANGE); // we get the bigger coin
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U);

        // but sometimes it's possible, and we use an exact subset (0.4 + 0.6 = 1.0)
        empty_wallet();
        add_coin(MIN_CHANGE * 4 / 10);
        add_coin(MIN_CHANGE * 6 / 10);
        add_coin(MIN_CHANGE * 8 / 10);
        add_coin(1111 * MIN_CHANGE);
        BOOST_CHECK( testWallet.SelectCoinsMinConf(MIN_CHANGE, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, MIN_CHANGE);   // we should get the exact amount
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 2U); // in two coins 0.4+0.6

        // test avoiding small change
        empty_wallet();
        add_coin(MIN_CHANGE * 5 / 100);
        add_coin(MIN_CHANGE * 1);
        add_coin(MIN_CHANGE * 100);

        // trying to make 100.01 from these three coins
        BOOST_CHECK(testWallet.SelectCoinsMinConf(MIN_CHANGE * 10001 / 100, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, MIN_CHANGE * 10105 / 100); // we should get all coins
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 3U);

        // but if we try to make 99.9, we should take the bigger of the two small coins to avoid small change
        BOOST_CHECK(testWallet.SelectCoinsMinConf(MIN_CHANGE * 9990 / 100, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
        BOOST_CHECK_EQUAL(nValueRet, 101 * MIN_CHANGE);
        BOOST_CHECK_EQUAL(setCoinsRet.size(), 2U);

        // test with many inputs
        for (CAmount amt=1500; amt < COIN; amt*=10) {
             empty_wallet();
             // Create 676 inputs (=  (old MAX_STANDARD_TX_SIZE == 100000)  / 148 bytes per input)
             for (uint16_t j = 0; j < 676; j++)
                 add_coin(amt);
             BOOST_CHECK(testWallet.SelectCoinsMinConf(2000, 1, 1, 0, vCoins, setCoinsRet, nValueRet));
             if (amt - 2000 < MIN_CHANGE) {
                 // needs more than one input:
                 uint16_t returnSize = std::ceil((2000.0 + MIN_CHANGE)/amt);
                 CAmount returnValue = amt * returnSize;
                 BOOST_CHECK_EQUAL(nValueRet, returnValue);
                 BOOST_CHECK_EQUAL(setCoinsRet.size(), returnSize);
             } else {
                 // one input is sufficient:
                 BOOST_CHECK_EQUAL(nValueRet, amt);
                 BOOST_CHECK_EQUAL(setCoinsRet.size(), 1U);
             }
        }

        // test randomness
        {
            empty_wallet();
            for (int i2 = 0; i2 < 100; i2++)
                add_coin(COIN);

            // picking 50 from 100 coins doesn't depend on the shuffle,
            // but does depend on randomness in the stochastic approximation code
            BOOST_CHECK(testWallet.SelectCoinsMinConf(50 * COIN, 1, 6, 0, vCoins, setCoinsRet , nValueRet));
            BOOST_CHECK(testWallet.SelectCoinsMinConf(50 * COIN, 1, 6, 0, vCoins, setCoinsRet2, nValueRet));
            BOOST_CHECK(!equal_sets(setCoinsRet, setCoinsRet2));

            int fails = 0;
            for (int j = 0; j < RANDOM_REPEATS; j++)
            {
                // selecting 1 from 100 identical coins depends on the shuffle; this test will fail 1% of the time
                // run the test RANDOM_REPEATS times and only complain if all of them fail
                BOOST_CHECK(testWallet.SelectCoinsMinConf(COIN, 1, 6, 0, vCoins, setCoinsRet , nValueRet));
                BOOST_CHECK(testWallet.SelectCoinsMinConf(COIN, 1, 6, 0, vCoins, setCoinsRet2, nValueRet));
                if (equal_sets(setCoinsRet, setCoinsRet2))
                    fails++;
            }
            BOOST_CHECK_NE(fails, RANDOM_REPEATS);

            // add 75 cents in small change.  not enough to make 90 cents,
            // then try making 90 cents.  there are multiple competing "smallest bigger" coins,
            // one of which should be picked at random
            add_coin(5 * CENT);
            add_coin(10 * CENT);
            add_coin(15 * CENT);
            add_coin(20 * CENT);
            add_coin(25 * CENT);

            fails = 0;
            for (int j = 0; j < RANDOM_REPEATS; j++)
            {
                // selecting 1 from 100 identical coins depends on the shuffle; this test will fail 1% of the time
                // run the test RANDOM_REPEATS times and only complain if all of them fail
                BOOST_CHECK(testWallet.SelectCoinsMinConf(90*CENT, 1, 6, 0, vCoins, setCoinsRet , nValueRet));
                BOOST_CHECK(testWallet.SelectCoinsMinConf(90*CENT, 1, 6, 0, vCoins, setCoinsRet2, nValueRet));
                if (equal_sets(setCoinsRet, setCoinsRet2))
                    fails++;
            }
            BOOST_CHECK_NE(fails, RANDOM_REPEATS);
        }
    }
    empty_wallet();
}

BOOST_AUTO_TEST_CASE(ApproximateBestSubset)
{
    CoinSet setCoinsRet;
    CAmount nValueRet;

    LOCK(testWallet.cs_wallet);

    empty_wallet();

    // Test vValue sort order
    for (int i = 0; i < 1000; i++)
        add_coin(1000 * COIN);
    add_coin(3 * COIN);

    BOOST_CHECK(testWallet.SelectCoinsMinConf(1003 * COIN, 1, 6, 0, vCoins, setCoinsRet, nValueRet));
    BOOST_CHECK_EQUAL(nValueRet, 1003 * COIN);
    BOOST_CHECK_EQUAL(setCoinsRet.size(), 2U);

    empty_wallet();
}

static void AddKey(CWallet& wallet, const CKey& key)
{
    LOCK(wallet.cs_wallet);
    wallet.AddKeyPubKey(key, key.GetPubKey());
}

BOOST_FIXTURE_TEST_CASE(rescan, TestChain100Setup)
{
    // Cap last block file size, and mine new block in a new block file.
    CBlockIndex* const nullBlock = nullptr;
    CBlockIndex* oldTip = chainActive.Tip();
    GetBlockFileInfo(oldTip->GetBlockPos().nFile)->nSize = MAX_BLOCKFILE_SIZE;
    CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
    CBlockIndex* newTip = chainActive.Tip();

    LOCK(cs_main);

    // Verify ScanForWalletTransactions picks up transactions in both the old
    // and new block files.
    {
        CWallet wallet;
        AddKey(wallet, coinbaseKey);
        WalletRescanReserver reserver(&wallet);
        reserver.reserve();
        BOOST_CHECK_EQUAL(nullBlock, wallet.ScanForWalletTransactions(oldTip, nullptr, reserver));
        BOOST_CHECK_EQUAL(wallet.GetImmatureBalance(), 100 * COIN);
    }

    // Prune the older block file.
    PruneOneBlockFile(oldTip->GetBlockPos().nFile);
    UnlinkPrunedFiles({oldTip->GetBlockPos().nFile});

    // Verify ScanForWalletTransactions only picks transactions in the new block
    // file.
    {
        CWallet wallet;
        AddKey(wallet, coinbaseKey);
        WalletRescanReserver reserver(&wallet);
        reserver.reserve();
        BOOST_CHECK_EQUAL(oldTip, wallet.ScanForWalletTransactions(oldTip, nullptr, reserver));
        BOOST_CHECK_EQUAL(wallet.GetImmatureBalance(), 50 * COIN);
    }

    // Verify importmulti RPC returns failure for a key whose creation time is
    // before the missing block, and success for a key whose creation time is
    // after.
    {
        CWallet wallet;
        vpwallets.insert(vpwallets.begin(), &wallet);
        UniValue keys;
        keys.setArray();
        UniValue key;
        key.setObject();
        key.pushKV("scriptPubKey", HexStr(GetScriptForRawPubKey(coinbaseKey.GetPubKey())));
        key.pushKV("timestamp", 0);
        key.pushKV("internal", UniValue(true));
        keys.push_back(key);
        key.clear();
        key.setObject();
        CKey futureKey;
        futureKey.MakeNewKey(true);
        key.pushKV("scriptPubKey", HexStr(GetScriptForRawPubKey(futureKey.GetPubKey())));
        key.pushKV("timestamp", newTip->GetBlockTimeMax() + TIMESTAMP_WINDOW + 1);
        key.pushKV("internal", UniValue(true));
        keys.push_back(key);
        JSONRPCRequest request;
        request.params.setArray();
        request.params.push_back(keys);

        UniValue response = importmulti(request);
        BOOST_CHECK_EQUAL(response.write(),
            strprintf("[{\"success\":false,\"error\":{\"code\":-1,\"message\":\"Rescan failed for key with creation "
                      "timestamp %d. There was an error reading a block from time %d, which is after or within %d "
                      "seconds of key creation, and could contain transactions pertaining to the key. As a result, "
                      "transactions and coins using this key may not appear in the wallet. This error could be caused "
                      "by pruning or data corruption (see garlicoind log for details) and could be dealt with by "
                      "downloading and rescanning the relevant blocks (see -reindex and -rescan "
                      "options).\"}},{\"success\":true}]",
                              0, oldTip->GetBlockTimeMax(), TIMESTAMP_WINDOW));
        vpwallets.erase(vpwallets.begin());
    }
}

// Verify importwallet RPC starts rescan at earliest block with timestamp
// greater or equal than key birthday. Previously there was a bug where
// importwallet RPC would start the scan at the latest block with timestamp less
// than or equal to key birthday.
BOOST_FIXTURE_TEST_CASE(importwallet_rescan, TestChain100Setup)
{
    g_address_type = OUTPUT_TYPE_DEFAULT;
    g_change_type = OUTPUT_TYPE_DEFAULT;

    // Create two blocks with same timestamp to verify that importwallet rescan
    // will pick up both blocks, not just the first.
    const int64_t BLOCK_TIME = chainActive.Tip()->GetBlockTimeMax() + 5;
    SetMockTime(BLOCK_TIME);
    coinbaseTxns.emplace_back(*CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey())).vtx[0]);
    coinbaseTxns.emplace_back(*CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey())).vtx[0]);

    // Set key birthday to block time increased by the timestamp window, so
    // rescan will start at the block time.
    const int64_t KEY_TIME = BLOCK_TIME + TIMESTAMP_WINDOW;
    SetMockTime(KEY_TIME);
    coinbaseTxns.emplace_back(*CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey())).vtx[0]);

    LOCK(cs_main);

    // Import key into wallet and call dumpwallet to create backup file.
    {
        CWallet wallet;
        LOCK(wallet.cs_wallet);
        wallet.mapKeyMetadata[coinbaseKey.GetPubKey().GetID()].nCreateTime = KEY_TIME;
        wallet.AddKeyPubKey(coinbaseKey, coinbaseKey.GetPubKey());

        JSONRPCRequest request;
        request.params.setArray();
        request.params.push_back((pathTemp / "wallet.backup").string());
        vpwallets.insert(vpwallets.begin(), &wallet);
        ::dumpwallet(request);
    }

    // Call importwallet RPC and verify all blocks with timestamps >= BLOCK_TIME
    // were scanned, and no prior blocks were scanned.
    {
        CWallet wallet;

        JSONRPCRequest request;
        request.params.setArray();
        request.params.push_back((pathTemp / "wallet.backup").string());
        vpwallets[0] = &wallet;
        ::importwallet(request);

        LOCK(wallet.cs_wallet);
        BOOST_CHECK_EQUAL(wallet.mapWallet.size(), 3);
        BOOST_CHECK_EQUAL(coinbaseTxns.size(), 103);
        for (size_t i = 0; i < coinbaseTxns.size(); ++i) {
            bool found = wallet.GetWalletTx(coinbaseTxns[i].GetHash());
            bool expected = i >= 100;
            BOOST_CHECK_EQUAL(found, expected);
        }
    }

    SetMockTime(0);
    vpwallets.erase(vpwallets.begin());
}

// Check that GetImmatureCredit() returns a newly calculated value instead of
// the cached value after a MarkDirty() call.
//
// This is a regression test written to verify a bugfix for the immature credit
// function. Similar tests probably should be written for the other credit and
// debit functions.
BOOST_FIXTURE_TEST_CASE(coin_mark_dirty_immature_credit, TestChain100Setup)
{
    CWallet wallet;
    CWalletTx wtx(&wallet, MakeTransactionRef(coinbaseTxns.back()));
    LOCK2(cs_main, wallet.cs_wallet);
    wtx.hashBlock = chainActive.Tip()->GetBlockHash();
    wtx.nIndex = 0;

    // Call GetImmatureCredit() once before adding the key to the wallet to
    // cache the current immature credit amount, which is 0.
    BOOST_CHECK_EQUAL(wtx.GetImmatureCredit(), 0);

    // Invalidate the cached value, add the key, and make sure a new immature
    // credit amount is calculated.
    wtx.MarkDirty();
    wallet.AddKeyPubKey(coinbaseKey, coinbaseKey.GetPubKey());
    BOOST_CHECK_EQUAL(wtx.GetImmatureCredit(), 50*COIN);
}

static int64_t AddTx(CWallet& wallet, uint32_t lockTime, int64_t mockTime, int64_t blockTime)
{
    CMutableTransaction tx;
    tx.nLockTime = lockTime;
    SetMockTime(mockTime);
    CBlockIndex* block = nullptr;
    if (blockTime > 0) {
        LOCK(cs_main);
        auto inserted = mapBlockIndex.emplace(GetRandHash(), new CBlockIndex);
        assert(inserted.second);
        const uint256& hash = inserted.first->first;
        block = inserted.first->second;
        block->nTime = blockTime;
        block->phashBlock = &hash;
    }

    CWalletTx wtx(&wallet, MakeTransactionRef(tx));
    if (block) {
        wtx.SetMerkleBranch(block, 0);
    }
    wallet.AddToWallet(wtx);
    LOCK(wallet.cs_wallet);
    return wallet.mapWallet.at(wtx.GetHash()).nTimeSmart;
}

// Simple test to verify assignment of CWalletTx::nSmartTime value. Could be
// expanded to cover more corner cases of smart time logic.
BOOST_AUTO_TEST_CASE(ComputeTimeSmart)
{
    CWallet wallet;

    // New transaction should use clock time if lower than block time.
    BOOST_CHECK_EQUAL(AddTx(wallet, 1, 100, 120), 100);

    // Test that updating existing transaction does not change smart time.
    BOOST_CHECK_EQUAL(AddTx(wallet, 1, 200, 220), 100);

    // New transaction should use clock time if there's no block time.
    BOOST_CHECK_EQUAL(AddTx(wallet, 2, 300, 0), 300);

    // New transaction should use block time if lower than clock time.
    BOOST_CHECK_EQUAL(AddTx(wallet, 3, 420, 400), 400);

    // New transaction should use latest entry time if higher than
    // min(block time, clock time).
    BOOST_CHECK_EQUAL(AddTx(wallet, 4, 500, 390), 400);

    // If there are future entries, new transaction should use time of the
    // newest entry that is no more than 300 seconds ahead of the clock time.
    BOOST_CHECK_EQUAL(AddTx(wallet, 5, 50, 600), 300);

    // Reset mock time for other tests.
    SetMockTime(0);
}

BOOST_AUTO_TEST_CASE(LoadReceiveRequests)
{
    CTxDestination dest = CKeyID();
    LOCK(pwalletMain->cs_wallet);
    pwalletMain->AddDestData(dest, "misc", "val_misc");
    pwalletMain->AddDestData(dest, "rr0", "val_rr0");
    pwalletMain->AddDestData(dest, "rr1", "val_rr1");

    auto values = pwalletMain->GetDestValues("rr");
    BOOST_CHECK_EQUAL(values.size(), 2);
    BOOST_CHECK_EQUAL(values[0], "val_rr0");
    BOOST_CHECK_EQUAL(values[1], "val_rr1");
}

class ListCoinsTestingSetup : public TestChain100Setup
{
public:
    ListCoinsTestingSetup()
    {
        CreateAndProcessBlock({}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
        ::bitdb.MakeMock();
        g_address_type = OUTPUT_TYPE_DEFAULT;
        g_change_type = OUTPUT_TYPE_DEFAULT;
        wallet.reset(new CWallet(std::unique_ptr<CWalletDBWrapper>(new CWalletDBWrapper(&bitdb, "wallet_test.dat"))));
        bool firstRun;
        wallet->LoadWallet(firstRun);
        AddKey(*wallet, coinbaseKey);
        WalletRescanReserver reserver(wallet.get());
        reserver.reserve();
        wallet->ScanForWalletTransactions(chainActive.Genesis(), nullptr, reserver);
    }

    ~ListCoinsTestingSetup()
    {
        wallet.reset();
        ::bitdb.Flush(true);
        ::bitdb.Reset();
    }

    CWalletTx& AddTx(CRecipient recipient)
    {
        CWalletTx wtx;
        CReserveKey reservekey(wallet.get());
        CAmount fee;
        int changePos = -1;
        std::string error;
        CCoinControl dummy;
        BOOST_CHECK(wallet->CreateTransaction({recipient}, wtx, reservekey, fee, changePos, error, dummy));
        CValidationState state;
        BOOST_CHECK(wallet->CommitTransaction(wtx, reservekey, nullptr, state));
        CMutableTransaction blocktx;
        {
            LOCK(wallet->cs_wallet);
            blocktx = CMutableTransaction(*wallet->mapWallet.at(wtx.GetHash()).tx);
        }
        CreateAndProcessBlock({CMutableTransaction(blocktx)}, GetScriptForRawPubKey(coinbaseKey.GetPubKey()));
        LOCK(wallet->cs_wallet);
        auto it = wallet->mapWallet.find(wtx.GetHash());
        BOOST_CHECK(it != wallet->mapWallet.end());
        it->second.SetMerkleBranch(chainActive.Tip(), 1);
        return it->second;
    }

    std::unique_ptr<CWallet> wallet;
};

BOOST_FIXTURE_TEST_CASE(ListCoins, ListCoinsTestingSetup)
{
    std::string coinbaseAddress = coinbaseKey.GetPubKey().GetID().ToString();

    // Confirm ListCoins initially returns 1 coin grouped under coinbaseKey
    // address.
    auto list = wallet->ListCoins();
    BOOST_CHECK_EQUAL(list.size(), 1);
    BOOST_CHECK_EQUAL(boost::get<CKeyID>(list.begin()->first).ToString(), coinbaseAddress);
    BOOST_CHECK_EQUAL(list.begin()->second.size(), 1);

    // Check initial balance from one mature coinbase transaction.
    BOOST_CHECK_EQUAL(50 * COIN, wallet->GetAvailableBalance());

    // Add a transaction creating a change address, and confirm ListCoins still
    // returns the coin associated with the change address underneath the
    // coinbaseKey pubkey, even though the change address has a different
    // pubkey.
    AddTx(CRecipient{GetScriptForRawPubKey({}), 1 * COIN, false /* subtract fee */});
    list = wallet->ListCoins();
    BOOST_CHECK_EQUAL(list.size(), 1);
    BOOST_CHECK_EQUAL(boost::get<CKeyID>(list.begin()->first).ToString(), coinbaseAddress);
    BOOST_CHECK_EQUAL(list.begin()->second.size(), 2);

    // Lock both coins. Confirm number of available coins drops to 0.
    std::vector<COutput> available;
    wallet->AvailableCoins(available);
    BOOST_CHECK_EQUAL(available.size(), 2);
    for (const auto& group : list) {
        for (const auto& coin : group.second) {
            LOCK(wallet->cs_wallet);
            wallet->LockCoin(COutPoint(coin.tx->GetHash(), coin.i));
        }
    }
    wallet->AvailableCoins(available);
    BOOST_CHECK_EQUAL(available.size(), 0);

    // Confirm ListCoins still returns same result as before, despite coins
    // being locked.
    list = wallet->ListCoins();
    BOOST_CHECK_EQUAL(list.size(), 1);
    BOOST_CHECK_EQUAL(boost::get<CKeyID>(list.begin()->first).ToString(), coinbaseAddress);
    BOOST_CHECK_EQUAL(list.begin()->second.size(), 2);
}

BOOST_AUTO_TEST_CASE(pq_wallet_upgrade_version)
{
    // Use the final 0.18.7 client version explicitly so RC/build metadata
    // cannot mask the mismatch between software and wallet-format versions.
    const int release = 180700;
    const int mainnetMax = WalletUpgradeMaxVersion(release, true, true);
    const int regtestMax = WalletUpgradeMaxVersion(release, true, false);
    BOOST_CHECK_EQUAL(mainnetMax, 180704);
    BOOST_CHECK_EQUAL(regtestMax, 180703);
    BOOST_CHECK_EQUAL(WalletUpgradeMaxVersion(release, false, false), release);
    BOOST_CHECK_EQUAL(WalletUpgradeMaxVersion(release, false, true), release);
    BOOST_CHECK_EQUAL(WalletUpgradeMaxVersion(180800, true, true), 180800);
    BOOST_CHECK_EQUAL(WalletUpgradeMaxVersion(180800, true, false), 180800);

    CWallet mainnetWallet;
    {
        LOCK(mainnetWallet.cs_wallet);
        mainnetWallet.LoadMinVersion(FEATURE_PQ_MAINNET_HD_POOL);
    }
    BOOST_CHECK(mainnetWallet.SetMaxVersion(mainnetMax));
    BOOST_CHECK_EQUAL(mainnetWallet.GetVersion(), 180704);
    // Explicit lower ceilings must still be rejected.
    BOOST_CHECK(!mainnetWallet.SetMaxVersion(release));
    BOOST_CHECK(!mainnetWallet.SetMaxVersion(regtestMax));
    BOOST_CHECK(mainnetWallet.SetMaxVersion(180704));

    CWallet regtestWallet;
    {
        LOCK(regtestWallet.cs_wallet);
        regtestWallet.LoadMinVersion(FEATURE_PQ_HD_POOL);
    }
    BOOST_CHECK(regtestWallet.SetMaxVersion(regtestMax));
    BOOST_CHECK(!regtestWallet.SetMaxVersion(180702));
    BOOST_CHECK_EQUAL(regtestWallet.GetVersion(), 180703);

    CWallet ordinaryWallet;
    {
        LOCK(ordinaryWallet.cs_wallet);
        ordinaryWallet.LoadMinVersion(FEATURE_NO_DEFAULT_KEY);
    }
    BOOST_CHECK(ordinaryWallet.SetMaxVersion(mainnetMax));
    BOOST_CHECK_EQUAL(ordinaryWallet.GetVersion(), static_cast<int>(FEATURE_NO_DEFAULT_KEY));
}

BOOST_AUTO_TEST_CASE(pq_retired_wallet_formats_rejected)
{
    for (int version = 180700; version <= 180702; ++version) {
        BOOST_CHECK(IsObsoletePQWalletFeature(version));
        BOOST_CHECK(!IsPQWalletFeatureForNetwork(version, false));
        BOOST_CHECK(!IsPQWalletFeatureForNetwork(version, true));
        CWalletDBWrapper dbw(&bitdb, "pq_retired_" + std::to_string(version) + ".dat");
        {
            CDB raw(dbw, "cr+");
            BOOST_REQUIRE(raw.Write(std::string("minversion"), version));
        }
        CWallet wallet;
        CWalletDB db(dbw, "r+");
        BOOST_CHECK(db.LoadWallet(&wallet) == DB_PQ_FORMAT_RETIRED);
        std::vector<uint256> hashes;
        std::vector<CWalletTx> txs;
        BOOST_CHECK(db.FindWalletTx(hashes, txs) == DB_PQ_FORMAT_RETIRED);
        BOOST_CHECK(db.ZapWalletTx(txs) == DB_PQ_FORMAT_RETIRED);
        CDataStream key(SER_DISK, CLIENT_VERSION), value(SER_DISK, CLIENT_VERSION);
        key << std::string("minversion");
        value << version;
        BOOST_CHECK(CWalletDB::RecoverKeysOnlyFilter(&wallet, key, value));
    }
    BOOST_CHECK(IsPQWalletFeatureForNetwork(180703, false));
    BOOST_CHECK(!IsPQWalletFeatureForNetwork(180703, true));
    BOOST_CHECK(IsPQWalletFeatureForNetwork(180704, true));
    BOOST_CHECK(!IsPQWalletFeatureForNetwork(180704, false));

    // Reject obsolete key records even without an obsolete version marker.
    // This also covers a previously migrated v2 wallet retaining such records.
    for (const std::string type : {"pqkey65v1", "pqnext65v1", "pqpool65v1"}) {
        CWalletDBWrapper dbw(&bitdb, type + "_rejected.dat");
        {
            CDB raw(dbw, "cr+");
            BOOST_REQUIRE(raw.Write(std::string("minversion"), int(FEATURE_NO_DEFAULT_KEY)));
            if (type == "pqkey65v1")
                BOOST_REQUIRE(raw.Write(std::make_pair(type, uint256S("01")), std::vector<unsigned char>(60, 1)));
            else if (type == "pqnext65v1")
                BOOST_REQUIRE(raw.Write(type, uint32_t{1}));
            else
                BOOST_REQUIRE(raw.Write(type, std::vector<uint256>{uint256S("01")}));
        }
        CWallet wallet;
        {
            CWalletDB db(dbw, "r+");
            BOOST_CHECK(db.LoadWallet(&wallet) == DB_PQ_FORMAT_RETIRED);
            std::vector<uint256> hashes;
            std::vector<CWalletTx> txs;
            BOOST_CHECK(db.FindWalletTx(hashes, txs) == DB_PQ_FORMAT_RETIRED);
            BOOST_CHECK(db.ZapWalletTx(txs) == DB_PQ_FORMAT_RETIRED);
        }
        {
            CDB raw(dbw, "r+");
            CDataStream key(SER_DISK, CLIENT_VERSION), value(SER_DISK, CLIENT_VERSION);
            if (type == "pqkey65v1") {
                std::vector<unsigned char> record;
                const auto dbKey = std::make_pair(type, uint256S("01"));
                BOOST_REQUIRE(raw.Read(dbKey, record));
                BOOST_CHECK(record == std::vector<unsigned char>(60, 1));
                key << dbKey;
                value << record;
            } else if (type == "pqnext65v1") {
                uint32_t counter = 0;
                BOOST_REQUIRE(raw.Read(type, counter));
                BOOST_CHECK_EQUAL(counter, 1);
                key << type;
                value << counter;
            } else {
                std::vector<uint256> pool;
                BOOST_REQUIRE(raw.Read(type, pool));
                BOOST_CHECK(pool == std::vector<uint256>{uint256S("01")});
                key << type;
                value << pool;
            }
            BOOST_CHECK(CWalletDB::RecoverKeysOnlyFilter(&wallet, key, value));
        }
    }
}

BOOST_AUTO_TEST_CASE(pq_mainnet_wallet_reopen)
{
    // Test only the real BDB loader with the mainnet domain configured.
    // No production activation setting or chain history is changed.
    LOCK(cs_main);
    auto& consensus = const_cast<Consensus::Params&>(Params().GetConsensus());
    BOOST_REQUIRE(consensus.MLDSA65Mainnet);
    BOOST_REQUIRE(consensus.MLDSA65Height < 0);
    struct RestoreHeight {
        Consensus::Params& params;
        int height;
        ~RestoreHeight() { params.MLDSA65Height = height; }
    } restore{consensus, consensus.MLDSA65Height};

    struct TestStore : CCryptoKeyStore {
        using CCryptoKeyStore::EncryptKeys;
        using CCryptoKeyStore::Unlock;
        using CCryptoKeyStore::DerivePQSeed;
        using CCryptoKeyStore::PQChildTag;
        using CCryptoKeyStore::mapCryptedKeys;
    } store;
    CKey legacy;
    legacy.MakeNewKey(true);
    const CPubKey pub = legacy.GetPubKey();
    BOOST_REQUIRE(store.AddKeyPubKey(legacy, pub));
    CKeyingMaterial master(32, 0x31);
    BOOST_REQUIRE(store.EncryptKeys(master));
    BOOST_REQUIRE(store.Unlock(master));
    SecureString passphrase("disposable-180704-test");
    CMasterKey masterRecord;
    masterRecord.vchSalt.assign(WALLET_CRYPTO_SALT_SIZE, 0x42);
    CCrypter crypter;
    BOOST_REQUIRE(crypter.SetKeyFromPassphrase(passphrase, masterRecord.vchSalt,
        masterRecord.nDeriveIterations, masterRecord.nDerivationMethod));
    BOOST_REQUIRE(crypter.Encrypt(master, masterRecord.vchCryptedKey));
    CKeyingMaterial derived;
    BOOST_REQUIRE(store.DerivePQSeed(0, derived, true));
    mldsa65::Seed seed{};
    BOOST_REQUIRE_EQUAL(derived.size(), seed.size());
    std::copy(derived.begin(), derived.end(), seed.begin());
    auto pqkey = mldsa65::FromSeed(seed);
    BOOST_REQUIRE(bool(pqkey));
    mldsa65::PublicKey pqpub{};
    mldsa65::KeyHash commitment{};
    BOOST_REQUIRE(mldsa65::ExportPublic(pqkey, pqpub));
    BOOST_REQUIRE(mldsa65::PublicKeyHash(pqpub, commitment));
    uint256 id, tag;
    std::copy(commitment.begin(), commitment.end(), id.begin());
    BOOST_REQUIRE(store.PQChildTag(0, id, tag, true));
    BOOST_REQUIRE(store.Lock());

    CWalletDBWrapper dbw(&bitdb, "pq_mainnet_reopen.dat");
    {
        CWalletDB db(dbw, "cr+");
        BOOST_REQUIRE(db.WriteMasterKey(1, masterRecord));
        BOOST_REQUIRE(db.WriteCryptedKey(pub, store.mapCryptedKeys.at(pub.GetID()).second, CKeyMetadata(1)));
        BOOST_REQUIRE(db.WritePQState({1, 0, 1, 0, 0}, {{0, {id, tag}}}, true));
    }
    {
        CWallet disabled;
        CWalletDB db(dbw, "r+");
        BOOST_CHECK(db.LoadWallet(&disabled) == DB_TOO_NEW);
    }
    consensus.MLDSA65Height = 1;
    {
        CWallet reopened;
        CWalletDB db(dbw, "r+");
        BOOST_REQUIRE(db.LoadWallet(&reopened) == DB_LOAD_OK);
        BOOST_CHECK_EQUAL(reopened.GetVersion(), 180704);
        BOOST_CHECK(reopened.ValidPQIndex());
        BOOST_CHECK(reopened.HavePQKey(id));
        BOOST_CHECK_EQUAL(reopened.GetPQNextIndex(), 1);
        BOOST_CHECK(reopened.IsLocked());
        BOOST_REQUIRE(reopened.Unlock(passphrase));
        CKey recovered;
        BOOST_REQUIRE(reopened.GetKey(pub.GetID(), recovered));
        BOOST_CHECK(recovered.GetPubKey() == pub);
        BOOST_REQUIRE(reopened.Lock());
    }
}

BOOST_AUTO_TEST_CASE(pq_recovery_scan_range)
{
    // A chain with genuinely absent pre-activation block data in the
    // synthetic block index. Recovery uses the inclusive activation block.
    CBlockIndex blocks[8];
    for (int i = 0; i < 8; ++i) {
        blocks[i].nHeight = i;
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nStatus = i >= 5 ? BLOCK_HAVE_DATA : 0;
        blocks[i].BuildSkip();
    }
    CBlockIndex* const tip = &blocks[7];
    BOOST_CHECK(CWallet::PQRecoveryStart(nullptr, 5, false) == nullptr);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, -1, false) == nullptr);
    BOOST_CHECK(CWallet::PQRecoveryStart(&blocks[4], 5, false) == nullptr);
    BOOST_CHECK(CWallet::PQRecoveryStart(&blocks[5], 5, false) == &blocks[5]);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false) == &blocks[5]);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, true) == &blocks[0]);
    BOOST_CHECK(CWallet::PQRecoveryRangeAvailable(tip, &blocks[5]));
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip, &blocks[0]));
    blocks[5].nStatus = 0;
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip, &blocks[5]));
    blocks[5].nStatus = BLOCK_HAVE_DATA;
    blocks[6].nStatus = 0;
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip, &blocks[5]));
    blocks[6].nStatus = BLOCK_HAVE_DATA;
    blocks[7].nStatus = 0;
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip, &blocks[5]));
    for (auto& index : blocks) index.nStatus = BLOCK_HAVE_DATA;
    BOOST_CHECK(CWallet::PQRecoveryRangeAvailable(tip, &blocks[0]));
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip, nullptr));
    CBlockIndex unrelated;
    unrelated.nHeight = 5;
    unrelated.nStatus = BLOCK_HAVE_DATA;
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip, &unrelated));

    // The same scan planner used by RecoverPQKeys must select only newly
    // appended blocks, not replay the activation-era prefix.
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false, &blocks[5]) == &blocks[6]);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false, &blocks[6]) == &blocks[7]);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false, tip) == nullptr);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false, &blocks[4]) == nullptr);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, true, &blocks[0]) == &blocks[1]);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false, &unrelated) == nullptr);
    // A replacement chain that diverges after height 5 invalidates an
    // anchor at height 6, but an anchor at the common ancestor is usable.
    CBlockIndex fork[2];
    fork[0].nHeight = 6;
    fork[0].pprev = &blocks[5];
    fork[0].nStatus = BLOCK_HAVE_DATA;
    fork[0].BuildSkip();
    fork[1].nHeight = 7;
    fork[1].pprev = &fork[0];
    fork[1].nStatus = BLOCK_HAVE_DATA;
    fork[1].BuildSkip();
    BOOST_CHECK(CWallet::PQRecoveryStart(&fork[1], 5, false, &blocks[6]) == nullptr);
    BOOST_CHECK(CWallet::PQRecoveryStart(&fork[1], 5, false, &blocks[5]) == &fork[0]);
    // A completed prefix may have been pruned in the meantime. Only
    // the still-unscanned suffix needs disk data unless coverage expands.
    blocks[5].nStatus = 0;
    BOOST_CHECK(CWallet::PQRecoveryRangeAvailable(tip,
        CWallet::PQRecoveryStart(tip, 5, false, &blocks[5])));
    BOOST_CHECK(!CWallet::PQRecoveryRangeAvailable(tip,
        CWallet::PQRecoveryStart(tip, 5, false)));
    // Clearing the anchor after pool growth restarts at the original floor.
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, false, nullptr) == &blocks[5]);
    BOOST_CHECK(CWallet::PQRecoveryStart(tip, 5, true, nullptr) == &blocks[0]);

    // An abort must remain set for the lifetime of a multi-pass reservation;
    // a failed attempt to reserve concurrently must not reset it.
    CWallet wallet;
    {
        WalletRescanReserver first(&wallet);
        BOOST_REQUIRE(first.reserve());
        BOOST_CHECK(!wallet.IsAbortingRescan());
        wallet.AbortRescan();
        WalletRescanReserver second(&wallet);
        BOOST_CHECK(!second.reserve());
        BOOST_CHECK(wallet.IsAbortingRescan());
    }
    {
        WalletRescanReserver fresh(&wallet);
        BOOST_REQUIRE(fresh.reserve());
        BOOST_CHECK(!wallet.IsAbortingRescan());
    }
}

BOOST_AUTO_TEST_CASE(pq_database_atomicity_and_structure)
{
    // Use real Berkeley DB operations against the fixture's isolated
    // in-memory environment. Duplicate child insertion forces an abort
    // after the new state and a preceding child have already been written.
    CWalletDBWrapper dbw(&bitdb, "pq_atomic_test.dat");
    const auto child0 = std::make_pair(uint32_t{0}, std::make_pair(uint256S("01"), uint256S("11")));
    const auto child1 = std::make_pair(uint32_t{1}, std::make_pair(uint256S("02"), uint256S("12")));
    const auto child2 = std::make_pair(uint32_t{2}, std::make_pair(uint256S("03"), uint256S("13")));
    const std::vector<uint32_t> original{0, 0, 1, 1, 0};
    const std::vector<uint32_t> advanced{1, 0, 2, 1, 0};
    {
        CWalletDB db(dbw, "cr+");
        BOOST_REQUIRE(db.WritePQState(original, {child0, child1}));
        BOOST_CHECK(!db.WritePQState(advanced, {child2, child0}));
    }
    {
        CDB raw(dbw, "r+");
        std::vector<uint32_t> stored;
        BOOST_REQUIRE(raw.Read(std::string("pqstate65v2"), stored));
        BOOST_CHECK(stored == original);
        std::pair<uint256, uint256> record;
        BOOST_REQUIRE(raw.Read(std::make_pair(std::string("pqchild65v2"), child0.first), record));
        BOOST_CHECK(record == child0.second);
        BOOST_REQUIRE(raw.Read(std::make_pair(std::string("pqchild65v2"), child1.first), record));
        BOOST_CHECK(record == child1.second);
        BOOST_CHECK(!raw.Read(std::make_pair(std::string("pqchild65v2"), child2.first), record));
    }
    {
        CWalletDB db(dbw, "r+");
        BOOST_REQUIRE(db.WritePQState(advanced, {child2}));
    }
    {
        CDB raw(dbw, "r+");
        std::vector<uint32_t> stored;
        BOOST_REQUIRE(raw.Read(std::string("pqstate65v2"), stored));
        BOOST_CHECK(stored == advanced);
        std::pair<uint256, uint256> record;
        BOOST_REQUIRE(raw.Read(std::make_pair(std::string("pqchild65v2"), child2.first), record));
        BOOST_CHECK(record == child2.second);
    }

    // Structural loader checks: missing records, out-of-range index,
    // duplicate commitment, malformed state, and downgrade marker.
    CWallet wallet;
    LOCK(wallet.cs_wallet);
    BOOST_REQUIRE(wallet.LoadMinVersion(FEATURE_PQ_HD_POOL));
    BOOST_CHECK(!wallet.LoadPQState({2, 0, 1, 1, 0}));
    BOOST_CHECK(!wallet.LoadPQState({0, 0, 1, 1, 2}));
    BOOST_REQUIRE(wallet.LoadPQState(original));
    BOOST_CHECK(!wallet.ValidPQIndex());
    BOOST_REQUIRE(wallet.LoadPQChild(child0.first, child0.second));
    BOOST_CHECK(!wallet.ValidPQIndex());
    BOOST_CHECK(!wallet.LoadPQChild(child0.first, child0.second));
    BOOST_CHECK(!wallet.LoadPQChild(child1.first, child0.second));
    BOOST_REQUIRE(wallet.LoadPQChild(child1.first, child1.second));
    BOOST_CHECK(wallet.ValidPQIndex());
    BOOST_REQUIRE(wallet.LoadPQChild(child2.first, child2.second));
    BOOST_CHECK(!wallet.ValidPQIndex());

    CWallet unmarked;
    LOCK(unmarked.cs_wallet);
    BOOST_REQUIRE(unmarked.LoadPQState(original));
    BOOST_REQUIRE(unmarked.LoadPQChild(child0.first, child0.second));
    BOOST_REQUIRE(unmarked.LoadPQChild(child1.first, child1.second));
    BOOST_CHECK(!unmarked.ValidPQIndex());
}

BOOST_AUTO_TEST_SUITE_END()
