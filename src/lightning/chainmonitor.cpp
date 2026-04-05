// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/chainmonitor.h>
#include <script/script.h>
#include <script/interpreter.h>
#include <script/sign.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <memory>

namespace lightning {

// ============================================================================
// Utility Functions
// ============================================================================

CAmount GetDustLimit(const std::vector<uint8_t>& script) {
    // Dilithium5 signatures are large, so dust limit is higher
    // Standard P2PKH equivalent: 546 INT
    // With Dilithium5: ~5000 INT (accounts for larger signature)
    size_t script_size = script.size();
    if (script_size > 100) {
        return 10000;  // Large scripts need higher dust threshold
    }
    return 5000;
}

// Overload for CScript
CAmount GetDustLimit(const CScript& script) {
    return GetDustLimit(std::vector<uint8_t>(script.begin(), script.end()));
}

size_t EstimateHtlcTimeoutVsize() {
    // HTLC timeout with Dilithium5 signatures
    // Input: 40 (outpoint) + 4 (sequence) + scriptSig (signature + script)
    // Dilithium5 signature: 4627 bytes
    // Estimate: ~5000 bytes
    return 5000;
}

size_t EstimateHtlcSuccessVsize() {
    // HTLC success similar to timeout but with preimage
    // Additional 32 bytes for preimage
    return 5032;
}

bool IsEconomicallySpendable(CAmount amount, CAmount fee_rate) {
    // Check if spending this output makes economic sense
    size_t estimated_size = 5000;  // Conservative estimate for Dilithium5
    CAmount fee = fee_rate * estimated_size;
    return amount > fee * 2;  // At least 2x the fee
}

const char* GetDeadlineTypeName(DeadlineType type) {
    switch (type) {
        case DeadlineType::HTLC_TIMEOUT: return "HTLC_TIMEOUT";
        case DeadlineType::HTLC_SUCCESS: return "HTLC_SUCCESS";
        case DeadlineType::COMMITMENT_BROADCAST: return "COMMITMENT_BROADCAST";
        case DeadlineType::PENALTY_CLAIM: return "PENALTY_CLAIM";
        case DeadlineType::ANCHOR_SPEND: return "ANCHOR_SPEND";
        case DeadlineType::DELAYED_OUTPUT: return "DELAYED_OUTPUT";
        case DeadlineType::REVOKED_OUTPUT: return "REVOKED_OUTPUT";
    }
    return "UNKNOWN";
}

const char* GetUrgencyName(DeadlineUrgency urgency) {
    switch (urgency) {
        case DeadlineUrgency::LOW: return "LOW";
        case DeadlineUrgency::MEDIUM: return "MEDIUM";
        case DeadlineUrgency::HIGH: return "HIGH";
        case DeadlineUrgency::CRITICAL: return "CRITICAL";
    }
    return "UNKNOWN";
}

// Helper to convert CMutableTransaction to CTransaction
static CTransaction MakeTransaction(const CMutableTransaction& mtx) {
    return CTransaction(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime);
}

// ============================================================================
// HTLC Timeout Builder
// ============================================================================

std::optional<CTransaction> HtlcTimeoutBuilder::Build(
    const COutPoint& htlc_output,
    const wallet::CKey& local_key,
    const wallet::CPubKey& revocation_pubkey,
    uint32_t cltv_expiry,
    uint16_t to_self_delay,
    CAmount amount,
    CAmount fee,
    [[maybe_unused]] const CScript& destination) {

    if (amount <= fee) {
        return std::nullopt;
    }

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = cltv_expiry;

    // Input: the HTLC output
    CTxIn input;
    input.prevout = htlc_output;
    input.nSequence = 0xFFFFFFFE;  // Enable locktime
    tx.vin.push_back(input);

    // Output: to delayed output script (CSV locked)
    // OP_IF
    //   <revocation_pubkey>
    // OP_ELSE
    //   <to_self_delay> OP_CSV OP_DROP
    //   <local_delayed_pubkey>
    // OP_ENDIF
    // OP_CHECKSIG_DILITHIUM
    CScript delayed_script;
    delayed_script << OP_IF;
    delayed_script << revocation_pubkey.GetVch();
    delayed_script << OP_ELSE;
    delayed_script << static_cast<int64_t>(to_self_delay);
    delayed_script << OP_CHECKSEQUENCEVERIFY << OP_DROP;
    delayed_script << local_key.GetPubKey().GetVch();
    delayed_script << OP_ENDIF;
    delayed_script << OP_CHECKSIG_DILITHIUM;

    CTxOut output;
    output.nValue = amount - fee;
    output.scriptPubKey = delayed_script;
    tx.vout.push_back(output);

    // Sign the input
    // For HTLC timeout, we need the timeout path of the HTLC script
    std::vector<uint8_t> sig;
    uint256 sighash = SignatureHash(CScript(), MakeTransaction(tx), 0, SIGHASH_ALL, amount);
    if (!local_key.Sign(sighash, sig)) {
        return std::nullopt;
    }

    // Build scriptSig with timeout path (INTcoin uses scriptSig, not witness)
    CScript scriptSig;
    scriptSig << sig;
    scriptSig << std::vector<uint8_t>{};  // Empty preimage (timeout path)
    scriptSig << std::vector<uint8_t>{0}; // Timeout path selector
    tx.vin[0].scriptSig = scriptSig;

    return MakeTransaction(tx);
}

std::optional<CTransaction> HtlcTimeoutBuilder::BuildSecondStage(
    const COutPoint& delayed_output,
    const wallet::CKey& delayed_key,
    uint16_t csv_delay,
    CAmount amount,
    CAmount fee,
    const CScript& destination) {

    if (amount <= fee) {
        return std::nullopt;
    }

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = 0;

    // Input with CSV sequence
    CTxIn input;
    input.prevout = delayed_output;
    input.nSequence = csv_delay;
    tx.vin.push_back(input);

    // Output to destination
    CTxOut output;
    output.nValue = amount - fee;
    output.scriptPubKey = destination;
    tx.vout.push_back(output);

    // Sign
    std::vector<uint8_t> sig;
    uint256 sighash = SignatureHash(CScript(), MakeTransaction(tx), 0, SIGHASH_ALL, amount);
    if (!delayed_key.Sign(sighash, sig)) {
        return std::nullopt;
    }

    CScript scriptSig;
    scriptSig << sig;
    scriptSig << std::vector<uint8_t>{0};  // Non-revocation path
    tx.vin[0].scriptSig = scriptSig;

    return MakeTransaction(tx);
}

// ============================================================================
// HTLC Success Builder
// ============================================================================

std::optional<CTransaction> HtlcSuccessBuilder::Build(
    const COutPoint& htlc_output,
    const wallet::CKey& local_key,
    const wallet::CPubKey& revocation_pubkey,
    const uint256& preimage,
    uint16_t to_self_delay,
    CAmount amount,
    CAmount fee,
    [[maybe_unused]] const CScript& destination) {

    if (amount <= fee) {
        return std::nullopt;
    }

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = 0;

    // Input
    CTxIn input;
    input.prevout = htlc_output;
    input.nSequence = 0xFFFFFFFF;
    tx.vin.push_back(input);

    // Output to delayed script
    CScript delayed_script;
    delayed_script << OP_IF;
    delayed_script << revocation_pubkey.GetVch();
    delayed_script << OP_ELSE;
    delayed_script << static_cast<int64_t>(to_self_delay);
    delayed_script << OP_CHECKSEQUENCEVERIFY << OP_DROP;
    delayed_script << local_key.GetPubKey().GetVch();
    delayed_script << OP_ENDIF;
    delayed_script << OP_CHECKSIG_DILITHIUM;

    CTxOut output;
    output.nValue = amount - fee;
    output.scriptPubKey = delayed_script;
    tx.vout.push_back(output);

    // Sign
    std::vector<uint8_t> sig;
    uint256 sighash = SignatureHash(CScript(), MakeTransaction(tx), 0, SIGHASH_ALL, amount);
    if (!local_key.Sign(sighash, sig)) {
        return std::nullopt;
    }

    // scriptSig with preimage (success path)
    CScript scriptSig;
    scriptSig << sig;
    scriptSig << std::vector<uint8_t>(preimage.begin(), preimage.end());
    scriptSig << std::vector<uint8_t>{1};  // Success path selector
    tx.vin[0].scriptSig = scriptSig;

    return MakeTransaction(tx);
}

// ============================================================================
// Anchor CPFP Builder
// ============================================================================

std::optional<CTransaction> AnchorCpfpBuilder::Build(
    const COutPoint& anchor_output,
    const wallet::CKey& anchor_key,
    [[maybe_unused]] const uint256& parent_txid,
    CAmount parent_fee,
    CAmount target_package_fee,
    const CScript& change_script) {

    // Anchor outputs are typically 330 INT
    constexpr CAmount ANCHOR_VALUE = 330;

    // Calculate required child fee
    CAmount child_fee = target_package_fee - parent_fee;

    if (child_fee <= 0) {
        return std::nullopt;  // No bump needed
    }

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = 0;

    // Input: anchor output
    CTxIn input;
    input.prevout = anchor_output;
    input.nSequence = 0xFFFFFFFF;
    tx.vin.push_back(input);

    // Output: change (anchor value minus fee)
    // If fee exceeds anchor value, this is a pure fee transaction
    if (ANCHOR_VALUE > child_fee) {
        CTxOut output;
        output.nValue = ANCHOR_VALUE - child_fee;
        output.scriptPubKey = change_script;
        tx.vout.push_back(output);
    }
    // Else: no output, entire anchor goes to fee

    // Sign
    std::vector<uint8_t> sig;
    uint256 sighash = SignatureHash(CScript(), MakeTransaction(tx), 0, SIGHASH_ALL, ANCHOR_VALUE);
    if (!anchor_key.Sign(sighash, sig)) {
        return std::nullopt;
    }

    CScript scriptSig;
    scriptSig << sig;
    tx.vin[0].scriptSig = scriptSig;

    return MakeTransaction(tx);
}

CAmount AnchorCpfpBuilder::CalculateChildFee(
    size_t parent_size,
    CAmount parent_fee,
    size_t child_size,
    CAmount target_feerate) {

    // Package fee = (parent_size + child_size) * target_feerate
    CAmount package_fee = (parent_size + child_size) * target_feerate;
    CAmount child_fee = package_fee - parent_fee;

    // Ensure child fee is at least the minimum relay fee
    CAmount min_child_fee = child_size;  // 1 INT/byte minimum
    return std::max(child_fee, min_child_fee);
}

// ============================================================================
// Penalty Builder
// ============================================================================

std::optional<CTransaction> PenaltyBuilder::Build(
    const CTransaction& revoked_tx,
    const wallet::CKey& revocation_key,
    [[maybe_unused]] const wallet::CPubKey& local_delayed_key,
    CAmount fee,
    const CScript& destination) {

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = 0;

    CAmount total_value = 0;

    // Find and add all spendable outputs from revoked tx
    for (size_t i = 0; i < revoked_tx.vout.size(); ++i) {
        const CTxOut& out = revoked_tx.vout[i];

        // Skip dust outputs
        if (out.nValue < GetDustLimit(out.scriptPubKey)) {
            continue;
        }

        CTxIn input;
        input.prevout = COutPoint(revoked_tx.GetHash(), i);
        input.nSequence = 0xFFFFFFFF;
        tx.vin.push_back(input);

        total_value += out.nValue;
    }

    if (tx.vin.empty() || total_value <= fee) {
        return std::nullopt;
    }

    // Single output to destination
    CTxOut output;
    output.nValue = total_value - fee;
    output.scriptPubKey = destination;
    tx.vout.push_back(output);

    // Sign all inputs with revocation key
    for (size_t i = 0; i < tx.vin.size(); ++i) {
        std::vector<uint8_t> sig;
        CAmount input_amount = revoked_tx.vout[tx.vin[i].prevout.n].nValue;
        uint256 sighash = SignatureHash(CScript(), MakeTransaction(tx), i, SIGHASH_ALL, input_amount);

        if (!revocation_key.Sign(sighash, sig)) {
            return std::nullopt;
        }

        CScript scriptSig;
        scriptSig << sig;
        scriptSig << std::vector<uint8_t>{1};  // Revocation path
        tx.vin[i].scriptSig = scriptSig;
    }

    return MakeTransaction(tx);
}

std::optional<CTransaction> PenaltyBuilder::BuildHtlcPenalty(
    const COutPoint& htlc_output,
    const wallet::CKey& revocation_key,
    CAmount amount,
    CAmount fee,
    const CScript& destination) {

    if (amount <= fee) {
        return std::nullopt;
    }

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = 0;

    CTxIn input;
    input.prevout = htlc_output;
    input.nSequence = 0xFFFFFFFF;
    tx.vin.push_back(input);

    CTxOut output;
    output.nValue = amount - fee;
    output.scriptPubKey = destination;
    tx.vout.push_back(output);

    // Sign with revocation key
    std::vector<uint8_t> sig;
    uint256 sighash = SignatureHash(CScript(), MakeTransaction(tx), 0, SIGHASH_ALL, amount);
    if (!revocation_key.Sign(sighash, sig)) {
        return std::nullopt;
    }

    CScript scriptSig;
    scriptSig << sig;
    scriptSig << std::vector<uint8_t>{1};  // Revocation path
    tx.vin[0].scriptSig = scriptSig;

    return MakeTransaction(tx);
}

// ============================================================================
// Chain Monitor
// ============================================================================

ChainMonitor::ChainMonitor() {
    m_fee_estimator = std::make_shared<SimpleFeeEstimator>();
}

ChainMonitor::~ChainMonitor() {
    Stop();
}

void ChainMonitor::Start() {
    if (m_running) return;
    m_running = true;
    m_stop_deadline_thread = false;

    m_deadline_thread = std::thread(&ChainMonitor::DeadlineLoop, this);
}

void ChainMonitor::Stop() {
    if (!m_running) return;
    m_running = false;
    m_stop_deadline_thread = true;

    if (m_deadline_thread.joinable()) {
        m_deadline_thread.join();
    }
}

void ChainMonitor::Subscribe(ChainEventCallback callback) {
    std::lock_guard<std::mutex> lock(m_callbacks_mutex);
    m_callbacks.push_back(std::move(callback));
}

void ChainMonitor::EmitEvent(const ChainEvent& event) {
    std::lock_guard<std::mutex> lock(m_callbacks_mutex);
    for (const auto& cb : m_callbacks) {
        cb(event);
    }
}

void ChainMonitor::WatchFundingOutput(
    const ChannelId& channel_id,
    const COutPoint& funding_outpoint,
    const CScript& funding_script,
    CAmount amount) {

    MonitoredOutput output;
    output.outpoint = funding_outpoint;
    output.channel_id = channel_id;
    output.script = funding_script;
    output.amount = amount;
    output.type = MonitoredOutput::Type::FUNDING;

    std::lock_guard<std::mutex> lock(m_outputs_mutex);
    m_channel_outputs[channel_id].push_back(output);
}

void ChainMonitor::WatchCommitmentOutputs(
    const ChannelId& channel_id,
    [[maybe_unused]] const CTransaction& commitment_tx,
    const std::vector<MonitoredOutput>& outputs) {

    std::lock_guard<std::mutex> lock(m_outputs_mutex);
    auto& channel_list = m_channel_outputs[channel_id];

    for (const auto& output : outputs) {
        channel_list.push_back(output);
    }
}

void ChainMonitor::UnwatchChannel(const ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_outputs_mutex);
    m_channel_outputs.erase(channel_id);

