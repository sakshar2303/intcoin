// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_DOS_PROTECTION_H
#define INTCOIN_CONSENSUS_DOS_PROTECTION_H

#include <primitives/uint256.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace consensus {

/**
 * Denial-of-Service protection for consensus-critical operations.
 *
 * This module provides rate limiting, resource tracking, and
 * protection against common DoS attack vectors:
 *
 * - CPU exhaustion (expensive validation)
 * - Memory exhaustion (large allocations)
 * - Bandwidth exhaustion (large messages)
 * - Connection exhaustion (peer flooding)
 */

// ============================================================================
// Resource Limits
// ============================================================================

/**
 * Consensus resource limits.
 *
 * These limits prevent resource exhaustion from malicious inputs.
 */
struct ResourceLimits {
    // Block/Transaction size limits
    static constexpr size_t MAX_BLOCK_SIZE = 32 * 1024 * 1024;         // 32MB
    static constexpr size_t MAX_TRANSACTION_SIZE = 4 * 1024 * 1024;    // 4MB
    // IIP-53: Minimum transaction size to prevent merkle-tx confusion attacks
    // (adapted from BIP 53 for INTcoin)
    // Merkle inner nodes are 64 bytes (2 × SHA3-256 hashes = 2 × 32 bytes)
    // Transactions <= 64 bytes could be confused with merkle nodes
    static constexpr size_t MIN_TX_SIZE = 65;
    static constexpr size_t MAX_SCRIPT_SIZE = 10000;
    static constexpr size_t MAX_SCRIPT_ELEMENT_SIZE = 5120;            // 5KB

    // Signature limits (Dilithium5 is large)
    static constexpr size_t MAX_SIGNATURE_SIZE = 8192;                 // ~8KB
    static constexpr size_t MAX_PUBKEY_SIZE = 4096;                    // ~4KB
    static constexpr size_t MAX_SIGOPS_PER_BLOCK = 20000;
    static constexpr size_t MAX_SIGOPS_PER_TX = 4000;

    // P2P message limits
    static constexpr size_t MAX_PROTOCOL_MESSAGE_SIZE = 32 * 1024 * 1024;
    static constexpr size_t MAX_HEADERS_RESULTS = 2000;
    static constexpr size_t MAX_INV_SIZE = 50000;
    static constexpr size_t MAX_ADDR_TO_SEND = 1000;

    // Memory pool limits
    static constexpr size_t MAX_MEMPOOL_SIZE = 300 * 1024 * 1024;      // 300MB
    static constexpr size_t MAX_ORPHAN_TX_SIZE = 400000;
    static constexpr size_t MAX_ORPHAN_TX_COUNT = 100;

    // Validation limits
    static constexpr uint32_t MAX_VALIDATION_TIME_MS = 30000;          // 30 seconds
    static constexpr uint32_t MAX_SIGCHECK_TIME_MS = 5000;             // 5 seconds per signature
};

// ============================================================================
// DoS Score Tracking
// ============================================================================

/**
 * DoS score categories for peer behavior tracking.
 */
enum class DoSCategory {
    INVALID_BLOCK,           // Sent invalid block
    INVALID_TRANSACTION,     // Sent invalid transaction
    INVALID_HEADER,          // Sent invalid header
    INVALID_SIGNATURE,       // Sent transaction with invalid signature
    OVERSIZED_MESSAGE,       // Sent oversized P2P message
    RATE_LIMIT_EXCEEDED,     // Exceeded rate limits
    MALFORMED_MESSAGE,       // Sent malformed P2P message
    RESOURCE_EXHAUSTION,     // Caused resource exhaustion
    CHECKPOINT_VIOLATION,    // Violated checkpoint
    PROTOCOL_VIOLATION       // General protocol violation
};

/**
 * Convert DoS category to string.
 */
const char* DoSCategoryToString(DoSCategory category);

/**
 * Get default DoS score for a category.
 */
int GetDefaultDoSScore(DoSCategory category);

/**
 * Peer DoS state tracking.
 */
struct PeerDoSState {
    int score{0};                    // Accumulated DoS score (ban at 100)
    int misbehavior_count{0};        // Number of misbehavior events
    uint64_t last_misbehavior{0};    // Timestamp of last misbehavior
    bool banned{false};              // Whether peer is banned
    uint64_t ban_time{0};            // When ban was applied
    std::string ban_reason;          // Why peer was banned

    /**
     * Add to DoS score.
     * @return true if peer should be banned
     */
    bool AddScore(int amount, const std::string& reason);

    /**
     * Decay score over time.
     */
    void DecayScore(uint64_t now);

    /**
     * Check if peer should be banned.
     */
    bool ShouldBan() const { return score >= 100 || banned; }
};

// ============================================================================
// Rate Limiting
// ============================================================================

/**
 * Token bucket rate limiter.
 *
 * Allows bursts up to bucket size, then enforces steady rate.
 */
class RateLimiter {
public:
    /**
     * Create rate limiter.
     *
     * @param rate_per_second Sustained rate limit
     * @param burst_size Maximum burst size
     */
    RateLimiter(double rate_per_second, size_t burst_size);

