// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_CONSENSUS_VALIDATION_H
#define INTCOIN_CONSENSUS_VALIDATION_H

#include <consensus/amount.h>
#include <consensus/params.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>

#include <ostream>
#include <string>

/**
 * Validation result for transactions.
 */
enum class TxValidationResult {
    TX_RESULT_UNSET = 0,        // Initial value
    TX_CONSENSUS,               // Invalid by consensus rules
    TX_RECENT_CONSENSUS_CHANGE, // Invalid by recent consensus change
    TX_NOT_STANDARD,            // Not standard (policy, not consensus)
    TX_MISSING_INPUTS,          // Inputs missing or already spent
    TX_PREMATURE_SPEND,         // Coinbase not mature
    TX_CONFLICT,                // Conflicts with existing tx
    TX_MEMPOOL_POLICY,          // Failed mempool policy
    TX_NO_MEMPOOL,              // Mempool not available
};

/**
 * Validation result for blocks.
 */
enum class BlockValidationResult {
    BLOCK_RESULT_UNSET = 0,     // Initial value
    BLOCK_CONSENSUS,            // Invalid by consensus rules
    BLOCK_RECENT_CONSENSUS_CHANGE, // Invalid by recent consensus change
    BLOCK_CACHED_INVALID,       // Previously marked invalid
    BLOCK_INVALID_HEADER,       // Invalid header
    BLOCK_MUTATED,              // Block data has been mutated
    BLOCK_MISSING_PREV,         // Previous block not found
    BLOCK_INVALID_PREV,         // Previous block is invalid
    BLOCK_TIME_FUTURE,          // Block time too far in future
    BLOCK_CHECKPOINT,           // Fails checkpoint verification
    BLOCK_INVALID_POW,          // Invalid proof-of-work
    BLOCK_SCRIPT_FAILED,        // Script verification failed
};

/**
 * Block validation state - tracks progression through validation stages.
 *
 * A block progresses through validation stages in order:
 * UNCHECKED -> HEADER_VALID -> CONTEXTUAL_VALID -> SCRIPTS_VALID -> FULLY_VALID
 *
 * Each stage validates different aspects:
 * - HEADER_VALID: Header fields, PoW, basic timestamp checks
 * - CONTEXTUAL_VALID: Chain context (median time, difficulty, height)
 * - SCRIPTS_VALID: All transaction scripts verified
 * - FULLY_VALID: All validation complete, block can be connected
 */
enum class BlockValidationStage {
    UNCHECKED = 0,          // Block has not been validated
    HEADER_VALID,           // Header validated (PoW, version, timestamp)
    CONTEXTUAL_VALID,       // Contextual validation passed (chain state)
    SCRIPTS_VALID,          // All scripts verified
    FULLY_VALID,            // Block is fully validated
};

// Stream operator for Boost.Test output
inline std::ostream& operator<<(std::ostream& os, BlockValidationStage stage) {
    switch (stage) {
        case BlockValidationStage::UNCHECKED: return os << "UNCHECKED";
        case BlockValidationStage::HEADER_VALID: return os << "HEADER_VALID";
        case BlockValidationStage::CONTEXTUAL_VALID: return os << "CONTEXTUAL_VALID";
        case BlockValidationStage::SCRIPTS_VALID: return os << "SCRIPTS_VALID";
        case BlockValidationStage::FULLY_VALID: return os << "FULLY_VALID";
        default: return os << "UNKNOWN";
    }
}

/**
 * Validation state for transactions and blocks.
 */
template<typename Result>
class ValidationState {
    Result m_result{};
    std::string m_reject_reason;
    std::string m_debug_message;
    bool m_valid{true};

public:
    bool IsValid() const { return m_valid; }
    bool IsInvalid() const { return !m_valid; }
    Result GetResult() const { return m_result; }
    const std::string& GetRejectReason() const { return m_reject_reason; }
    const std::string& GetDebugMessage() const { return m_debug_message; }

    bool Invalid(Result result,
                 const std::string& reject_reason = "",
                 const std::string& debug_message = "") {
        m_result = result;
        m_reject_reason = reject_reason;
        m_debug_message = debug_message;
        m_valid = false;
        return false;
    }

    std::string ToString() const {
        if (m_valid) return "Valid";
        return m_reject_reason + (m_debug_message.empty() ? "" : ": " + m_debug_message);
    }
};