    // Also remove deadlines for this channel
    std::lock_guard<std::mutex> dlock(m_deadlines_mutex);
    m_deadlines.erase(
        std::remove_if(m_deadlines.begin(), m_deadlines.end(),
            [&](const ChainDeadline& d) { return d.channel_id == channel_id; }),
        m_deadlines.end());
}

std::vector<MonitoredOutput> ChainMonitor::GetChannelOutputs(const ChannelId& channel_id) const {
    std::lock_guard<std::mutex> lock(m_outputs_mutex);
    auto it = m_channel_outputs.find(channel_id);
    if (it != m_channel_outputs.end()) {
        return it->second;
    }
    return {};
}

void ChainMonitor::AddDeadline(const ChainDeadline& deadline) {
    std::lock_guard<std::mutex> lock(m_deadlines_mutex);

    // Check for duplicate
    for (const auto& d : m_deadlines) {
        if (d.txid == deadline.txid && d.vout == deadline.vout) {
            return;  // Already tracking
        }
    }

    m_deadlines.push_back(deadline);
}

void ChainMonitor::RemoveDeadline(const ChannelId& channel_id, const uint256& txid, uint32_t vout) {
    std::lock_guard<std::mutex> lock(m_deadlines_mutex);
    m_deadlines.erase(
        std::remove_if(m_deadlines.begin(), m_deadlines.end(),
            [&](const ChainDeadline& d) {
                return d.channel_id == channel_id && d.txid == txid && d.vout == vout;
            }),
        m_deadlines.end());
}

