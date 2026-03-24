// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_STATE_MACHINE_H
#define INTCOIN_LIGHTNING_STATE_MACHINE_H

#include <lightning/channel.h>

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lightning {

/**
 * Channel state transition event.
 */
enum class StateEvent {
    // Opening events
    SEND_OPEN_CHANNEL,
    RECV_OPEN_CHANNEL,
    SEND_ACCEPT_CHANNEL,
    RECV_ACCEPT_CHANNEL,
    SEND_FUNDING_CREATED,
    RECV_FUNDING_CREATED,
    SEND_FUNDING_SIGNED,
    RECV_FUNDING_SIGNED,
    FUNDING_CONFIRMED,
    FUNDING_UNCONFIRMED,
    SEND_CHANNEL_READY,
    RECV_CHANNEL_READY,

    // Normal operation events
    SEND_UPDATE_ADD_HTLC,
    RECV_UPDATE_ADD_HTLC,
    SEND_UPDATE_FULFILL_HTLC,
    RECV_UPDATE_FULFILL_HTLC,
    SEND_UPDATE_FAIL_HTLC,
    RECV_UPDATE_FAIL_HTLC,
    SEND_COMMITMENT_SIGNED,
    RECV_COMMITMENT_SIGNED,
    SEND_REVOKE_AND_ACK,
    RECV_REVOKE_AND_ACK,
    SEND_UPDATE_FEE,
    RECV_UPDATE_FEE,

    // Closing events
    SEND_SHUTDOWN,
    RECV_SHUTDOWN,
    SEND_CLOSING_SIGNED,
    RECV_CLOSING_SIGNED,
    CLOSING_COMPLETE,

    // Error events
    SEND_ERROR,
    RECV_ERROR,
    FORCE_CLOSE,
    BREACH_DETECTED,
    FUNDING_TIMEOUT,

    // Reestablishment
    SEND_CHANNEL_REESTABLISH,
    RECV_CHANNEL_REESTABLISH,

    // Splicing events
    SEND_SPLICE_INIT,
    RECV_SPLICE_INIT,
    SEND_SPLICE_ACK,
    RECV_SPLICE_ACK,
    SPLICE_CONFIRMED,
    SEND_SPLICE_LOCKED,
    RECV_SPLICE_LOCKED
};

/**
 * State transition result.
 */
enum class TransitionResult {
    OK,                     // Transition allowed
    INVALID_STATE,          // Not in valid source state
    INVALID_TRANSITION,     // Transition not allowed from current state
    PRECONDITION_FAILED,    // Additional condition not met
    ALREADY_IN_STATE        // Already in target state (no-op)
};

/**
 * Channel state machine validator per BOLT #2.
 *
 * Enforces valid state transitions and guards conditions
 * for all channel operations.
 */
class ChannelStateMachine {
public:
    ChannelStateMachine();

    /**
     * Check if a transition is valid from the current state.
     *
     * @param current_state Current channel state
     * @param event The triggering event
     * @return Transition result
     */
    TransitionResult ValidateTransition(
        ChannelState current_state,
        StateEvent event) const;

    /**
     * Get the target state for a transition.
     *
     * @param current_state Current state
     * @param event Triggering event
     * @return Target state if transition is valid
     */
    std::optional<ChannelState> GetTargetState(
        ChannelState current_state,
        StateEvent event) const;

    /**
     * Get all valid events from a state.
     *
     * @param state Current state
     * @return Set of valid events
     */
    std::vector<StateEvent> GetValidEvents(ChannelState state) const;

    /**
     * Check if state is terminal.
     */
    bool IsTerminalState(ChannelState state) const;

    /**
     * Check if channel is operational.
     */
    bool IsOperationalState(ChannelState state) const;

    /**
     * Get state name for logging.
     */
    static const char* GetStateName(ChannelState state);

    /**
     * Get event name for logging.
     */
    static const char* GetEventName(StateEvent event);

private:
    // Transition table: (current_state, event) -> target_state
    struct TransitionKey {
        ChannelState state;
        StateEvent event;

        bool operator==(const TransitionKey& other) const {
            return state == other.state && event == other.event;
        }
    };

    struct TransitionKeyHash {
        size_t operator()(const TransitionKey& key) const {
            return std::hash<int>()(static_cast<int>(key.state)) ^
                   (std::hash<int>()(static_cast<int>(key.event)) << 8);
        }
    };

    std::unordered_map<TransitionKey, ChannelState, TransitionKeyHash> m_transitions;
    std::unordered_set<ChannelState> m_terminal_states;
    std::unordered_set<ChannelState> m_operational_states;

    void InitializeTransitions();
};

/**
 * Per-commitment point validator.
 *
 * Validates that per-commitment points form a valid chain
 * using the shachain derivation.
 */
class PerCommitmentPointValidator {
public:
    PerCommitmentPointValidator() = default;

    /**
     * Store the first per-commitment point.
     *
     * @param point The first point from channel open
     */
    void SetFirstPoint(const uint256& point);

    /**
     * Validate a new per-commitment point.
     *
     * Verifies the point is derived correctly from the previous
     * commitment secret using SHA3-256.
     *
     * @param point The new per-commitment point
     * @param secret The revealed secret for the previous commitment
     * @param commitment_number The new commitment number
     * @return True if valid
     */
    bool ValidateNextPoint(
        const uint256& point,
        const uint256& secret,
        uint64_t commitment_number);

    /**
     * Get the current per-commitment point.
     */
    const uint256& GetCurrentPoint() const { return m_current_point; }

    /**
     * Get the commitment number for the current point.
     */
    uint64_t GetCurrentCommitment() const { return m_commitment_number; }

    /**
     * Derive a per-commitment point from a secret.
     *
     * Per BOLT #3: point = G * SHA3-256(secret || "per_commitment")
     * For INTcoin with Dilithium, we use: point = SHA3-256(secret)
     */
    static uint256 DerivePoint(const uint256& secret);

    /**
     * Validate that a secret derives to an expected point.
     */
    static bool ValidateSecretForPoint(
        const uint256& secret,
        const uint256& expected_point);

private:
    uint256 m_first_point;
    uint256 m_current_point;
    uint256 m_previous_point;
    uint64_t m_commitment_number{0};
    bool m_initialized{false};
};

/**
 * Channel operation guard.
 *
 * Validates preconditions for various channel operations
 * beyond just state transitions.
 */
class ChannelGuard {
public:
    /**
     * Check if HTLC operations are allowed.
     *
     * @param state Channel state
     * @param shutting_down Whether shutdown is in progress
     * @param error Output error message
     * @return True if HTLCs can be added
     */
    static bool CanAddHtlc(
        ChannelState state,
        bool shutting_down,
        std::string& error);

    /**
     * Check if commitment signing is allowed.
     *
     * @param state Channel state
     * @param has_pending_updates Whether there are pending HTLC updates
     * @param awaiting_revocation Whether we're waiting for revoke_and_ack
     * @param error Output error message
     * @return True if can sign commitment
     */
    static bool CanSignCommitment(
        ChannelState state,
        bool has_pending_updates,
        bool awaiting_revocation,
        std::string& error);

    /**
     * Check if shutdown can be initiated.
     *
     * @param state Channel state
     * @param has_pending_htlcs Whether there are unresolved HTLCs
     * @param error Output error message
     * @return True if shutdown can begin
     */
    static bool CanInitiateShutdown(
        ChannelState state,
        bool has_pending_htlcs,
        std::string& error);

    /**
     * Check if closing negotiation is allowed.
     *
     * @param state Channel state
     * @param both_shutdown Whether both parties sent shutdown
     * @param htlcs_resolved Whether all HTLCs are resolved
     * @param error Output error message
     * @return True if can negotiate closing
     */
    static bool CanNegotiateClosing(
        ChannelState state,
        bool both_shutdown,
        bool htlcs_resolved,
        std::string& error);

    /**
     * Check if splice can be initiated.
     *
     * @param state Channel state
     * @param splice_in_progress Whether a splice is already in progress
     * @param error Output error message
     * @return True if splice can begin
     */
    static bool CanInitiateSplice(
        ChannelState state,
        bool splice_in_progress,
        std::string& error);
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_STATE_MACHINE_H
