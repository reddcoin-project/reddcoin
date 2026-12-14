// Copyright (c) 2026 The Reddcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Header chains checked against the checkpoint map: a header at a checkpoint
// height must be the checkpointed block, blocks are only downloaded up to
// the highest checkpoint a header chain has reached, and a node stays in
// initial block download until its tip passes the last checkpoint. Full
// blocks get the same checkpoint checks as headers. Header chains whose work
// would pass 2^256 are refused, and left out at load.

#include <arith_uint256.h>
#include <chain.h>
#include <chainparams.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <pow.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <streams.h>
#include <sync.h>
#include <txdb.h>
#include <uint256.h>
#include <util/strencodings.h>
#include <util/time.h>
#include <validation.h>
#include <validationinterface.h>
#include <version.h>

#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <deque>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

// The mainnet headers at heights 1 to 10. Height 10 is the first checkpoint.
const std::vector<std::string> MAINNET_HEADERS_1_TO_10{
    "02000000ccdec174ebd4fa10314b3b9ef9cb8adcf9aa87e57ec6ad0d0e3c3c5ad9e068b8a4e6eff44f3be55b5b8b7cd6310b3324b9c4ffb1114905718578721148f68ceab67ee552ffff0f1e30480000",
    "02000000e2b0dcacd801fc6919781300e8d2f6c29c1dde1e7ada96f05bf44e03215a1f9f75687ad983bf8f44bfa8e8a44c7fcd968731bfa0cba9edb580e2fefc20d625168a81e552ffff0f1ede950200",
    "0200000093451363762da48f76af07b4a7b28132d45bbed825ea82b9b15d22657c2d3ad7f5161921b264082fd6b1d6f65d43d78e664174b20b961a2f7373fc2636f9186b9081e552ffff0f1e17050000",
    "020000007ec182cf2e22b844cd27b4255f243e6920a7dcdd4eec893a323004f0930d199ae311f63f033c3889623fc44d319726e95f54efce9705e190374ab760d4036997b084e552ffff0f1e160d0200",
    "02000000f141fca9cfb0c0742994bd0a7255613b67fcc12777f8f8795907098cc439e388c4a1c50e3d15a56fa128354e1e757894dae95841596919f2fa19c17c185003724b85e552ffff0f1e75850000",
    "020000003dd4fa8c110b2cb75f052bf418b84cda434d2cf7ca9d087dfac5955d99f7f09d9dc9951b6cef3bf8d8a842af07856e1bf681b2e0151f1d31420cec7a64ec3e83de87e552ffff0f1efda70200",
    "020000009ec86a586b4fb0d5cdc14845f55de614e1ac95be75a4ed6a0d07211a8a8c5e2164bf9b2501c729868becaa8db490d92a61f83f0e78ec076dce74c2710df050040f8ce552ffff0f1edafd0400",
    "020000001f85b4ae5f2fb8d8fc013d2d5f6d3556f027a99ee239d7f52ec91649aa33f3764218c270d132b491e3fd2a28bb4509d7feb6bcb122e9bb5e3386e39032031f38258de552ffff0f1e64510100",
    "0200000069a20046158dcc174191330da5fd25a9cf814cbbfea347efe7a2e6bc5e9f69919167c3d55eaf38643b3d7955248c43475937977fc7172b352de3999adae5ede0508fe552ffff0f1eedc10100",
    "0200000076d2e87996ed1fb31cd52dd417e915b5419b1db4c206c96c7b7487572078fe4b9c250c2eb7f85d624cca2f634783eec96e37405b043720c127325577d7c23d6e4290e552ffff0f1ebeab0100",
};

CBlockHeader HeaderFromHex(const std::string& hex)
{
    CDataStream stream(ParseHex(hex), SER_NETWORK, PROTOCOL_VERSION);
    CBlockHeader header;
    stream >> header;
    return header;
}

