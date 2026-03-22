// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/validation.h>
#include <consensus/dos_protection.h>
#include <consensus/versionbits.h>
#include <util/serialize.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <limits>
#include <set>

// ============================================================================
// Transaction Validation
// ============================================================================

bool CheckTransaction(const CTransaction& tx, TxValidationState& state) {
    // Check for empty inputs
    if (tx.vin.empty()) {
        return state.Invalid(TxValidationResult::TX_CONSENSUS,
                             "bad-txns-vin-empty",
                             "Transaction has no inputs");
    }

    // Check for empty outputs
    if (tx.vout.empty()) {
        return state.Invalid(TxValidationResult::TX_CONSENSUS,
                             "bad-txns-vout-empty",
                             "Transaction has no outputs");
    }

    // IIP-53: Reject transactions <= 64 bytes (merkle-tx confusion attack prevention)
    // Merkle inner nodes are 64 bytes (2 × SHA3-256 = 2 × 32 bytes)
    // A 64-byte transaction could be confused with a merkle node
    DataStream ss;
    ::Serialize(ss, tx);
    if (ss.size() < consensus::ResourceLimits::MIN_TX_SIZE) {
        return state.Invalid(TxValidationResult::TX_CONSENSUS,
                             "bad-txns-undersize",
                             "Transaction too small");
    }

    // Check output values
    CAmount nTotalOutput = 0;
    for (const auto& txout : tx.vout) {
        if (txout.nValue < 0) {
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-vout-negative",
                                 "Output has negative value");
        }
        if (txout.nValue > MAX_MONEY) {
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-vout-toolarge",
                                 "Output value too large");
        }
        nTotalOutput += txout.nValue;
        if (!MoneyRange(nTotalOutput)) {
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-txouttotal-toolarge",
                                 "Total output value too large");
        }
    }

    // Check for duplicate inputs
    std::set<COutPoint> vInOutPoints;
    for (const auto& txin : tx.vin) {
        if (!vInOutPoints.insert(txin.prevout).second) {
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-inputs-duplicate",
                                 "Duplicate input");
        }
    }

    // Coinbase-specific checks
    if (tx.IsCoinBase()) {
        // Coinbase script must be between 2 and 100 bytes
        if (tx.vin[0].scriptSig.size() < 2 ||
            tx.vin[0].scriptSig.size() > 100) {
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-cb-length",
                                 "Coinbase script size out of range");
        }
    } else {
        // Non-coinbase must not have null prevouts
        for (const auto& txin : tx.vin) {
            if (txin.prevout.IsNull()) {
                return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                     "bad-txns-prevout-null",
                                     "Non-coinbase has null prevout");
            }
        }
    }

    return true;
}

CAmount GetTransactionOutputValue(const CTransaction& tx) {
    CAmount nTotal = 0;
    for (const auto& txout : tx.vout) {
        // CRITICAL: Check for overflow before accumulating
        // If adding would exceed MAX_MONEY, return MAX_MONEY + 1 to indicate overflow
        if (!MoneyRange(txout.nValue) || !MoneyRange(nTotal + txout.nValue)) {
            return MAX_MONEY + 1;  // Signal overflow to caller
        }
        nTotal += txout.nValue;
    }
    return nTotal;
}

// ============================================================================
// Block Validation
// ============================================================================

bool IsValidBits(uint32_t nBits) {
    // Check for invalid nBits encoding
    int nShift = (nBits >> 24) & 0xFF;

    // Negative encoding (sign bit set)
    if (nBits & 0x00800000) {
        return false;
    }

    // Exponent out of range (would overflow uint256)
    if (nShift > 34) {
        return false;
    }

    // Zero mantissa with non-zero exponent
    uint32_t nWord = nBits & 0x007FFFFF;
    if (nWord == 0 && nShift > 0) {
        return false;
    }

    return true;
}

