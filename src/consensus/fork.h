// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#ifndef INTCOIN_CONSENSUS_FORK_H
#define INTCOIN_CONSENSUS_FORK_H

#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/uint256.h>
#include <net/params.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace consensus {

/**
 * Fork detection and protection result codes
 */
enum class ForkResult {
    OK,                     // No fork detected, continue normally
    SHALLOW_REORG,          // Small reorg within acceptable limits
    DEEP_REORG_DETECTED,    // Deep reorg detected, needs review
    DEEP_REORG_REJECTED,    // Deep reorg rejected by policy
    CHECKPOINT_VIOLATION,   // Block violates a checkpoint
    INVALID_CHAIN,          // Chain is invalid
    STALE_TIP,              // Our tip is stale (no new blocks for too long)
    COMPETING_CHAINS,       // Multiple competing chain tips detected
    ECLIPSE_SUSPECTED       // Possible eclipse attack detected
};

/**
 * Convert ForkResult to string
 */
inline const char* ForkResultToString(ForkResult result) {
    switch (result) {
        case ForkResult::OK: return "OK";
        case ForkResult::SHALLOW_REORG: return "SHALLOW_REORG";
        case ForkResult::DEEP_REORG_DETECTED: return "DEEP_REORG_DETECTED";
        case ForkResult::DEEP_REORG_REJECTED: return "DEEP_REORG_REJECTED";
        case ForkResult::CHECKPOINT_VIOLATION: return "CHECKPOINT_VIOLATION";
        case ForkResult::INVALID_CHAIN: return "INVALID_CHAIN";
        case ForkResult::STALE_TIP: return "STALE_TIP";
        case ForkResult::COMPETING_CHAINS: return "COMPETING_CHAINS";
        case ForkResult::ECLIPSE_SUSPECTED: return "ECLIPSE_SUSPECTED";
        default: return "UNKNOWN";
    }
}

/**
 * Checkpoint - known block hash at specific height
 */
struct Checkpoint {
    int32_t height{0};
    uint256 hash;
    std::string name;  // Optional description

    Checkpoint() = default;
    Checkpoint(int32_t h, const uint256& hsh, const std::string& n = "")
        : height(h), hash(hsh), name(n) {}
};

/**
 * Chain tip information
 */
struct ChainTip {
    uint256 hash;
    int32_t height{0};
    int64_t timestamp{0};
    uint256 chainwork;
    bool is_active{false};
    int32_t branch_length{0};  // Length from fork point
    std::string status;        // "active", "valid-fork", "valid-headers", "invalid"
};

/**
 * Fork event for logging/notification
 */
struct ForkEvent {
    ForkResult type;
    int32_t height{0};
    uint256 old_tip;
    uint256 new_tip;
    int32_t reorg_depth{0};
    int64_t timestamp{0};
    std::string details;
};

/**
 * Fork protection configuration
 */
struct ForkProtectionConfig {
    // Reorg limits
    int32_t max_reorg_depth{100};              // Maximum automatic reorg depth
    int32_t warning_reorg_depth{6};            // Warn on reorgs deeper than this
    bool allow_deep_reorg{false};              // Allow deep reorgs (with confirmation)

    // Checkpoint settings
    bool enforce_checkpoints{true};            // Reject blocks violating checkpoints
    bool add_automatic_checkpoints{true};      // Add checkpoints for confirmed blocks
    int32_t automatic_checkpoint_depth{2016};  // Blocks before tip to checkpoint

    // Stale tip detection
    int64_t stale_tip_age_seconds{3600};       // Consider tip stale after 1 hour
    bool alert_on_stale_tip{true};

    // Eclipse attack protection
    int32_t min_chain_tips{1};                 // Minimum competing tips expected
    int32_t eclipse_detection_window{50};      // Check last N blocks for diversity (50 = ~1.5 hours at 2-min blocks)
    double eclipse_diversity_threshold{0.3};   // Minimum diversity ratio (30% unique sources)
    int32_t eclipse_min_sample_size{10};       // Minimum blocks before making a decision
    bool alert_on_eclipse_suspected{true};

    // Finality
    int32_t finality_depth{100};               // Blocks considered final
    bool enforce_finality{false};              // Reject reorgs past finality