std::vector<ChainDeadline> ChainMonitor::GetPendingDeadlines() const {
    std::lock_guard<std::mutex> lock(m_deadlines_mutex);
    std::vector<ChainDeadline> pending;
    for (const auto& d : m_deadlines) {
        if (!d.resolved) {
            pending.push_back(d);
        }
    }
    return pending;
}

std::vector<ChainDeadline> ChainMonitor::GetDeadlinesByUrgency(
    DeadlineUrgency min_urgency,
    uint32_t current_height) const {

    std::lock_guard<std::mutex> lock(m_deadlines_mutex);
    std::vector<ChainDeadline> urgent;

    for (const auto& d : m_deadlines) {
        if (!d.resolved && d.GetUrgency(current_height) >= min_urgency) {
            urgent.push_back(d);
        }
    }

    // Sort by deadline (earliest first)
    std::sort(urgent.begin(), urgent.end(),
        [](const ChainDeadline& a, const ChainDeadline& b) {
            return a.deadline_height < b.deadline_height;
        });

    return urgent;
}

std::optional<ChainDeadline> ChainMonitor::GetMostUrgentDeadline(uint32_t current_height) const {
    std::lock_guard<std::mutex> lock(m_deadlines_mutex);

    const ChainDeadline* most_urgent = nullptr;
    int32_t min_blocks = std::numeric_limits<int32_t>::max();

    for (const auto& d : m_deadlines) {
        if (!d.resolved) {
            int32_t blocks = d.GetBlocksRemaining(current_height);
            if (blocks < min_blocks) {
                min_blocks = blocks;
                most_urgent = &d;
            }
        }
    }

    if (most_urgent) {
        return *most_urgent;
    }
    return std::nullopt;
}

void ChainMonitor::ProcessBlock(const CBlock& block, uint32_t height) {
    m_current_height = height;
    m_current_block_hash = block.GetHash();

    std::lock_guard<std::mutex> lock(m_outputs_mutex);

    // Check each transaction in the block
    for (const auto& tx : block.vtx) {
        // Check for spent outputs
        auto spent = FindSpentOutputs(*tx);
        for (auto* output : spent) {
            output->spent = true;
            output->spending_txid = tx->GetHash();
            output->spent_height = height;

            // Emit appropriate event
            ChainEvent event;
            event.txid = tx->GetHash();
            event.block_height = height;
            event.confirmations = 1;
            event.channel_id = output->channel_id;

            if (output->type == MonitoredOutput::Type::FUNDING) {
                event.type = ChainEventType::FUNDING_SPENT;
            } else {
                event.type = ChainEventType::COMMITMENT_CONFIRMED;
            }

            EmitEvent(event);
        }

        // Check for revoked commitment broadcasts
        ChannelId breach_channel;
        if (DetectBreach(*tx, breach_channel)) {
            ChainEvent event;
            event.type = ChainEventType::REVOKED_BROADCAST;
            event.txid = tx->GetHash();
            event.block_height = height;
            event.confirmations = 1;
            event.channel_id = breach_channel;
            event.message = "Revoked commitment transaction detected";
            EmitEvent(event);
        }
    }

    // Update deadlines
    ProcessDeadlines();
}

void ChainMonitor::DisconnectBlock(const CBlock& block, uint32_t height) {
    std::lock_guard<std::mutex> lock(m_outputs_mutex);

    [[maybe_unused]] uint256 block_hash = block.GetHash();

    // Revert any outputs marked as spent in this block
    for (auto& [channel_id, outputs] : m_channel_outputs) {
        for (auto& output : outputs) {
            if (output.spent && output.spent_height == height) {
                output.spent = false;
                output.spending_txid.reset();
                output.spent_height.reset();
            }
        }
    }

    // Revert deadlines marked as resolved in this block
    std::lock_guard<std::mutex> dlock(m_deadlines_mutex);
    // (Note: we'd need to track resolution height for this)

    // Emit reorg event
    ChainEvent event;
    event.type = ChainEventType::REORG_DETECTED;
    event.block_height = height;
    event.message = "Block disconnected during reorg";
    EmitEvent(event);
}

void ChainMonitor::UpdateTip(uint32_t height, const uint256& block_hash) {
    m_current_height = height;
    m_current_block_hash = block_hash;
}

