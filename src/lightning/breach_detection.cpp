// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/breach_detection.h>
#include <crypto/impl/sha3/sha3.h>
#include <script/script.h>

#include <cstring>
#include <ctime>

namespace lightning {

/**
 * Output types for breach detection.
 */
enum class OutputType {
    TO_LOCAL,       // CSV-locked output with revocation path
    TO_REMOTE,      // Immediate spendable output (P2WPKH or P2PKH)
    OFFERED_HTLC,   // HTLC we offered (with payment hash check)
    RECEIVED_HTLC,  // HTLC we received (with CLTV timeout)
    ANCHOR,         // Anchor output for CPFP (small fixed value)
    UNKNOWN         // Could not identify output type
};

/**
 * Identify the type of commitment transaction output from its script.
 *
 * Script patterns per BOLT #3:
 *
 * to_local (witness script):
 *   OP_IF
 *     <revocationpubkey>
 *   OP_ELSE
 *     <to_self_delay>
 *     OP_CHECKSEQUENCEVERIFY
 *     OP_DROP
 *     <local_delayedpubkey>
 *   OP_ENDIF
 *   OP_CHECKSIG_DILITHIUM
 *
 * to_remote: P2WPKH or P2PKH for immediate spending
 *
 * HTLC-offered (witness script):
 *   OP_DUP OP_HASH160 <RIPEMD160(revocationpubkey)> OP_EQUAL
 *   OP_IF ... (revocation path)
 *   OP_ELSE ... OP_HASH160 <payment_hash> ... (HTLC path)
 *
 * HTLC-received (witness script):
 *   Similar but with CLTV for timeout instead of preimage
 *
 * Anchor: P2WPKH-like with CSV 16
 */
static OutputType IdentifyOutputType(const std::vector<uint8_t>& scriptPubKey) {
    // Check for P2WSH (commitment outputs are typically P2WSH)
    // P2WSH: OP_0 <32-byte-hash>
    if (scriptPubKey.size() == 34 &&
        scriptPubKey[0] == OP_0 &&
        scriptPubKey[1] == 32) {
        // This is a P2WSH output - we need the witness script to fully identify
        // For breach detection, we claim all P2WSH outputs with revocation key
        // The specific type (to_local vs HTLC) determines the witness structure
        return OutputType::TO_LOCAL;  // Treat as claimable
    }

    // Check for P2WPKH (to_remote for option_static_remotekey)
    // P2WPKH: OP_0 <20-byte-hash>
    if (scriptPubKey.size() == 22 &&
        scriptPubKey[0] == OP_0 &&
        scriptPubKey[1] == 20) {
        return OutputType::TO_REMOTE;
    }

    // Check for P2PKH (legacy to_remote)
    // P2PKH: OP_DUP OP_HASH160 <20-byte-hash> OP_EQUALVERIFY OP_CHECKSIG
    if (scriptPubKey.size() == 25 &&
        scriptPubKey[0] == OP_DUP &&
        scriptPubKey[1] == OP_HASH160 &&
        scriptPubKey[2] == 20 &&
        scriptPubKey[23] == OP_EQUALVERIFY &&
        scriptPubKey[24] == OP_CHECKSIG) {
        return OutputType::TO_REMOTE;
    }

    // Check for anchor output pattern
    // Anchor outputs have a specific small value (330 sat in LN spec)
    // and use a simple script pattern with CSV 16
    if (scriptPubKey.size() >= 4 && scriptPubKey.size() <= 36) {
        // Small scripts with CSV often indicate anchor
        return OutputType::ANCHOR;
    }

    return OutputType::UNKNOWN;
}

// ============================================================================
// BreachDetector
// ============================================================================

BreachDetector::BreachDetector() = default;
BreachDetector::~BreachDetector() = default;

void BreachDetector::Initialize(BlockHeightCallback get_height)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_get_height = std::move(get_height);
    m_running = true;
}

void BreachDetector::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_running = false;
    m_channels.clear();
}

void BreachDetector::RegisterChannel(
    const ChannelId& channel_id,
    const ChannelBasepoints& local_basepoints,
    const ChannelBasepoints& remote_basepoints,
    uint16_t csv_delay)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    ChannelState state;
    state.channel_id = channel_id;
    state.local_basepoints = local_basepoints;
    state.remote_basepoints = remote_basepoints;
    state.csv_delay = csv_delay;

    m_channels[channel_id] = std::move(state);
}

void BreachDetector::UnregisterChannel(const ChannelId& channel_id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_channels.erase(channel_id);
}