    /**
     * Try to consume tokens.
     *
     * @param count Number of tokens to consume
     * @return true if tokens available
     */
    bool TryConsume(size_t count = 1);

    /**
     * Get current token count.
     */
    size_t GetTokens() const;

    /**
     * Reset to full capacity.
     */
    void Reset();

private:
    void Refill();

    double m_rate;
    size_t m_capacity;
    double m_tokens;
    std::chrono::steady_clock::time_point m_last_refill;
    mutable std::mutex m_mutex;
};

// ============================================================================
// Validation Cost Tracking
// ============================================================================

/**
 * Track validation costs for DoS protection.
 */
class ValidationCostTracker {
public:
    /**
     * Start tracking validation of an item.
     *
     * @param item_hash Hash of item being validated
     * @param item_size Size of item
     * @return true if validation should proceed
     */
    bool StartValidation(const uint256& item_hash, size_t item_size);

    /**
     * Complete validation of an item.
     *
     * @param item_hash Hash of item
     * @param success Whether validation succeeded
     * @param sigops Number of signature operations
     */
    void CompleteValidation(const uint256& item_hash, bool success, uint32_t sigops);

    /**
     * Cancel validation (e.g., on timeout).
     *
     * @param item_hash Hash of item
     */
    void CancelValidation(const uint256& item_hash);

    /**
     * Check if an item is currently being validated.
     */
    bool IsValidating(const uint256& item_hash) const;

    /**
     * Get current validation load.
     */
    struct Load {
        size_t items_in_progress;
        size_t total_size_in_progress;
        uint64_t total_validated;
        uint64_t total_failed;
    };

    Load GetLoad() const;

    /**
     * Set maximum concurrent validations.
     */
    void SetMaxConcurrent(size_t max) { m_max_concurrent = max; }

private:
    struct ValidationEntry {
        uint256 hash;
        size_t size;
        std::chrono::steady_clock::time_point start_time;
    };

    mutable std::mutex m_mutex;
    std::map<uint256, ValidationEntry> m_in_progress;
    size_t m_max_concurrent{100};
    size_t m_max_total_size{100 * 1024 * 1024};  // 100MB

    std::atomic<uint64_t> m_total_validated{0};
    std::atomic<uint64_t> m_total_failed{0};
};

// ============================================================================
// DoS Protection Manager
// ============================================================================

/**
 * Central DoS protection manager.
 */
class DoSProtection {
public:
    DoSProtection();

    /**
     * Record misbehavior from a peer.
     *
     * @param peer_id Peer identifier
     * @param category Type of misbehavior
     * @param details Additional details
     * @return true if peer should be banned
     */
    bool RecordMisbehavior(int64_t peer_id, DoSCategory category,
                           const std::string& details = "");

    /**
     * Check if a peer is banned.
     *
     * @param peer_id Peer identifier
     */
    bool IsBanned(int64_t peer_id) const;

    /**
     * Get peer DoS state.
     */
    std::optional<PeerDoSState> GetPeerState(int64_t peer_id) const;

    /**
     * Clear all peer states.
     */
    void Clear();

    /**
     * Decay all peer scores.
     */
    void DecayScores();

    /**
     * Get rate limiter for a specific operation.
     */
    RateLimiter& GetRateLimiter(const std::string& operation);

    /**
     * Get validation cost tracker.
     */
    ValidationCostTracker& GetValidationTracker() { return m_validation_tracker; }

    /**
     * Statistics snapshot.
     */
    struct Stats {
        size_t tracked_peers;
        size_t banned_peers;
        uint64_t total_misbehaviors;
        uint64_t total_bans;
    };

    Stats GetStats() const;

private:
    mutable std::mutex m_mutex;
    std::map<int64_t, PeerDoSState> m_peer_states;
    std::map<std::string, std::unique_ptr<RateLimiter>> m_rate_limiters;
    ValidationCostTracker m_validation_tracker;

    std::atomic<uint64_t> m_total_misbehaviors{0};
    std::atomic<uint64_t> m_total_bans{0};
};

/**
 * Global DoS protection instance.
 */
DoSProtection& GetDoSProtection();

// ============================================================================
// Validation Guards
// ============================================================================

/**
 * RAII guard for validation tracking.
 *
 * Automatically starts validation on construction and completes on destruction.
 */
class ValidationGuard {
public:
    ValidationGuard(const uint256& hash, size_t size);
    ~ValidationGuard();

    ValidationGuard(const ValidationGuard&) = delete;
    ValidationGuard& operator=(const ValidationGuard&) = delete;

    /**
     * Mark validation as successful.
     *
     * @param sigops Number of sigops consumed
     */
    void SetSuccess(uint32_t sigops = 0);

    /**
     * Check if validation started successfully.
     */
    bool IsValid() const { return m_valid; }

private:
    uint256 m_hash;
    bool m_valid;
    bool m_completed;
    uint32_t m_sigops;
};

} // namespace consensus

#endif // INTCOIN_CONSENSUS_DOS_PROTECTION_H
