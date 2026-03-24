// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <lightning/state_machine.h>
#include <crypto/impl/sha3/sha3.h>

namespace lightning {

// ============================================================================
// ChannelStateMachine
// ============================================================================

ChannelStateMachine::ChannelStateMachine()
{
    InitializeTransitions();
}

void ChannelStateMachine::InitializeTransitions()
{
    // Define all valid state transitions per BOLT #2

    // Opening phase transitions
    m_transitions[{ChannelState::NONE, StateEvent::SEND_OPEN_CHANNEL}] = ChannelState::INIT_SENT;
    m_transitions[{ChannelState::NONE, StateEvent::RECV_OPEN_CHANNEL}] = ChannelState::INIT_RECEIVED;

    m_transitions[{ChannelState::INIT_RECEIVED, StateEvent::SEND_ACCEPT_CHANNEL}] = ChannelState::ACCEPT_SENT;
    m_transitions[{ChannelState::INIT_SENT, StateEvent::RECV_ACCEPT_CHANNEL}] = ChannelState::ACCEPT_RECEIVED;

    m_transitions[{ChannelState::ACCEPT_RECEIVED, StateEvent::SEND_FUNDING_CREATED}] = ChannelState::FUNDING_CREATED;
    m_transitions[{ChannelState::ACCEPT_SENT, StateEvent::RECV_FUNDING_CREATED}] = ChannelState::FUNDING_CREATED;

    m_transitions[{ChannelState::FUNDING_CREATED, StateEvent::SEND_FUNDING_SIGNED}] = ChannelState::FUNDING_SIGNED;
    m_transitions[{ChannelState::FUNDING_CREATED, StateEvent::RECV_FUNDING_SIGNED}] = ChannelState::FUNDING_SIGNED;

    m_transitions[{ChannelState::FUNDING_SIGNED, StateEvent::FUNDING_CONFIRMED}] = ChannelState::AWAITING_FUNDING_DEPTH;
    m_transitions[{ChannelState::AWAITING_FUNDING_DEPTH, StateEvent::SEND_CHANNEL_READY}] = ChannelState::AWAITING_FUNDING_DEPTH;
    m_transitions[{ChannelState::AWAITING_FUNDING_DEPTH, StateEvent::RECV_CHANNEL_READY}] = ChannelState::NORMAL;

    // Allow reorg handling
    m_transitions[{ChannelState::NORMAL, StateEvent::FUNDING_UNCONFIRMED}] = ChannelState::AWAITING_FUNDING_DEPTH;

    // Normal operation - these don't change state but are valid events
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_UPDATE_ADD_HTLC}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_UPDATE_ADD_HTLC}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_UPDATE_FULFILL_HTLC}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_UPDATE_FULFILL_HTLC}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_UPDATE_FAIL_HTLC}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_UPDATE_FAIL_HTLC}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_COMMITMENT_SIGNED}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_COMMITMENT_SIGNED}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_REVOKE_AND_ACK}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_REVOKE_AND_ACK}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_UPDATE_FEE}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_UPDATE_FEE}] = ChannelState::NORMAL;

    // Shutdown transitions
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_SHUTDOWN}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_SHUTDOWN}] = ChannelState::SHUTDOWN_RECEIVED;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::RECV_SHUTDOWN}] = ChannelState::CLOSING_NEGOTIATION;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::SEND_SHUTDOWN}] = ChannelState::CLOSING_NEGOTIATION;

    // Allow HTLC resolution during shutdown
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::RECV_UPDATE_FULFILL_HTLC}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::RECV_UPDATE_FAIL_HTLC}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::RECV_COMMITMENT_SIGNED}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::SEND_REVOKE_AND_ACK}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::RECV_REVOKE_AND_ACK}] = ChannelState::SHUTDOWN_SENT;

    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::SEND_UPDATE_FULFILL_HTLC}] = ChannelState::SHUTDOWN_RECEIVED;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::SEND_UPDATE_FAIL_HTLC}] = ChannelState::SHUTDOWN_RECEIVED;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::SEND_COMMITMENT_SIGNED}] = ChannelState::SHUTDOWN_RECEIVED;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::RECV_REVOKE_AND_ACK}] = ChannelState::SHUTDOWN_RECEIVED;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::SEND_REVOKE_AND_ACK}] = ChannelState::SHUTDOWN_RECEIVED;

    // Closing negotiation
    m_transitions[{ChannelState::CLOSING_NEGOTIATION, StateEvent::SEND_CLOSING_SIGNED}] = ChannelState::CLOSING_NEGOTIATION;
    m_transitions[{ChannelState::CLOSING_NEGOTIATION, StateEvent::RECV_CLOSING_SIGNED}] = ChannelState::CLOSING_NEGOTIATION;
    m_transitions[{ChannelState::CLOSING_NEGOTIATION, StateEvent::CLOSING_COMPLETE}] = ChannelState::CLOSING_SIGNED;
    m_transitions[{ChannelState::CLOSING_SIGNED, StateEvent::CLOSING_COMPLETE}] = ChannelState::CLOSED;

    // Force close from any operational state
    m_transitions[{ChannelState::NORMAL, StateEvent::FORCE_CLOSE}] = ChannelState::FORCE_CLOSED;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::FORCE_CLOSE}] = ChannelState::FORCE_CLOSED;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::FORCE_CLOSE}] = ChannelState::FORCE_CLOSED;
    m_transitions[{ChannelState::CLOSING_NEGOTIATION, StateEvent::FORCE_CLOSE}] = ChannelState::FORCE_CLOSED;

    // Breach detection
    m_transitions[{ChannelState::NORMAL, StateEvent::BREACH_DETECTED}] = ChannelState::BREACHED;
    m_transitions[{ChannelState::FORCE_CLOSED, StateEvent::BREACH_DETECTED}] = ChannelState::BREACHED;

    // Error handling
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_ERROR}] = ChannelState::FORCE_CLOSED;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_ERROR}] = ChannelState::FORCE_CLOSED;

    // Funding timeout
    m_transitions[{ChannelState::FUNDING_SIGNED, StateEvent::FUNDING_TIMEOUT}] = ChannelState::ABANDONED;
    m_transitions[{ChannelState::AWAITING_FUNDING_DEPTH, StateEvent::FUNDING_TIMEOUT}] = ChannelState::ABANDONED;

    // Reestablishment - valid from any operational state
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_CHANNEL_REESTABLISH}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_CHANNEL_REESTABLISH}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::SEND_CHANNEL_REESTABLISH}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::SHUTDOWN_SENT, StateEvent::RECV_CHANNEL_REESTABLISH}] = ChannelState::SHUTDOWN_SENT;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::SEND_CHANNEL_REESTABLISH}] = ChannelState::SHUTDOWN_RECEIVED;
    m_transitions[{ChannelState::SHUTDOWN_RECEIVED, StateEvent::RECV_CHANNEL_REESTABLISH}] = ChannelState::SHUTDOWN_RECEIVED;

    // Splicing - only from NORMAL state
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_SPLICE_INIT}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_SPLICE_INIT}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_SPLICE_ACK}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_SPLICE_ACK}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SPLICE_CONFIRMED}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::SEND_SPLICE_LOCKED}] = ChannelState::NORMAL;
    m_transitions[{ChannelState::NORMAL, StateEvent::RECV_SPLICE_LOCKED}] = ChannelState::NORMAL;

    // Terminal states
    m_terminal_states = {
        ChannelState::CLOSED,
        ChannelState::FORCE_CLOSED,
        ChannelState::BREACHED,
        ChannelState::ABANDONED
    };

    // Operational states (can process HTLCs/updates)
    m_operational_states = {
        ChannelState::NORMAL,
        ChannelState::SHUTDOWN_SENT,
        ChannelState::SHUTDOWN_RECEIVED
    };
}