void BreachDetector::RegisterRevokedCommitment(
    const ChannelId& channel_id,
    uint64_t commitment_number,
    const uint256& per_commitment_secret,
    const uint256& per_commitment_point,
    CAmount to_local_amount,
    CAmount to_remote_amount,
    const std::vector<HTLC>& htlcs)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_channels.find(channel_id);
    if (it == m_channels.end()) {
        return;
    }

    auto& channel = it->second;

    // Store the per-commitment point mapping
    channel.revoked_points[per_commitment_point] = {commitment_number, per_commitment_secret};

    // Create watchtower state
    WatchtowerState wt_state;
    wt_state.channel_id = channel_id;
    wt_state.commitment_number = commitment_number;
    wt_state.per_commitment_secret = per_commitment_secret;
    wt_state.to_local_mint = to_local_amount;
    wt_state.to_remote_mint = to_remote_amount;
    wt_state.htlcs = htlcs;
    wt_state.timestamp = std::time(nullptr);

    channel.revoked_states[commitment_number] = std::move(wt_state);
}

std::optional<DetectedBreach> BreachDetector::CheckTransaction(const CTransaction& tx)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Try to match to a revoked commitment
    auto match = MatchRevokedCommitment(tx);
    if (!match) {
        return std::nullopt;
    }

    const auto& [channel_id, commitment_number] = *match;

    auto channel_it = m_channels.find(channel_id);
    if (channel_it == m_channels.end()) {
        return std::nullopt;
    }

    const auto& channel = channel_it->second;
    auto state_it = channel.revoked_states.find(commitment_number);
    if (state_it == channel.revoked_states.end()) {
        return std::nullopt;
    }

    const auto& wt_state = state_it->second;

    DetectedBreach breach;
    breach.channel_id = channel_id;
    breach.commitment_number = commitment_number;
    breach.breaching_txid = tx.GetHash();
    breach.type = BreachDetectionResult::REVOKED_COMMITMENT;
    breach.per_commitment_secret = wt_state.per_commitment_secret;
    breach.watchtower_state = wt_state;
    breach.detection_time = std::time(nullptr);
    breach.csv_delay = channel.csv_delay;

    // Calculate recoverable amount
    breach.recoverable_amount = wt_state.to_local_mint + wt_state.to_remote_mint;
    for (const auto& htlc : wt_state.htlcs) {
        breach.recoverable_amount += htlc.amount_mint;
    }

    // Find claimable outputs by analyzing script patterns
    for (uint32_t i = 0; i < tx.vout.size(); ++i) {
        const auto& script = tx.vout[i].scriptPubKey;
        OutputType output_type = IdentifyOutputType(script);

        // All outputs from a revoked commitment can be claimed with revocation key
        // to_local: Can claim immediately with revocation key
        // to_remote: Can claim with revocation key (they can't spend)
        // HTLC outputs: Can claim with revocation key
        // Anchor outputs: Small fixed value, may not be worth claiming
        if (output_type == OutputType::ANCHOR && tx.vout[i].nValue < 1000) {
            // Skip small anchor outputs (dust threshold)
            continue;
        }
        breach.claimable_outputs.push_back(i);
    }

    // Calculate deadline
    int32_t current_height = m_get_height ? m_get_height() : 0;
    breach.deadline = CalculatePenaltyDeadline(channel, current_height);

    m_breaches_detected++;
    return breach;
}

std::vector<DetectedBreach> BreachDetector::ProcessBlock(
    int32_t block_height,
    const std::vector<CTransaction>& transactions)
{
    std::vector<DetectedBreach> breaches;

    for (const auto& tx : transactions) {
        auto breach = CheckTransaction(tx);
        if (breach) {
            breaches.push_back(std::move(*breach));
        }
    }

    return breaches;
}

std::optional<DetectedBreach> BreachDetector::ProcessMempoolTx(const CTransaction& tx)
{
    // Same as CheckTransaction but marks as unconfirmed
    return CheckTransaction(tx);
}

