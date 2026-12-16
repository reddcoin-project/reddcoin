// Copyright (c) 2014-2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <coins.h>
#include <consensus/merkle.h>
#include <consensus/tx_verify.h>
#include <consensus/validation.h>
#include <node/blockstorage.h>
#include <core_io.h>
#include <net.h>
#include <uint256.h>
#include <validation.h>

#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <string>
#include <utility>
#include <vector>

#include <limits>

BOOST_FIXTURE_TEST_SUITE(validation_tests, TestingSetup)

// Test Reddcoin's unique block reward schedule
BOOST_AUTO_TEST_CASE(block_subsidy_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    const Consensus::Params& consensusParams = chainParams->GetConsensus();

    // Genesis block (height 0): 10,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(0, consensusParams), 10000 * COIN);

    // Premine blocks (heights 1-10): 545,000,000 RDD each
    for (int height = 1; height <= 10; height++) {
        BOOST_CHECK_EQUAL(GetBlockSubsidy(height, consensusParams), 545000000 * COIN);
    }

    // Bonus period 1 (heights 11-9,999): 300,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(11, consensusParams), 300000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(5000, consensusParams), 300000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(9999, consensusParams), 300000 * COIN);

    // Bonus period 2 (heights 10,000-19,999): 200,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(10000, consensusParams), 200000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(15000, consensusParams), 200000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(19999, consensusParams), 200000 * COIN);

    // Bonus period 3 (heights 20,000-29,999): 150,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(20000, consensusParams), 150000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(25000, consensusParams), 150000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(29999, consensusParams), 150000 * COIN);

    // Standard reward period (heights 30,000-139,999): 100,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(30000, consensusParams), 100000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(100000, consensusParams), 100000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(139999, consensusParams), 100000 * COIN);

    // Halving period starts at 140,000
    // First halving at 140,000: 100,000 >> 1 = 50,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(140000, consensusParams), 50000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(189999, consensusParams), 50000 * COIN);

    // Second halving at 190,000: 50,000 >> 1 = 25,000 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(190000, consensusParams), 25000 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(239999, consensusParams), 25000 * COIN);

    // Third halving at 240,000: 25,000 >> 1 = 12,500 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(240000, consensusParams), 12500 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(289999, consensusParams), 12500 * COIN);

    // Fourth halving at 290,000: 12,500 >> 1 = 6,250 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(290000, consensusParams), 6250 * COIN);

    // Test many halvings into the future
    BOOST_CHECK_EQUAL(GetBlockSubsidy(340000, consensusParams), 3125 * COIN);
    BOOST_CHECK_EQUAL(GetBlockSubsidy(390000, consensusParams), 1562 * COIN + 50000000); // 1562.5 RDD
    BOOST_CHECK_EQUAL(GetBlockSubsidy(440000, consensusParams), 781 * COIN + 25000000); // 781.25 RDD
}