uint256 GetTargetFromBits(uint32_t nBits) {
    // Compact bits format (standard "nBits" encoding):
    //   Bits 24-31: exponent (nSize) - number of bytes in the full target
    //   Bits 0-22:  mantissa (nWord) - the significant 3 bytes
    //   Bit 23:     sign bit (must be 0 for valid targets)
    //
    // Target = mantissa * 256^(exponent-3)
    //
    // The mantissa bytes are placed at position [exponent-3, exponent-1] in the
    // little-endian uint256, with byte 0 of mantissa at position exponent-3.
    //
    // This O(1) implementation replaces the previous O(n) byte-shifting algorithm.

    int nSize = (nBits >> 24) & 0xFF;
    uint32_t nWord = nBits & 0x007FFFFF;

    // Handle negative encoding (sign bit set) - return zero target
    if (nBits & 0x00800000) {
        return uint256();
    }

    // Handle overflow - nSize > 32 would place bytes outside uint256
    // Also reject nSize > 34 which is clearly invalid
    if (nSize > 34) {
        return uint256();
    }

    // Zero mantissa means zero target
    if (nWord == 0) {
        return uint256();
    }

    // Build target directly in a single pass - O(1) instead of O(nSize)
    std::array<uint8_t, 32> data{};

    if (nSize <= 3) {
        // Mantissa is right-shifted to fit in nSize bytes
        // Example: nSize=2, nWord=0x00ABCD -> target = 0x00AB (shift right by 8)
        nWord >>= 8 * (3 - nSize);
        for (int i = 0; i < nSize; i++) {  // nSize <= 3, so i < 32 is always true
            data[i] = static_cast<uint8_t>(nWord & 0xFF);
            nWord >>= 8;
        }
    } else {
        // Mantissa is left-shifted by (nSize - 3) bytes
        // Place 3 mantissa bytes starting at position (nSize - 3)
        // Since nSize is in range [4, 34] (nSize > 3 and derived from uint8), pos is in [1, 31]
        int pos = nSize - 3;
        if (pos + 2 < 32) {
            // All 3 bytes fit within uint256
            data[pos] = static_cast<uint8_t>(nWord & 0xFF);
            data[pos + 1] = static_cast<uint8_t>((nWord >> 8) & 0xFF);
            data[pos + 2] = static_cast<uint8_t>((nWord >> 16) & 0xFF);
        } else if (pos + 1 < 32) {
            // Only 2 bytes fit (pos == 30)
            data[pos] = static_cast<uint8_t>(nWord & 0xFF);
            data[pos + 1] = static_cast<uint8_t>((nWord >> 8) & 0xFF);
        } else {
            // Only 1 byte fits (pos == 31)
            data[pos] = static_cast<uint8_t>(nWord & 0xFF);
        }
        // Note: pos is always < 32 since nSize comes from uint8 (max 255) minus 3
    }

    return uint256(std::span<const uint8_t>(data));
}

uint32_t GetBitsFromTarget(const uint256& target) {
    // Find the most significant byte
    int nSize = 32;
    while (nSize > 0 && target[nSize - 1] == 0) {
        nSize--;
    }

    if (nSize == 0) {
        return 0;
    }

    uint32_t nWord = 0;
    if (nSize <= 3) {
        nWord = target[0] | (static_cast<uint32_t>(target[1]) << 8) |
                (static_cast<uint32_t>(target[2]) << 16);
        nWord >>= 8 * (3 - nSize);
    } else {
        nWord = static_cast<uint32_t>(target[nSize - 3]) |
                (static_cast<uint32_t>(target[nSize - 2]) << 8) |
                (static_cast<uint32_t>(target[nSize - 1]) << 16);
    }

    // Handle sign bit
    if (nWord & 0x00800000) {
        nWord >>= 8;
        nSize++;
    }

    return (static_cast<uint32_t>(nSize) << 24) | nWord;
}

bool CheckProofOfWorkHash(const uint256& hash, uint32_t nBits) {
    uint256 target = GetTargetFromBits(nBits);

    // Check that target is not zero
    if (target.IsNull()) {
        return false;
    }

    // Check hash <= target
    return hash <= target;
}

bool CheckBlockHeader(const CBlockHeader& header,
                      BlockValidationState& state,
                      const Consensus::Params& params,
                      int64_t nTimeNow) {
    // Get current time if not provided
    if (nTimeNow == 0) {
        nTimeNow = std::time(nullptr);
    }

    // Check block timestamp not too far in future
    if (static_cast<int64_t>(header.nTime) > nTimeNow + MAX_FUTURE_BLOCK_TIME) {
        return state.Invalid(BlockValidationResult::BLOCK_TIME_FUTURE,
                             "time-too-new",
                             "Block timestamp too far in future");
    }

    // Check version (must be positive)
    if (header.nVersion < 1) {
        return state.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                             "bad-version",
                             "Block version must be positive");
    }

    return true;
}

bool CheckProofOfWork(const CBlockHeader& header,
                      const Consensus::Params& params) {
    // Get target from nBits
    uint256 target = GetTargetFromBits(header.nBits);

    // Check that target is not above powLimit
    if (target > params.powLimit) {
        return false;
    }

    // Check that hash meets target
    uint256 hash = header.GetHash();
    return hash <= target;
}

