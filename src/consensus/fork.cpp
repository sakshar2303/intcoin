// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <consensus/fork.h>
#include <util/logging.h>

#include <algorithm>
#include <chrono>

// Fork protection logging - uses the proper logging system
#define LogForkInfo(fmt, ...) \
    logging::GetLogger().Info(logging::Category::FORK, __FILE__, \
        logging::FormatLogMessage(fmt, ##__VA_ARGS__))
#define LogForkWarn(fmt, ...) \
    logging::GetLogger().Warning(logging::Category::FORK, __FILE__, \
        logging::FormatLogMessage(fmt, ##__VA_ARGS__))
#define LogForkError(fmt, ...) \
    logging::GetLogger().Error(logging::Category::FORK, __FILE__, \
        logging::FormatLogMessage(fmt, ##__VA_ARGS__))

namespace consensus {

namespace {

int64_t GetCurrentTimestamp() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
}

} // anonymous namespace

ForkProtection::ForkProtection() = default;

ForkProtection::~ForkProtection() = default;

void ForkProtection::Initialize(const ForkProtectionConfig& config) {
    m_config = config;

    // Initialize stats
    std::lock_guard<std::mutex> lock(m_stats_mutex);
    m_stats = ForkStats{};
}

void ForkProtection::AddCheckpoint(const Checkpoint& checkpoint) {
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
    m_checkpoints[checkpoint.height] = checkpoint;

    LogForkInfo("ForkProtection: Added checkpoint at height %d: %s\n",
              checkpoint.height, checkpoint.hash.GetHex().c_str());
}

void ForkProtection::AddCheckpoints(const std::vector<Checkpoint>& checkpoints) {
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
    for (const auto& cp : checkpoints) {
        m_checkpoints[cp.height] = cp;
    }

    LogForkInfo("ForkProtection: Added %zu checkpoints\n", checkpoints.size());
}

void ForkProtection::RemoveCheckpoint(int32_t height) {
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
    m_checkpoints.erase(height);
}

std::optional<Checkpoint> ForkProtection::GetCheckpoint(int32_t height) const {
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
    auto it = m_checkpoints.find(height);
    if (it != m_checkpoints.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<Checkpoint> ForkProtection::GetCheckpoints() const {
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
    std::vector<Checkpoint> result;
    result.reserve(m_checkpoints.size());
    for (const auto& [height, cp] : m_checkpoints) {
        result.push_back(cp);
    }
    return result;
}

std::optional<Checkpoint> ForkProtection::GetHighestCheckpoint() const {
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
    if (m_checkpoints.empty()) {
        return std::nullopt;
    }
    return m_checkpoints.rbegin()->second;
}

bool ForkProtection::CheckAgainstCheckpoints(const uint256& hash, int32_t height) const {
    if (!m_config.enforce_checkpoints) {
        return true;
    }

    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);

    // Check if there's a checkpoint at this exact height
    auto it = m_checkpoints.find(height);
    if (it != m_checkpoints.end()) {
        if (it->second.hash != hash) {
            LogForkInfo("ForkProtection: Block %s at height %d violates checkpoint (expected %s)\n",
                      hash.GetHex().c_str(), height, it->second.hash.GetHex().c_str());
            return false;
        }
    }

    // Check if this block would reorg past a checkpoint
    // Find the highest checkpoint at or below this height
    auto upper = m_checkpoints.upper_bound(height);
    if (upper != m_checkpoints.begin()) {
        --upper;
        // There's a checkpoint at or below this height
        // The block is valid from checkpoint perspective
    }

    return true;
}

ForkResult ForkProtection::ValidateReorg(const uint256& current_tip, int32_t current_height,
                                          const uint256& new_tip, int32_t new_height,
                                          int32_t fork_height) {
    // HIGH PRIORITY: Validate fork_height bounds before any arithmetic
    // fork_height should be <= current_height (can't fork from the future)
    // fork_height should be >= 0 (negative heights are invalid)
    if (fork_height < 0) {
        LogForkError("ForkProtection: Invalid fork_height %d (negative)\n", fork_height);
        return ForkResult::INVALID_CHAIN;
    }
    if (fork_height > current_height) {
        LogForkError("ForkProtection: Invalid fork_height %d > current_height %d\n",
                    fork_height, current_height);
        return ForkResult::INVALID_CHAIN;
    }
    if (current_height < 0) {
        LogForkError("ForkProtection: Invalid current_height %d (negative)\n", current_height);
        return ForkResult::INVALID_CHAIN;
    }
    if (new_height < 0) {
        LogForkError("ForkProtection: Invalid new_height %d (negative)\n", new_height);
        return ForkResult::INVALID_CHAIN;
    }

    // Chain is locked - reject all reorgs
    if (m_chain_locked.load()) {
        LogForkInfo("ForkProtection: Chain is locked, rejecting reorg to %s\n",
                  new_tip.GetHex().c_str());
        return ForkResult::DEEP_REORG_REJECTED;
    }

    // HIGH PRIORITY: Safe subtraction - we've validated fork_height <= current_height above
    int32_t reorg_depth = current_height - fork_height;

    // Check checkpoints
    {
        std::lock_guard<std::mutex> lock(m_checkpoint_mutex);
        for (const auto& [cp_height, cp] : m_checkpoints) {
            if (cp_height > fork_height && cp_height <= current_height) {
                // Reorg would orphan a checkpointed block
                LogForkInfo("ForkProtection: Reorg to %s would orphan checkpoint at height %d\n",
                          new_tip.GetHex().c_str(), cp_height);

                // Update stats
                {
                    std::lock_guard<std::mutex> slock(m_stats_mutex);
                    m_stats.checkpoint_violations++;
                }

                ForkEvent event;
                event.type = ForkResult::CHECKPOINT_VIOLATION;
                event.height = fork_height;
                event.old_tip = current_tip;
                event.new_tip = new_tip;
                event.reorg_depth = reorg_depth;
                event.timestamp = GetCurrentTimestamp();
                event.details = "Would orphan checkpoint at height " + std::to_string(cp_height);
                RecordEvent(event);

                return ForkResult::CHECKPOINT_VIOLATION;
            }
        }
    }

    // Check finality
    if (m_config.enforce_finality && reorg_depth > m_config.finality_depth) {
        LogForkInfo("ForkProtection: Reorg depth %d exceeds finality depth %d\n",
                  reorg_depth, m_config.finality_depth);

        ForkEvent event;
        event.type = ForkResult::DEEP_REORG_REJECTED;
        event.height = fork_height;
        event.old_tip = current_tip;
        event.new_tip = new_tip;
        event.reorg_depth = reorg_depth;
        event.timestamp = GetCurrentTimestamp();
        event.details = "Exceeds finality depth";
        RecordEvent(event);

        {
            std::lock_guard<std::mutex> slock(m_stats_mutex);
            m_stats.rejected_reorgs++;
        }

        return ForkResult::DEEP_REORG_REJECTED;
    }

    // Check if this is a pre-approved reorg
    if (m_allowed_reorgs.count(new_tip)) {
        LogForkInfo("ForkProtection: Reorg to %s is pre-approved\n", new_tip.GetHex().c_str());
        m_allowed_reorgs.erase(new_tip);
        return ForkResult::OK;
    }

    // Deep reorg detection
    if (reorg_depth > m_config.max_reorg_depth) {
        LogForkInfo("ForkProtection: Deep reorg detected (depth %d, max %d)\n",
                  reorg_depth, m_config.max_reorg_depth);

        ForkEvent event;
        event.type = ForkResult::DEEP_REORG_DETECTED;
        event.height = fork_height;
        event.old_tip = current_tip;
        event.new_tip = new_tip;
        event.reorg_depth = reorg_depth;
        event.timestamp = GetCurrentTimestamp();
        event.details = "Reorg depth " + std::to_string(reorg_depth) +
                        " exceeds limit " + std::to_string(m_config.max_reorg_depth);
        RecordEvent(event);

        {
            std::lock_guard<std::mutex> slock(m_stats_mutex);
            m_stats.deep_reorgs++;
            if (reorg_depth > m_stats.max_reorg_seen) {
                m_stats.max_reorg_seen = reorg_depth;
            }
        }

        // Check if we should allow with confirmation
        if (m_config.allow_deep_reorg) {
            if (m_config.on_deep_reorg_request) {
                // User confirmation callback is configured
                if (m_config.on_deep_reorg_request(event)) {
                    LogForkInfo("ForkProtection: Deep reorg to %s approved by user\n",
                              new_tip.GetHex().c_str());
                    return ForkResult::OK;
                }
                // User rejected the reorg
                LogForkInfo("ForkProtection: Deep reorg to %s rejected by user\n",
                          new_tip.GetHex().c_str());
            } else {
                // No callback configured - log warning about missing handler
                // This is a configuration issue that should be fixed
                LogForkInfo("ForkProtection: WARNING - Deep reorg detected but no "
                          "confirmation callback configured. Set on_deep_reorg_request "
                          "callback to handle reorg depth %d. Rejecting reorg by default.\n",
                          reorg_depth);
            }
        }

        return ForkResult::DEEP_REORG_REJECTED;
    }

    // Warning for medium depth reorgs
    if (reorg_depth > m_config.warning_reorg_depth) {
        LogForkInfo("ForkProtection: Warning - reorg depth %d (warning threshold %d)\n",
                  reorg_depth, m_config.warning_reorg_depth);

        ForkEvent event;
        event.type = ForkResult::SHALLOW_REORG;
        event.height = fork_height;
        event.old_tip = current_tip;
        event.new_tip = new_tip;
        event.reorg_depth = reorg_depth;
        event.timestamp = GetCurrentTimestamp();
        event.details = "Medium depth reorg";
        RecordEvent(event);

        if (m_config.on_fork_event) {
            m_config.on_fork_event(event);
        }
    }

    // Shallow reorg - OK
    {
        std::lock_guard<std::mutex> slock(m_stats_mutex);
        m_stats.shallow_reorgs++;
        m_stats.total_reorgs++;
        if (reorg_depth > m_stats.max_reorg_seen) {
            m_stats.max_reorg_seen = reorg_depth;
        }
    }

    return reorg_depth > m_config.warning_reorg_depth
        ? ForkResult::SHALLOW_REORG
        : ForkResult::OK;
}

void ForkProtection::NotifyReorg(const uint256& old_tip, int32_t old_height,
                                  const uint256& new_tip, int32_t new_height,
                                  int32_t fork_height) {
    int32_t reorg_depth = old_height - fork_height;

    LogForkInfo("ForkProtection: Reorg completed - depth %d, old tip %s, new tip %s\n",
              reorg_depth, old_tip.GetHex().c_str(), new_tip.GetHex().c_str());

    ForkEvent event;
    event.type = reorg_depth > m_config.warning_reorg_depth
                 ? ForkResult::SHALLOW_REORG
                 : ForkResult::OK;
    event.height = fork_height;
    event.old_tip = old_tip;
    event.new_tip = new_tip;
    event.reorg_depth = reorg_depth;
    event.timestamp = GetCurrentTimestamp();
    event.details = "Reorg completed";
    RecordEvent(event);

    if (m_config.on_fork_event) {
        m_config.on_fork_event(event);
    }

    // Update current tip
    UpdateTip(new_tip, new_height, GetCurrentTimestamp());
}

void ForkProtection::UpdateTip(const uint256& hash, int32_t height, int64_t timestamp) {
    std::lock_guard<std::mutex> lock(m_state_mutex);
    m_current_tip = hash;
    m_current_height = height;
    m_last_block_time = timestamp;

    // Update stats
    {
        std::lock_guard<std::mutex> slock(m_stats_mutex);
        m_stats.current_height = height;
        m_stats.last_block_time = timestamp;
    }

    // Maybe add automatic checkpoint
    if (m_config.add_automatic_checkpoints) {
        MaybeAddAutomaticCheckpoint(height, hash);
    }
}

ForkResult ForkProtection::CheckStaleTip() const {
    if (!m_config.alert_on_stale_tip) {
        return ForkResult::OK;
    }

    std::lock_guard<std::mutex> lock(m_state_mutex);

    int64_t now = GetCurrentTimestamp();
    int64_t age = now - m_last_block_time;

    if (age > m_config.stale_tip_age_seconds) {
        LogForkInfo("ForkProtection: Stale tip detected - no new blocks for %lld seconds\n", (long long)age);
        return ForkResult::STALE_TIP;
    }

    return ForkResult::OK;
}

void ForkProtection::RegisterChainTip(const ChainTip& tip) {
    std::lock_guard<std::mutex> lock(m_tips_mutex);

    // Check if we already have this tip
    for (auto& existing : m_chain_tips) {
        if (existing.hash == tip.hash) {
            existing = tip;
            return;
        }
    }

    m_chain_tips.push_back(tip);

    // Check for competing chains
    if (m_chain_tips.size() > 1) {
        int valid_fork_count = 0;
        for (const auto& t : m_chain_tips) {
            if (t.status == "valid-fork") valid_fork_count++;
        }

        if (valid_fork_count > 0) {
            LogForkInfo("ForkProtection: %d competing chain tips detected\n", valid_fork_count);

            ForkEvent event;
            event.type = ForkResult::COMPETING_CHAINS;
            event.timestamp = GetCurrentTimestamp();
            event.details = std::to_string(valid_fork_count) + " valid competing chains";
            RecordEvent(event);

            if (m_config.on_fork_event) {
                m_config.on_fork_event(event);
            }
        }
    }
}

std::vector<ChainTip> ForkProtection::GetChainTips() const {
    std::lock_guard<std::mutex> lock(m_tips_mutex);
    return m_chain_tips;
}

void ForkProtection::PruneChainTips() {
    std::lock_guard<std::mutex> lock(m_tips_mutex);

    // Remove tips that are too far behind or invalid
    int32_t current_height;
    {
        std::lock_guard<std::mutex> slock(m_state_mutex);
        current_height = m_current_height;
    }

    m_chain_tips.erase(
        std::remove_if(m_chain_tips.begin(), m_chain_tips.end(),
                       [current_height](const ChainTip& tip) {
                           // Remove invalid tips
                           if (tip.status == "invalid") return true;
                           // Remove very old tips (more than 1000 blocks behind)
                           if (current_height - tip.height > 1000) return true;
                           return false;
                       }),
        m_chain_tips.end());
}

ForkResult ForkProtection::CheckEclipseAttack() const {
    if (!m_config.alert_on_eclipse_suspected) {
        return ForkResult::OK;
    }

    std::lock_guard<std::mutex> lock(m_sources_mutex);

    // Need minimum sample size before making a determination
    size_t sample_size = m_recent_block_sources.size();
    if (sample_size < static_cast<size_t>(m_config.eclipse_min_sample_size)) {
        // Not enough data yet - can't make a reliable determination
        return ForkResult::OK;
    }

    // Count unique sources
    std::set<int64_t> unique_sources(m_recent_block_sources.begin(),
                                      m_recent_block_sources.end());

    // If all recent blocks came from the same peer, suspect eclipse
    if (unique_sources.size() <= 1) {
        LogForkInfo("ForkProtection: Possible eclipse attack - all %zu recent blocks from same source\n",
                  sample_size);
        return ForkResult::ECLIPSE_SUSPECTED;
    }

    // Check diversity against configurable threshold
    double diversity = static_cast<double>(unique_sources.size()) /
                       static_cast<double>(sample_size);

    if (diversity < m_config.eclipse_diversity_threshold) {
        LogForkInfo("ForkProtection: Low block source diversity (%.1f%%) below threshold (%.1f%%) - "
                  "%zu unique sources in %zu blocks\n",
                  diversity * 100,
                  m_config.eclipse_diversity_threshold * 100,
                  unique_sources.size(),
                  sample_size);
        return ForkResult::ECLIPSE_SUSPECTED;
    }

    return ForkResult::OK;
}

void ForkProtection::RecordBlockSource(int64_t peer_id) {
    std::lock_guard<std::mutex> lock(m_sources_mutex);

    m_recent_block_sources.push_back(peer_id);

    // Keep only recent entries
    while (m_recent_block_sources.size() >
           static_cast<size_t>(m_config.eclipse_detection_window)) {
        m_recent_block_sources.erase(m_recent_block_sources.begin());
    }
}

std::vector<ForkEvent> ForkProtection::GetRecentEvents(size_t count) const {
    std::lock_guard<std::mutex> lock(m_events_mutex);

    if (count >= m_events.size()) {
        return m_events;
    }

    return std::vector<ForkEvent>(m_events.end() - count, m_events.end());
}

ForkProtection::ForkStats ForkProtection::GetStats() const {
    std::lock_guard<std::mutex> lock(m_stats_mutex);
    return m_stats;
}

bool ForkProtection::IsBlockFinal(int32_t height) const {
    std::lock_guard<std::mutex> lock(m_state_mutex);
    return (m_current_height - height) >= m_config.finality_depth;
}

bool ForkProtection::RequestDeepReorgConfirmation(const ForkEvent& event) {
    if (m_config.on_deep_reorg_request) {
        return m_config.on_deep_reorg_request(event);
    }
    return false;
}

void ForkProtection::ForceAcceptReorg(const uint256& new_tip) {
    LogForkInfo("ForkProtection: Force accepting reorg to %s\n", new_tip.GetHex().c_str());
    m_allowed_reorgs.insert(new_tip);
}

void ForkProtection::LockChain() {
    m_chain_locked.store(true);
    LogForkInfo("ForkProtection: Chain locked - no reorgs will be accepted\n");
}

void ForkProtection::UnlockChain() {
    m_chain_locked.store(false);
    LogForkInfo("ForkProtection: Chain unlocked - reorgs allowed\n");
}

void ForkProtection::RecordEvent(const ForkEvent& event) {
    std::lock_guard<std::mutex> lock(m_events_mutex);

    m_events.push_back(event);

    // Trim to max size
    while (m_events.size() > MAX_EVENTS) {
        m_events.erase(m_events.begin());
    }
}

void ForkProtection::MaybeAddAutomaticCheckpoint(int32_t height, const uint256& /* hash */) {
    if (height <= m_config.automatic_checkpoint_depth) {
        return;
    }

    // Verify callback is set
    if (!m_config.get_block_hash_at_height) {
        // Cannot add automatic checkpoints without hash lookup capability
        return;
    }

    int32_t checkpoint_height = height - m_config.automatic_checkpoint_depth;

    // Don't add if we already have a checkpoint near this height
    std::lock_guard<std::mutex> lock(m_checkpoint_mutex);

    auto it = m_checkpoints.lower_bound(checkpoint_height - 100);
    if (it != m_checkpoints.end() && it->first <= checkpoint_height + 100) {
        // Already have a checkpoint nearby
        return;
    }

    // Look up the block hash at checkpoint height
    auto checkpoint_hash = m_config.get_block_hash_at_height(checkpoint_height);
    if (!checkpoint_hash) {
        // Block not found at checkpoint height (shouldn't happen for valid height)
        LogForkInfo("ForkProtection: Cannot add automatic checkpoint at height %d - hash lookup failed\n",
                  checkpoint_height);
        return;
    }

    // Add the automatic checkpoint
    Checkpoint cp(checkpoint_height, *checkpoint_hash, "auto");
    m_checkpoints[checkpoint_height] = cp;

    LogForkInfo("ForkProtection: Added automatic checkpoint at height %d: %s\n",
              checkpoint_height, checkpoint_hash->GetHex().c_str());
}

// Helper functions

bool ShouldAssumeValid(const uint256& block_hash, int32_t height,
                       const AssumedValidConfig& config) {
    if (!config.enabled) {
        return false;
    }

    // Height must be at or before the assumed-valid height
    if (height > config.height) {
        return false;
    }

    // For the exact assumed-valid block, verify the hash matches
    // This prevents an attacker from claiming any block at that height is valid
    if (height == config.height) {
        if (block_hash != config.block_hash) {
            // Block at assumed-valid height has wrong hash - don't assume valid
            return false;
        }
    }

    // For blocks BEFORE the assumed-valid block, we trust the chain
    // because the assumed-valid block implicitly validates its ancestors.
    // The assumed-valid hash was verified by developers/community.
    return true;
}

std::vector<Checkpoint> GetMainnetCheckpoints() {
    std::vector<Checkpoint> checkpoints;

    // Genesis block
    uint256 genesis_hash;
    genesis_hash.SetHex("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    checkpoints.emplace_back(0, genesis_hash, "Genesis");

    // Add more checkpoints as chain matures

    return checkpoints;
}

std::vector<Checkpoint> GetTestnetCheckpoints() {
    std::vector<Checkpoint> checkpoints;

    // Testnet genesis (would be different hash)
    // checkpoints.emplace_back(0, testnet_genesis_hash, "Testnet Genesis");

    return checkpoints;
}

} // namespace consensus