// Test Reddcoin's total PoW supply calculation
BOOST_AUTO_TEST_CASE(subsidy_limit_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    const Consensus::Params& consensusParams = chainParams->GetConsensus();

    CAmount nSum = 0;

    // Genesis block (height 0)
    nSum += GetBlockSubsidy(0, consensusParams);
    BOOST_CHECK_EQUAL(nSum, 10000 * COIN);

    // Premine (heights 1-10): 10 blocks × 545,000,000 RDD
    for (int h = 1; h <= 10; h++) {
        nSum += GetBlockSubsidy(h, consensusParams);
    }
    BOOST_CHECK_EQUAL(nSum, 10000 * COIN + 5450000000LL * COIN);

    // Bonus period 1 (heights 11-9,999): 9,989 blocks × 300,000 RDD
    for (int h = 11; h < 10000; h++) {
        nSum += GetBlockSubsidy(h, consensusParams);
    }
    CAmount expectedAfterBonus1 = 10000LL * COIN + 5450000000LL * COIN + 9989LL * 300000LL * COIN;
    BOOST_CHECK_EQUAL(nSum, expectedAfterBonus1);

    // Bonus period 2 (heights 10,000-19,999): 10,000 blocks × 200,000 RDD
    for (int h = 10000; h < 20000; h++) {
        nSum += GetBlockSubsidy(h, consensusParams);
    }
    CAmount expectedAfterBonus2 = expectedAfterBonus1 + 10000LL * 200000LL * COIN;
    BOOST_CHECK_EQUAL(nSum, expectedAfterBonus2);

    // Bonus period 3 (heights 20,000-29,999): 10,000 blocks × 150,000 RDD
    for (int h = 20000; h < 30000; h++) {
        nSum += GetBlockSubsidy(h, consensusParams);
    }
    CAmount expectedAfterBonus3 = expectedAfterBonus2 + 10000LL * 150000LL * COIN;
    BOOST_CHECK_EQUAL(nSum, expectedAfterBonus3);

    // Standard period (heights 30,000-139,999): 110,000 blocks × 100,000 RDD
    for (int h = 30000; h < 140000; h++) {
        nSum += GetBlockSubsidy(h, consensusParams);
    }
    CAmount expectedAfterStandard = expectedAfterBonus3 + 110000LL * 100000LL * COIN;
    BOOST_CHECK_EQUAL(nSum, expectedAfterStandard);

    // First halving period (heights 140,000-189,999): 50,000 blocks × 50,000 RDD
    for (int h = 140000; h < 190000; h++) {
        nSum += GetBlockSubsidy(h, consensusParams);
    }
    CAmount expectedAfterHalving1 = expectedAfterStandard + 50000LL * 50000LL * COIN;
    BOOST_CHECK_EQUAL(nSum, expectedAfterHalving1);

    // Verify all money is in valid range
    BOOST_CHECK(MoneyRange(nSum));

    // Test that subsidy becomes small after many halvings
    // Note: Right shift operations in C++ are limited to the bit width (63 for int64_t)
    // so extremely high blocks will cycle rather than reach 0
    CAmount farFuture = GetBlockSubsidy(1000000, consensusParams);
    BOOST_CHECK(farFuture < 100 * COIN); // Less than 100 RDD after ~17 halvings
}

// Test Proof-of-Stake reward calculation
BOOST_AUTO_TEST_CASE(pos_reward_test)
{
    // PoS reward is based on coin age: (coin-days × annual rate) / 365
    // Annual rate is 5% (COIN_YEAR_REWARD = 5 * CENT = 5000000)

    // Test 1: 1 coin for 365 days should give ~5% annual return
    int64_t nCoinAge = 365; // 1 coin × 365 days
    CAmount nFees = 0;
    CAmount nReward = GetProofOfStakeReward(nCoinAge, nFees);

    // Formula: nCoinAge * COIN_YEAR_REWARD * 33 / (365 * 33 + 8)
    // Expected: 365 * 5000000 * 33 / 12053 ≈ 4,996,681
    CAmount expected = 4996681; // ~0.04996681 RDD for 365 coin-days
    BOOST_CHECK_EQUAL(nReward, expected);

    // Test 2: 10 coins for 100 days = 1000 coin-days
    nCoinAge = 1000;
    nReward = GetProofOfStakeReward(nCoinAge, nFees);
    expected = 13689537; // ~0.13689537 RDD
    BOOST_CHECK_EQUAL(nReward, expected);

    // Test 3: With fees
    nCoinAge = 365;
    nFees = 1000 * COIN;
    nReward = GetProofOfStakeReward(nCoinAge, nFees);
    expected = 4996681 + 1000 * COIN; // Base reward + fees
    BOOST_CHECK_EQUAL(nReward, expected);

    // Test 4: Zero coin age
    nCoinAge = 0;
    nFees = 0;
    nReward = GetProofOfStakeReward(nCoinAge, nFees);
    BOOST_CHECK_EQUAL(nReward, 0);
}

//! Test retrieval of valid assumeutxo values.
BOOST_AUTO_TEST_CASE(test_assumeutxo)
{
    const auto params = CreateChainParams(*m_node.args, CBaseChainParams::REGTEST);

    // These heights don't have assumeutxo configurations associated, per the contents
    // of chainparams.cpp.
    std::vector<int> bad_heights{0, 100, 111, 115, 209, 211};

    for (auto empty : bad_heights) {
        const auto out = ExpectedAssumeutxo(empty, *params);
        BOOST_CHECK(!out);
    }

    const auto out110 = *ExpectedAssumeutxo(110, *params);
    // Reddcoin: UTXO set hash and nChainTx for the regtest PoS test chain,
    // computed via gettxoutsetinfo (HASH_SERIALIZED) on the chain built by the
    // C++ staking helpers (genesis + 89 PoW + PoS blocks).
    BOOST_CHECK_EQUAL(out110.hash_serialized.ToString(), "080f5ece159087ec489488c9f32f2ca67e1e5a0f4587e9f239bfa0e8e365baa7");
    BOOST_CHECK_EQUAL(out110.nChainTx, 132U);  // genesis + 89 PoW + 21 PoS (2 tx each)

    const auto out210 = *ExpectedAssumeutxo(200, *params);
    BOOST_CHECK_EQUAL(out210.hash_serialized.ToString(), "8938769375b98ee91f968cbe547cd364d7977317cc3d5241c4dca8fc92912569");
    BOOST_CHECK_EQUAL(out210.nChainTx, 312U);  // genesis + 89 PoW + 111 PoS (2 tx each)
}

