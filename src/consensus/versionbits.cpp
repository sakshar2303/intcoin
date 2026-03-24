// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <consensus/versionbits.h>
#include <storage/chainstate.h>
#include <script/interpreter.h>
#include <sync/ibd.h>
#include <util/logging.h>

#include <cassert>

namespace Consensus {

// Static caches for deployment states
std::map<std::pair<int32_t, DeploymentPos>, DeploymentState> VersionBitsState::s_period_cache;
std::map<std::pair<uint256, DeploymentPos>, DeploymentState> VersionBitsState::s_cache;
uint64_t VersionBitsState::s_cache_hits = 0;
uint64_t VersionBitsState::s_cache_misses = 0;

int VersionBitsState::GetPeriodStart(
    const storage::CBlockIndex* pindexPrev,
    const Params& params)
{
    if (pindexPrev == nullptr) {
        return 0;
    }

    // Get the deployment period (typically 2016 blocks)
    // Use first deployment's period, or default to 2016
    int period = 2016;
    if (NumDeployments() > 0) {
        period = params.deployments[0].period;
        if (period <= 0) period = 2016;
    }

    // Find start of current period
    int height = pindexPrev->nHeight + 1;
    return height - (height % period);
}

DeploymentState VersionBitsState::GetState(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    DeploymentPos pos,
    const IChainState& chainState)
{
    int posInt = static_cast<int>(pos);
    if (posInt < 0 || posInt >= NumDeployments()) {
        return DeploymentState::FAILED;
    }

    const DeploymentParams& deployment = params.deployments[posInt];

    // Invalid deployment configuration
    if (deployment.bit < 0 || deployment.bit >= VERSIONBITS_NUM_BITS) {
        return DeploymentState::FAILED;
    }

    // Check for special always/never active
    if (deployment.nStartTime == BIP9::ALWAYS_ACTIVE) {
        return DeploymentState::ACTIVE;
    }
    if (deployment.nStartTime == BIP9::NEVER_ACTIVE) {
        return DeploymentState::FAILED;
    }

    // Genesis block case
    if (pindexPrev == nullptr) {
        return DeploymentState::DEFINED;
    }

    // Check tip cache first (O(1) lookup for recently queried blocks)
    uint256 blockHash = pindexPrev->GetBlockHash();
    auto tipCacheKey = std::make_pair(blockHash, pos);
    auto tipIt = s_cache.find(tipCacheKey);
    if (tipIt != s_cache.end()) {
        ++s_cache_hits;
        return tipIt->second;
    }

    int period = deployment.period > 0 ? deployment.period : 2016;
    int threshold = deployment.threshold > 0 ? deployment.threshold : (period * 90 / 100);
    int height = pindexPrev->nHeight + 1;

    // Find the current period start
    int currentPeriodStart = height - (height % period);

    // Check period boundary cache for O(1) lookup at period boundaries
    // Find the most recent cached period boundary state
    DeploymentState state = DeploymentState::DEFINED;
    int cachedPeriodStart = 0;

    for (int checkPeriod = currentPeriodStart; checkPeriod >= 0; checkPeriod -= period) {
        auto periodKey = std::make_pair(checkPeriod, pos);
        auto periodIt = s_period_cache.find(periodKey);
        if (periodIt != s_period_cache.end()) {
            state = periodIt->second;
            cachedPeriodStart = checkPeriod;
            ++s_cache_hits;
            break;
        }
        if (checkPeriod == 0) break;
    }

    // If no cached state found, start from DEFINED at period 0
    if (cachedPeriodStart == 0 && state == DeploymentState::DEFINED) {
        ++s_cache_misses;
    }

    // Compute forward from the cached state to current period
    // This is O(periods_since_cache) instead of O(all_periods)
    for (int checkHeight = cachedPeriodStart + period; checkHeight <= height; checkHeight += period) {
        // Ensure checkHeight doesn't exceed the current tip
        if (checkHeight > pindexPrev->nHeight + 1) break;

        // Get block at this period boundary
        const storage::CBlockIndex* pindexCheck = chainState.GetAncestor(pindexPrev, checkHeight > 0 ? checkHeight - 1 : 0);
        if (pindexCheck == nullptr) break;

        int64_t mtp = chainState.GetMedianTimePast(pindexCheck);

        switch (state) {
            case DeploymentState::DEFINED:
                if (deployment.Started(mtp, checkHeight)) {
                    state = DeploymentState::STARTED;
                }
                break;

            case DeploymentState::STARTED:
                if (deployment.TimedOut(mtp, checkHeight)) {
                    state = DeploymentState::FAILED;
                } else if (checkHeight >= period) {
                    // Count signals in previous period
                    int count = 0;
                    for (int i = checkHeight - period; i < checkHeight; i++) {
                        const storage::CBlockIndex* pBlock = chainState.GetAncestor(pindexPrev, i);
                        if (pBlock && VersionBitsSignal(pBlock->nVersion, deployment.bit)) {
                            count++;
                        }
                    }
                    if (count >= threshold) {
                        state = DeploymentState::LOCKED_IN;
                    }
                }
                break;

            case DeploymentState::LOCKED_IN:
                if (checkHeight >= deployment.min_activation_height) {
                    state = DeploymentState::ACTIVE;
                }
                break;

            case DeploymentState::ACTIVE:
            case DeploymentState::FAILED:
                // Terminal states - no further changes
                break;
        }

        // Cache state at this period boundary
        auto periodKey = std::make_pair(checkHeight, pos);
        s_period_cache[periodKey] = state;
    }

    // Cache in tip cache for this specific block
    s_cache[tipCacheKey] = state;

    return state;
}

DeploymentState VersionBitsState::ComputeStateAtPeriodBoundary(
    int32_t periodStartHeight,
    const Params& params,
    DeploymentPos pos,
    const IChainState& chainState,
    const storage::CBlockIndex* pindexPrev)
{
    // This is called to populate the period cache
    // Simply delegate to GetState which will compute and cache
    const storage::CBlockIndex* pindexAtBoundary = chainState.GetAncestor(pindexPrev, periodStartHeight > 0 ? periodStartHeight - 1 : 0);
    if (pindexAtBoundary == nullptr) {
        return DeploymentState::DEFINED;
    }
    return GetState(pindexAtBoundary, params, pos, chainState);
}

int VersionBitsState::CountSignals(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    DeploymentPos pos,
    const IChainState& chainState)
{
    int posInt = static_cast<int>(pos);
    if (posInt < 0 || posInt >= NumDeployments()) {
        return 0;
    }

    const DeploymentParams& deployment = params.deployments[posInt];
    if (deployment.bit < 0) {
        return 0;
    }

    if (pindexPrev == nullptr) {
        return 0;
    }

    int period = deployment.period > 0 ? deployment.period : 2016;
    int height = pindexPrev->nHeight + 1;
    int periodStart = height - (height % period);
    int elapsed = height - periodStart;

    int count = 0;
    const storage::CBlockIndex* pindex = pindexPrev;

    for (int i = 0; i < elapsed && pindex != nullptr; i++) {
        if (VersionBitsSignal(pindex->nVersion, deployment.bit)) {
            count++;
        }
        pindex = pindex->pprev;
    }

    return count;
}

VersionBitsState::Statistics VersionBitsState::GetStatistics(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    DeploymentPos pos,
    const IChainState& chainState)
{
    Statistics stats{};

    int posInt = static_cast<int>(pos);
    if (posInt < 0 || posInt >= NumDeployments()) {
        return stats;
    }

    const DeploymentParams& deployment = params.deployments[posInt];
    stats.period = deployment.period > 0 ? deployment.period : 2016;
    stats.threshold = deployment.threshold > 0 ? deployment.threshold : (stats.period * 90 / 100);

    if (pindexPrev == nullptr) {
        stats.elapsed = 0;
        stats.count = 0;
        stats.possible = true;
        return stats;
    }

    int height = pindexPrev->nHeight + 1;
    int periodStart = height - (height % stats.period);
    stats.elapsed = height - periodStart;
    stats.count = CountSignals(pindexPrev, params, pos, chainState);

    // Check if threshold can still be reached
    int remaining = stats.period - stats.elapsed;
    stats.possible = (stats.count + remaining >= stats.threshold);

    return stats;
}

void VersionBitsState::ClearCache()
{
    s_cache.clear();
    s_period_cache.clear();
    s_cache_hits = 0;
    s_cache_misses = 0;
}

void VersionBitsState::InvalidateCacheAboveHeight(int32_t height)
{
    // Clear tip cache entries (we don't have height info for these, so clear all)
    s_cache.clear();

    // Clear period cache entries above the given height
    for (auto it = s_period_cache.begin(); it != s_period_cache.end(); ) {
        if (it->first.first > height) {
            it = s_period_cache.erase(it);
        } else {
            ++it;
        }
    }
}

VersionBitsState::CacheStats VersionBitsState::GetCacheStats()
{
    CacheStats stats;
    stats.period_cache_size = s_period_cache.size();
    stats.tip_cache_size = s_cache.size();
    stats.cache_hits = s_cache_hits;
    stats.cache_misses = s_cache_misses;
    return stats;
}

// ============================================================================
// Script Flags
// ============================================================================

uint32_t GetScriptFlags(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    const IChainState* chainState)
{
    // Start with base flags (always enforced)
    uint32_t flags = SCRIPT_VERIFY_NONE;

    // These are always enforced on INTcoin
    flags |= SCRIPT_VERIFY_STRICTENC;
    flags |= SCRIPT_VERIFY_DILITHIUM;

    // Calculate height (used for height-based activations in future)
    [[maybe_unused]] int height = pindexPrev ? (pindexPrev->nHeight + 1) : 0;

    // Height-based activations (hardcoded consensus rules)
    // These don't use version bits - they activate at fixed heights

    // MINIMALDATA: Always enforced from genesis
    flags |= SCRIPT_VERIFY_MINIMALDATA;

    // NULLFAIL: Always enforced (require failed sig checks to have empty sig)
    flags |= SCRIPT_VERIFY_NULLFAIL;

    // CHECKLOCKTIMEVERIFY (BIP 65 equivalent): Active from genesis
    flags |= SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY;

    // CHECKSEQUENCEVERIFY (BIP 112 equivalent): Active from genesis
    flags |= SCRIPT_VERIFY_CHECKSEQUENCEVERIFY;

    // Version-bits activated features would be checked here
    // Example (commented out until deployments are defined):
    //
    // if (chainState != nullptr) {
    //     // Check TAPROOT deployment
    //     if (VersionBitsState::GetState(pindexPrev, params,
    //             DeploymentPos::DEPLOYMENT_TAPROOT, *chainState)
    //             == DeploymentState::ACTIVE) {
    //         flags |= SCRIPT_VERIFY_TAPROOT;
    //     }
    // }

    return flags;
}

// ============================================================================
// Block Version
// ============================================================================

int32_t ComputeBlockVersion(
    const storage::CBlockIndex* pindexPrev,
    const Params& params,
    const IChainState& chainState)
{
    // Start with version bits indicator
    int32_t version = VERSIONBITS_TOP_BITS;

    // Signal for all deployments that are in STARTED state
    for (int i = 0; i < NumDeployments(); i++) {
        DeploymentPos pos = static_cast<DeploymentPos>(i);
        DeploymentState state = VersionBitsState::GetState(pindexPrev, params, pos, chainState);

        if (state == DeploymentState::STARTED || state == DeploymentState::LOCKED_IN) {
            const DeploymentParams& deployment = params.deployments[i];
            if (deployment.bit >= 0 && deployment.bit < VERSIONBITS_NUM_BITS) {
                version |= (1 << deployment.bit);
            }
        }
    }

    return version;
}

// ============================================================================
// Version Bits Warnings
// ============================================================================

// Helper: Get bitmask of all known deployment bits
static int32_t GetKnownBitsMask(const Params& params) {
    int32_t knownBits = 0;
    for (int i = 0; i < NumDeployments(); ++i) {
        int bit = params.deployments[i].bit;
        if (bit >= 0 && bit < VERSIONBITS_NUM_BITS) {
            knownBits |= (1 << bit);
        }
    }
    return knownBits;
}

bool HasUnknownVersionBits(int32_t nVersion, const Params& params) {
    // Check if version has the BIP9 top bits set
    if ((nVersion & VERSIONBITS_TOP_MASK) != VERSIONBITS_TOP_BITS) {
        // Not a BIP9-style version - no version bits to check
        return false;
    }

    // Get signaling bits (bits 0-28)
    int32_t signalBits = nVersion & ~VERSIONBITS_TOP_MASK;

    // Get known deployment bits
    int32_t knownBits = GetKnownBitsMask(params);

    // Check if any signaling bits are not in known deployments
    int32_t unknownBits = signalBits & ~knownBits;

    return unknownBits != 0;
}

bool HasUnknownVersionBits(int32_t nVersion) {
    // Overload without params - check if version has BIP9 format
    // and any signaling bits (conservative: all bits are unknown)
    if ((nVersion & VERSIONBITS_TOP_MASK) != VERSIONBITS_TOP_BITS) {
        return false;
    }

    int32_t signalBits = nVersion & ~VERSIONBITS_TOP_MASK;
    return signalBits != 0;
}

int WarnUnknownVersionBits(int32_t nVersion, int height, const uint256& hash, const Params& params) {
    // Don't warn during IBD - we're catching up on historical blocks
    // and warnings would spam the log. We'll check properly once synced.
    if (blocksync::IsInitialBlockDownload()) {
        return 0;
    }

    // Check if version has the BIP9 top bits set
    if ((nVersion & VERSIONBITS_TOP_MASK) != VERSIONBITS_TOP_BITS) {
        return 0;
    }

    // Get signaling bits and known bits
    int32_t signalBits = nVersion & ~VERSIONBITS_TOP_MASK;
    int32_t knownBits = GetKnownBitsMask(params);
    int32_t unknownBits = signalBits & ~knownBits;

    if (unknownBits == 0) {
        return 0;
    }

    // Count unknown bits
    int unknownCount = 0;
    for (int i = 0; i < VERSIONBITS_NUM_BITS; ++i) {
        if (unknownBits & (1 << i)) {
            ++unknownCount;
        }
    }

    // Log warning
    logging::GetLogger().Warning(logging::Category::CONSENSUS, "versionbits.cpp:WarnUnknownVersionBits",
        "Block at height " + std::to_string(height) + " (" + hash.ToString().substr(0, 16) + "...) " +
        "signals unknown version bits: 0x" + std::to_string(unknownBits));

    return unknownCount;
}

int WarnUnknownVersionBits(int32_t nVersion, int height, const uint256& hash) {
    // Overload without params - can't determine which bits are unknown
    // Don't warn without proper context
    (void)nVersion;
    (void)height;
    (void)hash;
    return 0;
}

} // namespace Consensus