std::optional<uint32_t> ChainMonitor::GetTxConfirmationHeight(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_tracked_txs_mutex);

    auto it = m_tracked_txs.find(txid);
    if (it != m_tracked_txs.end() && it->second.confirmed) {
        return it->second.confirmed_height;
    }

    // If not in our tracking map, we don't have confirmation info
    // The caller should track transactions they care about
    return std::nullopt;
}

std::vector<MonitoredOutput*> ChainMonitor::FindSpentOutputs(const CTransaction& tx) {
    std::vector<MonitoredOutput*> spent;

    for (const auto& input : tx.vin) {
        for (auto& [channel_id, outputs] : m_channel_outputs) {
            for (auto& output : outputs) {
                if (!output.spent && output.outpoint == input.prevout) {
                    spent.push_back(&output);
                }
            }
        }
    }

    return spent;
}

void ChainMonitor::ProcessDeadlines() {
    uint32_t height = m_current_height;

    std::lock_guard<std::mutex> lock(m_deadlines_mutex);

    for (auto& deadline : m_deadlines) {
        if (deadline.resolved) continue;

        int32_t blocks = deadline.GetBlocksRemaining(height);
        auto urgency = deadline.GetUrgency(height);

        // Log critical deadlines
        if (urgency == DeadlineUrgency::CRITICAL && blocks > 0) {
            // Trigger fee bumping for critical deadlines
            FeeTarget target = (blocks <= 2) ? FeeTarget::URGENT : FeeTarget::HIGH_PRIORITY;
            auto bump_request = RequestFeeBump(deadline.txid, target);

            // If we have an anchor output and broadcast callback, try to bump
            if (bump_request.strategy == FeeBumpStrategy::CPFP_ANCHOR &&
                m_anchor_sign_callback && m_broadcast_callback) {
                // Build CPFP transaction using anchor
                if (deadline.type == DeadlineType::ANCHOR_SPEND) {
                    COutPoint anchor_out(deadline.txid, deadline.vout);
                    CMutableTransaction mtx;
                    mtx.vin.emplace_back(anchor_out);

                    auto signed_tx = m_anchor_sign_callback(deadline.channel_id, anchor_out, mtx);
                    if (signed_tx) {
                        m_broadcast_callback(**signed_tx);
                    }
                }
            }
        }

        // Check if deadline passed
        if (blocks <= 0 && !deadline.resolved) {
            // Deadline missed - emit warning event
            ChainEvent event;
            event.type = ChainEventType::REORG_DETECTED;  // Reusing for deadline warning
            event.channel_id = deadline.channel_id;
            event.txid = deadline.txid;
            event.block_height = height;
            event.message = "HTLC deadline missed at height " + std::to_string(deadline.deadline_height);
            EmitEvent(event);
        }
    }
}

void ChainMonitor::DeadlineLoop() {
    while (!m_stop_deadline_thread) {
        // Check deadlines every 10 seconds
        std::this_thread::sleep_for(std::chrono::seconds(10));

        if (m_stop_deadline_thread) break;

        uint32_t height = m_current_height;

        // Process critical deadlines — schedule sweeps for any not yet handled
        auto critical = GetDeadlinesByUrgency(DeadlineUrgency::CRITICAL, height);
        if (m_sweep_manager && !m_sweep_destination.empty()) {
            for (const auto& deadline : critical) {
                if (deadline.resolved) continue;

                COutPoint outpoint(deadline.txid, deadline.vout);

                // Skip if already scheduled
                {
                    std::lock_guard<std::mutex> lock(m_auto_swept_mutex);
                    if (m_auto_swept.count(outpoint)) continue;
                    m_auto_swept.insert(outpoint);
                }

                // Schedule sweep
                m_sweep_manager->ScheduleSweep(
                    outpoint, deadline.channel_id, deadline.type,
                    deadline.amount, deadline.deadline_height);

                logging::GetLogger().Info(logging::Category::NET,
                    "chainmonitor.cpp:DeadlineLoop",
                    "Auto-scheduled " + std::string(GetDeadlineTypeName(deadline.type)) +
                    " sweep for channel " + deadline.channel_id.id.ToString().substr(0, 16) +
                    " deadline_height=" + std::to_string(deadline.deadline_height) +
                    " blocks_remaining=" + std::to_string(deadline.GetBlocksRemaining(height)));

                // Emit event for operator visibility
                ChainEvent event;
                event.type = ChainEventType::HTLC_TIMEOUT_CONFIRMED;
                event.channel_id = deadline.channel_id;
                event.txid = deadline.txid;
                event.block_height = height;
                event.message = "Auto-sweep scheduled: " +
                    std::string(GetDeadlineTypeName(deadline.type)) +
                    " (" + std::to_string(deadline.GetBlocksRemaining(height)) + " blocks remaining)";
                EmitEvent(event);
            }

            // Broadcast any pending sweeps that haven't been sent yet
            auto pending = m_sweep_manager->GetPendingSweeps();
            for (auto& sweep : pending) {
                if (!sweep.broadcast && sweep.sweep_tx) {
                    if (m_sweep_manager->BroadcastSweep(sweep)) {
                        logging::GetLogger().Info(logging::Category::NET,
                            "chainmonitor.cpp:DeadlineLoop",
                            "Auto-broadcast sweep tx " + sweep.sweep_tx->GetHash().ToString().substr(0, 16) +
                            " for channel " + sweep.channel_id.id.ToString().substr(0, 16));
                    }
                }
            }

            // Bump fees on sweeps that are stuck (already broadcast but not confirmed)
            auto needs_bump = m_sweep_manager->GetSweepsNeedingBump(height);
            for (auto* sweep : needs_bump) {
                // Use URGENT fee target for critical deadlines
                FeeTarget target = (sweep->deadline_height > 0 &&
                    sweep->deadline_height - height < 6)
                    ? FeeTarget::URGENT : FeeTarget::HIGH_PRIORITY;

                if (m_sweep_manager->BumpSweepFee(*sweep, target)) {
                    logging::GetLogger().Info(logging::Category::NET,
                        "chainmonitor.cpp:DeadlineLoop",
                        "Fee-bumped sweep for channel " + sweep->channel_id.id.ToString().substr(0, 16) +
                        " bump_count=" + std::to_string(sweep->bump_count) +
                        " new_fee=" + std::to_string(sweep->current_fee));
                }
            }
        }

        // Also process HIGH urgency deadlines for early warning logging
        auto high = GetDeadlinesByUrgency(DeadlineUrgency::HIGH, height);
        for (const auto& deadline : high) {
            if (deadline.resolved) continue;
            if (deadline.GetUrgency(height) == DeadlineUrgency::HIGH) {
                logging::GetLogger().Warning(logging::Category::NET,
                    "chainmonitor.cpp:DeadlineLoop",
                    std::string(GetDeadlineTypeName(deadline.type)) +
                    " approaching deadline: channel=" + deadline.channel_id.id.ToString().substr(0, 16) +
                    " blocks_remaining=" + std::to_string(deadline.GetBlocksRemaining(height)));
            }
        }
    }
}