//! The PoS-era transaction rules stay off on mainnet and testnet until a
//! deployment sets a height; regtest enforces them for the whole PoS era.
BOOST_AUTO_TEST_CASE(pos_era_tx_rules_activation)
{
    for (const auto& chain : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET}) {
        const auto params = CreateChainParams(*m_node.args, chain);
        BOOST_CHECK_EQUAL(params->GetConsensus().nPosTxVersionFloorHeight, std::numeric_limits<int>::max());
    }
    const auto regtest = CreateChainParams(*m_node.args, CBaseChainParams::REGTEST);
    BOOST_CHECK_EQUAL(regtest->GetConsensus().nPosTxVersionFloorHeight, regtest->GetConsensus().nLastPowHeight + 1);

    // -postxfloorheight moves it on regtest; -1 means never.
    {
        ArgsManager args;
        args.ForceSetArg("-postxfloorheight", "150");
        BOOST_CHECK_EQUAL(CreateChainParams(args, CBaseChainParams::REGTEST)->GetConsensus().nPosTxVersionFloorHeight, 150);
    }
    {
        ArgsManager args;
        args.ForceSetArg("-postxfloorheight", "-1");
        BOOST_CHECK_EQUAL(CreateChainParams(args, CBaseChainParams::REGTEST)->GetConsensus().nPosTxVersionFloorHeight, std::numeric_limits<int>::max());
    }
    {
        ArgsManager args;
        args.ForceSetArg("-postxfloorheight", "-2");
        BOOST_CHECK_THROW(CreateChainParams(args, CBaseChainParams::REGTEST), std::runtime_error);
    }
}

