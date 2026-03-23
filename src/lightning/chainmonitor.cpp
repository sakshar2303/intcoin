// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <lightning/chainmonitor.h>
#include <script/script.h>
#include <script/interpreter.h>
#include <script/sign.h>

#include <algorithm>
#include <chrono>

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
            // Would trigger fee bumping and priority handling here
        }

        // Check if deadline passed
        if (blocks <= 0 && !deadline.resolved) {
            // Deadline missed - emit warning event
            // In practice, the sweep should have been broadcast before this
        }
    }
}

void ChainMonitor::DeadlineLoop() {
    while (!m_stop_deadline_thread) {
        // Check deadlines every 10 seconds
        std::this_thread::sleep_for(std::chrono::seconds(10));

        if (m_stop_deadline_thread) break;

        // Process urgent deadlines
        auto critical = GetDeadlinesByUrgency(DeadlineUrgency::CRITICAL, m_current_height);
        for ([[maybe_unused]] const auto& deadline : critical) {
            // Would trigger automatic sweep broadcasting here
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

bool ChainMonitor::ExecuteFeeBump(FeeBumpRequest& request) {
    // Would build and broadcast CPFP transaction here
    request.success = false;
    request.error = "Fee bumping not yet implemented";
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
    [[maybe_unused]] const ChannelId& channel_id,
    uint64_t commitment_number,
    const uint256& txid,
    const uint256& revocation_secret) {

    std::lock_guard<std::mutex> lock(m_revoked_mutex);
    m_revoked_commitments[txid] = {revocation_secret, commitment_number};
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

bool ChainMonitor::DetectBreach(const CTransaction& tx, [[maybe_unused]] ChannelId& channel_id) {
    std::lock_guard<std::mutex> lock(m_revoked_mutex);

    auto it = m_revoked_commitments.find(tx.GetHash());
    if (it != m_revoked_commitments.end()) {
        // Find the channel this belongs to
        // Would need additional tracking to map txid -> channel_id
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
    [[maybe_unused]] const wallet::CKey& key,
    [[maybe_unused]] const CScript& destination) {

    // Build appropriate transaction based on type
    switch (sweep.type) {
        case DeadlineType::HTLC_TIMEOUT:
            // Would call HtlcTimeoutBuilder
            break;
        case DeadlineType::HTLC_SUCCESS:
            // Would call HtlcSuccessBuilder
            break;
        case DeadlineType::DELAYED_OUTPUT:
            // Would build CSV-locked sweep
            break;
        default:
            break;
    }

    return std::nullopt;  // Placeholder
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

void SweepManager::ProcessBlock([[maybe_unused]] uint32_t height) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check for confirmed sweeps
    // Would need to check actual block transactions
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

bool SweepManager::BumpSweepFee(PendingSweep& sweep, [[maybe_unused]] FeeTarget target) {
    // Would rebuild transaction with higher fee
    sweep.bump_count++;
    return false;  // Placeholder
}

std::optional<CTransaction> SweepManager::BatchSweeps(
    const std::vector<PendingSweep*>& sweeps,
    [[maybe_unused]] const CScript& destination) {

    if (sweeps.empty() || sweeps.size() > MAX_BATCH_SIZE) {
        return std::nullopt;
    }

    // Would build single transaction spending all inputs
    return std::nullopt;  // Placeholder
}

} // namespace lightning
