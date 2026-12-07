// Copyright (c) 2015-2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <arith_uint256.h>
#include <chain.h>
#include <chainparams.h>
#include <consensus/validation.h>
#include <crypto/scrypt.h>
#include <pow.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <uint256.h>
#include <validation.h>

#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <string>
#include <vector>

#ifndef WIN32
#include <algorithm>
#include <climits>
#include <pthread.h>
#include <unistd.h>
#endif

BOOST_FIXTURE_TEST_SUITE(pow_tests, BasicTestingSetup)

/* Test CalculateNextWorkRequired stub returns 0 */
// NOTE: Reddcoin uses Kimoto Gravity Well, not Bitcoin's CalculateNextWorkRequired
// CalculateNextWorkRequired() is a stub that returns 0 in Reddcoin
BOOST_AUTO_TEST_CASE(calculate_next_work_stub)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    CBlockIndex pindexLast;
    pindexLast.nHeight = 1000;
    pindexLast.nTime = 1391411877;
    pindexLast.nBits = 0x1c05f176;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, 0, chainParams->GetConsensus()), 0U);
}

/* Test GetNextWorkRequired with actual Reddcoin mainnet blocks */
// Kimoto Gravity Well difficulty adjustment
BOOST_AUTO_TEST_CASE(get_next_work_kgw)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);

    // Build a simple chain to test KGW
    // Using actual mainnet block data: height 1000, time 1391411877, bits 0x1c05f176
    CBlockIndex pindexLast;
    pindexLast.nHeight = 1000;
    pindexLast.nTime = 1391411877;
    pindexLast.nBits = 0x1c05f176;
    pindexLast.pprev = nullptr;

    // Test that GetNextWorkRequired returns a valid difficulty
    CBlockHeader blockHeader;
    blockHeader.nTime = pindexLast.nTime + 60; // 1 minute later
    unsigned int nBits = GetNextWorkRequired(&pindexLast, &blockHeader, chainParams->GetConsensus());

    // Verify it's within powLimit
    arith_uint256 bnTarget;
    bnTarget.SetCompact(nBits);
    BOOST_CHECK(bnTarget <= UintToArith256(chainParams->GetConsensus().powLimit));
    BOOST_CHECK(bnTarget > 0);
}

/* Test GetNextWorkRequired returns powLimit for very early blocks */
BOOST_AUTO_TEST_CASE(get_next_work_pow_limit)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);

    // Very early block should return powLimit
    CBlockIndex pindexLast;
    pindexLast.nHeight = 5;
    pindexLast.nTime = 1390280460; // shortly after genesis
    pindexLast.nBits = 0x1e0ffff0;
    pindexLast.pprev = nullptr;

    CBlockHeader blockHeader;
    blockHeader.nTime = pindexLast.nTime + 60;
    unsigned int nBits = GetNextWorkRequired(&pindexLast, &blockHeader, chainParams->GetConsensus());

    // Should return powLimit for blocks with height < PastBlocksMin
    BOOST_CHECK_EQUAL(nBits, UintToArith256(chainParams->GetConsensus().powLimit).GetCompact());
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_negative_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    nBits = UintToArith256(consensus.powLimit).GetCompact(true);
    hash.SetHex("0x1");
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_overflow_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits = ~0x00800000;
    hash.SetHex("0x1");
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_too_easy_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 nBits_arith = UintToArith256(consensus.powLimit);
    nBits_arith *= 2;
    nBits = nBits_arith.GetCompact();
    hash.SetHex("0x1");
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_biger_hash_than_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith = UintToArith256(consensus.powLimit);
    nBits = hash_arith.GetCompact();
    hash_arith *= 2; // hash > nBits
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_zero_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith{0};
    nBits = hash_arith.GetCompact();
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(GetBlockProofEquivalentTime_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    std::vector<CBlockIndex> blocks(10000);
    for (int i = 0; i < 10000; i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = 1269211443 + i * chainParams->GetConsensus().nPowTargetSpacing;
        blocks[i].nBits = 0x207fffff; /* target 0x7fffff000... */
        blocks[i].nChainWork = i ? blocks[i - 1].nChainWork + GetBlockProof(blocks[i - 1]) : arith_uint256(0);
    }

    for (int j = 0; j < 1000; j++) {
        CBlockIndex *p1 = &blocks[InsecureRandRange(10000)];
        CBlockIndex *p2 = &blocks[InsecureRandRange(10000)];
        CBlockIndex *p3 = &blocks[InsecureRandRange(10000)];

        int64_t tdiff = GetBlockProofEquivalentTime(*p1, *p2, *p3, chainParams->GetConsensus());
        BOOST_CHECK_EQUAL(tdiff, p1->GetBlockTime() - p2->GetBlockTime());
    }
}