// Proof-of-stake blocks whose coinbase pays a value predate the rule that it
// pays nothing (see CheckBlock). The two mainnet blocks listed in the consensus
// parameters stay valid so the chain still syncs; anything else is rejected.
BOOST_AUTO_TEST_CASE(pos_coinbase_value_exceptions)
{
    const Consensus::Params& consensus{Params().GetConsensus()};
    BOOST_CHECK_EQUAL(consensus.PoSCoinbaseValueExceptions.size(), 2U);

    const std::vector<std::pair<std::string, std::string>> blocks{
        {"a60bf1d5a85427f36fbaf8ec2c1b17d9400e71a7f46dd559ca63e1c81f2a6142",
         "000000209bc6200c644eed10d9cc611a8af83605bb1ae76723f06c5e9add34e0a8c4c082d09d59d4863baad855f1983d6946a9e15b49c0e16f4b42779b67ec681db4bde0d59f136bcb7d011c000000000202000000010000000000000000000000000000000000000000000000000000000000000000ffffffff0603989e660101ffffffff020000000000000000000000c16ff28623001976a91464fd2c78ad69b65893ba14c5cdf696817f637f8388ac00000000d59f136b0200000001ff1bfea5118bb158cd3adddb484f9c3dada4dacc75932ecfeefa5f0ddc44ef78000000006a47304402205b17cd7baece4b770fbede2fa29f7356084b3286f956e00bdddf67a4b33d9221022036b109005e5ffbdcd2e4fc47aa38075cab144a45ebfe09c137e43ba1e6114aa501210297516cf4c451f7967374c6515ef07fb1250c3565211e4173382ff82175d5d91cffffffff04000000000000000000c0b4cf9fdc89000023210297516cf4c451f7967374c6515ef07fb1250c3565211e4173382ff82175d5d91cacc823e79fdc89000023210297516cf4c451f7967374c6515ef07fb1250c3565211e4173382ff82175d5d91cac41f9db9a00000000232103c8fc5c87f00bcc32b5ce5c036957f8befeff05bf4d88d2dcde720249f78d9313ac00000000d59f136b473045022100e0763fbba4f62d3d304bcb48f4839a17f87980b7709ea8c40c0ea371dd31497002204dda411150b1d9c3da33fe005ce613863b764ec65eeeb4999babe689a1b5f96f"},
        {"1a0537108ac5f0a1b5d6893083355faa495851e50c223198adb905ebccf1af88",
         "000000204dc9b2c00d970586c631b8190f8f9f04c656b2a4346315cb3742ea4d5d8057d0d92f9d7ef694834e3493df34f4fcc8bf61a57af17030677c453d98603bce94436779156b4032011c000000000202000000010000000000000000000000000000000000000000000000000000000000000000ffffffff0603baa6660101ffffffff020000000000000000000000c16ff28623001976a914aaffdfb6845b7a8bcfa858f66e834f79e855d80488ac000000006779156b0200000001709bc726bdfaba8f9f144f94469aa4087c192bae259ad58df4e17a194016181c0100000048473044022043dbac584bbf4276b7ae8bafec0b6a6d79c67e466e4a8ed1c28616e777c0133f022068020f7a3fa85bc4d4bca12754cc788ae91adf0b7f29d65313fc9fe80642d19801ffffffff0300000000000000000048c9eee8e089000023210297516cf4c451f7967374c6515ef07fb1250c3565211e4173382ff82175d5d91cac65e0665f00000000232103c8fc5c87f00bcc32b5ce5c036957f8befeff05bf4d88d2dcde720249f78d9313ac000000006779156b473045022100d10348a5911804514a27a555f7e96065b55f889894b0672f3be73bcb88fb9c21022064d4436700c63255edebd2e973a407ebf9d1876922498fa7ba8d1308e662ba9d"},
    };
    for (const auto& [hash, hex] : blocks) {
        CBlock block;
        BOOST_REQUIRE(DecodeHexBlk(block, hex));
        BOOST_CHECK_EQUAL(block.GetHash(), uint256S(hash));
        BOOST_CHECK(consensus.PoSCoinbaseValueExceptions.count(block.GetHash()));
        BOOST_REQUIRE(block.IsProofOfStake());
        BOOST_CHECK_GT(block.vtx[0]->GetValueOut(), 0);

        // The listed block passes every context-free check, its signature included.
        BlockValidationState state;
        const bool valid{CheckBlock(block, state, consensus, /*fCheckPOW=*/true, /*fCheckMerkleRoot=*/true)};
        BOOST_CHECK_MESSAGE(valid, "rejected: " + state.GetRejectReason());

        // The same block paying one satoshi less from its coinbase is a
        // different block, and is not excepted.
        CBlock other{block};
        other.fChecked = false;
        CMutableTransaction coinbase{*other.vtx[0]};
        coinbase.vout.back().nValue -= 1;
        other.vtx[0] = MakeTransactionRef(std::move(coinbase));
        other.hashMerkleRoot = BlockMerkleRoot(other);
        BOOST_CHECK(!consensus.PoSCoinbaseValueExceptions.count(other.GetHash()));
        BlockValidationState other_state;
        BOOST_CHECK(!CheckBlock(other, other_state, consensus, /*fCheckPOW=*/true, /*fCheckMerkleRoot=*/true));
        BOOST_CHECK_EQUAL(other_state.GetRejectReason(), "bad-cb-amount");
    }

    // The exceptions are mainnet blocks only.
    for (const auto& chain : {CBaseChainParams::TESTNET, CBaseChainParams::REGTEST}) {
        BOOST_CHECK(CreateChainParams(*m_node.args, chain)->GetConsensus().PoSCoinbaseValueExceptions.empty());
    }
}