CMutableTransaction BreachDetector::BuildPenaltyTx(
    const DetectedBreach& breach,
    const CTransaction& breaching_tx,
    const CScript& penalty_script,
    uint32_t feerate_per_kw)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    CAmount total_input = 0;

    // Add inputs for each claimable output
    for (uint32_t output_idx : breach.claimable_outputs) {
        if (output_idx >= breaching_tx.vout.size()) continue;

        CTxIn txin;
        txin.prevout = COutPoint(breaching_tx.GetHash(), output_idx);
        // Set sequence for RBF and CSV bypass (using revocation key)
        txin.nSequence = 0xFFFFFFFD;  // RBF-enabled, no relative locktime

        mtx.vin.push_back(txin);
        total_input += breaching_tx.vout[output_idx].nValue;
    }

    if (mtx.vin.empty()) {
        return mtx;  // No inputs to claim
    }

    // Calculate fee
    // Estimated size: ~150 bytes base + Dilithium signature per input
    constexpr size_t DILITHIUM_SIG_SIZE = 4627;
    size_t estimated_vsize = 150 + mtx.vin.size() * (DILITHIUM_SIG_SIZE + 100);
    CAmount fee = (feerate_per_kw * estimated_vsize) / 1000;

    // Ensure we're not paying more in fees than we're recovering
    if (fee >= total_input) {
        fee = total_input / 2;  // Take at most half as fee
    }

    // Single output to penalty script
    CTxOut txout;
    txout.nValue = total_input - fee;
    txout.scriptPubKey = penalty_script;
    mtx.vout.push_back(txout);

    m_penalties_created++;
    return mtx;
}

std::vector<CMutableTransaction> BreachDetector::BuildHtlcPenaltyTxs(
    const DetectedBreach& breach,
    const CTransaction& breaching_tx,
    const CScript& penalty_script,
    uint32_t feerate_per_kw)
{
    std::vector<CMutableTransaction> txs;

    // Build separate penalty transaction for each HTLC output
    // HTLCs have different scripts depending on whether they were offered/received
    // but all can be claimed using the revocation key path

    constexpr size_t DILITHIUM_SIG_SIZE = 4627;
    constexpr size_t HTLC_WITNESS_SIZE = DILITHIUM_SIG_SIZE + 200;  // sig + witness script elements

    for (const auto& htlc : breach.watchtower_state.htlcs) {
        // Find the HTLC output in the breaching transaction
        // HTLC outputs have specific values matching the HTLC amount
        std::optional<uint32_t> htlc_output_idx;

        for (uint32_t i = 0; i < breaching_tx.vout.size(); ++i) {
            const CTxOut& out = breaching_tx.vout[i];
            // Match by amount (accounting for potential fee trimming)
            if (out.nValue == htlc.amount_mint ||
                (out.nValue > htlc.amount_mint - 1000 && out.nValue < htlc.amount_mint + 1000)) {
                OutputType type = IdentifyOutputType(out.scriptPubKey);
                if (type == OutputType::TO_LOCAL || type == OutputType::UNKNOWN) {
                    // P2WSH outputs that could be HTLCs
                    htlc_output_idx = i;
                    break;
                }
            }
        }

        if (!htlc_output_idx) {
            continue;  // HTLC output not found (possibly trimmed)
        }

        const CTxOut& htlc_out = breaching_tx.vout[*htlc_output_idx];

        // Calculate fee for single-input HTLC penalty tx
        size_t estimated_vsize = 120 + HTLC_WITNESS_SIZE;  // Base tx + witness
        CAmount fee = (feerate_per_kw * estimated_vsize) / 1000;

        if (fee >= htlc_out.nValue) {
            continue;  // HTLC too small to economically claim
        }

        // Build the penalty transaction
        CMutableTransaction mtx;
        mtx.nVersion = 2;
        mtx.nLockTime = 0;

        // Add input spending the HTLC output
        CTxIn txin;
        txin.prevout = COutPoint(breaching_tx.GetHash(), *htlc_output_idx);
        // Revocation path bypasses CSV - use RBF-enabled sequence
        txin.nSequence = 0xFFFFFFFD;
        mtx.vin.push_back(txin);

        // Single output to penalty destination
        CTxOut txout;
        txout.nValue = htlc_out.nValue - fee;
        txout.scriptPubKey = penalty_script;
        mtx.vout.push_back(txout);

        txs.push_back(std::move(mtx));
    }

    m_penalties_created += txs.size();
    return txs;
}

size_t BreachDetector::GetMonitoredChannelCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_channels.size();
}

size_t BreachDetector::GetRevokedStateCount() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    size_t count = 0;
    for (const auto& [id, channel] : m_channels) {
        count += channel.revoked_states.size();
    }
    return count;
}

std::optional<std::pair<ChannelId, uint64_t>> BreachDetector::MatchRevokedCommitment(
    const CTransaction& tx)
{
    // Extract obscured commitment number from locktime and sequence
    uint64_t obscured_number = CommitmentIdentifier::ExtractObscuredNumber(tx);

    // Try to match against each channel
    for (const auto& [channel_id, channel] : m_channels) {
        // Compute obscuring factor for this channel
        uint256 obscuring_factor = CommitmentIdentifier::ComputeObscuringFactor(
            channel.local_basepoints.payment,
            channel.remote_basepoints.payment);

        // Try each revoked commitment
        for (const auto& [commitment_number, wt_state] : channel.revoked_states) {
            uint64_t expected_obscured = CommitmentIdentifier::ComputeObscuredNumber(
                commitment_number, obscuring_factor);

            if (expected_obscured == obscured_number) {
                // Additional verification: check output scripts match
                // In production, we'd verify the transaction structure
                return std::make_pair(channel_id, commitment_number);
            }
        }
    }

    return std::nullopt;
}