bool CheckBlock(const CBlock& block,
                BlockValidationState& state,
                const Consensus::Params& params,
                int64_t nTimeNow) {
    // Check header
    if (!CheckBlockHeader(block, state, params, nTimeNow)) {
        return false;
    }

    // Check that block has at least one transaction
    if (block.vtx.empty()) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-length",
                             "Block has no transactions");
    }

    // Check transaction count limit
    // This prevents DoS via blocks with excessive transaction counts which
    // could exhaust memory during validation even within block size limits
    if (block.vtx.size() > params.nMaxBlockTransactions) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-txns-count",
                             "Block has too many transactions");
    }

    // First transaction must be coinbase
    if (!block.vtx[0]->IsCoinBase()) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-cb-missing",
                             "First transaction is not coinbase");
    }

    // Other transactions must not be coinbase
    for (size_t i = 1; i < block.vtx.size(); i++) {
        if (block.vtx[i]->IsCoinBase()) {
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-cb-multiple",
                                 "Multiple coinbase transactions");
        }
    }

    // Check merkle root
    uint256 computedMerkle = BlockMerkleRoot(block);
    if (computedMerkle != block.hashMerkleRoot) {
        return state.Invalid(BlockValidationResult::BLOCK_MUTATED,
                             "bad-txnmrklroot",
                             "Merkle root mismatch");
    }

    // Check block size
    size_t nBlockSize = GetBlockSerializedSize(block);
    if (nBlockSize > params.nMaxBlockSize) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-size",
                             "Block too large");
    }

    // Check each transaction
    int64_t nSigOps = 0;
    for (const auto& tx : block.vtx) {
        TxValidationState txState;
        if (!CheckTransaction(*tx, txState)) {
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-txns",
                                 txState.GetRejectReason());
        }
        int64_t nTxSigOps = GetTransactionSigOpCount(*tx);

        // CRITICAL: Check for overflow before accumulating sigops
        if (nTxSigOps > params.nMaxBlockSigOps - nSigOps) {
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-blk-sigops",
                                 "Too many signature operations");
        }
        nSigOps += nTxSigOps;
    }

    // Check sigops limit (already checked incrementally above, but verify final)
    if (nSigOps > params.nMaxBlockSigOps) {
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-sigops",
                             "Too many signature operations");
    }

    return true;
}

// ============================================================================
// Block Reward
// ============================================================================

CAmount GetBlockSubsidy(int nHeight, const Consensus::Params& params) {
    return params.GetBlockSubsidy(nHeight);
}

bool CheckCoinbaseValue(const CBlock& block,
                        CAmount nFees,
                        const Consensus::Params& params,
                        int nHeight) {
    CAmount nBlockSubsidy = GetBlockSubsidy(nHeight, params);
    CAmount nCoinbaseValue = GetTransactionOutputValue(*block.vtx[0]);

    // CRITICAL: Check for overflow before addition
    // If nBlockSubsidy + nFees would overflow, reject the block
    if (nBlockSubsidy > MAX_MONEY - nFees) {
        return false;  // Would overflow
    }

    return nCoinbaseValue <= nBlockSubsidy + nFees;
}

// ============================================================================
// Timestamp Validation
// ============================================================================

bool CheckBlockTime(int64_t nTime, int64_t nMedianTimePast, int64_t nTimeNow) {
    // Block time must be greater than median time of past 11 blocks
    if (nTime <= nMedianTimePast) {
        return false;
    }

    // Block time must not be too far in the future
    if (nTime > nTimeNow + MAX_FUTURE_BLOCK_TIME) {
        return false;
    }

    return true;
}

// ============================================================================
// Signature Operations
// ============================================================================

/**
 * Count signature operations in a single script.
 * Helper function to avoid code duplication between input and output counting.
 *
 * @param script The script bytes to analyze
 * @return Number of sigops found (capped at reasonable maximum)
 */
static int64_t CountScriptSigOps(const std::vector<uint8_t>& script) {
    int64_t nSigOps = 0;
    static constexpr int64_t MAX_SIGOPS_PER_SCRIPT = 1000;  // Sanity cap

    size_t i = 0;
    while (i < script.size()) {
        uint8_t opcode = script[i++];

        // Check for CHECKSIG opcodes
        if (opcode == 0xac || opcode == 0xc0) {  // OP_CHECKSIG or OP_CHECKSIG_DILITHIUM
            nSigOps++;
        } else if (opcode == 0xae) {  // OP_CHECKMULTISIG
            // Count as 20 sigops (conservative estimate)
            nSigOps += 20;
        } else if (opcode == 0xad || opcode == 0xaf) {  // OP_CHECKSIGVERIFY, OP_CHECKMULTISIGVERIFY
            nSigOps += (opcode == 0xad) ? 1 : 20;
        }

        // Early exit if we hit the cap (prevents DoS from malicious scripts)
        if (nSigOps >= MAX_SIGOPS_PER_SCRIPT) {
            return MAX_SIGOPS_PER_SCRIPT;
        }

        // Skip push data with bounds checking
        // CRITICAL: Ensure we don't read past end of script
        if (opcode <= 0x4b) {
            // Direct push of N bytes
            i += opcode;
            if (i > script.size()) break;  // Bounds check
        } else if (opcode == 0x4c) {  // OP_PUSHDATA1
            if (i >= script.size()) break;  // Bounds check
            size_t len = script[i];
            i += 1 + len;
            if (i > script.size()) break;  // Bounds check
        } else if (opcode == 0x4d) {  // OP_PUSHDATA2
            if (i + 1 >= script.size()) break;  // Bounds check
            uint16_t len = script[i] | (static_cast<uint16_t>(script[i + 1]) << 8);
            i += 2 + len;
            if (i > script.size()) break;  // Bounds check
        } else if (opcode == 0x4e) {  // OP_PUSHDATA4
            if (i + 3 >= script.size()) break;  // Bounds check
            uint32_t len = script[i] | (static_cast<uint32_t>(script[i + 1]) << 8) |
                           (static_cast<uint32_t>(script[i + 2]) << 16) |
                           (static_cast<uint32_t>(script[i + 3]) << 24);
            i += 4 + len;
            if (i > script.size()) break;  // Bounds check
        }
    }

    return nSigOps;
}