// A node that holds a block listed as invalid leaves its chain: the block and
// everything built on it are marked invalid and the tip moves to its parent.
BOOST_FIXTURE_TEST_CASE(invalidate_listed_blocks, TestChain100Setup)
{
    CChainState& chainstate = m_node.chainman->ActiveChainstate();
    const CBlockIndex* tip = WITH_LOCK(cs_main, return chainstate.m_chain.Tip());
    BOOST_REQUIRE(tip->nHeight > 10);
    CBlockIndex* listed = WITH_LOCK(cs_main, return chainstate.m_chain[tip->nHeight - 3]);
    const CBlockIndex* parent = listed->pprev;

    // A block the node has never seen changes nothing.
    BOOST_CHECK(InvalidateListedBlocks(chainstate, {uint256S("0x01")}));
    BOOST_CHECK(WITH_LOCK(cs_main, return chainstate.m_chain.Tip()) == tip);

    BOOST_CHECK(InvalidateListedBlocks(chainstate, {listed->GetBlockHash()}));
    {
        LOCK(cs_main);
        BOOST_CHECK(chainstate.m_chain.Tip() == parent);
        BOOST_CHECK(listed->nStatus & BLOCK_FAILED_VALID);
        BOOST_CHECK(tip->nStatus & BLOCK_FAILED_MASK);
    }

    // Activating the best chain does not return to it.
    BlockValidationState state;
    BOOST_CHECK(chainstate.ActivateBestChain(state));
    BOOST_CHECK(WITH_LOCK(cs_main, return chainstate.m_chain.Tip()) == parent);

    // Listing it again, as every restart does, changes nothing.
    BOOST_CHECK(InvalidateListedBlocks(chainstate, {listed->GetBlockHash()}));
    BOOST_CHECK(WITH_LOCK(cs_main, return chainstate.m_chain.Tip()) == parent);

    // Mainnet lists the block that broke the rule after the coinbase exceptions.
    const auto main = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    BOOST_CHECK_EQUAL(main->GetConsensus().InvalidBlocks.size(), 1U);
    BOOST_CHECK(main->GetConsensus().InvalidBlocks.count(uint256S("0xba9bf1fc6282738d745ac5ed199e9fbb45b3e03d316e959f4413d983a115b3c4")));
    BOOST_CHECK(CreateChainParams(*m_node.args, CBaseChainParams::REGTEST)->GetConsensus().InvalidBlocks.empty());
}

// No transaction may spend the coinbase of a block listed as invalid, even on
// a node that still holds its outputs.
BOOST_AUTO_TEST_CASE(spend_invalid_coinbase)
{
    // This suite runs on mainnet parameters; start from regtest, which lists
    // no invalid coinbase.
    const auto regtest = CreateChainParams(*m_node.args, CBaseChainParams::REGTEST);
    Consensus::Params consensus{regtest->GetConsensus()};
    const uint256 listed{uint256S("0x14ce02d561741970c5d1f0106695d2131bac1c0dcc6f5128053a31dbf1fdda8c")};
    const CScript script{CScript() << OP_TRUE};
    const int height{1000};

    CCoinsView base;
    CCoinsViewCache view(&base);
    view.AddCoin(COutPoint(listed, 1), Coin(CTxOut(1000 * COIN, script), height, /*fCoinBaseIn=*/true, /*fCoinStakeIn=*/false, /*nTimeIn=*/0), false);

    CMutableTransaction spend;
    spend.vin.emplace_back(COutPoint(listed, 1));
    spend.vout.emplace_back(999 * COIN, script);
    const CTransaction tx{spend};
    const int spend_height{height + 1000};

    CAmount fee;
    TxValidationState state;
    BOOST_CHECK(Consensus::CheckTxInputs(tx, state, view, spend_height, fee, consensus));

    consensus.InvalidCoinbaseTxids = {listed};
    state = TxValidationState{};
    BOOST_CHECK(!Consensus::CheckTxInputs(tx, state, view, spend_height, fee, consensus));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-spends-invalid-coinbase");

    // Mainnet lists the coinbase of its invalid block; the other networks list
    // none. Each network removes proof-of-stake coinbases on disconnect from the
    // height at which coinbases carry their height.
    const auto main = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    BOOST_CHECK_EQUAL(main->GetConsensus().InvalidCoinbaseTxids.size(), 1U);
    BOOST_CHECK(main->GetConsensus().InvalidCoinbaseTxids.count(listed));
    BOOST_CHECK_EQUAL(main->GetConsensus().PoSCoinbaseDisconnectHeight, 5558400);
    const auto test = CreateChainParams(*m_node.args, CBaseChainParams::TESTNET);
    BOOST_CHECK(test->GetConsensus().InvalidCoinbaseTxids.empty());
    BOOST_CHECK_EQUAL(test->GetConsensus().PoSCoinbaseDisconnectHeight, 491904);
    BOOST_CHECK(regtest->GetConsensus().InvalidCoinbaseTxids.empty());
    BOOST_CHECK_EQUAL(regtest->GetConsensus().PoSCoinbaseDisconnectHeight, 0);
}