FeeBumpRequest ChainMonitor::RequestFeeBump(
    const uint256& txid,
    FeeTarget target) {

    FeeBumpRequest request;
    request.txid = txid;
    request.target = target;
    request.target_fee = m_fee_estimator->GetFeeRate(target) * 5000;  // Estimate 5000 bytes
    request.strategy = FeeBumpStrategy::CPFP_ANCHOR;  // Default to CPFP

    return request;
}

void ChainMonitor::TrackTransaction(const CTransaction& tx, const ChannelId& channel_id, CAmount fee) {
    std::lock_guard<std::mutex> lock(m_tracked_txs_mutex);

    TrackedTransaction tracked;
    // Create a copy of the transaction for storage
    tracked.tx = std::make_shared<const CTransaction>(tx);
    tracked.channel_id = channel_id;
    tracked.fee = fee;
    tracked.timestamp = std::time(nullptr);
    tracked.confirmed = false;

    m_tracked_txs[tx.GetHash()] = std::move(tracked);
}

bool ChainMonitor::ExecuteFeeBump(FeeBumpRequest& request) {
    // Validate request has necessary information
    if (request.strategy == FeeBumpStrategy::CPFP_ANCHOR) {
        if (!request.anchor_outpoint) {
            request.error = "CPFP strategy requires anchor outpoint";
            request.success = false;
            return false;
        }
        if (!request.change_script) {
            request.error = "CPFP strategy requires change script";
            request.success = false;
            return false;
        }
        if (!m_anchor_sign_callback) {
            request.error = "No anchor signing callback configured";
            request.success = false;
            return false;
        }
        if (!m_broadcast_callback) {
            request.error = "No broadcast callback configured";
            request.success = false;
            return false;
        }

        // Build CPFP transaction
        // Anchor outputs are typically 330 INT
        constexpr CAmount ANCHOR_VALUE = 330;

        // Calculate required child fee to bring package to target
        CAmount child_fee = request.target_fee - request.current_fee;
        if (child_fee <= 0) {
            request.error = "Current fee already meets target";
            request.success = false;
            return false;
        }

        // Build unsigned CPFP transaction
        CMutableTransaction cpfp_tx;
        cpfp_tx.nVersion = 2;
        cpfp_tx.nLockTime = 0;

        // Input: anchor output
        CTxIn input;
        input.prevout = *request.anchor_outpoint;
        input.nSequence = 0xFFFFFFFF;
        cpfp_tx.vin.push_back(input);

        // Output: change (anchor value minus fee)
        if (ANCHOR_VALUE > child_fee) {
            CTxOut output;
            output.nValue = ANCHOR_VALUE - child_fee;
            output.scriptPubKey = *request.change_script;
            cpfp_tx.vout.push_back(output);
        }
        // Else: no output, entire anchor goes to fee

        // Sign via callback
        auto signed_tx = m_anchor_sign_callback(
            request.channel_id,
            *request.anchor_outpoint,
            cpfp_tx);

        if (!signed_tx) {
            request.error = "Failed to sign CPFP transaction";
            request.success = false;
            return false;
        }

        // Broadcast
        if (!m_broadcast_callback(**signed_tx)) {
            request.error = "Failed to broadcast CPFP transaction";
            request.success = false;
            return false;
        }

        request.bumped_txid = (*signed_tx)->GetHash();
        request.success = true;
        return true;
    }

    if (request.strategy == FeeBumpStrategy::RBF) {
        // RBF (Replace-By-Fee) requires:
        // 1. The original transaction must have signaled RBF (nSequence < 0xFFFFFFFE)
        // 2. The replacement must pay more fees than the original
        // 3. The replacement must pay for its own bandwidth (BIP 125)

        // Find the original transaction in our tracked set
        auto tx_it = m_tracked_txs.find(request.txid);
        if (tx_it == m_tracked_txs.end()) {
            request.error = "Original transaction not found";
            request.success = false;
            return false;
        }

        const TrackedTransaction& orig_tx = tx_it->second;

        // Check if original transaction signaled RBF
        bool rbf_signaled = false;
        for (const auto& txin : orig_tx.tx->vin) {
            if (txin.nSequence < 0xFFFFFFFE) {
                rbf_signaled = true;
                break;
            }
        }

        if (!rbf_signaled) {
            request.error = "Original transaction did not signal RBF";
            request.success = false;
            return false;
        }

        // Calculate new fee (must be higher than original + incremental relay fee)
        size_t tx_size = GetSerializeSize(*orig_tx.tx);
        CAmount incremental_fee = m_fee_estimator->GetMinRelayFee() * tx_size / 1000;
        CAmount min_new_fee = request.current_fee + incremental_fee;
        CAmount new_fee = request.target_fee;

        if (new_fee < min_new_fee) {
            new_fee = min_new_fee;
        }

        // Build replacement transaction
        CMutableTransaction replacement(*orig_tx.tx);

        // Ensure all inputs signal RBF
        for (auto& txin : replacement.vin) {
            if (txin.nSequence >= 0xFFFFFFFE) {
                txin.nSequence = 0xFFFFFFFD;  // Enable RBF
            }
        }

        // Adjust output values to account for new fee
        CAmount fee_increase = new_fee - request.current_fee;
        if (replacement.vout.empty()) {
            request.error = "Transaction has no outputs";
            request.success = false;
            return false;
        }

        // Decrease the largest output (or specified change output)
        size_t adjust_idx = 0;
        CAmount max_value = 0;
        for (size_t i = 0; i < replacement.vout.size(); ++i) {
            if (replacement.vout[i].nValue > max_value) {
                max_value = replacement.vout[i].nValue;
                adjust_idx = i;
            }
        }

        if (replacement.vout[adjust_idx].nValue <= fee_increase) {
            request.error = "Insufficient output value for fee bump";
            request.success = false;
            return false;
        }

        replacement.vout[adjust_idx].nValue -= fee_increase;

        // Clear signatures - transaction needs re-signing (INTcoin uses scriptSig only)
        for (auto& txin : replacement.vin) {
            txin.scriptSig.clear();
        }

        // The caller must sign the replacement transaction
        // We store it in the request for them to sign and broadcast
        request.replacement_tx.emplace(MakeTransaction(replacement));
        request.new_fee = new_fee;

        // Note: The actual signing and broadcast must be done by the caller
        // since we don't have access to the keys here
        request.error = "RBF replacement created - requires signing and broadcast";
        request.success = true;  // Partial success - replacement is ready
        return true;
    }

    if (request.strategy == FeeBumpStrategy::CPFP_OUTPUT) {
        // CPFP via any spendable output (not just anchor)
        // Similar to CPFP_ANCHOR but uses a different output type

        if (!request.anchor_outpoint) {
            request.error = "CPFP_OUTPUT strategy requires output to spend";
            request.success = false;
            return false;
        }

        if (!request.change_script) {
            request.error = "CPFP_OUTPUT strategy requires change script";
            request.success = false;
            return false;
        }

        // Find the output value
        auto tx_it = m_tracked_txs.find(request.txid);
        if (tx_it == m_tracked_txs.end()) {
            request.error = "Parent transaction not found";
            request.success = false;
            return false;
        }

        const CTransaction& parent_tx = *tx_it->second.tx;
        if (request.anchor_outpoint->n >= parent_tx.vout.size()) {
            request.error = "Invalid output index";
            request.success = false;
            return false;
        }

        CAmount output_value = parent_tx.vout[request.anchor_outpoint->n].nValue;

        // Calculate required child fee
        CAmount child_fee = request.target_fee - request.current_fee;
        if (child_fee <= 0) {
            request.error = "Current fee already meets target";
            request.success = false;
            return false;
        }

        if (output_value <= child_fee) {
            request.error = "Output value too small for required fee";
            request.success = false;
            return false;
        }

        // Build CPFP transaction
        CMutableTransaction cpfp_tx;
        cpfp_tx.nVersion = 2;
        cpfp_tx.nLockTime = 0;

        // Input: the spendable output
        CTxIn input;
        input.prevout = *request.anchor_outpoint;
        input.nSequence = 0xFFFFFFFD;  // Enable RBF on the child too
        cpfp_tx.vin.push_back(input);

        // Output: change
        CTxOut output;
        output.nValue = output_value - child_fee;
        output.scriptPubKey = *request.change_script;
        cpfp_tx.vout.push_back(output);

        // Store unsigned tx in request for caller to sign
        request.replacement_tx.emplace(MakeTransaction(cpfp_tx));
        request.new_fee = child_fee;
        request.error = "CPFP transaction created - requires signing and broadcast";
        request.success = true;
        return true;
    }

    // Unknown strategy
    request.error = "Unsupported fee bump strategy";
    request.success = false;
    return false;
}