std::vector<CBlockHeader> MainnetHeaders1To10()
{
    std::vector<CBlockHeader> headers;
    for (const auto& hex : MAINNET_HEADERS_1_TO_10) headers.push_back(HeaderFromHex(hex));
    return headers;
}

struct BranchResult {
    int tip_height{0};     //!< height of the last header the node accepted
    uint256 tip_hash;      //!< hash of that header
    int rejected_height{0}; //!< height of the first header the node refused, 0 if none
    std::string reject_reason;
};

/**
 * Offer `count` headers on top of `parent`, one at a time, as a peer would.
 * Each has the given version, nNonce 0, a timestamp `spacing` seconds after
 * its parent and the nBits the retarget asks for. They are not the mainnet
 * blocks. Stops at the first header the node refuses.
 */
BranchResult OfferBranch(ChainstateManager& chainman, const CChainParams& params, uint256 parent,
                         int count, int32_t version, int64_t spacing)
{
    BranchResult result;
    for (int i = 0; i < count; ++i) {
        CBlockHeader header;
        header.nVersion = version;
        header.hashPrevBlock = parent;
        header.nNonce = 0;
        int prev_height;
        {
            LOCK(cs_main);
            const CBlockIndex* prev = chainman.m_blockman.LookupBlockIndex(parent);
            BOOST_REQUIRE(prev != nullptr);
            prev_height = prev->nHeight;
            header.nTime = prev->nTime + spacing;
            header.hashMerkleRoot = ArithToUint256(arith_uint256(prev->nHeight + 1) + (arith_uint256(version) << 64));
            header.nBits = GetNextWorkRequired(prev, &header, params.GetConsensus());
        }
        BlockValidationState state;
        const CBlockIndex* pindex = nullptr;
        if (!chainman.ProcessNewBlockHeaders({header}, state, params, &pindex)) {
            result.rejected_height = prev_height + 1;
            result.reject_reason = state.GetRejectReason();
            break;
        }
        BOOST_REQUIRE(pindex != nullptr);
        result.tip_height = pindex->nHeight;
        parent = header.GetHash();
        result.tip_hash = parent;
    }
    return result;
}

int FirstCheckpointHeight(const CChainParams& params)
{
    return params.Checkpoints().mapCheckpoints.begin()->first;
}

/** A linear chain of index entries with made-up hashes, for CheckpointedDownloadTarget. */
struct TestChain {
    std::deque<uint256> hashes;
    std::deque<CBlockIndex> blocks;

    explicit TestChain(int length)
    {
        for (int h = 0; h < length; ++h) {
            hashes.push_back(ArithToUint256(arith_uint256(h + 1)));
            blocks.emplace_back();
            CBlockIndex& block = blocks.back();
            block.nHeight = h;
            block.phashBlock = &hashes.back();
            block.pprev = h ? &blocks[h - 1] : nullptr;
            block.BuildSkip();
        }
    }
    const CBlockIndex* at(int height) const { return &blocks.at(height); }
    const uint256& hash(int height) const { return hashes.at(height); }
};

struct MainnetSetup : public TestingSetup {
    MainnetSetup() : TestingSetup{CBaseChainParams::MAIN} {}
};

} // namespace

BOOST_AUTO_TEST_SUITE(checkpoint_header_tests)

// A header chain on genesis that is not the mainnet chain is refused at the
// first checkpoint height, even though the node holds no checkpoint yet.
BOOST_FIXTURE_TEST_CASE(other_chain_on_genesis_refused_at_first_checkpoint, MainnetSetup)
{
    const CChainParams& params = Params();
    const int first_checkpoint = FirstCheckpointHeight(params);
    BOOST_REQUIRE_EQUAL(first_checkpoint, 10);

    for (const int32_t version : {2, 3}) {
        const BranchResult r = OfferBranch(*m_node.chainman, params, params.GenesisBlock().GetHash(),
                                           first_checkpoint + 5, version, /*spacing=*/60);
        BOOST_CHECK_EQUAL(r.rejected_height, first_checkpoint);
        BOOST_CHECK_EQUAL(r.reject_reason, "checkpoint-mismatch");
        BOOST_CHECK_EQUAL(r.tip_height, first_checkpoint - 1);
    }
}