#ifdef ENABLE_WALLET
// Disconnecting a proof-of-stake block removes the outputs of its coinbase.
// The clean-up run at start-up removes the ones an earlier version left behind,
// and keeps the coinbase of the active chain.
BOOST_FIXTURE_TEST_CASE(disconnect_pos_coinbase_outputs, TestChain100Setup)
{
    CChainState& chainstate = m_node.chainman->ActiveChainstate();
    const Consensus::Params& consensus = Params().GetConsensus();

    CBlockIndex* stale = WITH_LOCK(cs_main, return chainstate.m_chain.Tip());
    CBlock stale_block;
    BOOST_REQUIRE(ReadBlockFromDisk(stale_block, stale, consensus));
    BOOST_REQUIRE(stale_block.IsProofOfStake());
    BOOST_REQUIRE(stale->nHeight >= consensus.PoSCoinbaseDisconnectHeight);
    const CTransactionRef coinbase = stale_block.vtx[0];
    BOOST_REQUIRE(!coinbase->vout.empty());

    auto held = [&](const CTransaction& tx) {
        LOCK(cs_main);
        size_t count{0};
        for (uint32_t n = 0; n < tx.vout.size(); ++n) {
            if (chainstate.CoinsTip().HaveCoin(COutPoint(tx.GetHash(), n))) ++count;
        }
        return count;
    };
    BOOST_CHECK_EQUAL(held(*coinbase), coinbase->vout.size());

    BlockValidationState state;
    BOOST_REQUIRE(chainstate.InvalidateBlock(state, stale));
    BOOST_CHECK_EQUAL(held(*coinbase), 0U);

    // What an earlier version left behind: the stale coinbase outputs.
    auto leave_behind = [&] {
        LOCK(cs_main);
        for (uint32_t n = 0; n < coinbase->vout.size(); ++n) {
            chainstate.CoinsTip().AddCoin(COutPoint(coinbase->GetHash(), n),
                Coin(coinbase->vout[n], stale->nHeight, /*fCoinBaseIn=*/true, /*fCoinStakeIn=*/false, coinbase->nTime), false);
        }
    };

    // The stale block is above the tip, as on a node that has not yet moved
    // past the height of a block it left: the clean-up still removes them.
    leave_behind();
    BOOST_CHECK_EQUAL(held(*coinbase), coinbase->vout.size());
    BOOST_CHECK_EQUAL(RemoveStaleCoinbaseOutputs(chainstate, consensus), static_cast<int>(coinbase->vout.size()));
    BOOST_CHECK_EQUAL(held(*coinbase), 0U);

    // The active chain grows past the stale block with a coinbase of its own.
    SetMockTime(GetTime() + 600);
    stakeBlocks(2);
    CBlock active_block;
    {
        LOCK(cs_main);
        BOOST_REQUIRE(chainstate.m_chain.Height() > stale->nHeight);
        BOOST_REQUIRE(ReadBlockFromDisk(active_block, chainstate.m_chain[stale->nHeight], consensus));
    }
    const CTransactionRef active_coinbase = active_block.vtx[0];
    BOOST_REQUIRE(active_coinbase->GetHash() != coinbase->GetHash());
    BOOST_CHECK_EQUAL(held(*active_coinbase), active_coinbase->vout.size());

    // A node that never kept the stale outputs has nothing to clean up.
    BOOST_CHECK_EQUAL(RemoveStaleCoinbaseOutputs(chainstate, consensus), 0);

    // Below the tip, next to the active block at the same height.
    leave_behind();
    BOOST_CHECK_EQUAL(held(*coinbase), coinbase->vout.size());

    BOOST_CHECK_EQUAL(RemoveStaleCoinbaseOutputs(chainstate, consensus), static_cast<int>(coinbase->vout.size()));
    BOOST_CHECK_EQUAL(held(*coinbase), 0U);
    BOOST_CHECK_EQUAL(held(*active_coinbase), active_coinbase->vout.size());

    // Every start runs it again and finds nothing more.
    BOOST_CHECK_EQUAL(RemoveStaleCoinbaseOutputs(chainstate, consensus), 0);
}
#endif // ENABLE_WALLET

BOOST_AUTO_TEST_SUITE_END()