TransitionResult ChannelStateMachine::ValidateTransition(
    ChannelState current_state,
    StateEvent event) const
{
    if (IsTerminalState(current_state)) {
        return TransitionResult::INVALID_STATE;
    }

    TransitionKey key{current_state, event};
    auto it = m_transitions.find(key);

    if (it == m_transitions.end()) {
        return TransitionResult::INVALID_TRANSITION;
    }

    if (it->second == current_state) {
        return TransitionResult::ALREADY_IN_STATE;
    }

    return TransitionResult::OK;
}

std::optional<ChannelState> ChannelStateMachine::GetTargetState(
    ChannelState current_state,
    StateEvent event) const
{
    TransitionKey key{current_state, event};
    auto it = m_transitions.find(key);

    if (it == m_transitions.end()) {
        return std::nullopt;
    }

    return it->second;
}

std::vector<StateEvent> ChannelStateMachine::GetValidEvents(ChannelState state) const
{
    std::vector<StateEvent> events;

    for (const auto& [key, target] : m_transitions) {
        if (key.state == state) {
            events.push_back(key.event);
        }
    }

    return events;
}

bool ChannelStateMachine::IsTerminalState(ChannelState state) const
{
    return m_terminal_states.count(state) > 0;
}

bool ChannelStateMachine::IsOperationalState(ChannelState state) const
{
    return m_operational_states.count(state) > 0;
}

