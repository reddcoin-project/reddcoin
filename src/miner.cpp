// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2020 The Bitcoin Core developers
// Copyright (c) 2014-2023 The Reddcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <miner.h>

#include <chain.h>
#include <chainparams.h>
#include <consensus/consensus.h>
#include <consensus/merkle.h>
#include <consensus/params.h>
#include <consensus/tx_verify.h>
#include <consensus/validation.h>
#include <deploymentstatus.h>
#include <interfaces/chain.h>
#include <interfaces/staking.h>
#include <logging.h>
#include <net.h>
#include <netbase.h>
#include <node/ui_interface.h>
#include <policy/policy.h>
#include <pow.h>
#include <prevector.h>
#include <primitives/transaction.h>
#include <random.h>
#include <script/script.h>
#include <script/standard.h>
#include <shutdown.h>
#include <stdexcept>
#include <sync.h>
#include <threadinterrupt.h>
#include <timedata.h>
#include <tinyformat.h>
#include <uint256.h>
#include <univalue.h>
#include <util/moneystr.h>
#include <util/settings.h>
#include <util/system.h>
#include <util/threadnames.h>
#include <util/time.h>
#include <validation.h>
#include <versionbits.h>
#include <warnings.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include <boost/multi_index/hashed_index.hpp>

//! forward declaration for createnewblock
CAmount GetBlockValue(int nHeight, const CAmount& nFees);

int64_t UpdateTime(CBlockHeader* pblock, const Consensus::Params& consensusParams, const CBlockIndex* pindexPrev)
{
    int64_t nOldTime = pblock->nTime;
    int64_t nNewTime = std::max(pindexPrev->GetMedianTimePast()+1, GetAdjustedTime());

    if (nOldTime < nNewTime)
        pblock->nTime = nNewTime;

    // Updating time can change work required on testnet:
    if (consensusParams.fPowAllowMinDifficultyBlocks)
        pblock->nBits = GetNextWorkRequired(pindexPrev, pblock, consensusParams);

    return nNewTime - nOldTime;
}

void RegenerateCommitments(CBlock& block, ChainstateManager& chainman)
{
    CMutableTransaction tx{*block.vtx.at(0)};
    if (GetWitnessCommitmentIndex(block) != NO_WITNESS_COMMITMENT) {
        tx.vout.erase(tx.vout.begin() + GetWitnessCommitmentIndex(block));
    }
    block.vtx.at(0) = MakeTransactionRef(tx);

    CBlockIndex* prev_block = WITH_LOCK(::cs_main, return chainman.m_blockman.LookupBlockIndex(block.hashPrevBlock));
    GenerateCoinbaseCommitment(block, prev_block, Params().GetConsensus());

    block.hashMerkleRoot = BlockMerkleRoot(block);
}

BlockAssembler::Options::Options() {
    blockMinFeeRate = CFeeRate(DEFAULT_BLOCK_MIN_TX_FEE);
    nBlockMaxWeight = DEFAULT_BLOCK_MAX_WEIGHT;
}

BlockAssembler::BlockAssembler(CChainState& chainstate, const CTxMemPool& mempool, const CChainParams& params, const Options& options)
    : chainparams(params),
      m_mempool(mempool),
      m_chainstate(chainstate)
{
    blockMinFeeRate = options.blockMinFeeRate;
    // Limit weight to between 4K and MAX_BLOCK_WEIGHT-4K for sanity:
    nBlockMaxWeight = std::max<size_t>(4000, std::min<size_t>(MAX_BLOCK_WEIGHT - 4000, options.nBlockMaxWeight));
}

static BlockAssembler::Options DefaultOptions()
{
    // Block resource limits
    // If -blockmaxweight is not given, limit to DEFAULT_BLOCK_MAX_WEIGHT
    BlockAssembler::Options options;
    options.nBlockMaxWeight = gArgs.GetArg("-blockmaxweight", DEFAULT_BLOCK_MAX_WEIGHT);
    CAmount n = 0;
    if (gArgs.IsArgSet("-blockmintxfee") && ParseMoney(gArgs.GetArg("-blockmintxfee", ""), n)) {
        options.blockMinFeeRate = CFeeRate(n);
    } else {
        options.blockMinFeeRate = CFeeRate(DEFAULT_BLOCK_MIN_TX_FEE);
    }
    return options;
}

BlockAssembler::BlockAssembler(CChainState& chainstate, const CTxMemPool& mempool, const CChainParams& params)
    : BlockAssembler(chainstate, mempool, params, DefaultOptions()) {}

void BlockAssembler::resetBlock()
{
    inBlock.clear();

    // Reserve space for coinbase tx
    nBlockWeight = 4000;
    nBlockSigOpsCost = 400;
    fIncludeWitness = false;

    // These counters do not include coinbase tx
    nBlockTx = 0;
    nFees = 0;
}