CAmount ChainMonitor::GetRecommendedFee(
    const ChainDeadline& deadline,
    size_t tx_size) const {

    FeeTarget target;

    switch (deadline.GetUrgency(m_current_height)) {
        case DeadlineUrgency::CRITICAL:
            target = FeeTarget::URGENT;
            break;
        case DeadlineUrgency::HIGH:
            target = FeeTarget::HIGH_PRIORITY;
            break;
        case DeadlineUrgency::MEDIUM:
            target = FeeTarget::NORMAL;
            break;
        default:
            target = FeeTarget::BACKGROUND;
    }

    return m_fee_estimator->GetFeeRate(target) * tx_size;
}

void ChainMonitor::RegisterRevokedCommitment(
    const ChannelId& channel_id,
    uint64_t commitment_number,
    const uint256& txid,
    const uint256& revocation_secret) {

    std::lock_guard<std::mutex> lock(m_revoked_mutex);
    m_revoked_commitments[txid] = {revocation_secret, commitment_number};
    m_txid_to_channel[txid] = channel_id;
}

bool ChainMonitor::IsRevokedCommitment(const uint256& txid) const {
    std::lock_guard<std::mutex> lock(m_revoked_mutex);
    return m_revoked_commitments.find(txid) != m_revoked_commitments.end();
}

std::optional<std::pair<uint256, uint64_t>> ChainMonitor::GetRevocationData(
    const uint256& txid) const {

    std::lock_guard<std::mutex> lock(m_revoked_mutex);
    auto it = m_revoked_commitments.find(txid);
    if (it != m_revoked_commitments.end()) {
        return it->second;
    }
    return std::nullopt;
}

bool ChainMonitor::DetectBreach(const CTransaction& tx, ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_revoked_mutex);

    auto txid = tx.GetHash();
    auto it = m_revoked_commitments.find(txid);
    if (it != m_revoked_commitments.end()) {
        // Look up the channel this commitment belongs to
        auto channel_it = m_txid_to_channel.find(txid);
        if (channel_it != m_txid_to_channel.end()) {
            channel_id = channel_it->second;
        }
        return true;
    }
    return false;
}

// ============================================================================
// Sweep Manager
// ============================================================================

SweepManager::SweepManager(ChainMonitor& monitor)
    : m_monitor(monitor) {}

void SweepManager::ScheduleSweep(
    const COutPoint& outpoint,
    const ChannelId& channel_id,
    DeadlineType type,
    CAmount amount,
    uint32_t deadline_height) {

    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if already scheduled
    for (const auto& sweep : m_sweeps) {
        if (sweep.outpoint == outpoint) {
            return;
        }
    }

    PendingSweep sweep;
    sweep.outpoint = outpoint;
    sweep.channel_id = channel_id;
    sweep.type = type;
    sweep.amount = amount;
    sweep.deadline_height = deadline_height;

    m_sweeps.push_back(sweep);
}