    // Callbacks
    std::function<void(const ForkEvent&)> on_fork_event;
    std::function<bool(const ForkEvent&)> on_deep_reorg_request;  // Returns true to allow

    /**
     * Callback to look up block hash at a specific height.
     * Required for automatic checkpoints to work.
     * Returns nullopt if height is invalid or block not found.
     */
    std::function<std::optional<uint256>(int32_t height)> get_block_hash_at_height;

    /**
     * Preset configuration: Conservative
     * - Low max reorg depth (50 blocks)
     * - Finality enforced
     * - Strict checkpoint enforcement
     * Suitable for high-value exchanges and services requiring maximum security.
     */
    static ForkProtectionConfig Conservative() {
        ForkProtectionConfig config;
        config.max_reorg_depth = 50;
        config.warning_reorg_depth = 3;
        config.allow_deep_reorg = false;
        config.enforce_checkpoints = true;
        config.add_automatic_checkpoints = true;
        config.automatic_checkpoint_depth = 1008;  // ~1.5 days at 2-min blocks
        config.finality_depth = 50;
        config.enforce_finality = true;
        config.stale_tip_age_seconds = 1800;  // 30 minutes
        config.eclipse_diversity_threshold = 0.4;  // 40% diversity required
        return config;
    }

    /**
     * Preset configuration: Standard
     * - Default production settings
     * - Balanced security and flexibility
     * Suitable for most production deployments.
     */
    static ForkProtectionConfig Standard() {
        ForkProtectionConfig config;
        // Uses all defaults
        return config;
    }

    /**
     * Preset configuration: Permissive
     * - High max reorg depth (500 blocks)
     * - No finality enforcement
     * - Deep reorgs allowed with confirmation
     * Suitable for development, testing, or research purposes.
     */
    static ForkProtectionConfig Permissive() {
        ForkProtectionConfig config;
        config.max_reorg_depth = 500;
        config.warning_reorg_depth = 50;
        config.allow_deep_reorg = true;
        config.enforce_checkpoints = true;  // Still enforce explicit checkpoints
        config.add_automatic_checkpoints = false;  // Don't auto-checkpoint
        config.finality_depth = 1000;
        config.enforce_finality = false;
        config.stale_tip_age_seconds = 7200;  // 2 hours
        config.eclipse_diversity_threshold = 0.2;  // 20% diversity
        return config;
    }

    /**
     * Preset configuration: Testnet
     * - Relaxed settings for testnet
     * - No finality enforcement
     * - Checkpoints disabled (testnet may reset)
     * Suitable for testnet and signet networks.
     */
    static ForkProtectionConfig Testnet() {
        ForkProtectionConfig config;
        config.max_reorg_depth = 200;
        config.warning_reorg_depth = 20;
        config.allow_deep_reorg = true;
        config.enforce_checkpoints = false;  // Testnet may have different chain
        config.add_automatic_checkpoints = false;
        config.finality_depth = 100;
        config.enforce_finality = false;
        config.stale_tip_age_seconds = 7200;  // 2 hours
        config.alert_on_stale_tip = false;
        config.alert_on_eclipse_suspected = false;
        return config;
    }
};

/**
 * Details about a reorganization
 */
struct ReorgDetails {
    uint256 from_tip;            // Original chain tip
    uint256 to_tip;              // New chain tip
    uint256 fork_point;          // Common ancestor
    int32_t from_height{0};      // Original chain height
    int32_t to_height{0};        // New chain height
    int32_t fork_height{0};      // Fork point height
    int32_t blocks_disconnected{0}; // Blocks removed from original chain
    int32_t blocks_connected{0};    // Blocks added on new chain
    int32_t depth{0};            // Reorg depth (blocks_disconnected)
    int64_t timestamp{0};        // When the reorg occurred
    ForkResult result;           // Result of the reorg validation
};

/**
 * Log callback type for detailed logging
 */
using ForkLogCallback = std::function<void(const std::string&)>;

/**
 * Fork Protection Manager
 *
 * Monitors the blockchain for forks and reorganizations, enforces
 * checkpoints, and protects against deep reorgs and eclipse attacks.
 *
 * Features:
 * - Checkpoint validation
 * - Reorg depth limits
 * - Stale tip detection
 * - Eclipse attack detection
 * - Fork event logging
 * - Finality enforcement
 */