std::unique_ptr<CBlockTemplate> BlockAssembler::CreateNewBlock(const CScript& scriptPubKeyIn, interfaces::StakingWallet* staking_wallet, bool* pfPoSCancel, bool from_found_kernel)
{
    int64_t nTimeStart = GetTimeMicros();

    resetBlock();

    pblocktemplate.reset(new CBlockTemplate());

    if(!pblocktemplate.get())
        return nullptr;
    pblock = &pblocktemplate->block; // pointer for convenience
    pblock->nTime = GetAdjustedTime();

    LOCK2(cs_main, m_mempool.cs);
    CBlockIndex* pindexPrev = m_chainstate.m_chain.Tip();
    assert(pindexPrev != nullptr);
    nHeight = pindexPrev->nHeight + 1;

    // Set block version
    pblock->nVersion = g_versionbitscache.ComputeBlockVersion(pindexPrev, chainparams.GetConsensus());
    // -regtest only: allow overriding block.nVersion with
    // -blockversion=N to test forking scenarios
    if (chainparams.MineBlocksOnDemand()) {
        pblock->nVersion = gArgs.GetArg("-blockversion", pblock->nVersion);
    }

    // Add dummy coinbase tx as first transaction
    pblock->vtx.emplace_back();
    pblocktemplate->vTxFees.push_back(-1); // updated at end
    pblocktemplate->vTxSigOpsCost.push_back(-1); // updated at end

    // reddcoin: if coinstake available add coinstake tx
    // Subtract 61s so the first call has a non-zero search interval.
    // Without this, nSearchTime == nLastCoinStakeSearchTime on first call,
    // causing CreateCoinStake to skip all coins (search loop count = 0).
    static int64_t nLastCoinStakeSearchTime = GetAdjustedTime() - 61;

    // Create coinbase transaction.
    CMutableTransaction coinbaseTx;
    coinbaseTx.nVersion = POSV_TX_VERSION;   // Explicit: coinbase stays v2 regardless of CTransaction::CURRENT_VERSION
    coinbaseTx.vin.resize(1);
    coinbaseTx.vin[0].prevout.SetNull();
    coinbaseTx.vout.resize(1);
    coinbaseTx.vout[0].scriptPubKey = scriptPubKeyIn;
    coinbaseTx.vout[0].nValue = nFees + GetBlockSubsidy(nHeight, chainparams.GetConsensus());

    if (staking_wallet)
    {
        // attempt to find a coinstake
        *pfPoSCancel = true;
        pblock->nBits = GetNextWorkRequired(pindexPrev, pblock, chainparams.GetConsensus());
        CMutableTransaction txCoinStake;
        txCoinStake.nVersion = POSV_TX_VERSION;   // Explicit: PoS coinstake stays v2
        txCoinStake.nTime = GetAdjustedTime(); // Initialize to current time for stake search
        const auto accept_coinstake = [&]() {
            if (txCoinStake.nTime >= std::max(pindexPrev->GetMedianTimePast()+1, pindexPrev->GetBlockTime() - MAX_FUTURE_STAKE_TIME))
            {   // make sure coinstake would meet timestamp protocol
                // as it would be the same as the block timestamp
                coinbaseTx.vout[0].SetEmpty();
                coinbaseTx.nTime = txCoinStake.nTime;
                pblock->vtx.push_back(MakeTransactionRef(CTransaction(txCoinStake)));
                // Add placeholder entries for coinstake fee and sigops (updated later)
                pblocktemplate->vTxFees.push_back(0);
                pblocktemplate->vTxSigOpsCost.push_back(-1); // updated at end
                *pfPoSCancel = false;
            }
        };
        if (from_found_kernel)
        {
            // The staking thread searched its candidates without the locks
            // and found a kernel. Build around it here, under them, where the
            // wallet re-checks it against the tip this template is built on.
            // The thread recorded the search interval and the stake weight
            // when it searched.
            if (staking_wallet->buildCoinStake(m_chainstate, pblock->nBits, txCoinStake, chainparams.GetConsensus()))
                accept_coinstake();
        }
        else
        {
            int64_t nSearchTime = txCoinStake.nTime; // search to current time
            // Handle mock time reset (e.g. between tests) - if time went backwards, reset search time
            if (nSearchTime < nLastCoinStakeSearchTime) {
                nLastCoinStakeSearchTime = nSearchTime - 1;
            }
            if (nSearchTime > nLastCoinStakeSearchTime)
            {
                if (staking_wallet->createCoinStake(m_chainstate, pblock->nBits, nSearchTime-nLastCoinStakeSearchTime, txCoinStake, chainparams.GetConsensus()))
                    accept_coinstake();
                staking_wallet->setLastCoinStakeSearchInterval(nSearchTime - nLastCoinStakeSearchTime);
                nLastCoinStakeSearchTime = nSearchTime;
            }
        }
        if (*pfPoSCancel)
            return nullptr; // reddcoin: there is no point to continue if we failed to create coinstake
    }

    const int64_t nMedianTimePast = pindexPrev->GetMedianTimePast();

    nLockTimeCutoff = (STANDARD_LOCKTIME_VERIFY_FLAGS & LOCKTIME_MEDIAN_TIME_PAST)
                       ? nMedianTimePast
                       : pblock->GetBlockTime();

    // Decide whether to include witness transactions
    // This is only needed in case the witness softfork activation is reverted
    // (which would require a very deep reorganization).
    // Note that the mempool would accept transactions with witness data before
    // the deployment is active, but we would only ever mine blocks after activation
    // unless there is a massive block reorganization with the witness softfork
    // not activated.
    // TODO: replace this with a call to main to assess validity of a mempool
    // transaction (which in most cases can be a no-op).
    fIncludeWitness = DeploymentActiveAfter(pindexPrev, chainparams.GetConsensus(), Consensus::DEPLOYMENT_SEGWIT);

    int nPackagesSelected = 0;
    int nDescendantsUpdated = 0;
    addPackageTxs(nPackagesSelected, nDescendantsUpdated);

    // reddcoin: now that mempool fees (nFees) are known, fold them into the
    // coinstake reward and re-sign. CreateCoinStake ran before addPackageTxs
    // with fees=0, so without this the staker forfeits the block's fees and
    // ConnectBlock's fee-inclusive reward check would only pass leniently.
    if (pblock->IsProofOfStake()) {
        CMutableTransaction txCoinStake(*pblock->vtx[1]);
        if (!staking_wallet->finalizeCoinStakeReward(m_chainstate, txCoinStake, nFees, chainparams.GetConsensus()))
            throw std::runtime_error(strprintf("%s: FinalizeCoinStakeReward failed", __func__));
        pblock->vtx[1] = MakeTransactionRef(std::move(txCoinStake));
    }

    int64_t nTime1 = GetTimeMicros();

    m_last_block_num_txs = nBlockTx;
    m_last_block_weight = nBlockWeight;

    coinbaseTx.vin[0].scriptSig = CScript() << nHeight << OP_0;
    pblock->vtx[0] = MakeTransactionRef(std::move(coinbaseTx));
    if (fIncludeWitness)
        pblocktemplate->vchCoinbaseCommitment = GenerateCoinbaseCommitment(*pblock, pindexPrev, chainparams.GetConsensus());
    pblocktemplate->vTxFees[0] = -nFees;

    LogPrintf("CreateNewBlock(): block weight: %u txs: %u fees: %ld sigops %d\n", GetBlockWeight(*pblock), nBlockTx, nFees, nBlockSigOpsCost);

    // Fill in header
    pblock->hashPrevBlock  = pindexPrev->GetBlockHash();
    if (pblock->IsProofOfStake())
        pblock->nTime      = pblock->vtx[1]->nTime; //same as coinstake timestamp
    else
        UpdateTime(pblock, Params().GetConsensus(), pindexPrev);
    // The target the retarget rule gives for this parent, which consensus
    // requires (bad-diffbits). It depends only on the parent, so for a
    // proof-of-stake block it is the target the kernel was searched with.
    pblock->nBits          = GetNextWorkRequired(pindexPrev, pblock, chainparams.GetConsensus());
    pblock->nNonce         = 0;
    pblocktemplate->vTxSigOpsCost[0] = WITNESS_SCALE_FACTOR * GetLegacySigOpCount(*pblock->vtx[0]);

    // For PoS blocks, also update coinstake sigops
    if (pblock->IsProofOfStake()) {
        pblocktemplate->vTxSigOpsCost[1] = WITNESS_SCALE_FACTOR * GetLegacySigOpCount(*pblock->vtx[1]);
    }

    BlockValidationState state;
    // Validate all blocks (PoW and PoS) - signature check skipped for unsigned PoS blocks
    if (!TestBlockValidity(state, chainparams, m_chainstate, *pblock, pindexPrev, false, false)) {
        throw std::runtime_error(strprintf("%s: TestBlockValidity failed: %s", __func__, state.ToString()));
    }
    int64_t nTime2 = GetTimeMicros();

    LogPrint(BCLog::BENCH, "CreateNewBlock() packages: %.2fms (%d packages, %d updated descendants), validity: %.2fms (total %.2fms)\n", 0.001 * (nTime1 - nTimeStart), nPackagesSelected, nDescendantsUpdated, 0.001 * (nTime2 - nTime1), 0.001 * (nTime2 - nTimeStart));

    return std::move(pblocktemplate);
}