void sanity_check_chainparams(const ArgsManager& args, std::string chainName)
{
    const auto chainParams = CreateChainParams(args, chainName);
    const auto consensus = chainParams->GetConsensus();

    // hash genesis is correct
    BOOST_CHECK_EQUAL(consensus.hashGenesisBlock, chainParams->GenesisBlock().GetHash());

    // target timespan is an even multiple of spacing
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan % consensus.nPowTargetSpacing, 0);

    // genesis nBits is positive, doesn't overflow and is lower than powLimit
    arith_uint256 pow_compact;
    bool neg, over;
    pow_compact.SetCompact(chainParams->GenesisBlock().nBits, &neg, &over);
    BOOST_CHECK(!neg && pow_compact != 0);
    BOOST_CHECK(!over);
    BOOST_CHECK(UintToArith256(consensus.powLimit) >= pow_compact);

    // check max target * 4*nPowTargetTimespan doesn't overflow -- see pow.cpp:CalculateNextWorkRequired()
    if (!consensus.fPowNoRetargeting) {
        arith_uint256 targ_max("0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF");
        targ_max /= consensus.nPowTargetTimespan*4;
        BOOST_CHECK(UintToArith256(consensus.powLimit) < targ_max);
    }
}

BOOST_AUTO_TEST_CASE(ChainParams_MAIN_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::MAIN);
}

BOOST_AUTO_TEST_CASE(ChainParams_REGTEST_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::REGTEST);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::TESTNET);
}

BOOST_AUTO_TEST_CASE(ChainParams_SIGNET_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::SIGNET);
}

//! A target far harder than any regtest header will meet by accident.
static const uint32_t UNREACHABLE_TARGET{0x1d00ffff};

//! Build a block carrying only a header.
//!
//! CheckBlockHeader runs before every check that inspects transactions, so a
//! block with no transactions is enough to reach it. Anything that gets past
//! the header check fails later for an unrelated reason, which is why the
//! cases below test the reject reason rather than the return value.
static CBlock HeaderOnlyBlock(int32_t version, uint32_t time, uint32_t bits)
{
    CBlock block;
    block.nVersion = version;
    block.hashPrevBlock.SetNull();
    block.hashMerkleRoot.SetNull();
    block.nTime = time;
    block.nBits = bits;
    block.nNonce = 0;
    return block;
}

//! Proof of work must actually be verified.
//!
//! This is the regression test for the stub CheckBlockHeader that shipped on
//! this line: 80b9c562c6 deleted the check during the PoSV migration, so a
//! block's claimed nBits went untested against any work for the whole of the
//! historical proof-of-work range.
BOOST_AUTO_TEST_CASE(pow_is_rejected_when_the_header_misses_its_target)
{
    const Consensus::Params& params = Params().GetConsensus();
    CBlock block = HeaderOnlyBlock(POW_BLOCK_VERSION, CHECK_POW_FROM_NTIME + 1, UNREACHABLE_TARGET);

    // The premise: this header does not meet the target it claims. Asserted
    // rather than assumed, so the case cannot quietly stop testing anything
    // if the hash or the target ever changes.
    BOOST_CHECK(!CheckProofOfWork(block.GetPoWHash(), block.nBits, params));

    BlockValidationState state;
    BOOST_CHECK(!CheckBlock(block, state, params));
    BOOST_CHECK_EQUAL(state.GetRejectReason(), std::string{"high-hash"});
}

//! The control: a header that meets its target passes the proof-of-work check.
//! Without this, the case above would still pass if the check rejected
//! everything put in front of it.
BOOST_AUTO_TEST_CASE(pow_is_accepted_when_the_header_meets_its_target)
{
    const Consensus::Params& params = Params().GetConsensus();
    const uint32_t easiest{UintToArith256(params.powLimit).GetCompact()};
    CBlock block = HeaderOnlyBlock(POW_BLOCK_VERSION, CHECK_POW_FROM_NTIME + 1, easiest);
    while (!CheckProofOfWork(block.GetPoWHash(), block.nBits, params)) ++block.nNonce;

    BlockValidationState state;
    CheckBlock(block, state, params);
    BOOST_CHECK_NE(state.GetRejectReason(), std::string{"high-hash"});
}

//! Proof-of-stake headers carry no proof of work and are exempt.
//!
//! Note which predicate decides this. CheckBlockHeader takes a CBlockHeader,
//! so IsProofOfWork resolves to the header's version test and not to the
//! coinstake test CBlock shadows it with. Every block the miner produces
//! carries a versionbits nVersion, so the check does not apply to them: its
//! reach is the historical proof-of-work era, where blocks carry version 1
//! or 2. This case exists to pin that down, because it is not obvious from
//! reading CheckBlockHeader alone.
BOOST_AUTO_TEST_CASE(pow_is_not_checked_for_proof_of_stake_headers)
{
    const Consensus::Params& params = Params().GetConsensus();
    CBlock block = HeaderOnlyBlock(POW_BLOCK_VERSION + 1, CHECK_POW_FROM_NTIME + 1, UNREACHABLE_TARGET);
    BOOST_CHECK(block.CBlockHeader::IsProofOfStake());
    BOOST_CHECK(!CheckProofOfWork(block.GetPoWHash(), block.nBits, params));

    BlockValidationState state;
    CheckBlock(block, state, params);
    BOOST_CHECK_NE(state.GetRejectReason(), std::string{"high-hash"});
}