using TxValidationState = ValidationState<TxValidationResult>;
using BlockValidationState = ValidationState<BlockValidationResult>;

/**
 * Block validation state machine - tracks validation progress.
 *
 * This class tracks which validation stages a block has passed,
 * allowing incremental validation and caching of validation results.
 */
class BlockValidationStateMachine {
    BlockValidationStage m_stage{BlockValidationStage::UNCHECKED};
    BlockValidationState m_state;

public:
    /**
     * Get current validation stage.
     */
    BlockValidationStage GetStage() const { return m_stage; }

    /**
     * Get validation state (for error reporting).
     */
    BlockValidationState& GetState() { return m_state; }
    const BlockValidationState& GetState() const { return m_state; }

    /**
     * Check if block is at or past a given stage.
     */
    bool HasPassedStage(BlockValidationStage stage) const {
        return static_cast<int>(m_stage) >= static_cast<int>(stage);
    }

    /**
     * Check if block has failed validation.
     */
    bool HasFailed() const { return m_state.IsInvalid(); }

    /**
     * Check if block is fully valid.
     */
    bool IsFullyValid() const {
        return m_stage == BlockValidationStage::FULLY_VALID && m_state.IsValid();
    }

    /**
     * Advance to next stage after successful validation.
     */
    void AdvanceToStage(BlockValidationStage stage) {
        if (!m_state.IsInvalid() && static_cast<int>(stage) > static_cast<int>(m_stage)) {
            m_stage = stage;
        }
    }

    /**
     * Mark validation as failed.
     */
    bool Invalid(BlockValidationResult result,
                 const std::string& reject_reason = "",
                 const std::string& debug_message = "") {
        return m_state.Invalid(result, reject_reason, debug_message);
    }

    /**
     * Reset to unchecked state.
     */
    void Reset() {
        m_stage = BlockValidationStage::UNCHECKED;
        m_state = BlockValidationState{};
    }

    /**
     * Get string representation of current stage.
     */
    std::string StageToString() const {
        switch (m_stage) {
            case BlockValidationStage::UNCHECKED: return "UNCHECKED";
            case BlockValidationStage::HEADER_VALID: return "HEADER_VALID";
            case BlockValidationStage::CONTEXTUAL_VALID: return "CONTEXTUAL_VALID";
            case BlockValidationStage::SCRIPTS_VALID: return "SCRIPTS_VALID";
            case BlockValidationStage::FULLY_VALID: return "FULLY_VALID";
            default: return "UNKNOWN";
        }
    }
};

// ============================================================================
// Transaction Validation
// ============================================================================

/**
 * Check if transaction is valid (consensus rules only).
 *
 * Does NOT check signatures or input existence.
 *
 * @param tx Transaction to check
 * @param state Output: validation state
 * @return true if transaction passes basic consensus checks
 */
bool CheckTransaction(const CTransaction& tx, TxValidationState& state);

/**
 * Get total output value of a transaction.
 */
CAmount GetTransactionOutputValue(const CTransaction& tx);

/**
 * Check if transaction is a coinbase.
 */
inline bool IsCoinBase(const CTransaction& tx) {
    return tx.IsCoinBase();
}

// ============================================================================
// Block Validation
// ============================================================================

/**
 * Check if block header is valid (without PoW check).
 *
 * Checks:
 * - Version is known
 * - Timestamp is not too far in future
 *
 * @param header Block header to check
 * @param state Output: validation state
 * @param params Consensus parameters
 * @param nTimeNow Current time (or 0 to use system time)
 * @return true if header passes checks
 */
bool CheckBlockHeader(const CBlockHeader& header,
                      BlockValidationState& state,
                      const Consensus::Params& params,
                      int64_t nTimeNow = 0);

/**
 * Check if block header has valid proof-of-work.
 *
 * @param header Block header to check
 * @param params Consensus parameters
 * @return true if PoW is valid
 */
bool CheckProofOfWork(const CBlockHeader& header,
                      const Consensus::Params& params);

/**
 * Check if block is valid (header + body).
 *
 * Checks:
 * - Header is valid
 * - Merkle root matches transactions
 * - Block size within limits
 * - All transactions valid
 * - First transaction is coinbase, rest are not
 *
 * @param block Block to check
 * @param state Output: validation state
 * @param params Consensus parameters
 * @param nTimeNow Current time
 * @return true if block passes checks
 */