// Version 2 headers stamped before CHECK_POW_FROM_NTIME are refused the same way.
BOOST_FIXTURE_TEST_CASE(old_timestamp_v2_chain_refused_at_first_checkpoint, MainnetSetup)
{
    const CChainParams& params = Params();
    const int first_checkpoint = FirstCheckpointHeight(params);
    BOOST_REQUIRE(int64_t{params.GenesisBlock().nTime} + (first_checkpoint + 5) * 30 <= CHECK_POW_FROM_NTIME);

    const BranchResult r = OfferBranch(*m_node.chainman, params, params.GenesisBlock().GetHash(),
                                       first_checkpoint + 5, /*version=*/2, /*spacing=*/30);
    BOOST_CHECK_EQUAL(r.rejected_height, first_checkpoint);
    BOOST_CHECK_EQUAL(r.reject_reason, "checkpoint-mismatch");
}

// The mainnet headers pass the first checkpoint. A chain built on them is only
// a download target up to that checkpoint until it reaches the next one.
BOOST_FIXTURE_TEST_CASE(download_target_stops_at_highest_checkpoint_reached, MainnetSetup)
{
    const CChainParams& params = Params();
    const auto& checkpoints = params.Checkpoints();
    BOOST_REQUIRE(checkpoints.mapCheckpoints.size() >= 2);
    const int second_checkpoint = std::next(checkpoints.mapCheckpoints.begin())->first;

    const std::vector<CBlockHeader> real = MainnetHeaders1To10();
    BOOST_REQUIRE_EQUAL(real.back().GetHash(), checkpoints.mapCheckpoints.at(10));
    {
        BlockValidationState state;
        BOOST_REQUIRE_MESSAGE(m_node.chainman->ProcessNewBlockHeaders(real, state, params), state.ToString());
    }

    // Extend the mainnet headers with headers that are not the mainnet blocks,
    // staying below the second checkpoint.
    const BranchResult r = OfferBranch(*m_node.chainman, params, real.back().GetHash(),
                                       50, /*version=*/2, /*spacing=*/60);
    BOOST_REQUIRE_EQUAL(r.rejected_height, 0);
    BOOST_REQUIRE_EQUAL(r.tip_height, 60);
    BOOST_REQUIRE_LT(r.tip_height, second_checkpoint);

    LOCK(cs_main);
    const CBlockIndex* below_first = m_node.chainman->m_blockman.LookupBlockIndex(real.at(8).GetHash());
    const CBlockIndex* first = m_node.chainman->m_blockman.LookupBlockIndex(real.back().GetHash());
    const CBlockIndex* branch_tip = m_node.chainman->m_blockman.LookupBlockIndex(r.tip_hash);
    BOOST_REQUIRE(below_first != nullptr && first != nullptr && branch_tip != nullptr);
    BOOST_CHECK(CheckpointedDownloadTarget(below_first, checkpoints) == nullptr);
    BOOST_CHECK(CheckpointedDownloadTarget(first, checkpoints) == first);
    BOOST_CHECK(CheckpointedDownloadTarget(branch_tip, checkpoints) == first);
}

