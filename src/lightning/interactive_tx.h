// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_LIGHTNING_INTERACTIVE_TX_H
#define INTCOIN_LIGHTNING_INTERACTIVE_TX_H

#include <lightning/channel_id.h>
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
 * Result of an input signing request.
 */
struct InputSigningResult {
    bool success{false};
    std::vector<uint8_t> signature;
    std::string error;
};

/**
 * Callback to sign an input in a splice transaction.
 *
 * @param tx The transaction to sign
 * @param input_index The index of the input to sign
 * @param prevout The previous output being spent
 * @param amount The value of the input
 * @return Signing result with signature or error
 */
using InputSigningCallback = std::function<InputSigningResult(
    const CTransaction& tx,
    size_t input_index,
    const COutPoint& prevout,
    CAmount amount)>;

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

// ============================================================================
// Fee Validation and Adjustment
// ============================================================================

/**
 * Fee validation result codes.
 */
enum class FeeValidationResult {
    VALID,
    INSUFFICIENT_INPUTS,      // Total inputs < total outputs
    FEE_TOO_LOW,              // Fee below minimum feerate
    FEE_TOO_HIGH,             // Fee unreasonably high
    UNFAIR_CONTRIBUTION,      // One party paying disproportionate fee
    INVALID_CHANGE_OUTPUT,    // Change output value is incorrect
    OVERFLOW_ERROR            // Arithmetic overflow detected
};

/**
 * Convert FeeValidationResult to string.
 */
const char* FeeValidationResultToString(FeeValidationResult result);

/**
 * Configuration for fee validation.
 */
struct FeeValidationConfig {
    uint32_t min_feerate_per_kw{253};      // Minimum ~1 sat/vB
    uint32_t max_feerate_per_kw{500000};   // Maximum ~2000 sat/vB
    CAmount dust_limit{354};               // Dust threshold
    double max_fee_proportion{0.70};       // Max fee one party can pay (70%)
    bool require_fair_split{true};         // Enforce proportional fee split
};

/**
 * Fee adjustment proposal for negotiation.
 */
struct FeeAdjustmentProposal {
    CAmount required_fee{0};               // Total fee required
    CAmount current_fee{0};                // Current total fee
    CAmount fee_delta{0};                  // Amount fee needs to change
    CAmount local_adjustment{0};           // How much we adjust
    CAmount remote_adjustment{0};          // How much peer should adjust
    bool requires_new_inputs{false};       // Need to add more inputs
    bool can_reduce_change{false};         // Can reduce change output instead
    std::string reason;                    // Explanation
};

/**
 * Input value validation result.
 */
struct InputValueValidation {
    bool valid{false};
    CAmount total_claimed{0};              // Sum of claimed values
    CAmount total_actual{0};               // Sum of actual UTXO values
    CAmount inflation_amount{0};           // total_claimed - total_actual (if positive = inflation attack)
    std::vector<uint64_t> mismatched_inputs;  // Serial IDs with value mismatches
    std::string error;
};

/**
 * Validate transaction fees meet requirements.
 *
 * Checks:
 * 1. Total inputs >= total outputs (fee must be positive)
 * 2. Fee rate meets minimum feerate_per_kw
 * 3. Fee is not unreasonably high (DoS protection)
 * 4. Each party's contribution is fair (proportional to their inputs)
 *
 * @param state Interactive transaction state
 * @param config Fee validation configuration
 * @param error Output error description
 * @return Validation result
 */
FeeValidationResult ValidateTxFees(
    const InteractiveTxState& state,
    const FeeValidationConfig& config,
    std::string& error);

/**
 * Propose fee adjustment when current fee is insufficient or disagreed upon.
 *
 * Per BOLT #2, when fee negotiation fails, parties can:
 * 1. Add more inputs to cover fee delta
 * 2. Reduce change outputs
 * 3. Send tx_abort and restart with new parameters
 *
 * @param state Current interactive transaction state
 * @param target_feerate_per_kw Target fee rate
 * @param local_can_add_inputs Whether we can add more inputs
 * @param remote_can_add_inputs Whether remote indicated they can add inputs
 * @return Fee adjustment proposal
 */