int64_t GetTransactionSigOpCount(const CTransaction& tx) {
    // Count signature operations in both inputs and outputs.
    // For post-quantum, each CHECKSIG is 1 sigop.
    // We must properly parse scripts to count only actual opcodes,
    // not raw bytes that happen to match opcode values.

    int64_t nSigOps = 0;

    // Count sigops in outputs (scriptPubKey)
    for (const auto& txout : tx.vout) {
        nSigOps += CountScriptSigOps(txout.scriptPubKey);
    }

    // Count sigops in inputs (scriptSig)
    // Note: For standard transactions, scriptSig should only contain push operations.
    // However, malformed/malicious scripts might include sigops, so we count them
    // for DoS protection. This follows standard practice.
    for (const auto& txin : tx.vin) {
        nSigOps += CountScriptSigOps(txin.scriptSig);
    }

    return nSigOps;
}

size_t GetBlockSerializedSize(const CBlock& block) {
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    block.Serialize(writer);
    return data.size();
}

// ============================================================================
// Block Validation State Machine Functions
// ============================================================================

#include <storage/chainstate.h>
#include <script/interpreter.h>

bool CheckBlockHeaderWithPoW(const CBlockHeader& header,
                              BlockValidationStateMachine& stateMachine,
                              const Consensus::Params& params,
                              int64_t nTimeNow,
                              bool skipPoW) {
    // Skip if already past this stage
    if (stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID)) {
        return true;
    }

    // Get current time if not provided
    if (nTimeNow == 0) {
        nTimeNow = std::time(nullptr);
    }

    // Check block timestamp not too far in future
    if (static_cast<int64_t>(header.nTime) > nTimeNow + MAX_FUTURE_BLOCK_TIME) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_TIME_FUTURE,
                                     "time-too-new",
                                     "Block timestamp too far in future");
    }

    // Check version (must be positive)
    if (header.nVersion < 1) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                     "bad-version",
                                     "Block version must be positive");
    }

    // Skip PoW checks if requested (for testing)
    if (!skipPoW) {
        // Check nBits encoding is valid
        if (!IsValidBits(header.nBits)) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "bad-diffbits-encoding",
                                         "Invalid nBits encoding");
        }

        // Check proof-of-work
        uint256 target = GetTargetFromBits(header.nBits);

        // Check that target is not above powLimit
        if (target > params.powLimit) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "high-target",
                                         "Target above powLimit");
        }

        // Check that target is not zero
        if (target.IsNull()) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "zero-target",
                                         "Target is zero");
        }

        // Check that hash meets target
        uint256 hash = header.GetHash();
        if (hash > target) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "high-hash",
                                         "Hash does not meet target");
        }
    }

    // Header is valid
    stateMachine.AdvanceToStage(BlockValidationStage::HEADER_VALID);
    return true;
}