namespace {

/**
 * A full block on `parent` that is not a mainnet block: version 2, nNonce 0,
 * stamped `spacing` seconds after its parent, with the nBits the retarget asks
 * for and a coinbase that pays nothing.
 */
std::shared_ptr<CBlock> MakeBlock(ChainstateManager& chainman, const CChainParams& params, const uint256& parent, int64_t spacing)
{
    auto block = std::make_shared<CBlock>();
    LOCK(cs_main);
    const CBlockIndex* prev = chainman.m_blockman.LookupBlockIndex(parent);
    BOOST_REQUIRE(prev != nullptr);
    block->nVersion = 2;
    block->hashPrevBlock = parent;
    block->nTime = prev->nTime + spacing;
    block->nNonce = 0;
    block->nBits = GetNextWorkRequired(prev, block.get(), params.GetConsensus());

    CMutableTransaction coinbase;
    coinbase.nVersion = 1;
    coinbase.nTime = block->nTime;
    coinbase.vin.resize(1);
    coinbase.vin[0].prevout.SetNull();
    coinbase.vin[0].scriptSig = CScript() << (prev->nHeight + 1) << OP_0;
    coinbase.vout.emplace_back(0, CScript() << OP_TRUE);
    block->vtx.push_back(MakeTransactionRef(std::move(coinbase)));
    block->hashMerkleRoot = BlockMerkleRoot(*block);
    return block;
}

/** Records why one block was refused. */
class RejectRecorder : public CValidationInterface
{
public:
    explicit RejectRecorder(const uint256& hash) : m_hash{hash} {}
    std::string reason;

protected:
    void BlockChecked(const CBlock& block, const BlockValidationState& state) override
    {
        if (block.GetHash() == m_hash && !state.IsValid()) reason = state.GetRejectReason();
    }

private:
    const uint256 m_hash;
};

struct SubmitResult {
    bool accepted{false};
    std::string reject_reason;
};

/**
 * Hand a full block to the node. force = true is how submitblock and a block
 * the node asked for arrive; force = false is a block a peer sent unasked.
 */
SubmitResult Submit(ChainstateManager& chainman, const CChainParams& params, const std::shared_ptr<CBlock>& block, bool force)
{
    auto recorder = std::make_shared<RejectRecorder>(block->GetHash());
    RegisterSharedValidationInterface(recorder);
    SubmitResult result;
    result.accepted = chainman.ProcessNewBlock(params, block, force, /*new_block=*/nullptr);
    UnregisterSharedValidationInterface(recorder);
    result.reject_reason = recorder->reason;
    return result;
}

bool InBlockIndex(ChainstateManager& chainman, const uint256& hash)
{
    LOCK(cs_main);
    return chainman.m_blockman.LookupBlockIndex(hash) != nullptr;
}

int ActiveHeight(ChainstateManager& chainman)
{
    LOCK(cs_main);
    return chainman.ActiveChain().Height();
}

} // namespace

// A full block stamped before CHECK_POW_FROM_NTIME, at a checkpoint height but
// not the checkpointed block, is refused like its header, whether it was asked
// for or not. Nothing of it is stored.
BOOST_FIXTURE_TEST_CASE(old_timestamp_full_block_refused_at_first_checkpoint, MainnetSetup)
{
    const CChainParams& params = Params();
    const int first_checkpoint = FirstCheckpointHeight(params);
    BOOST_REQUIRE(int64_t{params.GenesisBlock().nTime} + first_checkpoint * 30 <= CHECK_POW_FROM_NTIME);

    const BranchResult r = OfferBranch(*m_node.chainman, params, params.GenesisBlock().GetHash(),
                                       first_checkpoint - 1, /*version=*/2, /*spacing=*/30);
    BOOST_REQUIRE_EQUAL(r.rejected_height, 0);
    BOOST_REQUIRE_EQUAL(r.tip_height, first_checkpoint - 1);

    const auto block = MakeBlock(*m_node.chainman, params, r.tip_hash, /*spacing=*/30);
    BOOST_REQUIRE_LE(block->GetBlockTime(), CHECK_POW_FROM_NTIME);
    BOOST_REQUIRE(block->GetHash() != params.Checkpoints().mapCheckpoints.at(first_checkpoint));

    for (const bool force : {true, false}) {
        const SubmitResult s = Submit(*m_node.chainman, params, block, force);
        BOOST_CHECK_MESSAGE(!s.accepted, "force=" << force);
        BOOST_CHECK_EQUAL(s.reject_reason, "checkpoint-mismatch");
        BOOST_CHECK(!InBlockIndex(*m_node.chainman, block->GetHash()));
    }
    BOOST_CHECK_EQUAL(ActiveHeight(*m_node.chainman), 0);
}