class ForkProtection {
public:
    ForkProtection();
    ~ForkProtection();

    // Non-copyable
    ForkProtection(const ForkProtection&) = delete;
    ForkProtection& operator=(const ForkProtection&) = delete;

    /**
     * Initialize with configuration
     */
    void Initialize(const ForkProtectionConfig& config);

    /**
     * Add a checkpoint
     */
    void AddCheckpoint(const Checkpoint& checkpoint);

    /**
     * Add multiple checkpoints (e.g., from chainparams)
     */
    void AddCheckpoints(const std::vector<Checkpoint>& checkpoints);

    /**
     * Remove a checkpoint
     */
    void RemoveCheckpoint(int32_t height);

    /**
     * Get checkpoint at height (if exists)
     */
    std::optional<Checkpoint> GetCheckpoint(int32_t height) const;

    /**
     * Get all checkpoints
     */
    std::vector<Checkpoint> GetCheckpoints() const;

    /**
     * Get the highest checkpoint
     */
    std::optional<Checkpoint> GetHighestCheckpoint() const;

    /**
     * Find checkpoints within a height range (inclusive)
     * Uses binary search for O(log n) performance
     * @param start_height Start of range (inclusive)
     * @param end_height End of range (inclusive)
     * @return Vector of checkpoints in the range, sorted by height
     */
    std::vector<Checkpoint> FindCheckpointsInRange(int32_t start_height, int32_t end_height) const;

    /**
     * Check if a block violates any checkpoint
     * @param hash Block hash
     * @param height Block height
     * @return true if block is valid (doesn't violate checkpoints)
     */
    bool CheckAgainstCheckpoints(const uint256& hash, int32_t height) const;

    /**
     * Validate a potential chain reorganization
     * @param current_tip Current chain tip
     * @param current_height Current height
     * @param new_tip Proposed new tip
     * @param new_height New chain height
     * @param fork_height Height where chains diverge
     * @return Result indicating if reorg should proceed
     */
    ForkResult ValidateReorg(const uint256& current_tip, int32_t current_height,
                              const uint256& new_tip, int32_t new_height,
                              int32_t fork_height);

    /**
     * Notify of a completed reorg
     */
    void NotifyReorg(const uint256& old_tip, int32_t old_height,
                     const uint256& new_tip, int32_t new_height,
                     int32_t fork_height);

    /**
     * Update current chain tip
     */
    void UpdateTip(const uint256& hash, int32_t height, int64_t timestamp);

    /**
     * Check for stale tip
     * @return STALE_TIP if tip is stale, OK otherwise
     */
    ForkResult CheckStaleTip() const;

    /**
     * Register a competing chain tip
     */
    void RegisterChainTip(const ChainTip& tip);

    /**
     * Get all known chain tips
     */
    std::vector<ChainTip> GetChainTips() const;

    /**
     * Prune old/invalid chain tips
     */
    void PruneChainTips();

    /**
     * Check for eclipse attack indicators
     * @return ECLIPSE_SUSPECTED if attack suspected, OK otherwise
     */
    ForkResult CheckEclipseAttack() const;

    /**
     * Record block source diversity (for eclipse detection)
     * @param peer_id ID of peer that sent the block
     */
    void RecordBlockSource(int64_t peer_id);

    /**
     * Get recent fork events
     */
    std::vector<ForkEvent> GetRecentEvents(size_t count = 10) const;

    /**
     * Get fork statistics
     */
    struct ForkStats {
        uint64_t total_reorgs{0};
        uint64_t shallow_reorgs{0};
        uint64_t deep_reorgs{0};
        uint64_t rejected_reorgs{0};
        uint64_t checkpoint_violations{0};
        int32_t max_reorg_seen{0};
        int32_t current_height{0};
        int64_t last_block_time{0};
    };
    ForkStats GetStats() const;

    /**
     * Check if block is final (won't be reorged)
     */
    bool IsBlockFinal(int32_t height) const;

    /**
     * Get finality depth
     */
    int32_t GetFinalityDepth() const { return m_config.finality_depth; }