bool CheckBlock(const CBlock& block,
                BlockValidationState& state,
                const Consensus::Params& params,
                int64_t nTimeNow = 0);

/**
 * Convert compact bits to uint256 target.
 *
 * @param nBits Compact difficulty encoding
 * @return Target as uint256
 */
uint256 GetTargetFromBits(uint32_t nBits);

/**
 * Convert uint256 target to compact bits.
 *
 * @param target Target as uint256
 * @return Compact difficulty encoding
 */
uint32_t GetBitsFromTarget(const uint256& target);

/**
 * Check if hash meets target.
 *
 * @param hash Block hash
 * @param nBits Compact target
 * @return true if hash <= target
 */
bool CheckProofOfWorkHash(const uint256& hash, uint32_t nBits);

/**
 * Check if nBits encoding is valid.
 *
 * @param nBits Compact target encoding
 * @return true if encoding is valid
 */
bool IsValidBits(uint32_t nBits);

// ============================================================================
// Block Reward
// ============================================================================

/**
 * Calculate block reward at given height.
 *
 * @param nHeight Block height
 * @param params Consensus parameters
 * @return Block subsidy in base units
 */
CAmount GetBlockSubsidy(int nHeight, const Consensus::Params& params);

/**
 * Check if coinbase value is valid.
 *
 * @param block Block to check
 * @param nFees Total fees in block
 * @param params Consensus parameters
 * @param nHeight Block height
 * @return true if coinbase value <= subsidy + fees
 */
bool CheckCoinbaseValue(const CBlock& block,
                        CAmount nFees,
                        const Consensus::Params& params,
                        int nHeight);

// ============================================================================
// Timestamp Validation
// ============================================================================

/**
 * Maximum block time ahead of current time.
 *
 * For 10-minute block chains, 2 hours (7200 seconds) allows blocks up to
 * 12 block-times into the future. For INTcoin's 2-minute blocks, we use
 * a proportionally tighter limit of 30 minutes (1800 seconds), which is:
 *
 * - 15 block-times into the future (slightly more generous than the 12× ratio)
 * - Tight enough to prevent timestamp manipulation for difficulty gaming
 * - Loose enough to tolerate network time synchronization drift
 *
 * Rationale for not using 24 minutes (exact 12× ratio):
 * - Network clock drift affects all chains equally regardless of block time
 * - NTP sync issues can cause transient errors of several minutes
 * - 30 minutes provides margin while still being 4× tighter than 10-minute chains
 *
 * Attack mitigation:
 * - Prevents miners from timestamping blocks far into future to manipulate difficulty
 * - Combined with median time past rule, limits timestamp gaming
 */
static constexpr int64_t MAX_FUTURE_BLOCK_TIME = 30 * 60;  // 30 minutes

/**
 * Check if block timestamp is valid.
 *
 * @param nTime Block timestamp
 * @param nMedianTimePast Median time of previous 11 blocks
 * @param nTimeNow Current time
 * @return true if timestamp is valid
 */
bool CheckBlockTime(int64_t nTime, int64_t nMedianTimePast, int64_t nTimeNow);

// ============================================================================
// Signature Operations
// ============================================================================

/**
 * Count signature operations in a transaction.
 *
 * @param tx Transaction
 * @return Number of signature operations
 */
int64_t GetTransactionSigOpCount(const CTransaction& tx);

/**
 * Get serialized size of a block.
 *
 * @param block Block
 * @return Size in bytes
 */
size_t GetBlockSerializedSize(const CBlock& block);

// ============================================================================
// Block Validation State Machine Functions
// ============================================================================

// Forward declarations
namespace storage {
    class CBlockIndex;
}
class IUTXOView;

/**
 * Check block header with PoW validation (stage 1: HEADER_VALID).
 *
 * Validates:
 * - Block version is valid
 * - Timestamp is not too far in future
 * - Proof-of-work is valid
 * - Target is within bounds
 *
 * @param header Block header to check
 * @param stateMachine Validation state machine to update
 * @param params Consensus parameters
 * @param nTimeNow Current time (or 0 to use system time)
 * @return true if header is valid
 */
bool CheckBlockHeaderWithPoW(const CBlockHeader& header,
                              BlockValidationStateMachine& stateMachine,
                              const Consensus::Params& params,
                              int64_t nTimeNow = 0,
                              bool skipPoW = false);