// On a fresh node, a block a peer sends unasked below the first checkpoint is
// not stored or connected: its chain has less work than the minimum. Nor is it
// ever a download target, so the node never asks for it.
BOOST_FIXTURE_TEST_CASE(unrequested_full_block_below_first_checkpoint_not_stored, MainnetSetup)
{
    const CChainParams& params = Params();
    const auto block = MakeBlock(*m_node.chainman, params, params.GenesisBlock().GetHash(), /*spacing=*/30);
    BOOST_REQUIRE(block->GetHash() != MainnetHeaders1To10().front().GetHash());

    const SubmitResult s = Submit(*m_node.chainman, params, block, /*force=*/false);
    BOOST_CHECK(s.accepted);
    BOOST_CHECK_EQUAL(s.reject_reason, "");
    BOOST_CHECK_EQUAL(ActiveHeight(*m_node.chainman), 0);

    LOCK(cs_main);
    const CBlockIndex* pindex = m_node.chainman->m_blockman.LookupBlockIndex(block->GetHash());
    BOOST_REQUIRE(pindex != nullptr);
    BOOST_CHECK(pindex->nChainWork < nMinimumChainWork);
    BOOST_CHECK(!(pindex->nStatus & BLOCK_HAVE_DATA));
    BOOST_CHECK(CheckpointedDownloadTarget(pindex, params.Checkpoints()) == nullptr);
}

// A node that holds the mainnet headers up to a checkpoint refuses a full block
// on another chain below that checkpoint, asked for or not, and stores none of it.
BOOST_FIXTURE_TEST_CASE(full_block_forking_below_last_checkpoint_refused, MainnetSetup)
{
    const CChainParams& params = Params();
    const std::vector<CBlockHeader> real = MainnetHeaders1To10();
    {
        BlockValidationState state;
        BOOST_REQUIRE_MESSAGE(m_node.chainman->ProcessNewBlockHeaders(real, state, params), state.ToString());
    }

    for (const int height : {1, 5, 9}) {
        const uint256 parent = height == 1 ? params.GenesisBlock().GetHash() : real.at(height - 2).GetHash();
        const auto block = MakeBlock(*m_node.chainman, params, parent, /*spacing=*/30);
        BOOST_REQUIRE(block->GetHash() != real.at(height - 1).GetHash());
        BOOST_REQUIRE_LE(block->GetBlockTime(), CHECK_POW_FROM_NTIME);

        for (const bool force : {true, false}) {
            const SubmitResult s = Submit(*m_node.chainman, params, block, force);
            BOOST_CHECK_MESSAGE(!s.accepted, "height=" << height << " force=" << force);
            BOOST_CHECK_EQUAL(s.reject_reason, "bad-fork-prior-to-checkpoint");
            BOOST_CHECK(!InBlockIndex(*m_node.chainman, block->GetHash()));
        }
    }
    BOOST_CHECK_EQUAL(ActiveHeight(*m_node.chainman), 0);
}

// Every network's checkpoint map is ascending and, where it has an entry at
// height 0, that entry is the network's genesis block. A wrong entry would
// stop block download on that network.
BOOST_FIXTURE_TEST_CASE(checkpoint_maps_match_genesis, BasicTestingSetup)
{
    for (const auto& network : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET, CBaseChainParams::SIGNET, CBaseChainParams::REGTEST}) {
        const auto params = CreateChainParams(*m_node.args, network);
        const MapCheckpoints& checkpoints = params->Checkpoints().mapCheckpoints;
        const auto genesis_checkpoint = checkpoints.find(0);
        if (genesis_checkpoint != checkpoints.end()) {
            BOOST_CHECK_MESSAGE(genesis_checkpoint->second == params->GenesisBlock().GetHash(), network);
        }
        for (const auto& [height, hash] : checkpoints) {
            BOOST_CHECK_MESSAGE(height >= 0 && !hash.IsNull(), network << " " << height);
        }
        // A genesis-only chain is always a download target.
        CBlockIndex genesis_index{params->GenesisBlock()};
        const uint256 genesis_hash = params->GenesisBlock().GetHash();
        genesis_index.phashBlock = &genesis_hash;
        if (checkpoints.empty() || genesis_checkpoint != checkpoints.end()) {
            BOOST_CHECK_MESSAGE(CheckpointedDownloadTarget(&genesis_index, params->Checkpoints()) == &genesis_index, network);
        }
    }
}

