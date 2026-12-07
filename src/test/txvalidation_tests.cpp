// Copyright (c) 2017 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <validation.h>
#include <chain.h>
#include <chainparams.h>
#include <txmempool.h>
#include <amount.h>
#include <consensus/validation.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <test/test_bitcoin.h>

#include <boost/test/unit_test.hpp>


BOOST_AUTO_TEST_SUITE(txvalidation_tests)

BOOST_FIXTURE_TEST_CASE(pq_chainstate_validation_history, BasicTestingSetup)
{
    struct TestView : public CCoinsView {
        uint256 best;
        std::vector<uint256> heads;
        uint256 GetBestBlock() const override { return best; }
        std::vector<uint256> GetHeadBlocks() const override { return heads; }
    } view;

    LOCK(cs_main);
    Consensus::Params params = Params().GetConsensus();
    params.MLDSA65Height = 2;
    CBlockIndex blocks[5];
    BlockMap index;
    uint256 hashes[5];
    for (int h = 0; h < 5; ++h) {
        hashes[h] = uint256S(strprintf("%02x", h + 1));
        blocks[h].nHeight = h;
        blocks[h].pprev = h ? &blocks[h - 1] : nullptr;
        blocks[h].nStatus = BLOCK_VALID_SCRIPTS;
        index.emplace(hashes[h], &blocks[h]);
    }
    std::string error;
    BOOST_CHECK(CheckPQChainstate(params, view, index, error)); // fresh DB
    view.best = hashes[1];
    BOOST_CHECK(CheckPQChainstate(params, view, index, error)); // before activation
    view.best = hashes[4];
    BOOST_CHECK(!CheckPQChainstate(params, view, index, error)); // old client
    blocks[4].nStatus |= BLOCK_OPT_MLDSA65_VALIDATED;
    BOOST_CHECK(!CheckPQChainstate(params, view, index, error)); // tip alone insufficient
    blocks[3].nStatus |= BLOCK_OPT_MLDSA65_VALIDATED;
    blocks[2].nStatus |= BLOCK_OPT_MLDSA65_VALIDATED;
    BOOST_CHECK(CheckPQChainstate(params, view, index, error)); // also works without HAVE_DATA

    // Interrupted flush: even if the new tip is proven, an old unproven
    // branch must not be used by the script-skipping replay routine.
    CBlockIndex fork;
    fork.nHeight = 3;
    fork.pprev = &blocks[2];
    fork.nStatus = BLOCK_VALID_SCRIPTS;
    const uint256 forkHash = uint256S("ff");
    index.emplace(forkHash, &fork);
    view.best.SetNull();
    view.heads = {hashes[4], forkHash};
    BOOST_CHECK(!CheckPQChainstate(params, view, index, error));
    view.heads = {forkHash, hashes[4]};
    BOOST_CHECK(!CheckPQChainstate(params, view, index, error));
    fork.nStatus |= BLOCK_OPT_MLDSA65_VALIDATED;
    BOOST_CHECK(CheckPQChainstate(params, view, index, error));
    view.heads = {hashes[4], uint256()};
    BOOST_CHECK(CheckPQChainstate(params, view, index, error));
    view.heads = {hashes[4]};
    BOOST_CHECK(!CheckPQChainstate(params, view, index, error));
    view.heads.clear();
    view.best = uint256S("abcd");
    BOOST_CHECK(!CheckPQChainstate(params, view, index, error));
    params.MLDSA65Height = -1;
    BOOST_CHECK(CheckPQChainstate(params, view, index, error));
}

/**
 * Ensure that the mempool won't accept coinbase transactions.
 */
BOOST_FIXTURE_TEST_CASE(tx_mempool_reject_coinbase, TestChain100Setup)
{
    CScript scriptPubKey = CScript() << ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG;
    CMutableTransaction coinbaseTx;

    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.resize(1);
    coinbaseTx.vout.resize(1);
    coinbaseTx.vin[0].scriptSig = CScript() << OP_11 << OP_EQUAL;
    coinbaseTx.vout[0].nValue = 1 * CENT;
    coinbaseTx.vout[0].scriptPubKey = scriptPubKey;

    assert(CTransaction(coinbaseTx).IsCoinBase());

    CValidationState state;

    LOCK(cs_main);

    unsigned int initialPoolSize = mempool.size();

    BOOST_CHECK_EQUAL(
            false,
            AcceptToMemoryPool(mempool, state, MakeTransactionRef(coinbaseTx),
                nullptr /* pfMissingInputs */,
                nullptr /* plTxnReplaced */,
                true /* bypass_limits */,
                0 /* nAbsurdFee */));

    // Check that the transaction hasn't been added to mempool.
    BOOST_CHECK_EQUAL(mempool.size(), initialPoolSize);

    // Check that the validation state reflects the unsuccessful attempt.
    BOOST_CHECK(state.IsInvalid());
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "coinbase");

    int nDoS;
    BOOST_CHECK_EQUAL(state.IsInvalid(nDoS), true);
    BOOST_CHECK_EQUAL(nDoS, 100);
}

BOOST_AUTO_TEST_SUITE_END()