//! Headers at or before CHECK_POW_FROM_NTIME are exempt, matching the
//! historical chain, which is why the constant exists.
BOOST_AUTO_TEST_CASE(pow_is_not_checked_before_check_pow_from_ntime)
{
    const Consensus::Params& params = Params().GetConsensus();
    CBlock block = HeaderOnlyBlock(POW_BLOCK_VERSION, CHECK_POW_FROM_NTIME, UNREACHABLE_TARGET);
    BOOST_CHECK(!CheckProofOfWork(block.GetPoWHash(), block.nBits, params));

    BlockValidationState state;
    CheckBlock(block, state, params);
    BOOST_CHECK_NE(state.GetRejectReason(), std::string{"high-hash"});
}

#ifndef WIN32
//! The proof-of-work hash must not depend on the size of the thread stack.
//!
//! scrypt's scratchpad is 128 KiB, and musl gives every thread but the main
//! one a 128 KiB stack. While the scratchpad sat on the stack, reddcoind
//! segfaulted in the Alpine docker image the first time a header was hashed
//! off the main thread: at the testnet genesis block used here on testnet and
//! regtest, and during header sync on mainnet.
//!
//! The expected hash was computed independently with OpenSSL's scrypt
//! (N=1024, r=1, p=1). The guard below the stack is made at least as large as
//! the scratchpad, so a scratchpad back on the stack faults rather than
//! writing over whatever is mapped below it. macOS refuses a guard that is not
//! a whole number of pages, so the size is rounded up to one.
BOOST_AUTO_TEST_CASE(pow_hash_on_a_small_thread_stack)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::TESTNET);
    struct Job {
        CBlockHeader header;
        uint256 hash;
    } job{chainParams->GenesisBlock().GetBlockHeader(), {}};

    const size_t page_size{static_cast<size_t>(sysconf(_SC_PAGESIZE))};
    const size_t guard_size{(SCRYPT_SCRATCHPAD_SIZE + page_size - 1) / page_size * page_size};

    pthread_attr_t attr;
    BOOST_REQUIRE_EQUAL(pthread_attr_init(&attr), 0);
    BOOST_REQUIRE_EQUAL(pthread_attr_setstacksize(&attr, std::max<size_t>(64 * 1024, PTHREAD_STACK_MIN)), 0);
    BOOST_REQUIRE_EQUAL(pthread_attr_setguardsize(&attr, guard_size), 0);
    pthread_t thread;
    const int created{pthread_create(&thread, &attr, [](void* arg) -> void* {
        auto* job = static_cast<Job*>(arg);
        job->hash = job->header.GetPoWHash();
        return nullptr;
    }, &job)};
    pthread_attr_destroy(&attr);
    BOOST_REQUIRE_EQUAL(created, 0);
    BOOST_REQUIRE_EQUAL(pthread_join(thread, nullptr), 0);

    BOOST_CHECK_EQUAL(job.hash, uint256S("00000a9a56d92855f2590eb528ddfb52ac93811c53c9b50a3e8b25653efd509b"));
    BOOST_CHECK(CheckProofOfWork(job.hash, job.header.nBits, chainParams->GetConsensus()));
}
#endif

/* KimotoGravityWell results on synthetic mainnet chains, pinned to the values
 * the original implementation gave. The retarget is consensus code: a faster
 * implementation has to reproduce these exactly. */
BOOST_AUTO_TEST_CASE(get_next_work_kgw_pinned)
{
    SelectParams(CBaseChainParams::MAIN);
    const Consensus::Params& params = Params().GetConsensus();

    struct Pin { int pattern; int index; unsigned int nBits; };
    const std::vector<Pin> pins{
        {0, 400, 0x1c013795}, {0, 3000, 0x1c013814}, {0, 10500, 0x1c013815}, {0, 11999, 0x1c01381b},
        {1, 400, 0x1c018913}, {1, 3000, 0x1c018856}, {1, 10500, 0x1c018886}, {1, 11999, 0x1c018854},
        {2, 400, 0x1c0f4e16}, {2, 3000, 0x1c0f5056}, {2, 10500, 0x1c0f57c0}, {2, 11999, 0x1c0f50f7},
    };
    for (int pattern = 0; pattern < 3; pattern++) {
        // Blocks a little fast, a little slow, and far too slow.
        std::vector<CBlockIndex> chain(12000);
        int64_t time = 1790000000;
        for (int i = 0; i < (int)chain.size(); i++) {
            time += pattern == 0 ? 35 + (i * 7919) % 50 : pattern == 1 ? 60 + (i * 7919) % 31 : 300 + (i * 104729) % 900;
            chain[i].nHeight = 6700000 + i;
            chain[i].nTime = time;
            chain[i].nBits = 0x1c013aca + (unsigned int)((i * 104729) % 0x2000) - 0x1000;
            chain[i].pprev = i ? &chain[i - 1] : nullptr;
        }
        for (const Pin& pin : pins) {
            if (pin.pattern != pattern) continue;
            BOOST_CHECK_EQUAL(GetNextWorkRequired(&chain[pin.index], nullptr, params), pin.nBits);
        }
    }

    SelectParams(CBaseChainParams::REGTEST);
}

BOOST_AUTO_TEST_SUITE_END()