void BlockAssembler::onlyUnconfirmed(CTxMemPool::setEntries& testSet)
{
    for (CTxMemPool::setEntries::iterator iit = testSet.begin(); iit != testSet.end(); ) {
        // Only test txs not already in the block
        if (inBlock.count(*iit)) {
            testSet.erase(iit++);
        }
        else {
            iit++;
        }
    }
}

bool BlockAssembler::TestPackage(uint64_t packageSize, int64_t packageSigOpsCost) const
{
    // TODO: switch to weight-based accounting for packages instead of vsize-based accounting.
    if (nBlockWeight + WITNESS_SCALE_FACTOR * packageSize >= nBlockMaxWeight)
        return false;
    if (nBlockSigOpsCost + packageSigOpsCost >= MAX_BLOCK_SIGOPS_COST)
        return false;
    return true;
}

// Perform transaction-level checks before adding to block:
// - transaction finality (locktime)
// - premature witness (in case segwit transactions are added to mempool before
//   segwit activation)
bool BlockAssembler::TestPackageTransactions(const CTxMemPool::setEntries& package) const
{
    for (CTxMemPool::txiter it : package) {
        if (!IsFinalTx(it->GetTx(), nHeight, nLockTimeCutoff))
            return false;
        if (!fIncludeWitness && it->GetTx().HasWitness())
            return false;
    }
    return true;
}