std::optional<CTransaction> SweepManager::BuildSweep(
    const PendingSweep& sweep,
    const wallet::CKey& key,
    const CScript& destination) {

    // Get fee estimate based on deadline urgency
    FeeTarget target;
    ChainDeadline deadline;
    deadline.type = sweep.type;
    deadline.channel_id = sweep.channel_id;
    deadline.txid = sweep.outpoint.hash;
    deadline.vout = sweep.outpoint.n;
    deadline.deadline_height = sweep.deadline_height;
    deadline.amount = sweep.amount;
    auto urgency = deadline.GetUrgency(m_monitor.GetCurrentHeight());

    switch (urgency) {
        case DeadlineUrgency::CRITICAL:
            target = FeeTarget::URGENT;
            break;
        case DeadlineUrgency::HIGH:
            target = FeeTarget::HIGH_PRIORITY;
            break;
        case DeadlineUrgency::MEDIUM:
            target = FeeTarget::NORMAL;
            break;
        default:
            target = FeeTarget::BACKGROUND;
    }

    // Estimate transaction size and calculate fee
    // Base tx: version(4) + locktime(4) + marker(1) + flag(1) + input_count(1) + output_count(1)
    // + txin: prevout(36) + scriptSig_len(1) + sequence(4)
    // + txout: value(8) + scriptPubKey_len(1) + scriptPubKey(~34)
    // + witness: signature(~4627 for Dilithium) + script elements
    constexpr size_t BASE_TX_SIZE = 120;
    constexpr size_t DILITHIUM_WITNESS_SIZE = 4700;  // Signature + script
    size_t estimated_size = BASE_TX_SIZE + DILITHIUM_WITNESS_SIZE;

    CAmount fee_rate = m_monitor.GetFeeEstimator().GetFeeRate(target);
    CAmount fee = (fee_rate * estimated_size) / 1000;  // Convert from sat/kvB to sat

    // Minimum fee
    CAmount min_fee = m_monitor.GetFeeEstimator().GetMinRelayFee() * estimated_size / 1000;
    if (fee < min_fee) {
        fee = min_fee;
    }

    // Ensure we have enough to cover the fee
    if (sweep.amount <= fee) {
        return std::nullopt;  // Output would be dust
    }

    // Build transaction based on type
    CMutableTransaction mtx;
    mtx.nVersion = 2;

    // Add input
    CTxIn txin;
    txin.prevout = sweep.outpoint;
    txin.nSequence = 0xFFFFFFFD;  // Enable RBF

    // Build appropriate transaction based on type
    // Sweep transaction builder requires distinct handling for each deadline type
    switch (sweep.type) {
        case DeadlineType::HTLC_TIMEOUT: {
            // Set locktime to CLTV expiry (would be stored in sweep metadata)
            // For now, use current height
            mtx.nLockTime = m_monitor.GetCurrentHeight();
            txin.nSequence = 0xFFFFFFFE;  // Disable RBF for CLTV
            mtx.vin.push_back(txin);

            // Output to destination
            CTxOut txout;
            txout.nValue = sweep.amount - fee;
            txout.scriptPubKey = destination;
            mtx.vout.push_back(txout);

            // Sign the transaction
            CTransaction unsigned_tx = MakeTransaction(mtx);
            uint256 sighash = SignatureHash(CScript(), unsigned_tx, 0, SIGHASH_ALL, sweep.amount);

            std::vector<uint8_t> signature;
            if (!key.Sign(sighash, signature)) {
                return std::nullopt;
            }
            signature.push_back(static_cast<uint8_t>(SIGHASH_ALL));

            // Build scriptSig: <signature> <> (empty for timeout path)
            CScript scriptSig;
            scriptSig << signature;
            scriptSig << std::vector<uint8_t>{};  // Empty for timeout path
            mtx.vin[0].scriptSig = scriptSig;

            return MakeTransaction(mtx);
        }

        case DeadlineType::HTLC_SUCCESS: {
            mtx.nLockTime = 0;
            mtx.vin.push_back(txin);

            // Output to destination
            CTxOut txout;
            txout.nValue = sweep.amount - fee;
            txout.scriptPubKey = destination;
            mtx.vout.push_back(txout);

            // Sign the transaction
            CTransaction unsigned_tx = MakeTransaction(mtx);
            uint256 sighash = SignatureHash(CScript(), unsigned_tx, 0, SIGHASH_ALL, sweep.amount);

            std::vector<uint8_t> signature;
            if (!key.Sign(sighash, signature)) {
                return std::nullopt;
            }
            signature.push_back(static_cast<uint8_t>(SIGHASH_ALL));

            // Build scriptSig: <signature> <preimage>
            CScript scriptSig;
            scriptSig << signature;
            if (sweep.preimage) {
                // Add preimage for HTLC success path
                scriptSig << std::vector<uint8_t>(sweep.preimage->begin(), sweep.preimage->end());
            } else {
                // Fallback: empty preimage (will fail validation - caller must provide)
                scriptSig << std::vector<uint8_t>{};
            }
            mtx.vin[0].scriptSig = scriptSig;

            return MakeTransaction(mtx);
        }

        case DeadlineType::DELAYED_OUTPUT: {
            // CSV-locked output requires relative timelock
            txin.nSequence = sweep.csv_delay > 0 ? sweep.csv_delay : 144;
            mtx.nLockTime = 0;
            mtx.vin.push_back(txin);

            // Output to destination
            CTxOut txout;
            txout.nValue = sweep.amount - fee;
            txout.scriptPubKey = destination;
            mtx.vout.push_back(txout);

            // Sign the transaction
            CTransaction unsigned_tx = MakeTransaction(mtx);
            uint256 sighash = SignatureHash(CScript(), unsigned_tx, 0, SIGHASH_ALL, sweep.amount);

            std::vector<uint8_t> signature;
            if (!key.Sign(sighash, signature)) {
                return std::nullopt;
            }
            signature.push_back(static_cast<uint8_t>(SIGHASH_ALL));

            // Build scriptSig: <signature> <0> (for delayed path)
            CScript scriptSig;
            scriptSig << signature;
            scriptSig << std::vector<uint8_t>{0};  // OP_FALSE for delayed path
            mtx.vin[0].scriptSig = scriptSig;

            return MakeTransaction(mtx);
        }

        case DeadlineType::PENALTY_CLAIM:
        case DeadlineType::REVOKED_OUTPUT: {
            mtx.nLockTime = 0;
            mtx.vin.push_back(txin);

            // Output to destination
            CTxOut txout;
            txout.nValue = sweep.amount - fee;
            txout.scriptPubKey = destination;
            mtx.vout.push_back(txout);

            // Sign with revocation key
            CTransaction unsigned_tx = MakeTransaction(mtx);
            uint256 sighash = SignatureHash(CScript(), unsigned_tx, 0, SIGHASH_ALL, sweep.amount);

            std::vector<uint8_t> signature;
            if (!key.Sign(sighash, signature)) {
                return std::nullopt;
            }
            signature.push_back(static_cast<uint8_t>(SIGHASH_ALL));

            // Build scriptSig: <signature> <1> (OP_TRUE for revocation path)
            CScript scriptSig;
            scriptSig << signature;
            scriptSig << std::vector<uint8_t>{0x01};  // OP_TRUE for revocation path
            mtx.vin[0].scriptSig = scriptSig;

            return MakeTransaction(mtx);
        }

        case DeadlineType::ANCHOR_SPEND:
        case DeadlineType::COMMITMENT_BROADCAST:
        default:
            // These types are handled differently
            break;
    }

    return std::nullopt;
}

bool SweepManager::BroadcastSweep(PendingSweep& sweep) {
    if (!sweep.sweep_tx) {
        return false;
    }

    // Would broadcast to network here
    sweep.broadcast = true;
    sweep.broadcast_height = m_monitor.GetCurrentHeight();

    return true;
}

std::vector<PendingSweep> SweepManager::GetPendingSweeps() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<PendingSweep> pending;

    for (const auto& sweep : m_sweeps) {
        if (!sweep.confirmed) {
            pending.push_back(sweep);
        }
    }

    return pending;
}

