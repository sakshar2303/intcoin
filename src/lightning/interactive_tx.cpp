// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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

} // namespace lightning