void BlockAssembler::AddToBlock(CTxMemPool::txiter iter)
{
    pblocktemplate->block.vtx.emplace_back(iter->GetSharedTx());
    pblocktemplate->vTxFees.push_back(iter->GetFee());
    pblocktemplate->vTxSigOpsCost.push_back(iter->GetSigOpCost());
    nBlockWeight += iter->GetTxWeight();
    ++nBlockTx;
    nBlockSigOpsCost += iter->GetSigOpCost();
    nFees += iter->GetFee();
    inBlock.insert(iter);

    bool fPrintPriority = gArgs.GetBoolArg("-printpriority", DEFAULT_PRINTPRIORITY);
    if (fPrintPriority) {
        LogPrintf("fee %s txid %s\n",
                  CFeeRate(iter->GetModifiedFee(), iter->GetTxSize()).ToString(),
                  iter->GetTx().GetHash().ToString());
    }
}

int BlockAssembler::UpdatePackagesForAdded(const CTxMemPool::setEntries& alreadyAdded,
        indexed_modified_transaction_set &mapModifiedTx)
{
    int nDescendantsUpdated = 0;
    for (CTxMemPool::txiter it : alreadyAdded) {
        CTxMemPool::setEntries descendants;
        m_mempool.CalculateDescendants(it, descendants);
        // Insert all descendants (not yet in block) into the modified set
        for (CTxMemPool::txiter desc : descendants) {
            if (alreadyAdded.count(desc))
                continue;
            ++nDescendantsUpdated;
            modtxiter mit = mapModifiedTx.find(desc);
            if (mit == mapModifiedTx.end()) {
                CTxMemPoolModifiedEntry modEntry(desc);
                modEntry.nSizeWithAncestors -= it->GetTxSize();
                modEntry.nModFeesWithAncestors -= it->GetModifiedFee();
                modEntry.nSigOpCostWithAncestors -= it->GetSigOpCost();
                mapModifiedTx.insert(modEntry);
            } else {
                mapModifiedTx.modify(mit, update_for_parent_inclusion(it));
            }
        }
    }
    return nDescendantsUpdated;
}

// Skip entries in mapTx that are already in a block or are present
// in mapModifiedTx (which implies that the mapTx ancestor state is
// stale due to ancestor inclusion in the block)
// Also skip transactions that we've already failed to add. This can happen if
// we consider a transaction in mapModifiedTx and it fails: we can then
// potentially consider it again while walking mapTx.  It's currently
// guaranteed to fail again, but as a belt-and-suspenders check we put it in
// failedTx and avoid re-evaluation, since the re-evaluation would be using
// cached size/sigops/fee values that are not actually correct.
bool BlockAssembler::SkipMapTxEntry(CTxMemPool::txiter it, indexed_modified_transaction_set &mapModifiedTx, CTxMemPool::setEntries &failedTx)
{
    assert(it != m_mempool.mapTx.end());
    return mapModifiedTx.count(it) || inBlock.count(it) || failedTx.count(it);
}

void BlockAssembler::SortForBlock(const CTxMemPool::setEntries& package, std::vector<CTxMemPool::txiter>& sortedEntries)
{
    // Sort package by ancestor count
    // If a transaction A depends on transaction B, then A's ancestor count
    // must be greater than B's.  So this is sufficient to validly order the
    // transactions for block inclusion.
    sortedEntries.clear();
    sortedEntries.insert(sortedEntries.begin(), package.begin(), package.end());
    std::sort(sortedEntries.begin(), sortedEntries.end(), CompareTxIterByAncestorCount());
}