void SweepManager::ProcessBlock(uint32_t height) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check for confirmed sweeps by looking at blockchain confirmations
    // A sweep is confirmed if its transaction has been mined
    for (auto& sweep : m_sweeps) {
        if (sweep.confirmed || !sweep.broadcast) {
            continue;
        }

        // Check if sweep transaction is in a block
        // The sweep_tx outpoint points to what we're spending
        // We need to check if our spending tx was confirmed
        if (sweep.sweep_tx) {
            uint256 sweep_txid = sweep.sweep_tx->GetHash();

            // Use the chain monitor's transaction confirmation callback
            // to check if this transaction is confirmed
            auto confirmation_height = m_monitor.GetTxConfirmationHeight(sweep_txid);
            if (confirmation_height && *confirmation_height <= height) {
                sweep.confirmed = true;
                sweep.confirmed_height = *confirmation_height;

                // Note: Cleanup of confirmed sweeps happens below (> 100 blocks old)
            }
        }
    }

    // Clean up old confirmed sweeps (> 100 blocks old)
    // Use manual iteration since PendingSweep contains non-moveable std::optional<CTransaction>
    for (auto it = m_sweeps.begin(); it != m_sweeps.end(); ) {
        if (it->confirmed && it->confirmed_height + 100 < height) {
            it = m_sweeps.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<PendingSweep*> SweepManager::GetSweepsNeedingBump(uint32_t current_height) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<PendingSweep*> need_bump;

    for (auto& sweep : m_sweeps) {
        if (sweep.broadcast && !sweep.confirmed) {
            // If broadcast but not confirmed after 6 blocks, consider bumping
            if (current_height > sweep.broadcast_height + 6) {
                need_bump.push_back(&sweep);
            }
        }
    }

    return need_bump;
}

bool SweepManager::BumpSweepFee(PendingSweep& sweep, FeeTarget target) {
    if (!sweep.sweep_tx) {
        return false;
    }

    // Calculate new fee based on target
    const CTransaction& old_tx = *sweep.sweep_tx;
    size_t tx_size = GetSerializeSize(old_tx);

    CAmount new_fee_rate = m_monitor.GetFeeEstimator().GetFeeRate(target);
    CAmount new_fee = (new_fee_rate * tx_size) / 1000;

    // BIP 125: new fee must be at least old fee + incremental relay fee
    CAmount min_relay = m_monitor.GetFeeEstimator().GetMinRelayFee();
    CAmount incremental_fee = (min_relay * tx_size) / 1000;
    CAmount min_new_fee = sweep.current_fee + incremental_fee;

    if (new_fee < min_new_fee) {
        new_fee = min_new_fee;
    }

    // Ensure we still have enough value after fee
    CAmount total_input = sweep.amount;
    if (total_input <= new_fee) {
        return false;  // Would be dust
    }

    // Rebuild transaction with new fee
    CMutableTransaction mtx(*sweep.sweep_tx);

    if (mtx.vout.empty()) {
        return false;
    }

    // Adjust output value for new fee
    CAmount old_output = mtx.vout[0].nValue;
    CAmount fee_increase = new_fee - sweep.current_fee;
    if (old_output <= fee_increase) {
        return false;  // Can't afford the fee bump
    }

    mtx.vout[0].nValue = old_output - fee_increase;

    // The transaction needs to be re-signed
    // For now, we just update the transaction structure
    // The caller will need to re-sign after calling this
    sweep.sweep_tx = MakeTransactionRef(MakeTransaction(mtx));
    sweep.current_fee = new_fee;
    sweep.bump_count++;
    sweep.broadcast = false;  // Mark as needing re-broadcast

    return true;
}

std::optional<CTransaction> SweepManager::BatchSweeps(
    const std::vector<PendingSweep*>& sweeps,
    const CScript& destination) {

    if (sweeps.empty() || sweeps.size() > MAX_BATCH_SIZE) {
        return std::nullopt;
    }

    // Calculate total input amount
    CAmount total_amount = 0;
    for (const auto* sweep : sweeps) {
        total_amount += sweep->amount;
    }

    // Estimate transaction size
    // Base: version(4) + locktime(4) + marker(1) + flag(1) + counts(2)
    // Per input: prevout(36) + scriptSig_len(1) + sequence(4) + witness(~4700)
    // Per output: value(8) + scriptPubKey_len(1) + scriptPubKey(~34)
    constexpr size_t BASE_SIZE = 12;
    constexpr size_t PER_INPUT_SIZE = 41;
    constexpr size_t PER_INPUT_WITNESS = 4700;
    constexpr size_t PER_OUTPUT_SIZE = 43;

    size_t estimated_size = BASE_SIZE +
                            sweeps.size() * (PER_INPUT_SIZE + PER_INPUT_WITNESS) +
                            PER_OUTPUT_SIZE;

    // Calculate fee based on most urgent deadline
    DeadlineUrgency most_urgent = DeadlineUrgency::LOW;
    for (const auto* sweep : sweeps) {
        ChainDeadline deadline;
        deadline.type = sweep->type;
        deadline.channel_id = sweep->channel_id;
        deadline.txid = sweep->outpoint.hash;
        deadline.vout = sweep->outpoint.n;
        deadline.deadline_height = sweep->deadline_height;
        deadline.amount = sweep->amount;
        auto urgency = deadline.GetUrgency(m_monitor.GetCurrentHeight());
        if (urgency > most_urgent) {
            most_urgent = urgency;
        }
    }

    FeeTarget target;
    switch (most_urgent) {
        case DeadlineUrgency::CRITICAL:
            target = FeeTarget::URGENT;
            break;
        case DeadlineUrgency::HIGH:
            target = FeeTarget::HIGH_PRIORITY;
            break;
        case DeadlineUrgency::MEDIUM:
            target = FeeTarget::NORMAL;
            break;
        default:
            target = FeeTarget::BACKGROUND;
    }

    CAmount fee_rate = m_monitor.GetFeeEstimator().GetFeeRate(target);
    CAmount fee = (fee_rate * estimated_size) / 1000;

    // Minimum fee
    CAmount min_fee = m_monitor.GetFeeEstimator().GetMinRelayFee() * estimated_size / 1000;
    if (fee < min_fee) {
        fee = min_fee;
    }

    // Ensure we have enough to cover the fee
    if (total_amount <= fee) {
        return std::nullopt;  // Total output would be dust
    }

    // Build the batched transaction
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    // Add all inputs
    for (const auto* sweep : sweeps) {
        CTxIn txin;
        txin.prevout = sweep->outpoint;
        txin.nSequence = 0xFFFFFFFD;  // Enable RBF
        mtx.vin.push_back(txin);
    }

    // Single output to destination
    CTxOut txout;
    txout.nValue = total_amount - fee;
    txout.scriptPubKey = destination;
    mtx.vout.push_back(txout);

    // Note: This transaction is unsigned. The caller needs to sign each input
    // with the appropriate key. Use BatchSweepsSigned for automatic signing.

    return MakeTransaction(mtx);
}

std::optional<CTransaction> SweepManager::BatchSweepsSigned(
    const std::vector<PendingSweep*>& sweeps,
    const CScript& destination,
    KeyProviderCallback key_provider) {

    // First build the unsigned transaction
    auto unsigned_tx_opt = BatchSweeps(sweeps, destination);
    if (!unsigned_tx_opt) {
        return std::nullopt;
    }

    CMutableTransaction mtx(*unsigned_tx_opt);

    // Sign each input using the key provider
    for (size_t i = 0; i < mtx.vin.size(); ++i) {
        const auto* sweep = sweeps[i];

        // Get the signing key from the provider
        wallet::CKey key = key_provider(sweep->channel_id, sweep->outpoint);
        if (!key.IsValid()) {
            return std::nullopt;  // Can't sign without valid key
        }

        // Compute signature hash for this input
        // Use SIGHASH_ALL for standard sweeps
        CTransaction tx_for_hash = MakeTransaction(mtx);
        uint256 sighash = SignatureHash(
            CScript(), tx_for_hash, i, SIGHASH_ALL, sweep->amount);

        // Sign with the key
        std::vector<uint8_t> signature;
        if (!key.Sign(sighash, signature)) {
            return std::nullopt;  // Signing failed
        }

        // Append sighash type
        signature.push_back(static_cast<uint8_t>(SIGHASH_ALL));

        // Build scriptSig for this input (INTcoin uses scriptSig, not witness)
        // The script structure depends on the sweep type
        // For revocation penalty: <sig> <1>
        // For HTLC timeout/success: <sig> <preimage/0> <path_selector>
        CScript scriptSig;
        scriptSig << signature;
        scriptSig << std::vector<uint8_t>{0x01};  // Revocation path flag

        // Add witness script if stored in the sweep
        if (sweep->witness_script) {
            scriptSig << std::vector<uint8_t>(
                sweep->witness_script->begin(), sweep->witness_script->end());
        }

        mtx.vin[i].scriptSig = std::vector<uint8_t>(scriptSig.begin(), scriptSig.end());
    }

    return MakeTransaction(mtx);
}

} // namespace lightning
