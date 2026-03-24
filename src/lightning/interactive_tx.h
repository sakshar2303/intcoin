// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_INTERACTIVE_TX_H
#define INTCOIN_LIGHTNING_INTERACTIVE_TX_H

#include <lightning/channel.h>
#include <consensus/amount.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <script/script.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace lightning {

/**
 * UTXO information for input validation.
 */
struct UTXOInfo {
    CAmount value{0};             // UTXO value
    CScript scriptPubKey;         // UTXO scriptPubKey
    bool exists{false};           // Whether UTXO exists
    bool is_spent{false};         // Whether UTXO is already spent
    int32_t confirmation_depth{0}; // Number of confirmations (-1 for mempool)
};

/**
 * Callback to lookup UTXO information.
 */
using UTXOLookupCallback = std::function<UTXOInfo(const COutPoint&)>;

/**
 * Input validation result.
 */
enum class InputValidationResult {
    VALID,
    UTXO_NOT_FOUND,
    UTXO_SPENT,
    VALUE_MISMATCH,
    SCRIPT_INVALID,
    INSUFFICIENT_CONFIRMATIONS,
    DUPLICATE_INPUT
};

/**
 * Convert InputValidationResult to string.
 */
const char* InputValidationResultToString(InputValidationResult result);

/**
 * Interactive transaction construction state (IIP-416).
 *
 * Used for dual-funding channel opens and channel splicing.
 * Both parties take turns adding inputs/outputs until both send tx_complete.
 */
class InteractiveTxState {
public:
    /**
     * Role in the interactive transaction.
     */
    enum class Role {
        INITIATOR,  // Uses odd serial IDs
        RESPONDER   // Uses even serial IDs
    };

    /**
     * Current state of construction.
     */
    enum class State {
        NONE,
        AWAITING_INPUT,      // Waiting for peer's input/output/complete
        SENT_COMPLETE,       // We sent tx_complete, waiting for peer
        RECEIVED_COMPLETE,   // Peer sent tx_complete, we continue
        BOTH_COMPLETE,       // Both sent tx_complete, ready for signatures
        SIGNED,              // tx_signatures exchanged
        ABORTED              // tx_abort received or sent
    };

    /**
     * Input added to the transaction.
     */
    struct Input {
        uint64_t serial_id;
        COutPoint prevout;
        uint32_t sequence;
        CAmount value;           // Value of the input
        bool is_local;           // Added by us
        std::vector<uint8_t> witness;  // Witness data (after signing)
    };

    /**
     * Output added to the transaction.
     */
    struct Output {
        uint64_t serial_id;
        CAmount amount;
        CScript script;
        bool is_local;           // Added by us
        bool is_funding_output;  // The channel funding output
    };

    InteractiveTxState(const ChannelId& channel_id, Role role);

    /**
     * Get channel ID.
     */
    const ChannelId& GetChannelId() const { return m_channel_id; }

    /**
     * Get current state.
     */
    State GetState() const { return m_state; }

    /**
     * Check if we're the initiator.
     */
    bool IsInitiator() const { return m_role == Role::INITIATOR; }

    /**
     * Get next serial ID for our inputs/outputs.
     */
    uint64_t GetNextSerialId();

    /**
     * Validate serial ID parity (initiator=odd, responder=even).
     */
    bool ValidateSerialIdParity(uint64_t serial_id, bool from_remote) const;

    /**
     * Add an input (local or remote) - basic version without UTXO validation.
     */
    bool AddInput(uint64_t serial_id, const COutPoint& prevout,
                  uint32_t sequence, CAmount value, bool is_local);

    /**
     * Add an input with UTXO validation.
     *
     * @param serial_id Unique identifier for the input
     * @param prevout The outpoint being spent
     * @param sequence Sequence number
     * @param claimed_value Value claimed by the peer
     * @param is_local True if this is our input
     * @param utxo_lookup Callback to verify UTXO exists and get actual value
     * @return Validation result
     */
    InputValidationResult AddInputWithValidation(
        uint64_t serial_id,
        const COutPoint& prevout,
        uint32_t sequence,
        CAmount claimed_value,
        bool is_local,
        const UTXOLookupCallback& utxo_lookup);

    /**
     * Validate all remote inputs against UTXO set.
     *
     * @param utxo_lookup Callback to verify UTXOs
     * @param error Output error description
     * @return True if all inputs are valid
     */
    bool ValidateRemoteInputs(const UTXOLookupCallback& utxo_lookup,
                               std::string& error) const;

    /**
     * Check for duplicate inputs (same prevout).
     */
    bool HasDuplicateInputs() const;

    /**
     * Set UTXO lookup callback for ongoing validation.
     */
    void SetUTXOLookup(UTXOLookupCallback callback) { m_utxo_lookup = std::move(callback); }

    /**
     * Get minimum required confirmations for inputs.
     */
    int32_t GetMinConfirmations() const { return m_min_confirmations; }

    /**
     * Set minimum required confirmations for inputs.
     */
    void SetMinConfirmations(int32_t confs) { m_min_confirmations = confs; }

    /**
     * Add an output (local or remote).
     */
    bool AddOutput(uint64_t serial_id, CAmount amount,
                   const CScript& script, bool is_local);

    /**
     * Remove an input by serial ID.
     */
    bool RemoveInput(uint64_t serial_id);

    /**
     * Remove an output by serial ID.
     */
    bool RemoveOutput(uint64_t serial_id);

    /**
     * Mark that we sent tx_complete.
     */
    void SetLocalComplete();

