// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_HEADERSPRESYNC_H
#define INTCOIN_SYNC_HEADERSPRESYNC_H

#include <primitives/block.h>
#include <primitives/uint256.h>

#include <mutex>
#include <unordered_map>
#include <vector>

namespace blocksync {

/**
 * Maximum headers to store during presync phase.
 *
 * SECURITY: Limits memory usage when receiving headers from untrusted peers.
 * At ~80 bytes per PresyncHeader, 10,000 headers = ~800 KB.
 * Reduced from 100K to limit DoS potential - presync should reach work
 * threshold before this limit on legitimate chains.
 */
constexpr size_t MAX_PRESYNC_HEADERS = 10000;

/**
 * Result of processing a header during presync.
 */
enum class PresyncResult {
    CONTINUE_PRESYNC,    // Header accepted, continue collecting
    PRESYNC_COMPLETE,    // Work threshold met, ready for full sync
    INVALID_HEADER,      // Header failed validation
    INSUFFICIENT_WORK,   // Chain doesn't meet minimum work requirement
    MEMORY_LIMIT,        // Would exceed MAX_PRESYNC_HEADERS
};

/**
 * Convert PresyncResult to string.
 */
const char* PresyncResultToString(PresyncResult result);

/**
 * Minimal header data stored during presync.
 *
 * During presync, we only store essential data to track the chain
 * without full header storage. This prevents memory exhaustion from
 * low-work header chains sent by malicious peers.
 *
 * Full header reconstruction is not possible from this data - once
 * presync completes, headers must be re-downloaded for full validation.
 */
struct PresyncHeader {
    uint256 hash;           // Block hash
    uint256 prevHash;       // Previous block hash
    uint32_t nBits;         // Compact difficulty target

    PresyncHeader() = default;
    PresyncHeader(const CBlockHeader& header);

    bool operator==(const PresyncHeader& other) const {
        return hash == other.hash;
    }
};

/**
 * Headers presync anti-DoS protection.
 *
 * Problem: A malicious peer can send millions of low-difficulty headers
 * to exhaust node memory during initial sync.
 *
 * Solution: Before accepting full headers for storage, require the peer
 * to demonstrate sufficient cumulative proof-of-work. During this "presync"
 * phase, we only store minimal header data (hash, prevhash, bits).
 *
 * Once the presync chain accumulates enough work (MIN_PRESYNC_WORK),
 * we transition to full header storage mode. The presync headers are
 * then discarded and re-requested for full validation.
 *
 * This is similar to Bitcoin Core's "headers presync" introduced in
 * version 24.0 to mitigate header spam attacks.
 *
 * Thread Safety: All public methods are thread-safe.
 *
 * Usage:
 *   HeadersPresync presync;
 *   presync.Initialize(minWork, genesisHash);
 *
 *   for (const auto& header : receivedHeaders) {
 *       PresyncResult result = presync.ProcessHeader(header);
 *       if (result == PresyncResult::PRESYNC_COMPLETE) {
 *           // Switch to full header sync
 *           break;
 *       }
 *       if (result == PresyncResult::INVALID_HEADER) {
 *           // Disconnect peer
 *           break;
 *       }
 *   }
 */
class HeadersPresync {
public:
    HeadersPresync();
    ~HeadersPresync();

    // Non-copyable
    HeadersPresync(const HeadersPresync&) = delete;
    HeadersPresync& operator=(const HeadersPresync&) = delete;

    /**
     * Initialize presync with required work threshold.
     *
     * @param minWork       Minimum cumulative work required to complete presync
     * @param genesisHash   Genesis block hash (first valid prevHash)
     */
    void Initialize(const uint256& minWork, const uint256& genesisHash);

    /**
     * Process a header during presync.
     *
     * Validates the header connects to the presync chain, calculates work,
     * and returns the appropriate result.
     *
     * @param header    The header to process
     * @return PresyncResult indicating next action
     */
    PresyncResult ProcessHeader(const CBlockHeader& header);

    /**
     * Process multiple headers.
     *
     * Processes headers in order, stopping at the first failure or completion.
     *
     * @param headers   Headers to process
     * @param accepted  Output: number of headers accepted
     * @return Result of processing (from last header or first failure)
     */
    PresyncResult ProcessHeaders(const std::vector<CBlockHeader>& headers, size_t& accepted);

    /**
     * Get the minimum work required to complete presync.
     */
    const uint256& GetRequiredWork() const;

    /**
     * Get current cumulative work in presync chain.
     */
    const uint256& GetCurrentWork() const;

    /**
     * Check if presync is complete (sufficient work accumulated).
     */
    bool IsPresyncComplete() const;

    /**
     * Get presync progress as 0.0 to 1.0.
     *
     * Based on current work vs required work.
     * Note: This is approximate since work values can be very large.
     */
    double GetPresyncProgress() const;

    /**
     * Get number of headers in presync chain.
     */
    size_t GetHeaderCount() const;

    /**
     * Get the tip of the presync chain.
     */
    uint256 GetTipHash() const;

    /**
     * Get height of presync chain.
     */
    int GetHeight() const;

    /**
     * Clear presync state and reset.
     *
     * Call this when switching peers or restarting presync.
     */
    void Clear();

    /**
     * Check if presync has been initialized.
     */
    bool IsInitialized() const;

    /**
     * Get presync statistics.
     */
    struct Stats {
        bool initialized{false};
        bool complete{false};
        size_t headerCount{0};
        int height{0};
        double progress{0.0};
        uint256 tipHash;
        uint256 currentWork;
        uint256 requiredWork;
    };

    Stats GetStats() const;

private:
    /**
     * Calculate proof-of-work from nBits.
     *
     * Work = 2^256 / (target + 1), approximated.
     */
    uint256 CalculateWork(uint32_t nBits) const;

    /**
     * Add two uint256 values with carry.
     */
    void AddWork(uint256& result, const uint256& a, const uint256& b) const;

    /**
     * Validate basic header properties.
     */
    bool ValidateHeader(const CBlockHeader& header) const;

    mutable std::mutex m_mutex;

    // State
    bool m_initialized{false};
    bool m_complete{false};

    // Work tracking
    uint256 m_minWork;           // Required work to complete presync
    uint256 m_currentWork;       // Accumulated work so far

    // Chain tracking
    uint256 m_genesisHash;       // Genesis hash (valid prevHash for height 0)
    uint256 m_tipHash;           // Current presync chain tip
    int m_height{0};             // Current height

    // Header storage (minimal data only)
    std::unordered_map<uint256, PresyncHeader, std::hash<uint256>> m_headers;
};

} // namespace blocksync

#endif // INTCOIN_SYNC_HEADERSPRESYNC_H
