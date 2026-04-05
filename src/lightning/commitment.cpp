// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/commitment.h>
#include <crypto/impl/sha3/sha3.h>
#include <script/interpreter.h>

#include <algorithm>

namespace lightning {

// ============================================================================
// Helper Functions
// ============================================================================

namespace {

// Compute SHA3-256 hash of data and return as uint256
uint256 HashSHA3(const std::vector<uint8_t>& data) {
    crypto::SHA3_256 hasher;
    hasher.Update(data);
    auto result = hasher.Finalize();
    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

// Get pubkey as a vector
std::vector<uint8_t> PubKeyToVec(const wallet::CPubKey& pk) {
    return std::vector<uint8_t>(pk.begin(), pk.end());
}

// Convert to byte vector for script
std::vector<uint8_t> ToByteVector(const uint256& hash) {
    return std::vector<uint8_t>(hash.begin(), hash.end());
}

}  // anonymous namespace

// ============================================================================
// ChannelConfig Validation
// ============================================================================

bool ChannelConfig::IsValid(std::string& error) const
{
    // Validate dust limit
    if (dust_limit_mint < MIN_DUST_LIMIT) {
        error = "dust_limit below minimum (" + std::to_string(MIN_DUST_LIMIT) + ")";
        return false;
    }
    if (dust_limit_mint > MAX_DUST_LIMIT) {
        error = "dust_limit above maximum (" + std::to_string(MAX_DUST_LIMIT) + ")";
        return false;
    }

    // Validate max_accepted_htlcs
    if (max_accepted_htlcs > MAX_HTLCS_LIMIT) {
        error = "max_accepted_htlcs exceeds limit (" + std::to_string(MAX_HTLCS_LIMIT) + ")";
        return false;
    }

    // Validate to_self_delay
    if (to_self_delay < MIN_TO_SELF_DELAY) {
        error = "to_self_delay below minimum (" + std::to_string(MIN_TO_SELF_DELAY) + ")";
        return false;
    }
    if (to_self_delay > MAX_TO_SELF_DELAY) {
        error = "to_self_delay above maximum (" + std::to_string(MAX_TO_SELF_DELAY) + ")";
        return false;
    }

    // Validate feerate
    if (feerate_per_kw < MIN_FEERATE_PER_KW) {
        error = "feerate below minimum (" + std::to_string(MIN_FEERATE_PER_KW) + ")";
        return false;
    }
    if (feerate_per_kw > MAX_FEERATE_PER_KW) {
        error = "feerate above maximum (" + std::to_string(MAX_FEERATE_PER_KW) + ")";
        return false;
    }

    // Validate htlc_minimum
    if (htlc_minimum_mint < 0) {
        error = "htlc_minimum cannot be negative";
        return false;
    }

    // Validate max_htlc_value_in_flight
    if (max_htlc_value_in_flight_mint <= 0) {
        error = "max_htlc_value_in_flight must be positive";
        return false;
    }

    // Validate channel_reserve
    if (channel_reserve_mint < 0) {
        error = "channel_reserve cannot be negative";
        return false;
    }

    return true;
}

bool ChannelConfig::ValidatePeerConfig(const ChannelConfig& peer_config,
                                         CAmount channel_capacity,
                                         std::string& error)
{
    // Validate dust limit
    if (peer_config.dust_limit_mint < MIN_DUST_LIMIT) {
        error = "Peer dust_limit too low";
        return false;
    }
    if (peer_config.dust_limit_mint > MAX_DUST_LIMIT) {
        error = "Peer dust_limit too high";
        return false;
    }

    // Validate max_accepted_htlcs
    if (peer_config.max_accepted_htlcs > MAX_HTLCS_LIMIT) {
        error = "Peer max_accepted_htlcs exceeds limit";
        return false;
    }
    if (peer_config.max_accepted_htlcs == 0) {
        error = "Peer max_accepted_htlcs is zero (no HTLCs allowed)";
        return false;
    }

    // Validate to_self_delay
    if (peer_config.to_self_delay > MAX_TO_SELF_DELAY) {
        error = "Peer to_self_delay too long (" + std::to_string(peer_config.to_self_delay) +
                " blocks, max " + std::to_string(MAX_TO_SELF_DELAY) + ")";
        return false;
    }

    // Validate channel reserve relative to capacity
    // BOLT #2: channel_reserve_mint is less than dust_limit_mint
    if (peer_config.channel_reserve_mint < peer_config.dust_limit_mint) {
        error = "Peer channel_reserve less than dust_limit";
        return false;
    }

    // BOLT #2: channel_reserve_mint is greater than or equal to 1% of funding
    CAmount min_reserve = channel_capacity / 100;  // 1%
    if (peer_config.channel_reserve_mint < min_reserve) {
        // This is a warning but not necessarily an error
        // Peers may set lower reserves - allowed per BOLT #2
        (void)min_reserve;  // Informational check only
    }

    // Validate max_htlc_value_in_flight
    if (peer_config.max_htlc_value_in_flight_mint == 0) {
        error = "Peer max_htlc_value_in_flight is zero";
        return false;
    }

    // Validate htlc_minimum - shouldn't be higher than channel capacity
    if (peer_config.htlc_minimum_mint >= channel_capacity * 1000) {
        error = "Peer htlc_minimum higher than channel capacity";
        return false;
    }

    // Validate feerate bounds
    if (peer_config.feerate_per_kw < MIN_FEERATE_PER_KW) {
        error = "Peer feerate too low";
        return false;
    }
    if (peer_config.feerate_per_kw > MAX_FEERATE_PER_KW) {
        error = "Peer feerate too high";
        return false;
    }

    return true;
}

bool ChannelConfig::ValidateChannelCapacity(CAmount capacity, std::string& error)
{
    if (capacity < MIN_CHANNEL_CAPACITY) {
        error = "Channel capacity below minimum (" + std::to_string(MIN_CHANNEL_CAPACITY) + ")";
        return false;
    }

    // Check against MAX_MONEY (consensus limit)
    if (capacity > MAX_MONEY) {
        error = "Channel capacity exceeds MAX_MONEY";
        return false;
    }

    return true;
}

// ============================================================================
// CommitmentTx
// ============================================================================

std::optional<uint32_t> CommitmentTx::GetToLocalIndex() const
{
    for (const auto& output : outputs) {
        if (output.type == CommitmentOutputType::TO_LOCAL) {
            return output.output_index;
        }
    }
    return std::nullopt;
}

std::optional<uint32_t> CommitmentTx::GetToRemoteIndex() const
{
    for (const auto& output : outputs) {
        if (output.type == CommitmentOutputType::TO_REMOTE) {
            return output.output_index;
        }
    }
    return std::nullopt;
}

std::vector<const CommitmentOutput*> CommitmentTx::GetHtlcOutputs() const
{
    std::vector<const CommitmentOutput*> result;
    for (const auto& output : outputs) {
        if (output.type == CommitmentOutputType::OFFERED_HTLC ||
            output.type == CommitmentOutputType::RECEIVED_HTLC) {
            result.push_back(&output);
        }
    }
    return result;
}

bool CommitmentTx::HasHtlcs() const
{
    for (const auto& output : outputs) {
        if (output.type == CommitmentOutputType::OFFERED_HTLC ||
            output.type == CommitmentOutputType::RECEIVED_HTLC) {
            return true;
        }
    }
    return false;
}

CAmount CommitmentTx::GetTotalHtlcValue() const
{
    CAmount total = 0;
    for (const auto& output : outputs) {
        if (output.type == CommitmentOutputType::OFFERED_HTLC ||
            output.type == CommitmentOutputType::RECEIVED_HTLC) {
            total += output.amount_base;
        }
    }
    return total;
}

// ============================================================================
// CommitmentTxBuilder
// ============================================================================

CScript CommitmentTxBuilder::BuildToLocalScript(
    const wallet::CPubKey& revocation_pubkey,
    const wallet::CPubKey& local_delayed_pubkey,
    uint16_t to_self_delay)
{
    // to_local script per BOLT #3:
    //
    // OP_IF
    //     # Penalty transaction
    //     <revocationpubkey>
    // OP_ELSE
    //     <to_self_delay>
    //     OP_CHECKSEQUENCEVERIFY
    //     OP_DROP
    //     <local_delayedpubkey>
    // OP_ENDIF
    // OP_CHECKSIG_DILITHIUM

    auto revocation_data = PubKeyToVec(revocation_pubkey);
    auto delayed_data = PubKeyToVec(local_delayed_pubkey);

    CScript script;
    script << OP_IF;
        script << revocation_data;
    script << OP_ELSE;
        script << CScriptNum(to_self_delay).getvch();
        script << OP_CHECKSEQUENCEVERIFY;
        script << OP_DROP;
        script << delayed_data;
    script << OP_ENDIF;
    script << OP_CHECKSIG_DILITHIUM;

    return script;
}

CScript CommitmentTxBuilder::BuildToRemoteScript(
    const wallet::CPubKey& remote_payment_pubkey)
{
    // to_remote is P2PKH for simplicity (immediately spendable)
    auto pubkey_data = PubKeyToVec(remote_payment_pubkey);

    CScript script;
    script << pubkey_data;
    script << OP_CHECKSIG_DILITHIUM;

    return script;
}

CScript CommitmentTxBuilder::BuildAnchorScript(const wallet::CPubKey& funding_pubkey)
{
    // Anchor output: can be spent by funding key with 16-block CSV
    // or by anyone after 16 blocks
    auto pubkey_data = PubKeyToVec(funding_pubkey);

    CScript script;
    script << pubkey_data;
    script << OP_CHECKSIG_DILITHIUM;
    script << OP_IFDUP;
    script << OP_NOTIF;
        script << CScriptNum(16).getvch();
        script << OP_CHECKSEQUENCEVERIFY;
    script << OP_ENDIF;

    return script;
}

CommitmentTx CommitmentTxBuilder::Build(
    const FundingInfo& funding,
    const ChannelConfig& config,
    const PerCommitmentKeys& local_keys,
    uint64_t commitment_number,
    CAmount local_balance_mint,
    CAmount remote_balance_mint,
    const std::vector<const HTLC*>& htlcs,
    uint32_t feerate_per_kw,
    bool is_local_commitment,
    uint64_t obscuring_factor,
    bool use_anchors)
{
    CommitmentTx result;
    result.commitment_number = commitment_number;
    result.is_local = is_local_commitment;
    result.local_balance_mint = local_balance_mint;
    result.remote_balance_mint = remote_balance_mint;

    CMutableTransaction mtx;
    mtx.nVersion = 2;

    // Set locktime with obscured commitment number
    uint64_t obscured = LightningKeyDerivation::ObscureCommitmentNumber(
        commitment_number, obscuring_factor);
    mtx.nLockTime = (0x20 << 24) | (obscured & 0xFFFFFF);

    // Single input: funding output
    CTxIn input;
    input.prevout = funding.funding_outpoint;
    input.nSequence = (0x80 << 24) | ((obscured >> 24) & 0xFFFFFF);
    mtx.vin.push_back(input);

    // Calculate fee
    size_t num_htlcs = htlcs.size();
    bool has_to_local = (local_balance_mint / 1000) > config.dust_limit_mint;
    bool has_to_remote = (remote_balance_mint / 1000) > config.dust_limit_mint;

    result.fee_mint = CalculateCommitmentFee(
        feerate_per_kw, num_htlcs, has_to_local, has_to_remote, use_anchors);

    // Determine who pays the fee (the non-funder in anchor mode,
    // otherwise split based on implementation choice)
    CAmount local_base = local_balance_mint / 1000;
    CAmount remote_base = remote_balance_mint / 1000;

    // The funder (local in this case) pays the fee
    if (is_local_commitment) {
        if (local_base < result.fee_mint) {
            result.fee_mint = local_base; // Cap fee to available balance
        }
        local_base -= result.fee_mint;
    } else {
        if (remote_base < result.fee_mint) {
            result.fee_mint = remote_base; // Cap fee to available balance
        }
        remote_base -= result.fee_mint;
    }

    std::vector<CTxOut> outputs;
    std::vector<CommitmentOutput> output_info;

    // to_local output (CSV-delayed for us)
    if (local_base > static_cast<CAmount>(config.dust_limit_mint)) {
        CScript to_local_script = BuildToLocalScript(
            local_keys.revocation_pubkey,
            local_keys.local_delayed_pubkey,
            config.to_self_delay);

        // P2WSH wrapper
        uint256 script_hash = HashSHA3(
            std::vector<uint8_t>(to_local_script.begin(), to_local_script.end()));
        CScript output_script;
        output_script << OP_0 << ToByteVector(script_hash);

        CTxOut out;
        out.nValue = local_base;
        out.scriptPubKey = output_script;
        outputs.push_back(out);

        CommitmentOutput info;
        info.type = CommitmentOutputType::TO_LOCAL;
        info.amount_base = local_base;
        info.script_pubkey = output_script;
        info.witness_script = to_local_script;
        output_info.push_back(info);
    }

    // to_remote output (immediately spendable by them)
    if (remote_base > static_cast<CAmount>(config.dust_limit_mint)) {
        CScript to_remote_script = BuildToRemoteScript(local_keys.remote_htlc_pubkey);

        // P2WSH wrapper
        uint256 script_hash = HashSHA3(
            std::vector<uint8_t>(to_remote_script.begin(), to_remote_script.end()));
        CScript output_script;
        output_script << OP_0 << ToByteVector(script_hash);

        CTxOut out;
        out.nValue = remote_base;
        out.scriptPubKey = output_script;
        outputs.push_back(out);

        CommitmentOutput info;
        info.type = CommitmentOutputType::TO_REMOTE;
        info.amount_base = remote_base;
        info.script_pubkey = output_script;
        info.witness_script = to_remote_script;
        output_info.push_back(info);
    }

    // HTLC outputs
    for (const HTLC* htlc : htlcs) {
        CAmount htlc_base = htlc->GetAmountBase();

        // Skip dust HTLCs
        if (htlc_base < static_cast<CAmount>(config.dust_limit_mint)) {
            continue;
        }

        CScript htlc_script;
        CommitmentOutputType output_type;

        if (htlc->direction == HtlcDirection::OFFERED) {
            htlc_script = HtlcScriptBuilder::BuildOfferedHtlcScript(
                local_keys.revocation_pubkey,
                local_keys.local_htlc_pubkey,
                local_keys.remote_htlc_pubkey,
                htlc->payment_hash,
                htlc->cltv_expiry);
            output_type = CommitmentOutputType::OFFERED_HTLC;
        } else {
            htlc_script = HtlcScriptBuilder::BuildReceivedHtlcScript(
                local_keys.revocation_pubkey,
                local_keys.local_htlc_pubkey,
                local_keys.remote_htlc_pubkey,
                htlc->payment_hash,
                htlc->cltv_expiry);
            output_type = CommitmentOutputType::RECEIVED_HTLC;
        }

        // P2WSH wrapper
        uint256 script_hash = HashSHA3(
            std::vector<uint8_t>(htlc_script.begin(), htlc_script.end()));
        CScript output_script;
        output_script << OP_0 << ToByteVector(script_hash);

        CTxOut out;
        out.nValue = htlc_base;
        out.scriptPubKey = output_script;
        outputs.push_back(out);

        CommitmentOutput info;
        info.type = output_type;
        info.amount_base = htlc_base;
        info.script_pubkey = output_script;
        info.witness_script = htlc_script;
        info.htlc_id = htlc->id;
        info.cltv_expiry = htlc->cltv_expiry;
        output_info.push_back(info);
    }

    // Anchor outputs (if option_anchor_outputs is enabled)
    if (use_anchors) {
        // Local anchor output
        CScript local_anchor_script = BuildAnchorScript(funding.local_funding_pubkey);
        uint256 local_anchor_hash = HashSHA3(
            std::vector<uint8_t>(local_anchor_script.begin(), local_anchor_script.end()));
        CScript local_anchor_output_script;
        local_anchor_output_script << OP_0 << ToByteVector(local_anchor_hash);

        CTxOut local_anchor;
        local_anchor.nValue = ANCHOR_OUTPUT_VALUE;
        local_anchor.scriptPubKey = local_anchor_output_script;
        outputs.push_back(local_anchor);

        CommitmentOutput local_anchor_info;
        local_anchor_info.type = CommitmentOutputType::TO_LOCAL_ANCHOR;
        local_anchor_info.amount_base = ANCHOR_OUTPUT_VALUE;
        local_anchor_info.script_pubkey = local_anchor_output_script;
        local_anchor_info.witness_script = local_anchor_script;
        output_info.push_back(local_anchor_info);

        // Remote anchor output
        CScript remote_anchor_script = BuildAnchorScript(funding.remote_funding_pubkey);
        uint256 remote_anchor_hash = HashSHA3(
            std::vector<uint8_t>(remote_anchor_script.begin(), remote_anchor_script.end()));
        CScript remote_anchor_output_script;
        remote_anchor_output_script << OP_0 << ToByteVector(remote_anchor_hash);

        CTxOut remote_anchor;
        remote_anchor.nValue = ANCHOR_OUTPUT_VALUE;
        remote_anchor.scriptPubKey = remote_anchor_output_script;
        outputs.push_back(remote_anchor);

        CommitmentOutput remote_anchor_info;
        remote_anchor_info.type = CommitmentOutputType::TO_REMOTE_ANCHOR;
        remote_anchor_info.amount_base = ANCHOR_OUTPUT_VALUE;
        remote_anchor_info.script_pubkey = remote_anchor_output_script;
        remote_anchor_info.witness_script = remote_anchor_script;
        output_info.push_back(remote_anchor_info);
    }

    // Sort outputs (BIP69-like ordering)
    SortOutputs(outputs, output_info);

    // Add outputs to transaction
    mtx.vout = outputs;

    // Update output indices in info
    for (size_t i = 0; i < output_info.size(); ++i) {
        output_info[i].output_index = static_cast<uint32_t>(i);
    }

    // Use placement new since CTransaction has deleted assignment
    result.tx.~CTransaction();
    new (&result.tx) CTransaction(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
    result.outputs = output_info;

    // Compute sighash
    result.sighash = ComputeCommitmentSighash(
        result.tx, funding.funding_script, funding.funding_mint);

    return result;
}

uint256 CommitmentTxBuilder::ComputeCommitmentSighash(
    const CTransaction& tx,
    const CScript& funding_script,
    CAmount funding_amount)
{
    // Use SIGHASH_ALL for commitment transactions
    return SignatureHash(funding_script, tx, 0, SIGHASH_ALL, funding_amount);
}

void CommitmentTxBuilder::AddCommitmentWitness(
    CMutableTransaction& tx,
    const std::vector<uint8_t>& local_sig,
    const std::vector<uint8_t>& remote_sig,
    const CScript& funding_script,
    bool local_pubkey_first)
{
    // Build scriptSig for 2-of-2 multisig: OP_0 <sig1> <sig2>
    // Note: INTcoin doesn't use segregated witness - signatures go in scriptSig
    CScript scriptSig;
    scriptSig << OP_0;  // Multisig dummy for CHECKMULTISIG bug

    if (local_pubkey_first) {
        scriptSig << local_sig;
        scriptSig << remote_sig;
    } else {
        scriptSig << remote_sig;
        scriptSig << local_sig;
    }

    // Set scriptSig on input 0
    if (!tx.vin.empty()) {
        tx.vin[0].scriptSig = std::vector<uint8_t>(scriptSig.begin(), scriptSig.end());
    }
}

size_t CommitmentTxBuilder::CalculateCommitmentWeight(
    size_t num_htlcs,
    bool has_to_local,
    bool has_to_remote,
    bool use_anchors)
{
    size_t weight = COMMITMENT_TX_BASE_WEIGHT;

    if (has_to_local) {
        weight += TO_LOCAL_OUTPUT_WEIGHT;
    }
    if (has_to_remote) {
        weight += TO_REMOTE_OUTPUT_WEIGHT;
    }

    // Anchor outputs (one for each party)
    if (use_anchors) {
        weight += 2 * ANCHOR_OUTPUT_WEIGHT;
    }

    weight += num_htlcs * COMMITMENT_TX_WEIGHT_PER_HTLC;

    return weight;
}

CAmount CommitmentTxBuilder::CalculateCommitmentFee(
    uint32_t feerate_per_kw,
    size_t num_htlcs,
    bool has_to_local,
    bool has_to_remote,
    bool use_anchors)
{
    size_t weight = CalculateCommitmentWeight(num_htlcs, has_to_local, has_to_remote, use_anchors);
    return (weight * feerate_per_kw) / 1000;
}

CAmount CommitmentTxBuilder::CalculateHtlcFee(uint32_t feerate_per_kw, bool is_offered)
{
    // Calculate the fee for one HTLC output on the commitment transaction.
    // This uses the weight of the HTLC output itself (COMMITMENT_TX_WEIGHT_PER_HTLC).
    //
    // BOLT #3: An HTLC is "trimmed" if its value minus fees would be below dust limit.
    // The fee considered is the commitment tx fee share for that HTLC output.
    //
    // For offered HTLCs (we're offering, they need to timeout/claim):
    //   - HTLC-timeout tx weight: 663 (we claim after timeout)
    // For received HTLCs (we received, we need to success/claim):
    //   - HTLC-success tx weight: 703 (we claim with preimage)
    //
    // But for trimming calculation, we use the commitment tx HTLC output weight.

    // Weight of HTLC output on commitment transaction
    size_t htlc_weight = COMMITMENT_TX_WEIGHT_PER_HTLC;

    return (htlc_weight * feerate_per_kw) / 1000;
}

void CommitmentTxBuilder::SortOutputs(std::vector<CTxOut>& outputs,
                                       std::vector<CommitmentOutput>& output_info)
{
    // Create indices for sorting
    std::vector<size_t> indices(outputs.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        indices[i] = i;
    }

    // Sort by amount first, then by script (BIP69)
    std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
        if (outputs[a].nValue != outputs[b].nValue) {
            return outputs[a].nValue < outputs[b].nValue;
        }
        return outputs[a].scriptPubKey < outputs[b].scriptPubKey;
    });