// This transaction selection algorithm orders the mempool based
// on feerate of a transaction including all unconfirmed ancestors.
// Since we don't remove transactions from the mempool as we select them
// for block inclusion, we need an alternate method of updating the feerate
// of a transaction with its not-yet-selected ancestors as we go.
// This is accomplished by walking the in-mempool descendants of selected
// transactions and storing a temporary modified state in mapModifiedTxs.
// Each time through the loop, we compare the best transaction in
// mapModifiedTxs with the next transaction in the mempool to decide what
// transaction package to work on next.
void BlockAssembler::addPackageTxs(int &nPackagesSelected, int &nDescendantsUpdated)
{
    // mapModifiedTx will store sorted packages after they are modified
    // because some of their txs are already in the block
    indexed_modified_transaction_set mapModifiedTx;
    // Keep track of entries that failed inclusion, to avoid duplicate work
    CTxMemPool::setEntries failedTx;

    // Start by adding all descendants of previously added txs to mapModifiedTx
    // and modifying them for their already included ancestors
    UpdatePackagesForAdded(inBlock, mapModifiedTx);

    CTxMemPool::indexed_transaction_set::index<ancestor_score>::type::iterator mi = m_mempool.mapTx.get<ancestor_score>().begin();
    CTxMemPool::txiter iter;

    // Limit the number of attempts to add transactions to the block when it is
    // close to full; this is just a simple heuristic to finish quickly if the
    // mempool has a lot of entries.
    const int64_t MAX_CONSECUTIVE_FAILURES = 1000;
    int64_t nConsecutiveFailed = 0;

    while (mi != m_mempool.mapTx.get<ancestor_score>().end() || !mapModifiedTx.empty()) {
        // First try to find a new transaction in mapTx to evaluate.
        if (mi != m_mempool.mapTx.get<ancestor_score>().end() &&
            SkipMapTxEntry(m_mempool.mapTx.project<0>(mi), mapModifiedTx, failedTx)) {
            ++mi;
            continue;
        }

        // Now that mi is not stale, determine which transaction to evaluate:
        // the next entry from mapTx, or the best from mapModifiedTx?
        bool fUsingModified = false;

        modtxscoreiter modit = mapModifiedTx.get<ancestor_score>().begin();
        if (mi == m_mempool.mapTx.get<ancestor_score>().end()) {
            // We're out of entries in mapTx; use the entry from mapModifiedTx
            iter = modit->iter;
            fUsingModified = true;
        } else {
            // Try to compare the mapTx entry to the mapModifiedTx entry
            iter = m_mempool.mapTx.project<0>(mi);
            if (modit != mapModifiedTx.get<ancestor_score>().end() &&
                    CompareTxMemPoolEntryByAncestorFee()(*modit, CTxMemPoolModifiedEntry(iter))) {
                // The best entry in mapModifiedTx has higher score
                // than the one from mapTx.
                // Switch which transaction (package) to consider
                iter = modit->iter;
                fUsingModified = true;
            } else {
                // Either no entry in mapModifiedTx, or it's worse than mapTx.
                // Increment mi for the next loop iteration.
                ++mi;
            }
        }

        // We skip mapTx entries that are inBlock, and mapModifiedTx shouldn't
        // contain anything that is inBlock.
        assert(!inBlock.count(iter));

        uint64_t packageSize = iter->GetSizeWithAncestors();
        CAmount packageFees = iter->GetModFeesWithAncestors();
        int64_t packageSigOpsCost = iter->GetSigOpCostWithAncestors();
        if (fUsingModified) {
            packageSize = modit->nSizeWithAncestors;
            packageFees = modit->nModFeesWithAncestors;
            packageSigOpsCost = modit->nSigOpCostWithAncestors;
        }

        if (packageFees < blockMinFeeRate.GetFee(packageSize)) {
            // Everything else we might consider has a lower fee rate
            return;
        }

        if (!TestPackage(packageSize, packageSigOpsCost)) {
            if (fUsingModified) {
                // Since we always look at the best entry in mapModifiedTx,
                // we must erase failed entries so that we can consider the
                // next best entry on the next loop iteration
                mapModifiedTx.get<ancestor_score>().erase(modit);
                failedTx.insert(iter);
            }

            ++nConsecutiveFailed;

            if (nConsecutiveFailed > MAX_CONSECUTIVE_FAILURES && nBlockWeight >
                    nBlockMaxWeight - 4000) {
                // Give up if we're close to full and haven't succeeded in a while
                break;
            }
            continue;
        }

        CTxMemPool::setEntries ancestors;
        uint64_t nNoLimit = std::numeric_limits<uint64_t>::max();
        std::string dummy;
        m_mempool.CalculateMemPoolAncestors(*iter, ancestors, nNoLimit, nNoLimit, nNoLimit, nNoLimit, dummy, false);

        onlyUnconfirmed(ancestors);
        ancestors.insert(iter);

        // Test if all tx's are Final
        if (!TestPackageTransactions(ancestors)) {
            if (fUsingModified) {
                mapModifiedTx.get<ancestor_score>().erase(modit);
                failedTx.insert(iter);
            }
            continue;
        }

        // This transaction will make it in; reset the failed counter.
        nConsecutiveFailed = 0;

        // Package can be added. Sort the entries in a valid order.
        std::vector<CTxMemPool::txiter> sortedEntries;
        SortForBlock(ancestors, sortedEntries);

        for (size_t i=0; i<sortedEntries.size(); ++i) {
            AddToBlock(sortedEntries[i]);
            // Erase from the modified set, if present
            mapModifiedTx.erase(sortedEntries[i]);
        }

        ++nPackagesSelected;

        // Update transactions that depend on each of these
        nDescendantsUpdated += UpdatePackagesForAdded(ancestors, mapModifiedTx);
    }
}

