// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_DEPLOYMENT_H
#define INTCOIN_CONSENSUS_DEPLOYMENT_H

#include <array>
#include <cstdint>
#include <limits>
#include <string>

namespace Consensus {

/**
 * BIP 9-style softfork deployment states.
 *
 * A deployment progresses through these states based on miner signaling:
 *
 *   DEFINED -> STARTED -> LOCKED_IN -> ACTIVE
 *                 |
 *                 +-> FAILED (if timeout reached without lock-in)
 *
 * State transitions happen at retarget period boundaries (every 2016 blocks).
 */
enum class DeploymentState : uint8_t {
    DEFINED,    // Deployment is known but start time not reached
    STARTED,    // Signaling period has begun
    LOCKED_IN,  // Threshold reached, activation imminent
    ACTIVE,     // Deployment rules are enforced
    FAILED,     // Timeout reached without achieving lock-in
};

/**
 * String representation of deployment state.
 */
inline const char* DeploymentStateToString(DeploymentState state) {
    switch (state) {
        case DeploymentState::DEFINED:   return "defined";
        case DeploymentState::STARTED:   return "started";
        case DeploymentState::LOCKED_IN: return "locked_in";
        case DeploymentState::ACTIVE:    return "active";
        case DeploymentState::FAILED:    return "failed";
        default: return "unknown";
    }
}

/**
 * Deployment identifiers for tracked softforks.
 *
 * Each deployment uses a specific version bit (0-28) for signaling.
 * Bits 29-31 are reserved for version number compatibility.
 *
 * Add new deployments at the end to maintain ordering.
 */
enum class DeploymentPos : int {
    /**
     * Deployment 0: Test dummy deployment.
     *
     * This deployment is reserved for testing the BIP9 version bits mechanism.
     * It does not implement any consensus changes - when activated, it has no
     * effect on validation rules.
     *
     * On mainnet: Configured with past start/timeout dates (always FAILED)
     * On testnet: Can be configured for testing version bits behavior
     * On regtest: Can be activated for testing deployment code paths
     *
     * This allows testing of:
     * - Version bits state machine (DEFINED->STARTED->LOCKED_IN->ACTIVE)
     * - Miner signaling detection
     * - Deployment caching behavior
     * - getblockchaininfo deployment reporting
     *
     * Following Bitcoin Core's pattern, this position is never used for
     * real deployments.
     */
    DEPLOYMENT_TESTDUMMY,

    // Deployment 1: Taproot-style script improvements (future)
    DEPLOYMENT_TAPROOT,

    // Deployment 2: Cross-chain atomic swap improvements (future)
    DEPLOYMENT_ATOMICSWAP,

    // Deployment 3: Enhanced privacy features (future)
    DEPLOYMENT_PRIVACY,

    // Deployment 4: Extended OP_RETURN for payment codes (IIP-47)
    DEPLOYMENT_EXTENDED_OPRETURN,

    // Sentinel value - must be last
    MAX_VERSION_BITS_DEPLOYMENTS
};

/**
 * Get the number of defined deployments.
 */
constexpr int NumDeployments() {
    return static_cast<int>(DeploymentPos::MAX_VERSION_BITS_DEPLOYMENTS);
}

/**
 * Get the version bit for a deployment position.
 *
 * Returns the bit number (0-28) used for signaling this deployment,
 * or -1 if the deployment is not configured.
 *
 * Note: The actual bit values are stored in consensus params, but
 * for a quick check without access to params, this returns the
 * position as the bit (matching the typical configuration pattern).
 *
 * @param pos Deployment position
 * @return Bit number (0-28) or -1 if invalid
 */
inline int GetDeploymentBit(DeploymentPos pos) {
    int posInt = static_cast<int>(pos);
    if (posInt < 0 || posInt >= NumDeployments()) {
        return -1;
    }
    // By convention, deployment position maps to bit number
    // This can be overridden by actual params when available
    return posInt;
}

/**
 * Parameters for a single softfork deployment.
 *
 * Based on BIP 9 with modifications:
 * - Uses block height instead of MTP for activation (BIP 8 style option)
 * - Supports "speedy trial" activation pattern
 * - Includes minimum activation height for safety
 */
struct DeploymentParams {
    /** The version bit to use for signaling (0-28) */
    int bit;