    // Reorder both vectors
    std::vector<CTxOut> sorted_outputs;
    std::vector<CommitmentOutput> sorted_info;

    for (size_t idx : indices) {
        sorted_outputs.push_back(outputs[idx]);
        sorted_info.push_back(output_info[idx]);
    }

    outputs = std::move(sorted_outputs);
    output_info = std::move(sorted_info);
}

// ============================================================================
// SecondStageTxBuilder
// ============================================================================

CTransaction SecondStageTxBuilder::BuildHtlcSuccess(
    const CommitmentOutput& htlc_output,
    const uint256& commitment_txid,
    const uint256& preimage,
    const wallet::CPubKey& local_delayed_pubkey,
    const wallet::CPubKey& revocation_pubkey,
    uint16_t to_self_delay,
    uint32_t feerate_per_kw)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;  // No CLTV for success

    // Input: the HTLC output
    CTxIn input;
    input.prevout = COutPoint(commitment_txid, htlc_output.output_index);
    input.nSequence = 0;  // No CSV on input
    mtx.vin.push_back(input);

    // Output: to_local style (CSV-delayed)
    CScript output_script = HtlcScriptBuilder::BuildHtlcSuccessScript(
        revocation_pubkey, local_delayed_pubkey, to_self_delay);

    uint256 script_hash = HashSHA3(
        std::vector<uint8_t>(output_script.begin(), output_script.end()));
    CScript p2wsh;
    p2wsh << OP_0 << ToByteVector(script_hash);

