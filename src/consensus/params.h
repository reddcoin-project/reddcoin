// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2020 The Bitcoin Core developers
// Copyright (c) 2014-2023 The Reddcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_CONSENSUS_PARAMS_H
#define BITCOIN_CONSENSUS_PARAMS_H

#include <uint256.h>
#include <limits>
#include <set>
#include <script/script.h>

class CScript;

namespace Consensus {

/**
 * A buried deployment is one where the height of the activation has been hardcoded into
 * the client implementation long after the consensus change has activated. See BIP 90.
 */
enum BuriedDeployment : int16_t {
    // buried deployments get negative values to avoid overlap with DeploymentPos
    DEPLOYMENT_POSV = std::numeric_limits<int16_t>::min(),
    DEPLOYMENT_DERSIG,
    DEPLOYMENT_DEV,
};
constexpr bool ValidDeployment(BuriedDeployment dep) { return dep <= DEPLOYMENT_DEV; }

enum DeploymentPos : uint16_t {
    DEPLOYMENT_TESTDUMMY,
    DEPLOYMENT_HEIGHTINCB, // Deployment of BIP34.
    DEPLOYMENT_CLTV,       // Deployment of BIP65.
    DEPLOYMENT_CSV,        // Deployment of BIP68, BIP112, and BIP113.
    DEPLOYMENT_SEGWIT,     // Deployment of BIP141, BIP143, and BIP147.
    DEPLOYMENT_TAPROOT,    // Deployment of Schnorr/Taproot (BIPs 340-342)
    // NOTE: Also add new deployments to VersionBitsDeploymentInfo in deploymentinfo.cpp
    MAX_VERSION_BITS_DEPLOYMENTS
};
constexpr bool ValidDeployment(DeploymentPos dep) { return dep < MAX_VERSION_BITS_DEPLOYMENTS; }

/**
 * Struct for each individual consensus rule change using BIP9.
 */
struct BIP9Deployment {
    /** Bit position to select the particular bit in nVersion. */
    int bit;
    /** Start MedianTime for version bits miner confirmation. Can be a date in the past */
    int64_t nStartTime;
    /** Timeout/expiry MedianTime for the deployment attempt. */
    int64_t nTimeout;
    /** If lock in occurs, delay activation until at least this block
     *  height.  Note that activation will only occur on a retarget
     *  boundary.
     */
    int min_activation_height{0};

    /** Constant for nTimeout very far in the future. */
    static constexpr int64_t NO_TIMEOUT = std::numeric_limits<int64_t>::max();

    /** Special value for nStartTime indicating that the deployment is always active.
     *  This is useful for testing, as it means tests don't need to deal with the activation
     *  process (which takes at least 3 BIP9 intervals). Only tests that specifically test the
     *  behaviour during activation cannot use this. */
    static constexpr int64_t ALWAYS_ACTIVE = -1;