void IncrementExtraNonce(CBlock* pblock, const CBlockIndex* pindexPrev, unsigned int& nExtraNonce)
{
    // Update nExtraNonce
    static uint256 hashPrevBlock;
    if (hashPrevBlock != pblock->hashPrevBlock)
    {
        nExtraNonce = 0;
        hashPrevBlock = pblock->hashPrevBlock;
    }
    ++nExtraNonce;
    unsigned int nHeight = pindexPrev->nHeight+1; // Height first in coinbase required for block.version=2
    CMutableTransaction txCoinbase(*pblock->vtx[0]);
    txCoinbase.vin[0].scriptSig = (CScript() << nHeight << CScriptNum(nExtraNonce));
    assert(txCoinbase.vin[0].scriptSig.size() <= 100);

    pblock->vtx[0] = MakeTransactionRef(std::move(txCoinbase));
    pblock->hashMerkleRoot = BlockMerkleRoot(*pblock);
}

static bool ProcessBlockFound(const CBlock* pblock, ChainstateManager* chainman, CChainState* chainstate, const CChainParams& chainparams)
{
    LogPrintf("%s\n", pblock->ToString());
    LogPrintf("generated %s\n", FormatMoney(pblock->vtx[0]->vout[0].nValue));

    // Found a solution
    {
        LOCK(cs_main);
        if (pblock->hashPrevBlock != chainstate->m_chain.Tip()->GetBlockHash())
            return error("ReddcoinMiner: generated block is stale");
    }

    // Process this block the same as if we had received it from another node
    std::shared_ptr<const CBlock> shared_pblock = std::make_shared<const CBlock>(*pblock);
    if (!chainman->ProcessNewBlock(Params(), shared_pblock, true, NULL))
        return error("ProcessNewBlock, block not accepted");

    return true;
}