bool ContextualCheckBlock(const CBlock& block,
                          BlockValidationStateMachine& stateMachine,
                          const Consensus::Params& params,
                          const storage::CBlockIndex* pindexPrev,
                          int64_t nMedianTimePast,
                          int64_t nTimeNow) {
    // Skip if already past this stage
    if (stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID)) {
        return true;
    }

    // Must have passed header validation first
    if (!stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID)) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                     "header-not-validated",
                                     "Header validation required before contextual check");
    }

    // Get current time if not provided
    if (nTimeNow == 0) {
        nTimeNow = std::time(nullptr);
    }

    // Block time must be greater than median time past
    // Genesis block (no previous block) is exempt from this check
    if (pindexPrev != nullptr && static_cast<int64_t>(block.nTime) <= nMedianTimePast) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "time-too-old",
                                     "Block timestamp before median time past");
    }

    // Check expected difficulty (if we have previous block)
    if (pindexPrev != nullptr) {
        // Check that nBits matches expected difficulty
        uint32_t nExpectedBits = GetNextWorkRequired(pindexPrev, params);
        if (block.nBits != nExpectedBits) {
            // Allow min difficulty blocks on testnet
            if (!params.fPowAllowMinDifficultyBlocks) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                             "bad-diffbits",
                                             "Incorrect difficulty target");
            }
        }

        // HIGH PRIORITY: Timestamp monotonicity validation
        // Block timestamp should not be significantly earlier than parent
        // This prevents timestamp manipulation attacks on difficulty
        // Allow up to 10 minutes backwards for clock drift tolerance
        static constexpr int64_t MAX_TIMESTAMP_BACKWARDS = 600;  // 10 minutes
        int64_t nParentTime = pindexPrev->GetBlockTime();
        // Handle edge case: For early blocks where nParentTime could be near epoch (0),
        // avoid underflow by checking if subtraction would go negative
        int64_t minAllowedTime = (nParentTime > MAX_TIMESTAMP_BACKWARDS)
                                     ? (nParentTime - MAX_TIMESTAMP_BACKWARDS)
                                     : 0;
        if (static_cast<int64_t>(block.nTime) < minAllowedTime) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                         "time-too-old-vs-parent",
                                         "Block timestamp too early relative to parent");
        }

        // Check that block builds on previous block
        if (block.hashPrevBlock != pindexPrev->GetBlockHash()) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_PREV,
                                         "bad-prevblk",
                                         "Block does not build on expected previous block");
        }
    }

    // Check block structure (transactions, merkle root, etc.)
    BlockValidationState blockState;
    if (!CheckBlock(block, blockState, params, nTimeNow)) {
        stateMachine.Invalid(blockState.GetResult(),
                              blockState.GetRejectReason(),
                              blockState.GetDebugMessage());
        return false;
    }

    // Calculate block height
    // HIGH PRIORITY: Check for height overflow before incrementing
    // INT_MAX height would be ~4 billion blocks at 2-min intervals = millions of years,
    // but we still guard against it for correctness
    int nHeight = 0;
    if (pindexPrev) {
        if (pindexPrev->nHeight >= std::numeric_limits<int>::max()) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-height-overflow",
                                         "Block height would overflow");
        }
        nHeight = pindexPrev->nHeight + 1;
    }

    // Check coinbase includes correct block height (BIP34 style)
    // Height must be serialized as the first item in coinbase scriptSig
    if (nHeight > 0 && block.vtx.size() > 0 && block.vtx[0]->IsCoinBase()) {
        const std::vector<uint8_t>& scriptSig = block.vtx[0]->vin[0].scriptSig;

        if (scriptSig.empty()) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-cb-height",
                                         "Coinbase scriptSig empty, expected height");
        }

        // Decode the height from scriptSig
        // First byte indicates length of height encoding (OP_PUSHDATA style)
        int nHeightSize = scriptSig[0];
        int64_t nCoinbaseHeight = 0;

        if (nHeightSize >= 1 && nHeightSize <= 4 && scriptSig.size() >= static_cast<size_t>(nHeightSize + 1)) {
            // Little-endian height encoding
            for (int i = 0; i < nHeightSize; i++) {
                nCoinbaseHeight |= static_cast<int64_t>(scriptSig[1 + i]) << (8 * i);
            }
        } else if (nHeightSize == 0) {
            // Height 0 is encoded as OP_0
            nCoinbaseHeight = 0;
        } else {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-cb-height",
                                         "Invalid coinbase height encoding");
        }

        // HIGH PRIORITY: Check for negative height encoding
        // BIP34 uses minimally-encoded script numbers which have a sign bit in the MSB.
        // A malicious block could encode a negative height if the high bit is set.
        //
        // BIP34 scriptSig layout for height:
        //   scriptSig[0]            = nHeightSize (number of bytes for height)
        //   scriptSig[1..nHeightSize] = height in little-endian
        //
        // Examples:
        //   Height 100:  {0x01, 0x64}           -> nHeightSize=1, MSB at index 1
        //   Height 500:  {0x02, 0xf4, 0x01}     -> nHeightSize=2, MSB at index 2
        //   Height 65535:{0x02, 0xff, 0xff}     -> nHeightSize=2, MSB at index 2 (0xff has sign bit!)
        //   Height -1:   {0x01, 0x81}           -> nHeightSize=1, MSB at index 1 (0x81 = -1)
        //
        // For little-endian encoding, the MSB (most significant byte) is at the LAST position,
        // which is scriptSig[nHeightSize]. This is correct because:
        //   - Height bytes start at index 1 (after length prefix)
        //   - Height bytes end at index nHeightSize (inclusive)
        //   - Index nHeightSize is the last byte = MSB in little-endian
        //
        if (nHeightSize >= 1 && scriptSig.size() >= static_cast<size_t>(nHeightSize + 1)) {
            // MSB is at scriptSig[nHeightSize] - the last byte of the little-endian encoded height
            uint8_t msb = scriptSig[nHeightSize];
            if (msb & 0x80) {
                // Sign bit is set - this encodes a negative number in script semantics
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-cb-height-negative",
                                             "Coinbase height is negative");
            }
        }

        // Verify height matches expected
        if (nCoinbaseHeight != static_cast<int64_t>(nHeight)) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-cb-height",
                                         "Coinbase height mismatch: expected " +
                                         std::to_string(nHeight) + ", got " +
                                         std::to_string(nCoinbaseHeight));
        }
    }

    // Contextual validation passed
    stateMachine.AdvanceToStage(BlockValidationStage::CONTEXTUAL_VALID);
    return true;
}