namespace {

// Meets every other condition for leaving initial block download: no minimum
// chain work, and the clock set to the tip's time so the tip is recent.
// Undone when it goes out of scope.
struct RecentTipConditions {
    const arith_uint256 saved_minimum_chain_work{nMinimumChainWork};
    explicit RecentTipConditions(int64_t tip_time)
    {
        nMinimumChainWork = 0;
        SetMockTime(tip_time);
    }
    ~RecentTipConditions()
    {
        nMinimumChainWork = saved_minimum_chain_work;
        SetMockTime(0);
        fCheckpointsEnabled = DEFAULT_CHECKPOINTS_ENABLED;
    }
};

} // namespace

// A node stays in initial block download while its tip is below the last
// checkpoint, even when the tip is recent and has the minimum chain work.
BOOST_FIXTURE_TEST_CASE(initial_block_download_lasts_until_last_checkpoint, MainnetSetup)
{
    CChainState& chainstate = m_node.chainman->ActiveChainstate();
    BOOST_REQUIRE_EQUAL(WITH_LOCK(cs_main, return chainstate.m_chain.Height()), 0);
    BOOST_REQUIRE(Params().Checkpoints().GetHeight() > 0);

    RecentTipConditions conditions{Params().GenesisBlock().GetBlockTime()};
    BOOST_CHECK(chainstate.IsInitialBlockDownload());

    // Only the checkpoint rule kept it there: without checkpoints it leaves.
    fCheckpointsEnabled = false;
    BOOST_CHECK(!chainstate.IsInitialBlockDownload());
}

// With only a genesis checkpoint, as on regtest, the rule changes nothing.
BOOST_FIXTURE_TEST_CASE(initial_block_download_genesis_checkpoint_only, RegTestingSetup)
{
    CChainState& chainstate = m_node.chainman->ActiveChainstate();
    BOOST_REQUIRE_EQUAL(Params().Checkpoints().GetHeight(), 0);

    RecentTipConditions conditions{WITH_LOCK(cs_main, return chainstate.m_chain.Tip()->GetBlockTime())};
    BOOST_CHECK(!chainstate.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(download_target_follows_checkpoints)
{
    const bool saved = fCheckpointsEnabled;
    fCheckpointsEnabled = true;

    TestChain chain(40);
    CCheckpointData data;
    data.mapCheckpoints = {{10, chain.hash(10)}, {20, chain.hash(20)}, {30, chain.hash(30)}};

    // No checkpoint reached yet: nothing to download.
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(5), data) == nullptr);
    // Between checkpoints: up to the highest one reached.
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(10), data) == chain.at(10));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(15), data) == chain.at(10));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(29), data) == chain.at(20));
    // At or past the last checkpoint: the whole chain.
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(30), data) == chain.at(30));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(39), data) == chain.at(39));
    BOOST_CHECK(CheckpointedDownloadTarget(nullptr, data) == nullptr);

    // A chain whose block at the highest checkpoint reached differs is never a target.
    CCheckpointData other = data;
    other.mapCheckpoints[20] = ArithToUint256(arith_uint256(1000));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(15), other) == chain.at(10));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(25), other) == nullptr);
    other.mapCheckpoints[20] = chain.hash(20);
    other.mapCheckpoints[30] = ArithToUint256(arith_uint256(1000));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(35), other) == nullptr);

    // Only a genesis checkpoint, as on regtest: every chain is a target.
    CCheckpointData genesis_only;
    genesis_only.mapCheckpoints = {{0, chain.hash(0)}};
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(0), genesis_only) == chain.at(0));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(39), genesis_only) == chain.at(39));

    // Checkpoints disabled: the chain is returned unchanged.
    fCheckpointsEnabled = false;
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(5), data) == chain.at(5));
    BOOST_CHECK(CheckpointedDownloadTarget(chain.at(25), other) == chain.at(25));
    fCheckpointsEnabled = saved;
}