    /** Start of signaling period (Unix timestamp or block height) */
    int64_t nStartTime;

    /** Timeout/failure time (Unix timestamp or block height) */
    int64_t nTimeout;

    /** Minimum activation height (blocks after LOCKED_IN before ACTIVE) */
    int32_t min_activation_height;

    /** Human-readable name for this deployment */
    std::string name;

    /** Whether this deployment uses height-based activation (BIP 8 style) */
    bool use_height_based_activation;

    /** Threshold for activation (e.g., 1815 out of 2016 = 90%) */
    int threshold;

    /** Retarget period for counting signals (typically 2016 blocks) */
    int period;

    /**
     * Check if signaling has started at given time/height.
     */
    bool Started(int64_t nMedianTime, int32_t height) const {
        if (use_height_based_activation) {
            return height >= nStartTime;
        }
        return nMedianTime >= nStartTime;
    }

    /**
     * Check if timeout has been reached.
     */
    bool TimedOut(int64_t nMedianTime, int32_t height) const {
        if (use_height_based_activation) {
            return height >= nTimeout;
        }
        return nMedianTime >= nTimeout;
    }

    /**
     * Default constructor for uninitialized deployments.
     */
    DeploymentParams()
        : bit(-1)
        , nStartTime(0)
        , nTimeout(0)
        , min_activation_height(0)
        , name("undefined")
        , use_height_based_activation(false)
        , threshold(1815)  // 90% of 2016
        , period(2016)
    {}
};

/**
 * Special time values for deployments.
 */
namespace BIP9 {
    /** Deployment is always active (for testing) */
    constexpr int64_t ALWAYS_ACTIVE = -1;

    /** Deployment is never active (disabled) */
    constexpr int64_t NEVER_ACTIVE = -2;

    /** No timeout (deployment runs forever until locked in) */
    constexpr int64_t NO_TIMEOUT = std::numeric_limits<int64_t>::max();
}

/**
 * Version bits signaling in block version.
 *
 * Block version format for BIP 9:
 *   Bits 0-28:  Deployment signaling bits (1 = signal support)
 *   Bits 29-31: Version bits indicator (must be 001 = 0x20000000)
 *
 * A block with version 0x20000001 signals support for deployment bit 0.
 * A block with version 0x20000003 signals support for deployments 0 and 1.
 */
constexpr int32_t VERSIONBITS_TOP_BITS = 0x20000000;
constexpr int32_t VERSIONBITS_TOP_MASK = 0xE0000000;
constexpr int32_t VERSIONBITS_NUM_BITS = 29;

/**
 * Check if a block version signals support for a deployment.
 *
 * @param nVersion Block version
 * @param bit Deployment bit (0-28)
 * @return true if signaling
 */
inline bool VersionBitsSignal(int32_t nVersion, int bit) {
    // Must have version bits indicator set
    if ((nVersion & VERSIONBITS_TOP_MASK) != VERSIONBITS_TOP_BITS) {
        return false;
    }
    // Check the specific bit
    if (bit < 0 || bit >= VERSIONBITS_NUM_BITS) {
        return false;
    }
    return (nVersion & (1 << bit)) != 0;
}

/**
 * Create a block version signaling support for a set of deployments.
 *
 * @param bits Bitmask of deployment bits to signal
 * @return Block version
 */
inline int32_t VersionBitsCreate(uint32_t bits) {
    return VERSIONBITS_TOP_BITS | (bits & ~VERSIONBITS_TOP_MASK);
}

/**
 * Cache for deployment state computations.
 *
 * Computing deployment states requires traversing the chain, so we cache
 * results per-deployment per-period for efficiency.
 */
struct DeploymentStateCache {
    /** Cached state for each deployment at each period boundary */
    std::array<DeploymentState, NumDeployments()> states;

    /** Height at which cache was computed */
    int32_t cached_height;

    /** Whether cache is valid */
    bool valid;

    DeploymentStateCache() : cached_height(0), valid(false) {
        states.fill(DeploymentState::DEFINED);
    }

    void Invalidate() { valid = false; }
};

} // namespace Consensus

#endif // INTCOIN_CONSENSUS_DEPLOYMENT_H