const char* ChannelStateMachine::GetStateName(ChannelState state)
{
    switch (state) {
        case ChannelState::NONE: return "NONE";
        case ChannelState::INIT_SENT: return "INIT_SENT";
        case ChannelState::INIT_RECEIVED: return "INIT_RECEIVED";
        case ChannelState::ACCEPT_SENT: return "ACCEPT_SENT";
        case ChannelState::ACCEPT_RECEIVED: return "ACCEPT_RECEIVED";
        case ChannelState::FUNDING_CREATED: return "FUNDING_CREATED";
        case ChannelState::FUNDING_SIGNED: return "FUNDING_SIGNED";
        case ChannelState::AWAITING_FUNDING_DEPTH: return "AWAITING_FUNDING_DEPTH";
        case ChannelState::NORMAL: return "NORMAL";
        case ChannelState::SHUTDOWN_SENT: return "SHUTDOWN_SENT";
        case ChannelState::SHUTDOWN_RECEIVED: return "SHUTDOWN_RECEIVED";
        case ChannelState::CLOSING_NEGOTIATION: return "CLOSING_NEGOTIATION";
        case ChannelState::CLOSING_SIGNED: return "CLOSING_SIGNED";
        case ChannelState::CLOSED: return "CLOSED";
        case ChannelState::FORCE_CLOSED: return "FORCE_CLOSED";
        case ChannelState::BREACHED: return "BREACHED";
        case ChannelState::ABANDONED: return "ABANDONED";
        default: return "UNKNOWN";
    }
}

const char* ChannelStateMachine::GetEventName(StateEvent event)
{
    switch (event) {
        case StateEvent::SEND_OPEN_CHANNEL: return "SEND_OPEN_CHANNEL";
        case StateEvent::RECV_OPEN_CHANNEL: return "RECV_OPEN_CHANNEL";
        case StateEvent::SEND_ACCEPT_CHANNEL: return "SEND_ACCEPT_CHANNEL";
        case StateEvent::RECV_ACCEPT_CHANNEL: return "RECV_ACCEPT_CHANNEL";
        case StateEvent::SEND_FUNDING_CREATED: return "SEND_FUNDING_CREATED";
        case StateEvent::RECV_FUNDING_CREATED: return "RECV_FUNDING_CREATED";
        case StateEvent::SEND_FUNDING_SIGNED: return "SEND_FUNDING_SIGNED";
        case StateEvent::RECV_FUNDING_SIGNED: return "RECV_FUNDING_SIGNED";
        case StateEvent::FUNDING_CONFIRMED: return "FUNDING_CONFIRMED";
        case StateEvent::FUNDING_UNCONFIRMED: return "FUNDING_UNCONFIRMED";
        case StateEvent::SEND_CHANNEL_READY: return "SEND_CHANNEL_READY";
        case StateEvent::RECV_CHANNEL_READY: return "RECV_CHANNEL_READY";
        case StateEvent::SEND_UPDATE_ADD_HTLC: return "SEND_UPDATE_ADD_HTLC";
        case StateEvent::RECV_UPDATE_ADD_HTLC: return "RECV_UPDATE_ADD_HTLC";
        case StateEvent::SEND_UPDATE_FULFILL_HTLC: return "SEND_UPDATE_FULFILL_HTLC";
        case StateEvent::RECV_UPDATE_FULFILL_HTLC: return "RECV_UPDATE_FULFILL_HTLC";
        case StateEvent::SEND_UPDATE_FAIL_HTLC: return "SEND_UPDATE_FAIL_HTLC";
        case StateEvent::RECV_UPDATE_FAIL_HTLC: return "RECV_UPDATE_FAIL_HTLC";
        case StateEvent::SEND_COMMITMENT_SIGNED: return "SEND_COMMITMENT_SIGNED";
        case StateEvent::RECV_COMMITMENT_SIGNED: return "RECV_COMMITMENT_SIGNED";
        case StateEvent::SEND_REVOKE_AND_ACK: return "SEND_REVOKE_AND_ACK";
        case StateEvent::RECV_REVOKE_AND_ACK: return "RECV_REVOKE_AND_ACK";
        case StateEvent::SEND_UPDATE_FEE: return "SEND_UPDATE_FEE";
        case StateEvent::RECV_UPDATE_FEE: return "RECV_UPDATE_FEE";
        case StateEvent::SEND_SHUTDOWN: return "SEND_SHUTDOWN";
        case StateEvent::RECV_SHUTDOWN: return "RECV_SHUTDOWN";
        case StateEvent::SEND_CLOSING_SIGNED: return "SEND_CLOSING_SIGNED";
        case StateEvent::RECV_CLOSING_SIGNED: return "RECV_CLOSING_SIGNED";
        case StateEvent::CLOSING_COMPLETE: return "CLOSING_COMPLETE";
        case StateEvent::SEND_ERROR: return "SEND_ERROR";
        case StateEvent::RECV_ERROR: return "RECV_ERROR";
        case StateEvent::FORCE_CLOSE: return "FORCE_CLOSE";
        case StateEvent::BREACH_DETECTED: return "BREACH_DETECTED";
        case StateEvent::FUNDING_TIMEOUT: return "FUNDING_TIMEOUT";
        case StateEvent::SEND_CHANNEL_REESTABLISH: return "SEND_CHANNEL_REESTABLISH";
        case StateEvent::RECV_CHANNEL_REESTABLISH: return "RECV_CHANNEL_REESTABLISH";
        case StateEvent::SEND_SPLICE_INIT: return "SEND_SPLICE_INIT";
        case StateEvent::RECV_SPLICE_INIT: return "RECV_SPLICE_INIT";
        case StateEvent::SEND_SPLICE_ACK: return "SEND_SPLICE_ACK";
        case StateEvent::RECV_SPLICE_ACK: return "RECV_SPLICE_ACK";
        case StateEvent::SPLICE_CONFIRMED: return "SPLICE_CONFIRMED";
        case StateEvent::SEND_SPLICE_LOCKED: return "SEND_SPLICE_LOCKED";
        case StateEvent::RECV_SPLICE_LOCKED: return "RECV_SPLICE_LOCKED";
        default: return "UNKNOWN";
    }
}