BOOST_AUTO_TEST_CASE(chain_work_overflow_boundary)
{
    const arith_uint256 max_work = ~arith_uint256(0);
    BOOST_CHECK(!ChainWorkOverflows(0, 0));
    BOOST_CHECK(!ChainWorkOverflows(0, max_work));
    BOOST_CHECK(!ChainWorkOverflows(max_work, 0));
    BOOST_CHECK(!ChainWorkOverflows(max_work - 5, 5));
    BOOST_CHECK(ChainWorkOverflows(max_work - 5, 6));
    BOOST_CHECK(ChainWorkOverflows(max_work, 1));
    BOOST_CHECK(ChainWorkOverflows(max_work, max_work));
}

// Headers one second apart on top of the mainnet headers drive the retarget
// down until each header claims close to 2^255 work. The header whose chain
// work would pass 2^256 is refused and not stored, and the node keeps the
// headers below it.
BOOST_FIXTURE_TEST_CASE(chain_work_overflow_refused, MainnetSetup)
{
    const CChainParams& params = Params();
    const std::vector<CBlockHeader> real = MainnetHeaders1To10();
    {
        BlockValidationState state;
        BOOST_REQUIRE_MESSAGE(m_node.chainman->ProcessNewBlockHeaders(real, state, params), state.ToString());
    }

    const int second_checkpoint = std::next(params.Checkpoints().mapCheckpoints.begin())->first;
    const BranchResult r = OfferBranch(*m_node.chainman, params, real.back().GetHash(),
                                       second_checkpoint - 20, /*version=*/2, /*spacing=*/1);
    BOOST_REQUIRE_GT(r.rejected_height, 10);
    BOOST_CHECK_LT(r.rejected_height, second_checkpoint);
    BOOST_CHECK_EQUAL(r.reject_reason, "chainwork-overflow");
    BOOST_CHECK_EQUAL(r.tip_height, r.rejected_height - 1);

    {
        LOCK(cs_main);
        const CBlockIndex* tip = m_node.chainman->m_blockman.LookupBlockIndex(r.tip_hash);
        BOOST_REQUIRE(tip != nullptr);
        // The last header kept is close to the limit, and is the best header.
        BOOST_CHECK(tip->nChainWork > (arith_uint256(1) << 255));
        BOOST_CHECK(pindexBestHeader == tip);
        // Only the one header chain is stored: genesis up to the tip.
        BOOST_CHECK_EQUAL(m_node.chainman->m_blockman.m_block_index.size(), size_t(r.tip_height + 1));
    }

    // Offered again, it is refused for the same reason, not as a known failed header.
    const BranchResult again = OfferBranch(*m_node.chainman, params, r.tip_hash, 1, /*version=*/2, /*spacing=*/1);
    BOOST_CHECK_EQUAL(again.rejected_height, r.rejected_height);
    BOOST_CHECK_EQUAL(again.reject_reason, "chainwork-overflow");
}

namespace {

struct MainnetBasicSetup : public BasicTestingSetup {
    MainnetBasicSetup() : BasicTestingSetup{CBaseChainParams::MAIN} {}
};

// pindexBestHeader is set while building or loading an index.
// Put them back when the test's own index goes away.
struct SavedBestPointers {
    CBlockIndex* const best_header{WITH_LOCK(cs_main, return pindexBestHeader)};
    ~SavedBestPointers()
    {
        LOCK(cs_main);
        pindexBestHeader = best_header;
    }
};

} // namespace