    CAmount fee = CalculateHtlcTxFee(feerate_per_kw, true);
    CAmount output_value = htlc_output.amount_base - fee;

    CTxOut out;
    out.nValue = output_value;
    out.scriptPubKey = p2wsh;
    mtx.vout.push_back(out);

    return CTransaction(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
}

CTransaction SecondStageTxBuilder::BuildHtlcTimeout(
    const CommitmentOutput& htlc_output,
    const uint256& commitment_txid,
    const wallet::CPubKey& local_delayed_pubkey,
    const wallet::CPubKey& revocation_pubkey,
    uint16_t to_self_delay,
    uint32_t cltv_expiry,
    uint32_t feerate_per_kw)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = cltv_expiry;  // CLTV for timeout

    // Input: the HTLC output
    CTxIn input;
    input.prevout = COutPoint(commitment_txid, htlc_output.output_index);
    input.nSequence = 0;
    mtx.vin.push_back(input);

    // Output: to_local style (CSV-delayed)
    CScript output_script = HtlcScriptBuilder::BuildHtlcTimeoutScript(
        revocation_pubkey, local_delayed_pubkey, to_self_delay);

    uint256 script_hash = HashSHA3(
        std::vector<uint8_t>(output_script.begin(), output_script.end()));
    CScript p2wsh;
    p2wsh << OP_0 << ToByteVector(script_hash);

