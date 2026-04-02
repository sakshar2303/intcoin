// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/interactive_tx.h>
#include <crypto/impl/sha3/sha3.h>

#include <algorithm>
#include <unordered_set>

namespace lightning {

const char* InputValidationResultToString(InputValidationResult result) {
    switch (result) {
        case InputValidationResult::VALID: return "valid";
        case InputValidationResult::UTXO_NOT_FOUND: return "utxo_not_found";
        case InputValidationResult::UTXO_SPENT: return "utxo_spent";
        case InputValidationResult::VALUE_MISMATCH: return "value_mismatch";
        case InputValidationResult::SCRIPT_INVALID: return "script_invalid";
        case InputValidationResult::INSUFFICIENT_CONFIRMATIONS: return "insufficient_confirmations";
        case InputValidationResult::DUPLICATE_INPUT: return "duplicate_input";
        default: return "unknown";
    }
}

// ============================================================================
// InteractiveTxState
// ============================================================================

InteractiveTxState::InteractiveTxState(const ChannelId& channel_id, Role role)
    : m_channel_id(channel_id)
    , m_role(role)
{
    // Initiator uses odd serial IDs starting at 1
    // Responder uses even serial IDs starting at 0
    m_next_serial_id = (role == Role::INITIATOR) ? 1 : 0;
    m_state = State::AWAITING_INPUT;
}

uint64_t InteractiveTxState::GetNextSerialId() {
    uint64_t id = m_next_serial_id;
    m_next_serial_id += 2;  // Skip to next same-parity ID
    return id;
}

bool InteractiveTxState::ValidateSerialIdParity(uint64_t serial_id, bool from_remote) const {
    bool is_odd = (serial_id % 2) == 1;
    bool initiator_id = is_odd;

    if (from_remote) {
        // Remote's IDs should be opposite parity to ours
        return (m_role == Role::INITIATOR) ? !initiator_id : initiator_id;
    } else {
        // Our IDs should match our role's parity
        return (m_role == Role::INITIATOR) ? initiator_id : !initiator_id;
    }
}

bool InteractiveTxState::AddInput(uint64_t serial_id, const COutPoint& prevout,
                                   uint32_t sequence, CAmount value, bool is_local) {
    if (m_state == State::BOTH_COMPLETE || m_state == State::ABORTED) {
        return false;
    }

    // Validate serial ID parity
    if (!ValidateSerialIdParity(serial_id, !is_local)) {
        return false;
    }

    // Check for duplicate serial ID
    if (m_inputs.count(serial_id) > 0 || m_outputs.count(serial_id) > 0) {
        return false;
    }

    Input input;
    input.serial_id = serial_id;
    input.prevout = prevout;
    input.sequence = sequence;
    input.value = value;
    input.is_local = is_local;

    m_inputs[serial_id] = input;
    return true;
}

InputValidationResult InteractiveTxState::AddInputWithValidation(
    uint64_t serial_id,
    const COutPoint& prevout,
    uint32_t sequence,
    CAmount claimed_value,
    bool is_local,
    const UTXOLookupCallback& utxo_lookup)
{
    if (m_state == State::BOTH_COMPLETE || m_state == State::ABORTED) {
        return InputValidationResult::SCRIPT_INVALID;  // Invalid state
    }

    // Validate serial ID parity
    if (!ValidateSerialIdParity(serial_id, !is_local)) {
        return InputValidationResult::SCRIPT_INVALID;
    }

    // Check for duplicate serial ID
    if (m_inputs.count(serial_id) > 0 || m_outputs.count(serial_id) > 0) {
        return InputValidationResult::DUPLICATE_INPUT;
    }

    // Check for duplicate prevout (same UTXO used twice)
    for (const auto& [existing_id, existing_input] : m_inputs) {
        if (existing_input.prevout == prevout) {
            return InputValidationResult::DUPLICATE_INPUT;
        }
    }

    // Validate UTXO
    UTXOInfo utxo = utxo_lookup(prevout);

    if (!utxo.exists) {
        return InputValidationResult::UTXO_NOT_FOUND;
    }

    if (utxo.is_spent) {
        return InputValidationResult::UTXO_SPENT;
    }

    // Verify claimed value matches actual UTXO value
    if (utxo.value != claimed_value) {
        return InputValidationResult::VALUE_MISMATCH;
    }

    // Check confirmation depth
    if (utxo.confirmation_depth < m_min_confirmations) {
        return InputValidationResult::INSUFFICIENT_CONFIRMATIONS;
    }

    // Validate script is standard and spendable
    if (utxo.scriptPubKey.empty()) {
        return InputValidationResult::SCRIPT_INVALID;
    }

    // Input is valid, add it
    Input input;
    input.serial_id = serial_id;
    input.prevout = prevout;
    input.sequence = sequence;
    input.value = utxo.value;  // Use verified value, not claimed
    input.is_local = is_local;

    m_inputs[serial_id] = input;
    return InputValidationResult::VALID;
}

bool InteractiveTxState::ValidateRemoteInputs(
    const UTXOLookupCallback& utxo_lookup,
    std::string& error) const
{
    // Track all prevouts to detect duplicates
    std::unordered_set<std::string> seen_prevouts;

    for (const auto& [serial_id, input] : m_inputs) {
        // Create unique key for prevout
        std::string prevout_key = input.prevout.hash.ToString() + ":" +
                                  std::to_string(input.prevout.n);

        if (seen_prevouts.count(prevout_key) > 0) {
            error = "Duplicate prevout: " + prevout_key;
            return false;
        }
        seen_prevouts.insert(prevout_key);

        // Only validate remote inputs (we trust our own)
        if (input.is_local) {
            continue;
        }

        UTXOInfo utxo = utxo_lookup(input.prevout);

        if (!utxo.exists) {
            error = "Remote input UTXO not found: " + prevout_key;
            return false;
        }

        if (utxo.is_spent) {
            error = "Remote input UTXO already spent: " + prevout_key;
            return false;
        }

        if (utxo.value != input.value) {
            error = "Remote input value mismatch for " + prevout_key +
                    ": claimed " + std::to_string(input.value) +
                    " but UTXO has " + std::to_string(utxo.value);
            return false;
        }

        if (utxo.confirmation_depth < m_min_confirmations) {
            error = "Remote input insufficient confirmations for " + prevout_key;
            return false;
        }
    }

    return true;
}

bool InteractiveTxState::HasDuplicateInputs() const {
    std::unordered_set<std::string> seen_prevouts;

    for (const auto& [serial_id, input] : m_inputs) {
        std::string prevout_key = input.prevout.hash.ToString() + ":" +
                                  std::to_string(input.prevout.n);

        if (seen_prevouts.count(prevout_key) > 0) {
            return true;
        }
        seen_prevouts.insert(prevout_key);
    }

    return false;
}

bool InteractiveTxState::AddOutput(uint64_t serial_id, CAmount amount,
                                    const CScript& script, bool is_local) {
    if (m_state == State::BOTH_COMPLETE || m_state == State::ABORTED) {
        return false;
    }

    // Validate serial ID parity
    if (!ValidateSerialIdParity(serial_id, !is_local)) {
        return false;
    }

    // Check for duplicate serial ID
    if (m_inputs.count(serial_id) > 0 || m_outputs.count(serial_id) > 0) {
        return false;
    }

    Output output;
    output.serial_id = serial_id;
    output.amount = amount;
    output.script = script;
    output.is_local = is_local;
    output.is_funding_output = false;

    m_outputs[serial_id] = output;
    return true;
}

bool InteractiveTxState::RemoveInput(uint64_t serial_id) {
    if (m_state == State::BOTH_COMPLETE || m_state == State::ABORTED) {
        return false;
    }
    return m_inputs.erase(serial_id) > 0;
}

bool InteractiveTxState::RemoveOutput(uint64_t serial_id) {
    if (m_state == State::BOTH_COMPLETE || m_state == State::ABORTED) {
        return false;
    }
    return m_outputs.erase(serial_id) > 0;
}

void InteractiveTxState::SetLocalComplete() {
    m_local_complete = true;
    if (m_remote_complete) {
        m_state = State::BOTH_COMPLETE;
    } else {
        m_state = State::SENT_COMPLETE;
    }
}

void InteractiveTxState::SetRemoteComplete() {
    m_remote_complete = true;
    if (m_local_complete) {
        m_state = State::BOTH_COMPLETE;
    } else {
        m_state = State::RECEIVED_COMPLETE;
    }
}

void InteractiveTxState::SetFundingOutput(uint64_t serial_id, CAmount amount, const CScript& script) {
    // Find or create the funding output
    auto it = m_outputs.find(serial_id);
    if (it != m_outputs.end()) {
        it->second.is_funding_output = true;
    } else {
        Output output;
        output.serial_id = serial_id;
        output.amount = amount;
        output.script = script;
        output.is_local = true;
        output.is_funding_output = true;
        m_outputs[serial_id] = output;
    }
    m_funding_serial_id = serial_id;
}

CMutableTransaction InteractiveTxState::BuildTransaction() const {
    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = m_locktime;

    // Collect and sort serial IDs for deterministic ordering
    std::vector<uint64_t> input_ids;
    input_ids.reserve(m_inputs.size());
    for (const auto& [serial_id, input] : m_inputs) {
        input_ids.push_back(serial_id);
    }
    std::sort(input_ids.begin(), input_ids.end());

    for (uint64_t serial_id : input_ids) {
        const auto& input = m_inputs.at(serial_id);
        tx.vin.emplace_back(input.prevout, CScript(), input.sequence);
    }

    // Collect and sort output serial IDs
    std::vector<uint64_t> output_ids;
    output_ids.reserve(m_outputs.size());
    for (const auto& [serial_id, output] : m_outputs) {
        output_ids.push_back(serial_id);
    }
    std::sort(output_ids.begin(), output_ids.end());

    for (uint64_t serial_id : output_ids) {
        const auto& output = m_outputs.at(serial_id);
        tx.vout.emplace_back(output.amount, output.script);
    }

    return tx;
}

uint256 InteractiveTxState::GetTxId() const {
    CMutableTransaction tx = BuildTransaction();
    return tx.GetHash();
}

void InteractiveTxState::AddWitness(uint64_t serial_id, const std::vector<uint8_t>& witness) {
    auto it = m_inputs.find(serial_id);
    if (it != m_inputs.end()) {
        it->second.witness = witness;
    }
}

bool InteractiveTxState::AllInputsSigned() const {
    for (const auto& [serial_id, input] : m_inputs) {
        if (input.witness.empty()) {
            return false;
        }
    }
    return !m_inputs.empty();
}

CAmount InteractiveTxState::GetTotalInputValue() const {
    CAmount total = 0;
    for (const auto& [serial_id, input] : m_inputs) {
        total += input.value;
    }
    return total;
}

CAmount InteractiveTxState::GetTotalOutputValue() const {
    CAmount total = 0;
    for (const auto& [serial_id, output] : m_outputs) {
        total += output.amount;
    }
    return total;
}

CAmount InteractiveTxState::GetFee() const {
    return GetTotalInputValue() - GetTotalOutputValue();
}

CAmount InteractiveTxState::GetLocalContribution() const {
    CAmount input_total = 0;
    CAmount output_total = 0;

    for (const auto& [serial_id, input] : m_inputs) {
        if (input.is_local) {
            input_total += input.value;
        }
    }

    for (const auto& [serial_id, output] : m_outputs) {
        if (output.is_local && !output.is_funding_output) {
            output_total += output.amount;
        }
    }

    return input_total - output_total;
}

CAmount InteractiveTxState::GetRemoteContribution() const {
    CAmount input_total = 0;
    CAmount output_total = 0;

    for (const auto& [serial_id, input] : m_inputs) {
        if (!input.is_local) {
            input_total += input.value;
        }
    }

    for (const auto& [serial_id, output] : m_outputs) {
        if (!output.is_local && !output.is_funding_output) {
            output_total += output.amount;
        }
    }

    return input_total - output_total;
}

bool InteractiveTxState::Validate(std::string& error) const {
    // Must have at least one input and one output
    if (m_inputs.empty()) {
        error = "No inputs";
        return false;
    }

    if (m_outputs.empty()) {
        error = "No outputs";
        return false;
    }

    // Total inputs must cover total outputs
    CAmount total_in = GetTotalInputValue();
    CAmount total_out = GetTotalOutputValue();

    if (total_in < total_out) {
        error = "Inputs insufficient for outputs";
        return false;
    }

    // Fee must be positive
    CAmount fee = total_in - total_out;
    if (fee <= 0) {
        error = "Fee must be positive";
        return false;
    }

    // Must have a funding output for channel opens/splices
    bool has_funding = false;
    for (const auto& [serial_id, output] : m_outputs) {
        if (output.is_funding_output) {
            has_funding = true;
            break;
        }
    }

    if (!has_funding && m_funding_serial_id.has_value()) {
        error = "Missing funding output";
        return false;
    }

    return true;
}

void InteractiveTxState::Abort(const std::string& reason) {
    m_state = State::ABORTED;
    m_abort_reason = reason;
}

void InteractiveTxState::ResetForRbf(uint32_t new_locktime, uint32_t new_feerate) {
    m_locktime = new_locktime;
    m_feerate_per_kw = new_feerate;
    m_local_complete = false;
    m_remote_complete = false;
    m_state = State::AWAITING_INPUT;

    // Clear witnesses but keep inputs/outputs
    for (auto& [serial_id, input] : m_inputs) {
        input.witness.clear();
    }
}

// ============================================================================
// SpliceState
// ============================================================================

SpliceState::SpliceState(const ChannelId& channel_id, bool is_initiator)
    : m_channel_id(channel_id)
    , m_tx_state(channel_id, is_initiator ? InteractiveTxState::Role::INITIATOR
                                          : InteractiveTxState::Role::RESPONDER)
{
}

void SpliceState::InitiateIn(CAmount our_contribution, uint32_t feerate) {
    m_our_contribution = our_contribution;
    m_tx_state.SetFeerate(feerate);
    m_phase = Phase::INITIATED;
}

void SpliceState::AcceptSplice(CAmount our_contribution) {
    m_our_contribution = our_contribution;
    m_phase = Phase::ACKNOWLEDGED;
}

void SpliceState::SetBroadcast(const uint256& txid) {
    m_splice_txid = txid;
    m_phase = Phase::AWAITING_CONFIRM;
}

void SpliceState::SetLocalLocked() {
    m_local_locked = true;
    if (m_remote_locked) {
        m_phase = Phase::LOCKED;
    }
}

void SpliceState::SetRemoteLocked() {
    m_remote_locked = true;
    if (m_local_locked) {
        m_phase = Phase::LOCKED;
    }
}

// ============================================================================
// Fee Validation and Adjustment
// ============================================================================

const char* FeeValidationResultToString(FeeValidationResult result) {
    switch (result) {
        case FeeValidationResult::VALID: return "valid";
        case FeeValidationResult::INSUFFICIENT_INPUTS: return "insufficient_inputs";
        case FeeValidationResult::FEE_TOO_LOW: return "fee_too_low";
        case FeeValidationResult::FEE_TOO_HIGH: return "fee_too_high";
        case FeeValidationResult::UNFAIR_CONTRIBUTION: return "unfair_contribution";
        case FeeValidationResult::INVALID_CHANGE_OUTPUT: return "invalid_change_output";
        case FeeValidationResult::OVERFLOW_ERROR: return "overflow_error";
        default: return "unknown";
    }
}

FeeValidationResult ValidateTxFees(
    const InteractiveTxState& state,
    const FeeValidationConfig& config,
    std::string& error)
{
    // Get totals
    CAmount total_inputs = state.GetTotalInputValue();
    CAmount total_outputs = state.GetTotalOutputValue();

    // Check for overflow - inputs and outputs must be in valid money range
    if (!MoneyRange(total_inputs) || !MoneyRange(total_outputs)) {
        error = "Input or output total out of valid range";
        return FeeValidationResult::OVERFLOW_ERROR;
    }

    // Total inputs must cover outputs
    if (total_inputs < total_outputs) {
        error = "Total inputs (" + std::to_string(total_inputs) +
                ") less than total outputs (" + std::to_string(total_outputs) + ")";
        return FeeValidationResult::INSUFFICIENT_INPUTS;
    }

    CAmount fee = total_inputs - total_outputs;

    // Fee must be positive
    if (fee <= 0) {
        error = "Transaction fee must be positive";
        return FeeValidationResult::FEE_TOO_LOW;
    }

    // Estimate transaction weight for fee rate calculation
    // Base weight: 4 * (10 + nInputs*148 + nOutputs*34)
    // For INTcoin with Dilithium signatures, witness is ~4627 bytes per input
    const auto& inputs = state.GetInputs();
    const auto& outputs = state.GetOutputs();

    size_t base_size = 10;  // Version (4) + locktime (4) + varint overhead (2)
    base_size += inputs.size() * 41;  // prevout(36) + scriptSig len(1) + sequence(4)
    base_size += outputs.size() * 43; // value(8) + script len(1) + typical script(34)

    // Witness weight: each Dilithium signature is ~4627 bytes
    size_t witness_weight = inputs.size() * (4627 + 2592 + 10);  // sig + pubkey + overhead

    // Total weight = base_size * 4 + witness_weight (SegWit-style calculation)
    size_t tx_weight = base_size * 4 + witness_weight;

    // Calculate required minimum fee based on feerate
    // fee_required = (weight * feerate_per_kw) / 1000
    CAmount min_fee = (static_cast<CAmount>(tx_weight) * config.min_feerate_per_kw) / 1000;

    if (fee < min_fee) {
        error = "Fee " + std::to_string(fee) + " below minimum " +
                std::to_string(min_fee) + " for weight " + std::to_string(tx_weight) +
                " at feerate " + std::to_string(config.min_feerate_per_kw) + "/kw";
        return FeeValidationResult::FEE_TOO_LOW;
    }

    // Check fee isn't unreasonably high (protection against fee griefing)
    CAmount max_fee = (static_cast<CAmount>(tx_weight) * config.max_feerate_per_kw) / 1000;

    if (fee > max_fee) {
        error = "Fee " + std::to_string(fee) + " exceeds maximum " +
                std::to_string(max_fee) + " for weight " + std::to_string(tx_weight);
        return FeeValidationResult::FEE_TOO_HIGH;
    }

    // Validate fair fee contribution if required
    if (config.require_fair_split && inputs.size() > 0) {
        CAmount local_inputs = 0;
        CAmount remote_inputs = 0;
        CAmount local_outputs = 0;
        CAmount remote_outputs = 0;

        for (const auto& [serial_id, input] : inputs) {
            if (input.is_local) {
                local_inputs += input.value;
            } else {
                remote_inputs += input.value;
            }
        }

        for (const auto& [serial_id, output] : outputs) {
            // Don't count funding output in fairness calculation
            if (output.is_funding_output) continue;

            if (output.is_local) {
                local_outputs += output.amount;
            } else {
                remote_outputs += output.amount;
            }
        }

        // Calculate each party's implied fee contribution
        // Local fee = local_inputs - local_outputs (positive = paying fee)
        CAmount local_contribution = local_inputs - local_outputs;
        CAmount remote_contribution = remote_inputs - remote_outputs;

        // Get funding output amount (shared contribution)
        CAmount funding_amount = 0;
        for (const auto& [serial_id, output] : outputs) {
            if (output.is_funding_output) {
                funding_amount = output.amount;
                break;
            }
        }
        (void)funding_amount;  // May be used in future fee validation

        // Subtract funding contributions to get pure fee payments
        CAmount local_fee_payment = local_contribution;
        CAmount remote_fee_payment = remote_contribution;

        // Total contributed to funding
        CAmount total_funding_contribution = local_fee_payment + remote_fee_payment - fee;
        (void)total_funding_contribution;  // For debugging/logging

        // If one party is funding more, adjust their fee payment expectation
        // Fair fee split is proportional to input contribution
        if (total_inputs > 0) {
            double local_ratio = static_cast<double>(local_inputs) / static_cast<double>(total_inputs);
            CAmount fair_local_fee = static_cast<CAmount>(fee * local_ratio);

            // Check if local is paying way more than their fair share
            // Allow some tolerance (up to max_fee_proportion of total fee)
            CAmount max_local_fee = static_cast<CAmount>(fee * config.max_fee_proportion);

            // NOLINTNEXTLINE(readability-simplify-boolean-expr) lgtm[cpp/constant-comparison]: remote_inputs can be 0
            if (local_fee_payment > max_local_fee && remote_inputs > 0) {
                error = "Local party paying " + std::to_string(local_fee_payment) +
                        " in fees, which exceeds fair maximum of " + std::to_string(max_local_fee) +
                        " (fair share would be ~" + std::to_string(fair_local_fee) + ")";
                return FeeValidationResult::UNFAIR_CONTRIBUTION;
            }
        }
    }

    return FeeValidationResult::VALID;
}

FeeAdjustmentProposal ProposeFeeAdjustment(
    const InteractiveTxState& state,
    uint32_t target_feerate_per_kw,
    bool local_can_add_inputs,
    bool remote_can_add_inputs)
{
    FeeAdjustmentProposal proposal;

    // Calculate current fee and required fee
    const auto& inputs = state.GetInputs();
    const auto& outputs = state.GetOutputs();

    CAmount total_inputs = state.GetTotalInputValue();
    CAmount total_outputs = state.GetTotalOutputValue();

    proposal.current_fee = total_inputs - total_outputs;

    // Calculate transaction weight
    size_t base_size = 10 + inputs.size() * 41 + outputs.size() * 43;
    size_t witness_weight = inputs.size() * (4627 + 2592 + 10);
    size_t tx_weight = base_size * 4 + witness_weight;

    proposal.required_fee = (static_cast<CAmount>(tx_weight) * target_feerate_per_kw) / 1000;
    proposal.fee_delta = proposal.required_fee - proposal.current_fee;

    if (proposal.fee_delta <= 0) {
        // Current fee is already sufficient
        proposal.reason = "Current fee is sufficient";
        return proposal;
    }

    // Calculate fair split of the fee delta
    CAmount local_inputs = 0;
    CAmount remote_inputs = 0;

    for (const auto& [serial_id, input] : inputs) {
        if (input.is_local) {
            local_inputs += input.value;
        } else {
            remote_inputs += input.value;
        }
    }
    (void)remote_inputs;  // May be used in future for remote ratio calculation

    // Proportional split based on input contribution
    double local_ratio = (total_inputs > 0) ?
        static_cast<double>(local_inputs) / static_cast<double>(total_inputs) : 0.5;

    proposal.local_adjustment = static_cast<CAmount>(proposal.fee_delta * local_ratio);
    proposal.remote_adjustment = proposal.fee_delta - proposal.local_adjustment;

    // Check if we can cover our share by reducing change output
    CAmount local_change_available = 0;
    for (const auto& [serial_id, output] : outputs) {
        if (output.is_local && !output.is_funding_output) {
            // This is likely a change output
            local_change_available += output.amount;
        }
    }

    // Leave dust_limit in change output
    const CAmount dust_limit = 354;
    if (local_change_available > dust_limit + proposal.local_adjustment) {
        proposal.can_reduce_change = true;
        proposal.reason = "Can cover fee by reducing change output by " +
                          std::to_string(proposal.local_adjustment);
    } else if (local_can_add_inputs) {
        proposal.requires_new_inputs = true;
        proposal.reason = "Need to add inputs to cover additional " +
                          std::to_string(proposal.local_adjustment) + " in fees";
    } else {
        proposal.reason = "Cannot cover fee increase - need remote to contribute more or abort";
    }

    return proposal;
}

InputValueValidation ValidateInputValues(
    const InteractiveTxState& state,
    const UTXOLookupCallback& utxo_lookup)
{
    InputValueValidation result;
    result.valid = true;

    const auto& inputs = state.GetInputs();

    for (const auto& [serial_id, input] : inputs) {
        // Look up actual UTXO value
        UTXOInfo utxo = utxo_lookup(input.prevout);

        if (!utxo.exists) {
            result.valid = false;
            result.mismatched_inputs.push_back(serial_id);
            result.error = "Input " + std::to_string(serial_id) + " references non-existent UTXO";
            continue;
        }

        if (utxo.is_spent) {
            result.valid = false;
            result.mismatched_inputs.push_back(serial_id);
            result.error = "Input " + std::to_string(serial_id) + " references already-spent UTXO";
            continue;
        }

        result.total_claimed += input.value;
        result.total_actual += utxo.value;

        // Check for value mismatch
        if (input.value != utxo.value) {
            result.valid = false;
            result.mismatched_inputs.push_back(serial_id);

            if (input.value > utxo.value) {
                // Inflation attack: claiming more than UTXO contains
                result.error = "Input " + std::to_string(serial_id) +
                              " claims value " + std::to_string(input.value) +
                              " but UTXO only contains " + std::to_string(utxo.value) +
                              " (inflation attack detected)";
            } else {
                // Under-claiming value (unusual but not an attack)
                result.error = "Input " + std::to_string(serial_id) +
                              " claims value " + std::to_string(input.value) +
                              " but UTXO contains " + std::to_string(utxo.value);
            }
        }
    }

    // Calculate total inflation (positive = attack, negative = under-claim)
    result.inflation_amount = result.total_claimed - result.total_actual;

    if (result.inflation_amount > 0 && result.valid) {
        // This shouldn't happen if we caught all mismatches, but double check
        result.valid = false;
        result.error = "Total claimed value exceeds actual UTXO values by " +
                      std::to_string(result.inflation_amount);
    }

    return result;
}

bool ValidateChangeOutputs(
    const InteractiveTxState& state,
    CAmount expected_local_change,
    CAmount expected_remote_change,
    CAmount dust_limit,
    std::string& error)
{
    const auto& outputs = state.GetOutputs();

    CAmount actual_local_change = 0;
    CAmount actual_remote_change = 0;

    for (const auto& [serial_id, output] : outputs) {
        // Skip funding output
        if (output.is_funding_output) continue;

        if (output.is_local) {
            actual_local_change += output.amount;
        } else {
            actual_remote_change += output.amount;
        }
    }

    // Validate local change (we know what we expect)
    if (expected_local_change >= dust_limit) {
        if (actual_local_change != expected_local_change) {
            error = "Local change output mismatch: expected " +
                    std::to_string(expected_local_change) + " but got " +
                    std::to_string(actual_local_change);
            return false;
        }
    } else if (expected_local_change > 0 && expected_local_change < dust_limit) {
        // Change below dust should be added to fee
        if (actual_local_change > 0) {
            error = "Local change " + std::to_string(expected_local_change) +
                    " is below dust limit, should not have change output";
            return false;
        }
    }

    // Validate remote change if we know the expectation
    if (expected_remote_change > 0) {
        if (expected_remote_change >= dust_limit) {
            if (actual_remote_change != expected_remote_change) {
                error = "Remote change output mismatch: expected " +
                        std::to_string(expected_remote_change) + " but got " +
                        std::to_string(actual_remote_change);
                return false;
            }
        }
    }

    // Check all outputs are above dust
    for (const auto& [serial_id, output] : outputs) {
        if (output.amount < dust_limit && output.amount > 0) {
            error = "Output " + std::to_string(serial_id) + " with amount " +
                    std::to_string(output.amount) + " is below dust limit " +
                    std::to_string(dust_limit);
            return false;
        }
    }

    return true;
}

bool CompleteFinalTx(
    InteractiveTxState& state,
    const UTXOLookupCallback& utxo_lookup,
    const FeeValidationConfig& config,
    CMutableTransaction& final_tx,
    std::string& error)
{
    // Verify state is ready
    if (!state.BothComplete()) {
        error = "Transaction construction not complete - both parties must send tx_complete";
        return false;
    }

    // Step 1: Validate all inputs
    std::string validation_error;
    if (!state.ValidateRemoteInputs(utxo_lookup, validation_error)) {
        error = "Input validation failed: " + validation_error;
        return false;
    }

    // Step 2: Validate input values (detect inflation attacks)
    InputValueValidation value_validation = ValidateInputValues(state, utxo_lookup);
    if (!value_validation.valid) {
        error = "Input value validation failed: " + value_validation.error;
        return false;
    }

    // Step 3: Validate transaction fees
    FeeValidationResult fee_result = ValidateTxFees(state, config, error);
    if (fee_result != FeeValidationResult::VALID) {
        // Error message already set by ValidateTxFees
        return false;
    }

    // Step 4: Basic transaction validation
    if (!state.Validate(validation_error)) {
        error = "Transaction validation failed: " + validation_error;
        return false;
    }

    // Step 5: Build the final transaction
    final_tx = state.BuildTransaction();

    // Verify the built transaction
    if (final_tx.vin.empty()) {
        error = "Built transaction has no inputs";
        return false;
    }

    if (final_tx.vout.empty()) {
        error = "Built transaction has no outputs";
        return false;
    }

    // Verify transaction serializes correctly
    CTransaction ctx(
        std::vector<CTxIn>(final_tx.vin.begin(), final_tx.vin.end()),
        std::vector<CTxOut>(final_tx.vout.begin(), final_tx.vout.end()),
        final_tx.nVersion, final_tx.nLockTime);
    if (ctx.GetHash().IsNull()) {
        error = "Transaction hash computation failed";
        return false;
    }

    return true;
}

bool HandleFeeDisagreement(
    const InteractiveTxState& state,
    uint32_t their_proposed_feerate,
    uint32_t our_min_acceptable,
    uint32_t our_max_acceptable,
    bool& should_abort,
    std::string& abort_reason,
    uint32_t& counter_feerate)
{
    should_abort = false;

    // Check if their proposal is within our acceptable range
    if (their_proposed_feerate >= our_min_acceptable &&
        their_proposed_feerate <= our_max_acceptable) {
        // Accept their proposal
        counter_feerate = their_proposed_feerate;
        return true;
    }

    // Their proposal is outside our range
    if (their_proposed_feerate < our_min_acceptable) {
        // They want lower fee than we accept
        // Counter with our minimum, or abort if they're being unreasonable
        if (their_proposed_feerate * 2 < our_min_acceptable) {
            // Their proposal is less than half our minimum - abort
            should_abort = true;
            abort_reason = "Proposed feerate " + std::to_string(their_proposed_feerate) +
                          " is unacceptably low (our minimum: " +
                          std::to_string(our_min_acceptable) + ")";
            return true;
        }

        // Counter with our minimum
        counter_feerate = our_min_acceptable;
        return true;
    }

    // They want higher fee than we accept
    if (their_proposed_feerate > our_max_acceptable) {
        if (their_proposed_feerate > our_max_acceptable * 2) {
            // Their proposal is more than double our maximum - abort
            should_abort = true;
            abort_reason = "Proposed feerate " + std::to_string(their_proposed_feerate) +
                          " is unacceptably high (our maximum: " +
                          std::to_string(our_max_acceptable) + ")";
            return true;
        }

        // Counter with our maximum
        counter_feerate = our_max_acceptable;
        return true;
    }

    return false;
}

CAmount CalculateRbfMinFee(
    CAmount original_fee,
    size_t original_weight,
    size_t new_weight,
    CAmount min_fee_increase,
    uint32_t required_feerate)
{
    // RBF rule: new fee must be higher than original
    CAmount min_fee_by_rbf = original_fee + min_fee_increase;

    // Also must meet minimum feerate
    CAmount min_fee_by_rate = (static_cast<CAmount>(new_weight) * required_feerate) / 1000;

    // Return the higher requirement
    return std::max(min_fee_by_rbf, min_fee_by_rate);
}

} // namespace lightning