// A block index stored by an earlier version can hold a header chain whose
// work wrapped past 2^256. Loading leaves those entries, and everything built
// on them, out of the index. A wrapped entry with block data stops the load.
BOOST_FIXTURE_TEST_CASE(overflowed_header_chain_left_out_at_load, MainnetBasicSetup)
{
    const CChainParams& params = Params();
    SavedBestPointers saved;
    CBlockTreeDB block_tree(1 << 20, /*fMemory=*/true);
    CBlockTreeDB block_tree_with_data(1 << 20, /*fMemory=*/true);
    const auto load = [&](BlockManager& blockman, CBlockTreeDB& tree) EXCLUSIVE_LOCKS_REQUIRED(cs_main) {
        pindexBestHeader = nullptr;
        std::set<CBlockIndex*, CBlockIndexWorkComparator> candidates;
        return blockman.LoadBlockIndex(params.GetConsensus(), tree, candidates);
    };

    std::vector<uint256> kept;
    std::vector<uint256> wrapped;
    {
        // Build the index the way an earlier version stored it: AddToBlockIndex
        // sums the work without the check.
        BlockManager writer;
        LOCK(cs_main);
        pindexBestHeader = nullptr;
        std::vector<CBlockHeader> headers{params.GenesisBlock().GetBlockHeader()};
        for (const CBlockHeader& h : MainnetHeaders1To10()) headers.push_back(h);
        for (const CBlockHeader& h : headers) kept.push_back(writer.AddToBlockIndex(h)->GetBlockHash());

        CBlockIndex* prev = writer.LookupBlockIndex(kept.back());
        while (wrapped.size() < 5) {
            CBlockHeader header;
            header.nVersion = 2;
            header.hashPrevBlock = prev->GetBlockHash();
            header.nTime = prev->nTime + 1;
            header.hashMerkleRoot = ArithToUint256(arith_uint256(prev->nHeight + 1));
            header.nBits = GetNextWorkRequired(prev, &header, params.GetConsensus());
            CBlockIndex* pindex = writer.AddToBlockIndex(header);
            BOOST_REQUIRE(pindex->nHeight < 1000);
            if (!wrapped.empty() || pindex->nChainWork < prev->nChainWork) {
                wrapped.push_back(pindex->GetBlockHash());
            } else {
                kept.push_back(pindex->GetBlockHash());
            }
            prev = pindex;
        }

        std::vector<const CBlockIndex*> entries;
        for (const auto& entry : writer.m_block_index) entries.push_back(entry.second);
        BOOST_REQUIRE(block_tree.WriteBatchSync({}, 0, entries));

        // The second copy has block data on the first wrapped entry.
        writer.LookupBlockIndex(wrapped.front())->nTx = 1;
        BOOST_REQUIRE(block_tree_with_data.WriteBatchSync({}, 0, entries));
    }

    {
        BlockManager reader;
        LOCK(cs_main);
        BOOST_REQUIRE(load(reader, block_tree));
        BOOST_CHECK_EQUAL(reader.m_block_index.size(), kept.size());
        for (const uint256& hash : kept) BOOST_CHECK(reader.LookupBlockIndex(hash) != nullptr);
        for (const uint256& hash : wrapped) BOOST_CHECK(reader.LookupBlockIndex(hash) == nullptr);
        // The best header is the last entry below the wrap.
        BOOST_CHECK(pindexBestHeader == reader.LookupBlockIndex(kept.back()));
        BOOST_CHECK(pindexBestHeader->nChainWork > (arith_uint256(1) << 255));
    }

    // The same chain with block data on a wrapped entry is not loaded.
    {
        BlockManager reader;
        LOCK(cs_main);
        BOOST_CHECK(!load(reader, block_tree_with_data));
    }
}

BOOST_AUTO_TEST_SUITE_END()