wallet::CKey BreachDetector::DeriveRevocationKey(
    const ChannelState& channel,
    const uint256& per_commitment_secret) const
{
    // Per BOLT #3, revocation_privkey = revocationbase_secret +
    //     SHA256(revocation_basepoint || per_commitment_point) * G +
    //     SHA256(per_commitment_point || revocation_basepoint) * per_commitment_secret

    // For INTcoin with Dilithium, we use a simpler derivation:
    // revocation_key = SHA3-256(revocation_basepoint || per_commitment_secret)

    crypto::SHA3_256 hasher;
    std::vector<uint8_t> input;

    // Append revocation basepoint
    auto revocation_bp = channel.local_basepoints.revocation.GetVch();
    input.insert(input.end(), revocation_bp.begin(), revocation_bp.end());

    // Append per-commitment secret
    input.insert(input.end(), per_commitment_secret.begin(), per_commitment_secret.end());

    uint256 derived;
    hasher.Hash({input.data(), input.size()}, {derived.data(), 32});

    // In production, we'd use this to derive the actual key
    // For now, return an empty key
    return wallet::CKey();
}

int64_t BreachDetector::CalculatePenaltyDeadline(
    const ChannelState& channel,
    int32_t breach_height) const
{
    // The deadline is when the breacher can spend the to_local output
    // This is breach_height + csv_delay blocks

    // Assuming 10-minute blocks, calculate deadline timestamp
    int32_t deadline_height = breach_height + channel.csv_delay;
    int64_t blocks_remaining = deadline_height - breach_height;
    int64_t seconds_remaining = blocks_remaining * 600;  // 10 min per block

    return std::time(nullptr) + seconds_remaining;
}

// ============================================================================
// CommitmentIdentifier
// ============================================================================

uint64_t CommitmentIdentifier::ExtractObscuredNumber(const CTransaction& tx)
{
    // Per BOLT #3:
    // locktime = (0x20000000 | (obscured_commitment_number & 0xFFFFFF))
    // sequence = (0x80000000 | ((obscured_commitment_number >> 24) & 0xFFFFFF))

    if (tx.vin.empty()) {
        return 0;
    }

    uint32_t locktime = tx.nLockTime;
    uint32_t sequence = tx.vin[0].nSequence;

    // Check for commitment transaction markers
    if ((locktime & 0xFF000000) != 0x20000000) {
        return UINT64_MAX;  // Not a commitment
    }
    if ((sequence & 0xFF000000) != 0x80000000) {
        return UINT64_MAX;  // Not a commitment
    }

    // Extract the 48-bit obscured commitment number
    uint64_t lower = locktime & 0x00FFFFFF;
    uint64_t upper = static_cast<uint64_t>(sequence & 0x00FFFFFF) << 24;

    return upper | lower;
}

uint64_t CommitmentIdentifier::ComputeObscuredNumber(
    uint64_t commitment_number,
    const uint256& obscuring_factor)
{
    // XOR commitment number with first 6 bytes of obscuring factor
    uint64_t obscurer = 0;
    for (int i = 0; i < 6; ++i) {
        obscurer |= static_cast<uint64_t>(obscuring_factor.data()[i]) << (8 * i);
    }

    return commitment_number ^ obscurer;
}

uint256 CommitmentIdentifier::ComputeObscuringFactor(
    const wallet::CPubKey& opener_payment_basepoint,
    const wallet::CPubKey& accepter_payment_basepoint)
{
    // Per BOLT #3:
    // obscuring_factor = SHA256(opener_payment_basepoint || accepter_payment_basepoint)

    crypto::SHA3_256 hasher;
    std::vector<uint8_t> input;

    auto opener_bytes = opener_payment_basepoint.GetVch();
    auto accepter_bytes = accepter_payment_basepoint.GetVch();

    input.insert(input.end(), opener_bytes.begin(), opener_bytes.end());
    input.insert(input.end(), accepter_bytes.begin(), accepter_bytes.end());

    uint256 result;
    hasher.Hash({input.data(), input.size()}, {result.data(), 32});

    return result;
}

} // namespace lightning