    CAmount fee = CalculateHtlcTxFee(feerate_per_kw, false);
    CAmount output_value = htlc_output.amount_base - fee;

    CTxOut out;
    out.nValue = output_value;
    out.scriptPubKey = p2wsh;
    mtx.vout.push_back(out);

    return CTransaction(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
}

uint256 SecondStageTxBuilder::ComputeHtlcSighash(
    const CTransaction& tx,
    const CScript& htlc_witness_script,
    CAmount htlc_amount)
{
    return SignatureHash(htlc_witness_script, tx, 0, SIGHASH_ALL, htlc_amount);
}

CAmount SecondStageTxBuilder::CalculateHtlcTxFee(uint32_t feerate_per_kw, bool is_success)
{
    size_t weight = is_success ? HTLC_SUCCESS_WEIGHT : HTLC_TIMEOUT_WEIGHT;
    return (weight * feerate_per_kw) / 1000;
}

// ============================================================================
// PenaltyTxBuilder
// ============================================================================

CTransaction PenaltyTxBuilder::BuildToLocalPenalty(
    const CTransaction& revoked_commitment,
    const CommitmentOutput& to_local_output,
    const uint256& revocation_secret,
    const wallet::CKey& revocation_basepoint_secret,
    const CScript& destination,
    uint32_t feerate_per_kw)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    // Input: to_local output from revoked commitment
    CTxIn input;
    input.prevout = COutPoint(revoked_commitment.GetHash(), to_local_output.output_index);
    input.nSequence = 0xFFFFFFFF;
    mtx.vin.push_back(input);