bool CheckBlockScripts(const CBlock& block,
                       BlockValidationStateMachine& stateMachine,
                       const IUTXOView& utxoView,
                       uint32_t flags,
                       int nHeight,
                       const Consensus::Params& params) {
    // Skip if already past this stage
    if (stateMachine.HasPassedStage(BlockValidationStage::SCRIPTS_VALID)) {
        return true;
    }

    // Must have passed contextual validation first
    if (!stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID)) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "contextual-not-validated",
                                     "Contextual validation required before script check");
    }

    // BIP30: Check that no transaction outputs already exist in the UTXO set
    // This prevents duplicate coinbase transactions from overwriting existing UTXOs
    for (const auto& tx : block.vtx) {
        uint256 txid = tx->GetHash();
        for (uint32_t i = 0; i < tx->vout.size(); ++i) {
            // Skip unspendable outputs (OP_RETURN)
            if (!tx->vout[i].scriptPubKey.empty() &&
                tx->vout[i].scriptPubKey[0] == 0x6a) {
                continue;
            }
            COutPoint outpoint(txid, i);
            CTxOut unused;
            if (utxoView.GetCoin(outpoint, unused)) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-txns-BIP30",
                                             "Transaction output already exists in UTXO set");
            }
        }
    }

    // Calculate total fees for coinbase check
    CAmount nFees = 0;
    CAmount nTotalInputValue = 0;
    CAmount nTotalOutputValue = 0;

    // Verify scripts for all transactions (except coinbase)
    for (size_t txIndex = 0; txIndex < block.vtx.size(); txIndex++) {
        const CTransaction& tx = *block.vtx[txIndex];

        // Coinbase doesn't have input scripts to verify
        if (tx.IsCoinBase()) {
            CAmount coinbaseValue = GetTransactionOutputValue(tx);
            // CRITICAL: Check for overflow in coinbase output accumulation
            if (!MoneyRange(coinbaseValue)) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-cb-value-overflow",
                                             "Coinbase output value overflow");
            }
            if (!MoneyRange(nTotalOutputValue + coinbaseValue)) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-txns-outputvalues-overflow",
                                             "Total output values overflow");
            }
            nTotalOutputValue += coinbaseValue;
            continue;
        }

        CAmount nInputValue = 0;

        // Verify each input
        for (size_t inputIndex = 0; inputIndex < tx.vin.size(); inputIndex++) {
            const CTxIn& txin = tx.vin[inputIndex];

            // Look up previous output
            CTxOut prevOut;
            if (!utxoView.GetCoin(txin.prevout, prevOut)) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-txns-inputs-missingorspent",
                                             "Input refers to missing or spent coin");
            }

            // Check coinbase maturity
            if (!utxoView.CheckCoinbaseMaturity(txin.prevout, nHeight, params.nCoinbaseMaturity)) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-txns-premature-spend-of-coinbase",
                                             "Tried to spend coinbase before maturity");
            }

            nInputValue += prevOut.nValue;

            // Create signature checker
            TransactionSignatureChecker checker(&tx, inputIndex, prevOut.nValue);

            // Convert scriptSig and scriptPubKey to CScript
            CScript scriptSig(txin.scriptSig);
            CScript scriptPubKey(prevOut.scriptPubKey);

            // Verify script
            ScriptError serror = ScriptError::OK;
            if (!VerifyScript(scriptSig, scriptPubKey, flags, checker, &serror)) {
                return stateMachine.Invalid(BlockValidationResult::BLOCK_SCRIPT_FAILED,
                                             "bad-txns-script-failed",
                                             std::string("Script verification failed: ") +
                                             ScriptErrorString(serror));
            }
        }

        CAmount nOutputValue = GetTransactionOutputValue(tx);

        // CRITICAL: Check for overflow before accumulating input/output totals
        if (!MoneyRange(nTotalInputValue + nInputValue)) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-inputvalues-overflow",
                                         "Total input values overflow");
        }
        if (!MoneyRange(nTotalOutputValue + nOutputValue)) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-outputvalues-overflow",
                                         "Total output values overflow");
        }

        nTotalInputValue += nInputValue;
        nTotalOutputValue += nOutputValue;

        // Check that inputs >= outputs
        if (nInputValue < nOutputValue) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-in-belowout",
                                         "Transaction inputs less than outputs");
        }

        CAmount nTxFee = nInputValue - nOutputValue;

        // Check for fee overflow before accumulating
        if (!MoneyRange(nFees + nTxFee)) {
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-fee-overflow",
                                         "Total fees overflow");
        }

        nFees += nTxFee;
    }

    // CRITICAL: Final sanity check on accumulated values
    // This guards against any edge cases missed by incremental checks
    if (!MoneyRange(nFees)) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-txns-fee-outofrange",
                                     "Total fees out of valid money range");
    }
    if (!MoneyRange(nTotalInputValue)) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-txns-total-inputs-outofrange",
                                     "Total input values out of valid money range");
    }
    if (!MoneyRange(nTotalOutputValue)) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-txns-total-outputs-outofrange",
                                     "Total output values out of valid money range");
    }

    // Verify coinbase value doesn't exceed allowed
    if (!CheckCoinbaseValue(block, nFees, params, nHeight)) {
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-cb-amount",
                                     "Coinbase value exceeds allowed");
    }

    // Scripts validated
    stateMachine.AdvanceToStage(BlockValidationStage::SCRIPTS_VALID);
    return true;
}