// ============================================================================
// PerCommitmentPointValidator
// ============================================================================

void PerCommitmentPointValidator::SetFirstPoint(const uint256& point)
{
    m_first_point = point;
    m_current_point = point;
    m_commitment_number = 0;
    m_initialized = true;
}

bool PerCommitmentPointValidator::ValidateNextPoint(
    const uint256& point,
    const uint256& secret,
    uint64_t commitment_number)
{
    if (!m_initialized) {
        return false;
    }

    // The secret should derive to the previous point
    if (commitment_number > 0) {
        uint256 derived = DerivePoint(secret);
        if (derived != m_current_point) {
            return false;
        }
    }

    // Update state
    m_previous_point = m_current_point;
    m_current_point = point;
    m_commitment_number = commitment_number;

    return true;
}

uint256 PerCommitmentPointValidator::DerivePoint(const uint256& secret)
{
    crypto::SHA3_256 hasher;
    uint256 point;
    hasher.Hash({secret.data(), 32}, {point.data(), 32});
    return point;
}

bool PerCommitmentPointValidator::ValidateSecretForPoint(
    const uint256& secret,
    const uint256& expected_point)
{
    return DerivePoint(secret) == expected_point;
}

// ============================================================================
// ChannelGuard
// ============================================================================

bool ChannelGuard::CanAddHtlc(
    ChannelState state,
    bool shutting_down,
    std::string& error)
{
    if (state != ChannelState::NORMAL) {
        error = "Channel not in NORMAL state";
        return false;
    }

    if (shutting_down) {
        error = "Cannot add HTLCs during shutdown";
        return false;
    }

    return true;
}

bool ChannelGuard::CanSignCommitment(
    ChannelState state,
    bool has_pending_updates,
    bool awaiting_revocation,
    std::string& error)
{
    ChannelStateMachine sm;
    if (!sm.IsOperationalState(state)) {
        error = "Channel not in operational state";
        return false;
    }

    if (!has_pending_updates) {
        error = "No pending updates to sign";
        return false;
    }

    if (awaiting_revocation) {
        error = "Still awaiting revocation for previous commitment";
        return false;
    }

    return true;
}

bool ChannelGuard::CanInitiateShutdown(
    ChannelState state,
    bool has_pending_htlcs,
    std::string& error)
{
    if (state != ChannelState::NORMAL) {
        error = "Channel not in NORMAL state";
        return false;
    }

    // Note: We CAN initiate shutdown with pending HTLCs
    // They must be resolved before closing negotiation
    // Per BOLT #2, shutdown is allowed with pending HTLCs
    (void)has_pending_htlcs;  // Informational - allowed per protocol

    return true;
}

bool ChannelGuard::CanNegotiateClosing(
    ChannelState state,
    bool both_shutdown,
    bool htlcs_resolved,
    std::string& error)
{
    if (state != ChannelState::CLOSING_NEGOTIATION) {
        error = "Not in closing negotiation state";
        return false;
    }

    if (!both_shutdown) {
        error = "Both parties must have sent shutdown";
        return false;
    }

    if (!htlcs_resolved) {
        error = "All HTLCs must be resolved before closing";
        return false;
    }

    return true;
}

bool ChannelGuard::CanInitiateSplice(
    ChannelState state,
    bool splice_in_progress,
    std::string& error)
{
    if (state != ChannelState::NORMAL) {
        error = "Channel not in NORMAL state";
        return false;
    }

    if (splice_in_progress) {
        error = "Splice already in progress";
        return false;
    }

    return true;
}

} // namespace lightning