    /**
     * Check if a specific block at given height is finalized
     * A block is finalized when it's deeper than finality_depth from current tip
     * @param height Block height to check
     * @return true if the block is finalized
     */
    bool IsBlockFinalized(int32_t height) const;

    /**
     * Set whether finality is enforced
     * When enforced, reorgs past finalized blocks are rejected
     * @param enforce true to enforce finality
     */
    void SetEnforceFinality(bool enforce);

    /**
     * Check if finality is enforced
     */
    bool IsFinalityEnforced() const;

    /**
     * Request user confirmation for deep reorg
     * Used when allow_deep_reorg is true but still want to confirm
     */
    bool RequestDeepReorgConfirmation(const ForkEvent& event);

    /**
     * Force accept a deep reorg (admin override)
     */
    void ForceAcceptReorg(const uint256& new_tip);

    /**
     * Lock chain at current tip (prevent all reorgs)
     */
    void LockChain();

    /**
     * Unlock chain (allow reorgs again)
     */
    void UnlockChain();

    /**
     * Check if chain is locked
     */
    bool IsChainLocked() const { return m_chain_locked.load(); }

    /**
     * Set a custom log callback for detailed logging
     * @param callback Function to receive log messages
     */
    void SetLogCallback(ForkLogCallback callback);

    /**
     * Get details about a potential reorganization
     * @param from_tip Current chain tip
     * @param from_height Current height
     * @param to_tip Proposed new tip
     * @param to_height Proposed new height
     * @param fork_height Height where chains diverge
     * @return ReorgDetails structure with full analysis
     */
    ReorgDetails GetReorgDetails(const uint256& from_tip, int32_t from_height,
                                  const uint256& to_tip, int32_t to_height,
                                  int32_t fork_height) const;

    /**
     * Get detailed reorg analysis with fork point hash lookup.
     *
     * @param from_tip Original chain tip hash
     * @param from_height Original chain height
     * @param to_tip New chain tip hash
     * @param to_height New chain height
     * @param fork_height Height of fork point (common ancestor)
     * @param hash_at_height Callback to look up block hash at height
     * @return ReorgDetails structure with fork_point hash filled in
     */
    ReorgDetails GetReorgDetails(const uint256& from_tip, int32_t from_height,
                                  const uint256& to_tip, int32_t to_height,
                                  int32_t fork_height,
                                  std::function<uint256(int32_t)> hash_at_height) const;

    /**
     * Get recent reorganization history
     * @param count Maximum number of entries to return
     * @return Vector of recent reorg details, most recent first
     */
    std::vector<ReorgDetails> GetRecentReorgs(size_t count = 10) const;

    /**
     * Load checkpoints for a specific network type
     * Clears existing checkpoints and loads appropriate ones
     * @param chain_type Network type (MAINNET, TESTNET, SIGNET, REGTEST)
     */
    void LoadCheckpointsForNetwork(net::ChainType chain_type);

    /**
     * Get the current network type
     */
    std::optional<net::ChainType> GetNetworkType() const;

    // =========================================================================
    // Precious Block Support
    // =========================================================================

    /**
     * Mark a block as precious (tie-breaker for equal-work chains).
     * When two chains have equal work, the precious block's chain is preferred.
     * @param hash Block hash to mark as precious
     */
    void SetPreciousBlock(const uint256& hash);

    /**
     * Get the current precious block hash.
     * @return Precious block hash, or null hash if none set
     */
    uint256 GetPreciousBlock() const;

    /**
     * Clear the precious block designation.
     */
    void ClearPreciousBlock();

    /**
     * Check if a block is the precious block.
     * @param hash Block hash to check
     * @return true if this is the precious block
     */
    bool IsPreciousBlock(const uint256& hash) const;

    /**
     * Compare two chain tips, considering precious block preference.
     * Returns positive if tip1 preferred, negative if tip2 preferred, 0 if equal.
     * @param tip1 First chain tip
     * @param work1 Chain work of first tip
     * @param tip2 Second chain tip
     * @param work2 Chain work of second tip
     * @return Comparison result
     */
    int CompareTips(const uint256& tip1, const CAmount& work1,
                    const uint256& tip2, const CAmount& work2) const;

private:
    // Record a fork event
    void RecordEvent(const ForkEvent& event);