void PoSMiner(interfaces::StakingWallet& staking_wallet, ChainstateManager* chainman, CConnman* connman, CTxMemPool* mempool, std::thread::id thread_id, std::atomic<bool> &running, CThreadInterrupt& interrupt)
{
    LogPrintf("CPUMiner [%d] started for proof-of-stake wallet [%s]\n", thread_id, staking_wallet.getName());
    util::ThreadRename(strprintf("staker-%d", thread_id));

    unsigned int nExtraNonce = 0;

    // The reserved destination is owned by the staking wallet and held until
    // keepDestination() claims it after a block is found, matching the
    // ReserveDestination this loop used to keep on its stack.
    CTxDestination dest;

    {
        auto wallet_lock = staking_wallet.lock();

        std::string strError;
        if (!staking_wallet.reserveDestination(dest, strError))
            throw std::runtime_error("Error: Keypool ran out, please call keypoolrefill first");
    }

    // The coins to search. Collecting them walks the whole wallet under its
    // lock, seconds on a large one, so it happens once per block the wallet
    // processes rather than once per pass; the search itself runs over the
    // collected set without the lock. The first collection also sizes the
    // sleep between passes as sqrt(numUTXO).
    staking_wallet.collectStakeCandidates();
    const size_t num_coins = staking_wallet.stakeCandidateCount();
    const unsigned int pos_timio = gArgs.GetArg("-staketimio", DEFAULT_STAKETIMIO) + 30 * sqrt(num_coins);
    LogPrintf("Staker thread [%d]: Set proof-of-stake timeout: %ums for %u UTXOs\n", thread_id, pos_timio, num_coins);

    // How far the previous search reached, per thread; this used to be the
    // static CreateNewBlock keeps for its on-demand callers. Starts a full
    // interval back so that the first pass searches even on a clock that
    // does not move, as under mock time.
    int64_t nLastCoinStakeSearchTime = GetAdjustedTime() - 61;

    std::string strMintMessage = _("Info: Staking suspended due to locked wallet.").translated;
    std::string strMintSyncMessage = _("Info: Staking suspended while synchronizing wallet.").translated;
    std::string strMintDisabledMessage = _("Info: Staking disabled by 'nominting' option.").translated;
    std::string strMintBlockMessage = _("Info: Staking suspended due to block creation failure.").translated;
    std::string strMintEmpty = "";
    if (!gArgs.GetBoolArg("-staking", true))
    {
        strMintWarning = strMintDisabledMessage;
        LogPrintf("Staker thread [%d]: proof-of-stake minter disabled\n", thread_id);
        return;
    }

    // Every reason this thread should return. The waiting loops below can run
    // for as long as the condition they wait on lasts, which for a locked wallet
    // is indefinitely, so each of them has to check all of these and not just
    // the shutdown flag: otherwise disabling staking for this wallet cannot
    // stop it, and neither can the node-wide switch.
    const auto stop_requested = [&]() {
        return ShutdownRequested() || !running || !staking_wallet.getEnableStaking();
    };

    try {
        bool fNeedToClear = false;
        while (running) {
            if (!staking_wallet.getEnableStaking())
                return;
            if (ShutdownRequested())
                return;
            while (staking_wallet.isLocked()) {
                if (stop_requested())
                    return;
                if (strMintWarning != strMintMessage) {
                    strMintWarning = strMintMessage;
                    uiInterface.NotifyAlertChanged();
                    staking_wallet.notifyStakingStatusChanged();
                }
                fNeedToClear = true;
                if (!interrupt.sleep_for(std::chrono::seconds(2)))
                    return;
            }

            // Busy-wait for the network to come online so we don't waste time mining
            // on an obsolete chain. In regtest mode we expect to fly solo.
            bool isRegTest = Params().NetworkIDString() == CBaseChainParams::REGTEST;
            while(connman == nullptr || (!isRegTest && (connman->GetNodeCount(ConnectionDirection::Both) == 0 || chainman->ActiveChainstate().IsInitialBlockDownload()))) {
                if (stop_requested())
                    return;
                LogPrintf("Staker thread [%d]: sleeps while IBD at %d\n", thread_id, chainman->ActiveChain().Tip()->nHeight);
                if (strMintWarning != strMintSyncMessage) {
                    strMintWarning = strMintSyncMessage;
                    uiInterface.NotifyAlertChanged();
                    staking_wallet.notifyStakingStatusChanged();
                }
                fNeedToClear = true;
                if (!interrupt.sleep_for(std::chrono::seconds(2)))
                    return;
            }

            while (!isRegTest && GuessVerificationProgress(Params().TxData(), chainman->ActiveChain().Tip()) < 0.9996)
            {
                if (stop_requested())
                    return;
                LogPrintf("Staker thread [%d]: sleeps while sync at %f\n", thread_id, GuessVerificationProgress(Params().TxData(), chainman->ActiveChain().Tip()));
                if (strMintWarning != strMintSyncMessage) {
                    strMintWarning = strMintSyncMessage;
                    uiInterface.NotifyAlertChanged();
                    staking_wallet.notifyStakingStatusChanged();
                }
                fNeedToClear = true;
                if (!interrupt.sleep_for(std::chrono::seconds(2)))
                        return;
            }
            if (fNeedToClear) {
                strMintWarning = strMintEmpty;
                uiInterface.NotifyAlertChanged();
                staking_wallet.notifyStakingStatusChanged();
                fNeedToClear = false;
            }

            //
            // Search for a kernel, then build the block around it
            //
            // Take the tip and the wallet's coin view from the same point in
            // time. A block that arrived while this thread was sleeping reaches
            // the wallet asynchronously, and staking off the newer tip with the
            // older coin view drops coins that have just matured. See
            // StakingWallet. No lock is held here, which is what this needs.
            staking_wallet.blockUntilSyncedToCurrentChain();

            // Collect the candidates again once the wallet's view of the
            // chain has moved, or the last build refused its kernel: a block
            // may have matured or spent some of them. This is the only step
            // that holds the wallet lock for long.
            if (!staking_wallet.stakeCandidatesCurrent()) {
                staking_wallet.collectStakeCandidates();
                if (!staking_wallet.stakeCandidatesCurrent()) {
                    // The reserve balance setting could not be parsed; the
                    // collection has logged it, and there is nothing to search.
                    if (!interrupt.sleep_for(std::chrono::milliseconds(pos_timio)))
                        return;
                    continue;
                }
                LogPrintf("Staker thread [%d]: collected %u stake candidates\n", thread_id, staking_wallet.stakeCandidateCount());
            }

            bool fPoSCancel = false;
            CScript scriptPubKey = GetScriptForDestination(dest);
            CBlock *pblock;
            std::unique_ptr<CBlockTemplate> pblocktemplate;

            // The search holds neither the wallet lock nor cs_main for the
            // pass; a pass that finds nothing never takes either. The weight
            // it measures and the interval it covered are published from
            // here, as CreateNewBlock does for its on-demand callers.
            const int64_t nSearchTime = GetAdjustedTime();
            if (nSearchTime < nLastCoinStakeSearchTime) {
                nLastCoinStakeSearchTime = nSearchTime - 1; // the clock went backwards: mock time was reset
            }
            if (nSearchTime <= nLastCoinStakeSearchTime) {
                if (!interrupt.sleep_for(std::chrono::milliseconds(pos_timio)))
                    return;
                continue;
            }
            unsigned int nBits;
            {
                LOCK(cs_main);
                CBlockHeader next;
                next.nTime = nSearchTime;
                nBits = GetNextWorkRequired(chainman->ActiveChain().Tip(), &next, Params().GetConsensus());
            }
            const bool found = staking_wallet.searchStakeKernel(chainman->ActiveChainstate(), nBits, nSearchTime - nLastCoinStakeSearchTime, nSearchTime, Params().GetConsensus());
            staking_wallet.setLastCoinStakeSearchInterval(nSearchTime - nLastCoinStakeSearchTime);
            nLastCoinStakeSearchTime = nSearchTime;
            if (!found) {
                if (!interrupt.sleep_for(std::chrono::milliseconds(pos_timio)))
                    return;
                continue;
            }

            {
                auto wallet_lock = staking_wallet.lock();
                pblocktemplate = BlockAssembler(chainman->ActiveChainstate(), *mempool, Params()).CreateNewBlock(scriptPubKey, &staking_wallet, &fPoSCancel, /* from_found_kernel= */ true);
            }

            if (!pblocktemplate.get())
            {
                if (fPoSCancel == true)
                {
                    // The kernel did not survive the re-check under the
                    // locks; the wallet has marked its candidates for a new
                    // collection on the next pass.
                    if (!interrupt.sleep_for(std::chrono::milliseconds(pos_timio)))
                        return;
                    continue;
                }
                strMintWarning = strMintBlockMessage;
                uiInterface.NotifyAlertChanged();
                staking_wallet.notifyStakingStatusChanged();
                LogPrintf("Staker thread [%d]: Error in ReddcoinMiner: Keypool ran out, please call keypoolrefill before restarting the mining thread\n", thread_id);
                if (!interrupt.sleep_for(std::chrono::seconds(10)))
                   return;

                return;
            }
            pblock = &pblocktemplate->block;

            // reddcoin: take the parent from the template we actually got, not
            // from a tip sampled before the call. CreateNewBlock() re-reads the
            // tip under cs_main and builds on whatever it finds there, so an
            // earlier sample can already be one block behind by the time it
            // returns. IncrementExtraNonce() rewrites the coinbase height from
            // whichever index it is handed, and a stale one leaves a block whose
            // coinbase claims its parent's height instead of its own. This node
            // then rejects its own block as bad-cb-height and the stake is lost.
            CBlockIndex* pindexPrev = WITH_LOCK(::cs_main, return chainman->m_blockman.LookupBlockIndex(pblock->hashPrevBlock));
            assert(pindexPrev != nullptr);
            IncrementExtraNonce(pblock, pindexPrev, nExtraNonce);

            staking_wallet.notifyStakingStatusChanged();

            // reddcoin: if proof-of-stake block found then process block
            if (pblock->IsProofOfStake())
            {
                {
                    auto wallet_lock = staking_wallet.lock();
                    if (!staking_wallet.signBlock(*pblock))
                    {
                        LogPrintf("Staker thread [%d]: failed to sign PoS block\n", thread_id);
                        continue;
                    }
                }
                LogPrintf("Staker thread [%d]: proof-of-stake block found %s\n", thread_id, pblock->GetHash().ToString());
                ProcessBlockFound(pblock, chainman, &chainman->ActiveChainstate(), Params());
                staking_wallet.keepDestination();
                // Rest after successful block to preserve resources
                // Use shorter interval for regtest (10 second) vs mainnet/testnet (60 seconds)
                int nStakeInterval = Params().NetworkIDString() == CBaseChainParams::REGTEST ? 10 : 60;
                if (!interrupt.sleep_for(std::chrono::seconds(nStakeInterval + GetRand(4))))
                    return;
            }

            if (!interrupt.sleep_for(std::chrono::milliseconds(pos_timio)))
                return;

            continue;
        }
    }
    catch (const std::runtime_error &e)
    {
        LogPrintf("Staker thread [%d]: ReddcoinMiner runtime error: %s\n", thread_id, e.what());
        return;
    }
}

