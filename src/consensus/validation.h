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
};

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
 * Maximum block time ahead of current time (2 hours).
 */
static constexpr int64_t MAX_FUTURE_BLOCK_TIME = 2 * 60 * 60;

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

#endif // INTCOIN_CONSENSUS_VALIDATION_H