bool ValidateBlock(const CBlock& block,
                   BlockValidationStateMachine& stateMachine,
                   const Consensus::Params& params,
                   const storage::CBlockIndex* pindexPrev,
                   const IUTXOView& utxoView,
                   int64_t nTimeNow,
                   bool skipPoW) {
    // Get current time if not provided
    if (nTimeNow == 0) {
        nTimeNow = std::time(nullptr);
    }

    // Stage 1: Header validation with PoW
    if (!CheckBlockHeaderWithPoW(block, stateMachine, params, nTimeNow, skipPoW)) {
        return false;
    }

    // Calculate median time past from previous block
    int64_t nMedianTimePast = 0;
    if (pindexPrev != nullptr) {
        nMedianTimePast = pindexPrev->GetMedianTimePast();
    }

    // Stage 2: Contextual validation
    if (!ContextualCheckBlock(block, stateMachine, params, pindexPrev, nMedianTimePast, nTimeNow)) {
        return false;
    }

    // Calculate height
    int nHeight = pindexPrev ? (pindexPrev->nHeight + 1) : 0;

    // Stage 3: Script validation
    // Use height-based script flags to enable gradual softfork activation
    uint32_t scriptFlags = Consensus::GetScriptFlags(pindexPrev, params, nullptr);
    if (!CheckBlockScripts(block, stateMachine, utxoView, scriptFlags, nHeight, params)) {
        return false;
    }

    // Mark as fully valid
    stateMachine.AdvanceToStage(BlockValidationStage::FULLY_VALID);
    return true;
}

// ============================================================================
// Difficulty Calculation
// ============================================================================