/**
 * Contextual block validation (stage 2: CONTEXTUAL_VALID).
 *
 * Validates block against chain state:
 * - Block time > median time past
 * - Difficulty matches expected
 * - Block builds on valid ancestor
 * - Coinbase maturity rules
 *
 * @param block Block to check
 * @param stateMachine Validation state machine to update
 * @param params Consensus parameters
 * @param pindexPrev Previous block index (parent block)
 * @param nMedianTimePast Median time of previous 11 blocks
 * @param nTimeNow Current time (or 0 to use system time)
 * @return true if contextual validation passes
 */
bool ContextualCheckBlock(const CBlock& block,
                          BlockValidationStateMachine& stateMachine,
                          const Consensus::Params& params,
                          const storage::CBlockIndex* pindexPrev,
                          int64_t nMedianTimePast,
                          int64_t nTimeNow = 0);

/**
 * Script validation result for a single input.
 */
struct ScriptCheckResult {
    bool valid{false};
    size_t txIndex{0};
    size_t inputIndex{0};
    std::string error;

    ScriptCheckResult() = default;
    ScriptCheckResult(bool v) : valid(v) {}
    ScriptCheckResult(bool v, size_t tx, size_t input, const std::string& err)
        : valid(v), txIndex(tx), inputIndex(input), error(err) {}

    explicit operator bool() const { return valid; }
};

/**
 * Check all transaction scripts in a block (stage 3: SCRIPTS_VALID).
 *
 * Validates all input scripts against their corresponding outputs.
 * This is the most computationally expensive validation step.
 *
 * @param block Block to check
 * @param stateMachine Validation state machine to update
 * @param utxoView UTXO view for looking up previous outputs
 * @param flags Script verification flags
 * @param nHeight Block height (for coinbase maturity)
 * @param params Consensus parameters
 * @return true if all scripts are valid
 */
bool CheckBlockScripts(const CBlock& block,
                       BlockValidationStateMachine& stateMachine,
                       const IUTXOView& utxoView,
                       uint32_t flags,
                       int nHeight,
                       const Consensus::Params& params);

/**
 * Perform full block validation through state machine.
 *
 * This function orchestrates all validation stages:
 * 1. Header validation with PoW
 * 2. Contextual validation
 * 3. Script validation
 *
 * @param block Block to validate
 * @param stateMachine Validation state machine to update
 * @param params Consensus parameters
 * @param pindexPrev Previous block index
 * @param utxoView UTXO view for script validation
 * @param nTimeNow Current time
 * @return true if block is fully valid
 */
bool ValidateBlock(const CBlock& block,
                   BlockValidationStateMachine& stateMachine,
                   const Consensus::Params& params,
                   const storage::CBlockIndex* pindexPrev,
                   const IUTXOView& utxoView,
                   int64_t nTimeNow = 0,
                   bool skipPoW = false);

/**
 * Interface for UTXO view (for script validation).
 *
 * Provides read-only access to UTXO set for validation.
 */
class IUTXOView {
public:
    virtual ~IUTXOView() = default;

    /**
     * Get the output for a given outpoint.
     *
     * @param outpoint The outpoint to look up
     * @param txout Output: the transaction output
     * @return true if found, false if spent or never existed
     */
    virtual bool GetCoin(const COutPoint& outpoint, CTxOut& txout) const = 0;

    /**
     * Check if an outpoint exists in the UTXO set.
     */
    virtual bool HaveCoin(const COutPoint& outpoint) const = 0;

    /**
     * Get the best block hash this view represents.
     */
    virtual uint256 GetBestBlock() const = 0;

    /**
     * Check coinbase maturity.
     *
     * @param outpoint The coinbase outpoint
     * @param nSpendHeight Height at which the output will be spent
     * @param maturity Required coinbase maturity
     * @return true if mature, false if immature
     */
    virtual bool CheckCoinbaseMaturity(const COutPoint& outpoint,
                                       int nSpendHeight,
                                       int maturity) const = 0;
};

/**
 * Check expected difficulty for next block.
 *
 * @param pindexPrev Previous block index
 * @param params Consensus parameters
 * @return Expected nBits value
 */
uint32_t GetNextWorkRequired(const storage::CBlockIndex* pindexPrev,
                             const Consensus::Params& params);

#endif // INTCOIN_CONSENSUS_VALIDATION_H