    /**
     * Mark that peer sent tx_complete.
     */
    void SetRemoteComplete();

    /**
     * Check if both parties are complete.
     */
    bool BothComplete() const { return m_state == State::BOTH_COMPLETE; }

    /**
     * Set the funding output details.
     */
    void SetFundingOutput(uint64_t serial_id, CAmount amount, const CScript& script);

    /**
     * Build the transaction from current state.
     */
    CMutableTransaction BuildTransaction() const;

    /**
     * Get the transaction hash (after building).
     */
    uint256 GetTxId() const;

    /**
     * Add witness data for an input.
     */
    void AddWitness(uint64_t serial_id, const std::vector<uint8_t>& witness);

    /**
     * Check if all inputs have witnesses.
     */
    bool AllInputsSigned() const;

    /**
     * Get total input value.
     */
    CAmount GetTotalInputValue() const;

    /**
     * Get total output value.
     */
    CAmount GetTotalOutputValue() const;

    /**
     * Get implied fee.
     */
    CAmount GetFee() const;

    /**
     * Get our contribution (inputs - outputs, excluding funding).
     */
    CAmount GetLocalContribution() const;

    /**
     * Get peer's contribution.
     */
    CAmount GetRemoteContribution() const;

    /**
     * Validate the transaction is balanced and meets requirements.
     */
    bool Validate(std::string& error) const;

    /**
     * Abort the construction.
     */
    void Abort(const std::string& reason);

    /**
     * Get abort reason if aborted.
     */
    const std::string& GetAbortReason() const { return m_abort_reason; }

    /**
     * Reset for RBF (keeps inputs/outputs, clears signatures).
     */
    void ResetForRbf(uint32_t new_locktime, uint32_t new_feerate);

    /**
     * Set locktime for the transaction.
     */
    void SetLocktime(uint32_t locktime) { m_locktime = locktime; }

    /**
     * Get locktime.
     */
    uint32_t GetLocktime() const { return m_locktime; }

    /**
     * Set feerate for validation.
     */
    void SetFeerate(uint32_t feerate_per_kw) { m_feerate_per_kw = feerate_per_kw; }

    /**
     * Get all inputs.
     */
    const std::map<uint64_t, Input>& GetInputs() const { return m_inputs; }

    /**
     * Get all outputs.
     */
    const std::map<uint64_t, Output>& GetOutputs() const { return m_outputs; }

private:
    ChannelId m_channel_id;
    Role m_role;
    State m_state{State::NONE};

    std::map<uint64_t, Input> m_inputs;    // serial_id -> Input
    std::map<uint64_t, Output> m_outputs;  // serial_id -> Output

    uint64_t m_next_serial_id{0};  // Next serial ID for our items
    uint32_t m_locktime{0};
    uint32_t m_feerate_per_kw{0};

    bool m_local_complete{false};
    bool m_remote_complete{false};

    std::string m_abort_reason;

    // Funding output tracking
    std::optional<uint64_t> m_funding_serial_id;

    // UTXO validation
    UTXOLookupCallback m_utxo_lookup;
    int32_t m_min_confirmations{0};  // Minimum confirmations for inputs
};

/**
 * Splice state tracking.
 */
class SpliceState {
public:
    enum class Phase {
        NONE,
        INITIATED,         // splice_init sent
        ACKNOWLEDGED,      // splice_ack received
        CONSTRUCTING,      // Interactive TX in progress
        SIGNED,           // Signatures exchanged
        AWAITING_CONFIRM, // Waiting for confirmation
        LOCKED,           // splice_locked received from both
        FAILED
    };

    SpliceState(const ChannelId& channel_id, bool is_initiator);

    /**
     * Get current phase.
     */
    Phase GetPhase() const { return m_phase; }

    /**
     * Initialize splice as initiator.
     */
    void InitiateIn(CAmount our_contribution, uint32_t feerate);

    /**
     * Initialize splice as responder.
     */
    void AcceptSplice(CAmount our_contribution);

    /**
     * Get interactive TX state.
     */
    InteractiveTxState& GetTxState() { return m_tx_state; }
    const InteractiveTxState& GetTxState() const { return m_tx_state; }

    /**
     * Mark splice transaction as broadcast.
     */
    void SetBroadcast(const uint256& txid);

    /**
     * Get splice transaction ID.
     */
    const uint256& GetSpliceTxId() const { return m_splice_txid; }

    /**
     * Mark local splice_locked sent.
     */
    void SetLocalLocked();

    /**
     * Mark remote splice_locked received.
     */
    void SetRemoteLocked();

    /**
     * Check if both locked.
     */
    bool BothLocked() const { return m_local_locked && m_remote_locked; }

    /**
     * Advance phase.
     */
    void AdvancePhase(Phase new_phase) { m_phase = new_phase; }

    /**
     * Get our contribution.
     */
    CAmount GetOurContribution() const { return m_our_contribution; }

    /**
     * Get their contribution.
     */
    CAmount GetTheirContribution() const { return m_their_contribution; }

    /**
     * Set their contribution (from splice_ack).
     */
    void SetTheirContribution(CAmount amount) { m_their_contribution = amount; }

private:
    ChannelId m_channel_id;
    Phase m_phase{Phase::NONE};
    InteractiveTxState m_tx_state;

    CAmount m_our_contribution{0};
    CAmount m_their_contribution{0};

    uint256 m_splice_txid;
    bool m_local_locked{false};
    bool m_remote_locked{false};
};

} // namespace lightning

#endif // INTCOIN_LIGHTNING_INTERACTIVE_TX_H