uint32_t GetNextWorkRequired(const storage::CBlockIndex* pindexPrev,
                             const Consensus::Params& params) {
    // Genesis block
    if (pindexPrev == nullptr) {
        return GetBitsFromTarget(params.powLimit);
    }

    // No retargeting on regtest
    if (params.fPowNoRetargeting) {
        return pindexPrev->nBits;
    }

    // =========================================================================
    // Digishield V5 Algorithm
    // =========================================================================
    // V5 improvements over V3:
    // - Weighted averaging: Recent blocks have more influence (decay factor 0.85)
    // - Asymmetric limits: Difficulty up 16% max, down 8% max per adjustment
    // - Better stability through improved damping
    // =========================================================================

    // Get timestamps for averaging window (newest to oldest)
    const storage::CBlockIndex* pindex = pindexPrev;
    std::vector<int64_t> timestamps;
    timestamps.reserve(params.nDigishieldAveragingWindow + 1);

    for (int i = 0; i <= params.nDigishieldAveragingWindow && pindex != nullptr; i++) {
        timestamps.push_back(pindex->GetBlockTime());
        pindex = pindex->pprev;
    }

    if (timestamps.size() < 2) {
        // Not enough blocks, use min difficulty
        return GetBitsFromTarget(params.powLimit);
    }

    // V5: Calculate weighted average timespan
    // Uses exponential decay: Weight(i) = 0.85^i where i=0 is most recent
    // This gives recent blocks ~3x more influence than oldest blocks
    constexpr double DECAY_FACTOR = 0.85;
    double totalWeight = 0.0;
    double weightedSum = 0.0;

    for (size_t i = 0; i + 1 < timestamps.size(); i++) {
        double weight = std::pow(DECAY_FACTOR, static_cast<double>(i));
        int64_t interval = timestamps[i] - timestamps[i + 1];
        weightedSum += weight * static_cast<double>(interval);
        totalWeight += weight;
    }

    int64_t nActualTimespan = (totalWeight > 0.0)
        ? static_cast<int64_t>(weightedSum / totalWeight * static_cast<double>(timestamps.size() - 1))
        : params.TargetTimespan();

    // Safety: clamp unreasonable values
    constexpr int64_t MAX_REASONABLE_TIMESPAN = 365 * 24 * 60 * 60;
    if (nActualTimespan <= 0) {
        nActualTimespan = params.TargetTimespan();
    }
    if (nActualTimespan > MAX_REASONABLE_TIMESPAN) {
        nActualTimespan = MAX_REASONABLE_TIMESPAN;
    }

    int64_t nTargetTimespan = params.TargetTimespan();

    // V5: Apply asymmetric damping
    // Difficulty increases faster than decreases - protects against hashrate dumps
    // Max increase: 16%, Max decrease: 8% per adjustment
    int64_t maxUpPercent = params.nDigishieldMaxAdjustUp;      // typically 16
    int64_t maxDownPercent = params.nDigishieldMaxAdjustDown / 4;  // typically 8

    // Asymmetric bounds
    int64_t nMinTimespan = nTargetTimespan * (100 - maxUpPercent) / 100;
    int64_t nMaxTimespan = nTargetTimespan * (100 + maxDownPercent) / 100;

    if (nActualTimespan < nMinTimespan) {
        nActualTimespan = nMinTimespan;
    } else if (nActualTimespan > nMaxTimespan) {
        nActualTimespan = nMaxTimespan;
    }

    // Calculate new target using INTEGER-ONLY arithmetic via compact bits
    // This avoids floating-point rounding differences across platforms
    //
    // newTarget = prevTarget * nActualTimespan / nTargetTimespan
    //
    // We scale the mantissa of compact bits representation directly

    uint32_t prevBits = pindexPrev->nBits;

    // Extract exponent and mantissa from compact bits
    int nShift = (prevBits >> 24) & 0xFF;
    int64_t nMantissa = prevBits & 0x007FFFFF;

    // Handle sign bit (shouldn't be set for valid targets)
    if (nMantissa & 0x00800000) {
        nMantissa = 0;
    }

    // Safety: prevent overflow in mantissa scaling
    // nMantissa max is 0x007FFFFF = 8,388,607
    // nActualTimespan is bounded by maxTimespan (~2700 for default params)
    if (nMantissa > 0 && nActualTimespan > 0 && nMantissa > INT64_MAX / nActualTimespan) {
        // Would overflow - cap the multiplication
        nMantissa = INT64_MAX / nActualTimespan;
    }

    // MEDIUM PRIORITY: Guard against division by zero
    // nTargetTimespan is derived from consensus params (nTargetSpacing * averaging window)
    // and should always be positive, but we guard against misconfiguration
    if (nTargetTimespan <= 0) {
        // Fallback to previous difficulty if params are misconfigured
        return pindexPrev->nBits;
    }

    // Scale the mantissa: newMantissa = oldMantissa * actualTimespan / targetTimespan
    nMantissa = nMantissa * nActualTimespan / nTargetTimespan;

    // Normalize: mantissa should be 3 bytes without leading zeros
    while (nMantissa > 0x007FFFFF && nShift < 32) {
        nMantissa >>= 8;
        nShift++;
    }

    while (nMantissa > 0 && (nMantissa & 0x00FF0000) == 0 && nShift > 3) {
        nMantissa <<= 8;
        nShift--;
    }

    // Handle sign bit (clear if set)
    if (nMantissa & 0x00800000) {
        nMantissa >>= 8;
        nShift++;
    }

    // Clamp shift to valid range
    if (nShift > 32) nShift = 32;
    if (nShift < 3) nShift = 3;

    uint32_t newBits = (static_cast<uint32_t>(nShift) << 24) | static_cast<uint32_t>(nMantissa & 0x007FFFFF);

    // Convert to target and check against powLimit
    uint256 bnTarget = GetTargetFromBits(newBits);

    // Ensure we don't exceed powLimit
    if (bnTarget > params.powLimit) {
        return GetBitsFromTarget(params.powLimit);
    }

    // Ensure target is not zero
    if (bnTarget.IsNull()) {
        return pindexPrev->nBits;
    }

    return newBits;
}