bool AddStakeSetting(interfaces::Chain& chain, const std::string& wallet_name)
{
    util::SettingsValue setting_value = chain.getRwSetting("stake");
    if (!setting_value.isArray()) setting_value.setArray();
    for (const util::SettingsValue& value : setting_value.getValues()) {
        if (value.isStr() && value.get_str() == wallet_name) return true;
    }
    setting_value.push_back(wallet_name);
    return chain.updateRwSetting("stake", setting_value);
}

bool RemoveStakeSetting(interfaces::Chain& chain, const std::string& wallet_name)
{
    util::SettingsValue setting_value = chain.getRwSetting("stake");
    if (!setting_value.isArray()) return true;
    util::SettingsValue new_value(util::SettingsValue::VARR);
    for (const util::SettingsValue& value : setting_value.getValues()) {
        if (!value.isStr() || value.get_str() != wallet_name) new_value.push_back(value);
    }
    if (new_value.size() == setting_value.size()) return true;
    return chain.updateRwSetting("stake", new_value);
}

static void UpdateStakeSetting(interfaces::Chain& chain,
                                const std::string& wallet_name,
                                std::optional<bool> load_on_startup,
                                std::vector<bilingual_str>& warnings)
{
    if (!load_on_startup) return;
    if (load_on_startup.value() && !AddStakeSetting(chain, wallet_name)) {
        warnings.emplace_back(Untranslated("Wallet stake on startup setting could not be updated, so wallet may not stake next node startup."));
    } else if (!load_on_startup.value() && !RemoveStakeSetting(chain, wallet_name)) {
        warnings.emplace_back(Untranslated("Wallet stake on startup setting could not be updated, so wallet may still be staking next node startup."));
    }
}

void StakeWallet(interfaces::Chain& chain, const std::string& name, std::optional<bool> load_on_start, std::vector<bilingual_str>& warnings)
{
    UpdateStakeSetting(chain, name, load_on_start, warnings);
}