    // Calculate fee (rough estimate)
    CAmount fee = (500 * feerate_per_kw) / 1000;  // ~500 vbytes
    CAmount output_value = to_local_output.amount_base - fee;

    if (output_value <= 0) {
        return CTransaction();  // Not worth claiming
    }

    CTxOut out;
    out.nValue = output_value;
    out.scriptPubKey = destination;
    mtx.vout.push_back(out);

    // Signing would be done with the derived revocation key
    // which requires both revocation_secret and revocation_basepoint_secret

    return CTransaction(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
}

std::vector<CTransaction> PenaltyTxBuilder::BuildHtlcPenalties(
    const CTransaction& revoked_commitment,
    const std::vector<CommitmentOutput>& htlc_outputs,
    const uint256& revocation_secret,
    const wallet::CKey& revocation_basepoint_secret,
    const CScript& destination,
    uint32_t feerate_per_kw)
{
    std::vector<CTransaction> penalties;

    for (const auto& htlc_output : htlc_outputs) {
        if (htlc_output.type != CommitmentOutputType::OFFERED_HTLC &&
            htlc_output.type != CommitmentOutputType::RECEIVED_HTLC) {
            continue;
        }

        CMutableTransaction mtx;
        mtx.nVersion = 2;
        mtx.nLockTime = 0;

        CTxIn input;
        input.prevout = COutPoint(revoked_commitment.GetHash(), htlc_output.output_index);
        input.nSequence = 0xFFFFFFFF;
        mtx.vin.push_back(input);

        CAmount fee = (400 * feerate_per_kw) / 1000;
        CAmount output_value = htlc_output.amount_base - fee;

        if (output_value <= 0) {
            continue;
        }

        CTxOut out;
        out.nValue = output_value;
        out.scriptPubKey = destination;
        mtx.vout.push_back(out);

        penalties.push_back(CTransaction(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime));
    }

    return penalties;
}

// ============================================================================
// ClosingTxBuilder
// ============================================================================

CTransaction ClosingTxBuilder::Build(
    const FundingInfo& funding,
    const CScript& local_script,
    const CScript& remote_script,
    CAmount local_amount,
    CAmount remote_amount,
    CAmount fee)
{
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    // Input: funding output
    CTxIn input;
    input.prevout = funding.funding_outpoint;
    input.nSequence = 0xFFFFFFFF;
    mtx.vin.push_back(input);

    // Outputs (sorted by script for determinism)
    std::vector<CTxOut> outputs;

    if (local_amount > 0) {
        CTxOut out;
        out.nValue = local_amount;
        out.scriptPubKey = local_script;
        outputs.push_back(out);
    }

    if (remote_amount > 0) {
        CTxOut out;
        out.nValue = remote_amount;
        out.scriptPubKey = remote_script;
        outputs.push_back(out);
    }

    // Sort outputs by script
    std::sort(outputs.begin(), outputs.end(), [](const CTxOut& a, const CTxOut& b) {
        return a.scriptPubKey < b.scriptPubKey;
    });

    mtx.vout = outputs;

    return CTransaction(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);
}

uint256 ClosingTxBuilder::ComputeClosingSighash(
    const CTransaction& tx,
    const CScript& funding_script,
    CAmount funding_amount)
{
    return SignatureHash(funding_script, tx, 0, SIGHASH_ALL, funding_amount);
}

std::optional<CAmount> ClosingTxBuilder::NegotiateFee(
    CAmount our_preference,
    CAmount their_preference,
    CAmount min_fee,
    CAmount max_fee)
{
    // Simple negotiation: take the midpoint
    CAmount midpoint = (our_preference + their_preference) / 2;

    // Clamp to bounds
    if (midpoint < min_fee) {
        midpoint = min_fee;
    }
    if (midpoint > max_fee) {
        midpoint = max_fee;
    }

    // Check if both parties can accept
    if (midpoint >= min_fee && midpoint <= max_fee) {
        return midpoint;
    }

    return std::nullopt;
}

} // namespace lightning