FeeAdjustmentProposal ProposeFeeAdjustment(
    const InteractiveTxState& state,
    uint32_t target_feerate_per_kw,
    bool local_can_add_inputs,
    bool remote_can_add_inputs);

/**
 * Validate input values against UTXO database.
 *
 * Detects value inflation attacks where a party claims higher input values
 * than what the UTXOs actually contain, which would let them extract value.
 *
 * @param state Interactive transaction state
 * @param utxo_lookup Callback to lookup actual UTXO values
 * @return Validation result with details
 */
InputValueValidation ValidateInputValues(
    const InteractiveTxState& state,
    const UTXOLookupCallback& utxo_lookup);

/**
 * Validate change outputs are correctly calculated.
 *
 * Ensures that change outputs match expected values based on inputs,
 * funding contribution, and fee.
 *
 * @param state Interactive transaction state
 * @param expected_local_change Expected local change amount
 * @param expected_remote_change Expected remote change amount (0 if unknown)
 * @param dust_limit Minimum output value
 * @param error Output error description
 * @return True if change outputs are valid
 */
bool ValidateChangeOutputs(
    const InteractiveTxState& state,
    CAmount expected_local_change,
    CAmount expected_remote_change,
    CAmount dust_limit,
    std::string& error);

/**
 * Complete the final transaction after both parties signal tx_complete.
 *
 * This function:
 * 1. Validates all inputs against UTXO set
 * 2. Validates fee meets requirements
 * 3. Validates change outputs
 * 4. Builds the final unsigned transaction
 * 5. Returns the transaction ready for signing
 *
 * @param state Interactive transaction state (must be BOTH_COMPLETE)
 * @param utxo_lookup Callback to verify UTXOs
 * @param config Fee validation configuration
 * @param final_tx Output: the completed transaction
 * @param error Output error description
 * @return True if transaction is valid and ready for signing
 */
bool CompleteFinalTx(
    InteractiveTxState& state,
    const UTXOLookupCallback& utxo_lookup,
    const FeeValidationConfig& config,
    CMutableTransaction& final_tx,
    std::string& error);

/**
 * Generate a fee disagreement response per BOLT #2.
 *
 * When fee negotiation fails, this generates the appropriate response:
 * - tx_abort with reason if we cannot/will not meet the fee requirements
 * - Updated contribution if we're willing to pay more
 *
 * @param state Interactive transaction state
 * @param their_proposed_feerate Remote party's proposed feerate
 * @param our_min_acceptable Minimum feerate we'll accept
 * @param our_max_acceptable Maximum feerate we'll accept
 * @param should_abort Output: whether to send tx_abort
 * @param abort_reason Output: reason for abort (if applicable)
 * @param counter_feerate Output: our counter-proposed feerate (if not aborting)
 * @return True if we generated a response
 */
bool HandleFeeDisagreement(
    const InteractiveTxState& state,
    uint32_t their_proposed_feerate,
    uint32_t our_min_acceptable,
    uint32_t our_max_acceptable,
    bool& should_abort,
    std::string& abort_reason,
    uint32_t& counter_feerate);

/**
 * Calculate RBF fee requirements for interactive transaction.
 *
 * Per BOLT #2, RBF transactions must pay higher fees than the original.
 *
 * @param original_fee Fee of the original transaction
 * @param original_weight Weight of the original transaction
 * @param new_weight Weight of the new transaction (may differ due to inputs/outputs)
 * @param min_fee_increase Minimum absolute fee increase
 * @param required_feerate Minimum required feerate for new tx
 * @return Minimum fee for the RBF transaction
 */
CAmount CalculateRbfMinFee(
    CAmount original_fee,
    size_t original_weight,
    size_t new_weight,
    CAmount min_fee_increase,
    uint32_t required_feerate);

} // namespace lightning

#endif // INTCOIN_LIGHTNING_INTERACTIVE_TX_H