    // Maybe add automatic checkpoint
    void MaybeAddAutomaticCheckpoint(int32_t height, const uint256& hash);

    // Configuration
    ForkProtectionConfig m_config;

    // Checkpoints (sorted by height)
    mutable std::mutex m_checkpoint_mutex;
    std::map<int32_t, Checkpoint> m_checkpoints;

    // Current chain state
    mutable std::mutex m_state_mutex;
    uint256 m_current_tip;
    int32_t m_current_height{0};
    int64_t m_last_block_time{0};

    // Chain tips tracking
    mutable std::mutex m_tips_mutex;
    std::vector<ChainTip> m_chain_tips;

    // Block source diversity (for eclipse detection)
    mutable std::mutex m_sources_mutex;
    std::vector<int64_t> m_recent_block_sources;

    // Fork events
    mutable std::mutex m_events_mutex;
    std::vector<ForkEvent> m_events;
    static constexpr size_t MAX_EVENTS = 1000;

    // Statistics
    mutable std::mutex m_stats_mutex;
    ForkStats m_stats;

    // Chain lock
    std::atomic<bool> m_chain_locked{false};

    // Forced reorg allowlist
    std::set<uint256> m_allowed_reorgs;

    // Custom log callback
    ForkLogCallback m_log_callback;
    mutable std::mutex m_log_mutex;

    // Reorg history
    mutable std::mutex m_reorg_history_mutex;
    std::vector<ReorgDetails> m_reorg_history;
    static constexpr size_t MAX_REORG_HISTORY = 100;

    // Network type for checkpoint loading
    std::optional<net::ChainType> m_network_type;

    // Precious block (tie-breaker for equal-work chains)
    mutable std::mutex m_precious_mutex;
    uint256 m_precious_block;

    // Helper to log with callback
    void Log(const std::string& message) const;
};

/**
 * Assumed-valid blocks configuration
 *
 * Blocks at or before this hash are assumed to have valid scripts.
 * This speeds up initial sync by skipping script verification for
 * historical blocks that are deeply buried in the chain.
 */
struct AssumedValidConfig {
    uint256 block_hash;
    int32_t height{0};
    bool enabled{true};

    // Minimum chainwork to consider valid
    uint256 minimum_chainwork;
};

/**
 * Check if block should skip script verification
 */
bool ShouldAssumeValid(const uint256& block_hash, int32_t height,
                       const AssumedValidConfig& config);

/**
 * Get default checkpoints for mainnet
 */
std::vector<Checkpoint> GetMainnetCheckpoints();

/**
 * Get default checkpoints for testnet
 */
std::vector<Checkpoint> GetTestnetCheckpoints();

/**
 * Get default checkpoints for signet
 */
std::vector<Checkpoint> GetSignetCheckpoints();

/**
 * Get default checkpoints for regtest (typically empty)
 */
std::vector<Checkpoint> GetRegtestCheckpoints();

/**
 * Get checkpoints for a specific network type
 */
std::vector<Checkpoint> GetCheckpointsForNetwork(net::ChainType chain_type);

/**
 * Initialize the global ForkProtection instance
 * Must be called before GetForkProtection()
 * Thread-safe, but should only be called once at startup
 * @param config Configuration to use
 */
void InitializeForkProtection(const ForkProtectionConfig& config);

/**
 * Initialize the global ForkProtection for a specific network
 * Convenience function that loads appropriate checkpoints
 * @param chain_type Network type
 * @param config Optional custom configuration (defaults to Standard for mainnet, Testnet for others)
 */
void InitializeForkProtectionForNetwork(net::ChainType chain_type,
                                         std::optional<ForkProtectionConfig> config = std::nullopt);

/**
 * Get the global ForkProtection instance
 * Must call InitializeForkProtection() first
 * Thread-safe
 * @return Reference to the global ForkProtection instance
 */
ForkProtection& GetForkProtection();

/**
 * Check if global ForkProtection is initialized
 */
bool IsForkProtectionInitialized();

/**
 * Shutdown and cleanup the global ForkProtection instance
 */
void ShutdownForkProtection();

} // namespace consensus

#endif // INTCOIN_CONSENSUS_FORK_H