    /** Special value for nStartTime indicating that the deployment is never active.
     *  This is useful for integrating the code changes for a new feature
     *  prior to deploying it on some or all networks. */
    static constexpr int64_t NEVER_ACTIVE = -2;
};

/**
 * Parameters that influence chain consensus.
 */
struct Params {
    uint256 hashGenesisBlock;
    int nSubsidyHalvingInterval;
    /* Block hash that is excepted from BIP16 enforcement */
    uint256 BIP16Exception;
    /** Proof-of-stake blocks whose coinbase pays a value. They predate the
     *  rule that a proof-of-stake coinbase pays nothing and stay valid. */
    std::set<uint256> PoSCoinbaseValueExceptions;
    /** Blocks that break the consensus rules but that nodes may have accepted
     *  before those rules were enforced. A node that holds one marks it, and
     *  every block built on it, invalid when it starts. */
    std::set<uint256> InvalidBlocks;
    /** Coinbase transactions of the InvalidBlocks. A node that connected one
     *  of those blocks may still hold its outputs, so no transaction may spend
     *  them. */
    std::set<uint256> InvalidCoinbaseTxids;
    /** Height from which disconnecting a proof-of-stake block also removes the
     *  outputs of its coinbase. From this height every coinbase starts with
     *  its block height, so coinbase ids cannot repeat. Below it two blocks can
     *  share a coinbase id and the later one overwrote the earlier one's coin. */
    int PoSCoinbaseDisconnectHeight{0};
    /* The amount of confirmations coinbase/stake needs before being spent */
    int nCoinbaseMaturity;
    /** Block height and hash at which BIP34 becomes active */
    int BIP34Height;
    uint256 BIP34Hash;
    /** Block height at which POSV becomes active */
    int POSVHeight;
    /** Block height at which BIP65 becomes active */
    int BIP65Height;
    /** Block height at which BIP66 becomes active */
    int BIP66Height;
    /** Block height at which Developer donation address becomes active */
    int DonationHeight;
    /** Don't warn about unknown BIP 9 activations below this height.
     * This prevents us from warning about the CSV and segwit activations. */
    int MinBIP9WarningHeight;
    /**
     * Minimum blocks including miner confirmation of the total of 2016 blocks in a retargeting period,
     * (nPowTargetTimespan / nPowTargetSpacing) which is also used for BIP9 deployments.
     * Examples: 1916 for 95%, 1512 for testchains.
     */
    uint32_t nRuleChangeActivationThreshold;
    uint32_t nMinerConfirmationWindow;
    BIP9Deployment vDeployments[MAX_VERSION_BITS_DEPLOYMENTS];
    /** Proof of work parameters */
    uint256 powLimit;
    bool fPowAllowMinDifficultyBlocks;
    bool fPowNoRetargeting;
    int64_t nPowTargetSpacing;
    int64_t nPowTargetTimespan;
    int64_t DifficultyAdjustmentInterval() const { return nPowTargetTimespan / nPowTargetSpacing; }
    /** The best chain should have at least this much work */
    uint256 nMinimumChainWork;
    /** By default assume that the signatures in ancestors of this block are valid */
    uint256 defaultAssumeValid;

    /** reddcoin-specific (oddities) */
    int nRevertCoinbase;
    std::vector<CScript> devScript;

    /** reddcoin-specific (posv) */
    uint256 posLimit;
    uint256 posReset;
    int64_t nStakeTargetSpacing;
    int64_t nTargetSpacingWorkMax;
    int64_t nTargetTimespan;
    int64_t nStakeMinAge;
    int64_t nStakeMaxAge;
    int64_t nModifierInterval;
    int nLastPowHeight;
    /** Height at (and above) which PoS-era blocks must contain only
     *  nVersion > POW_TX_VERSION transactions (bad-txns-version-pos).
     *  Also the height for bad-txns-time-zero. History contains PoS-era v1
     *  transactions, so only a future height can be used (audited with
     *  contrib/devtools/audit_tx_version.py).
     *  Defaults to "never active" so a network that does not set it (e.g. signet)
     *  never spuriously rejects blocks. */
    int nPosTxVersionFloorHeight{std::numeric_limits<int>::max()};

    /**
     * If true, witness commitments contain a payload equal to a Bitcoin Script solution
     * to the signet challenge. See BIP325.
     */
    bool signet_blocks{false};
    std::vector<uint8_t> signet_challenge;

    int GetCoinbaseMaturity() const
    {
        return nCoinbaseMaturity;
    }

    int DeploymentHeight(BuriedDeployment dep) const
    {
        switch (dep) {
        case DEPLOYMENT_POSV:
            return POSVHeight;
        case DEPLOYMENT_DERSIG:
            return BIP66Height;
        case DEPLOYMENT_DEV:
            return DonationHeight;
        } // no default case, so the compiler can warn about missing cases
        return std::numeric_limits<int>::max();
    }
};

} // namespace Consensus

#endif // BITCOIN_CONSENSUS_PARAMS_H
