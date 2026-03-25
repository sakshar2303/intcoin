// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <consensus/validation.h>
#include <consensus/dos_protection.h>
#include <consensus/versionbits.h>
#include <pow/difficulty.h>
#include <util/logging.h>
#include <util/serialize.h>

#include <algorithm>
#include <ctime>
#include <limits>
#include <set>

// ============================================================================
// Transaction Validation
// ============================================================================

bool CheckTransaction(const CTransaction& tx, TxValidationState& state) {
    const std::string txid_short = tx.GetHash().ToString().substr(0, 16);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
        "Starting tx validation: txid=" + txid_short + "... inputs=" + std::to_string(tx.vin.size()) +
        " outputs=" + std::to_string(tx.vout.size()));

    // Check for empty inputs
    if (tx.vin.empty()) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
            "REJECTED txid=" + txid_short + "... reason=bad-txns-vin-empty (no inputs)");
        return state.Invalid(TxValidationResult::TX_CONSENSUS,
                             "bad-txns-vin-empty",
                             "Transaction has no inputs");
    }

    // Check for empty outputs
    if (tx.vout.empty()) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
            "REJECTED txid=" + txid_short + "... reason=bad-txns-vout-empty (no outputs)");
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
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
            "REJECTED txid=" + txid_short + "... reason=bad-txns-undersize size=" +
            std::to_string(ss.size()) + " min_required=" + std::to_string(consensus::ResourceLimits::MIN_TX_SIZE));
        return state.Invalid(TxValidationResult::TX_CONSENSUS,
                             "bad-txns-undersize",
                             "Transaction too small");
    }

    // Check output values
    CAmount nTotalOutput = 0;
    for (size_t i = 0; i < tx.vout.size(); ++i) {
        const auto& txout = tx.vout[i];
        if (txout.nValue < 0) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
                "REJECTED txid=" + txid_short + "... reason=bad-txns-vout-negative output_index=" +
                std::to_string(i) + " value=" + std::to_string(txout.nValue));
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-vout-negative",
                                 "Output has negative value");
        }
        if (txout.nValue > MAX_MONEY) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
                "REJECTED txid=" + txid_short + "... reason=bad-txns-vout-toolarge output_index=" +
                std::to_string(i) + " value=" + std::to_string(txout.nValue) + " max=" + std::to_string(MAX_MONEY));
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-vout-toolarge",
                                 "Output value too large");
        }
        nTotalOutput += txout.nValue;
        if (!MoneyRange(nTotalOutput)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
                "REJECTED txid=" + txid_short + "... reason=bad-txns-txouttotal-toolarge total_output=" +
                std::to_string(nTotalOutput));
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-txns-txouttotal-toolarge",
                                 "Total output value too large");
        }
    }

    // Check for duplicate inputs
    std::set<COutPoint> vInOutPoints;
    for (const auto& txin : tx.vin) {
        if (!vInOutPoints.insert(txin.prevout).second) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
                "REJECTED txid=" + txid_short + "... reason=bad-txns-inputs-duplicate prevout=" +
                txin.prevout.hash.ToString().substr(0, 16) + ":" + std::to_string(txin.prevout.n));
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
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
                "REJECTED txid=" + txid_short + "... reason=bad-cb-length scriptsig_size=" +
                std::to_string(tx.vin[0].scriptSig.size()) + " (valid range: 2-100)");
            return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                 "bad-cb-length",
                                 "Coinbase script size out of range");
        }
    } else {
        // Non-coinbase must not have null prevouts
        for (size_t i = 0; i < tx.vin.size(); ++i) {
            const auto& txin = tx.vin[i];
            if (txin.prevout.IsNull()) {
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
                    "REJECTED txid=" + txid_short + "... reason=bad-txns-prevout-null input_index=" +
                    std::to_string(i));
                return state.Invalid(TxValidationResult::TX_CONSENSUS,
                                     "bad-txns-prevout-null",
                                     "Non-coinbase has null prevout");
            }
        }
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckTransaction",
        "PASSED txid=" + txid_short + "... total_output=" + std::to_string(nTotalOutput) +
        " tx_size=" + std::to_string(ss.size()));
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
    const std::string hash_short = header.GetHash().ToString().substr(0, 16);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeader",
        "Starting header validation: hash=" + hash_short + "... version=" + std::to_string(header.nVersion) +
        " time=" + std::to_string(header.nTime) + " nBits=0x" +
        ([&]() { std::ostringstream ss; ss << std::hex << header.nBits; return ss.str(); })());

    // Get current time if not provided
    if (nTimeNow == 0) {
        nTimeNow = std::time(nullptr);
    }

    // Check block timestamp not too far in future
    if (static_cast<int64_t>(header.nTime) > nTimeNow + MAX_FUTURE_BLOCK_TIME) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeader",
            "REJECTED hash=" + hash_short + "... reason=time-too-new block_time=" +
            std::to_string(header.nTime) + " current_time=" + std::to_string(nTimeNow) +
            " max_future=" + std::to_string(MAX_FUTURE_BLOCK_TIME));
        return state.Invalid(BlockValidationResult::BLOCK_TIME_FUTURE,
                             "time-too-new",
                             "Block timestamp too far in future");
    }

    // Check version (must be positive)
    if (header.nVersion < 1) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeader",
            "REJECTED hash=" + hash_short + "... reason=bad-version version=" + std::to_string(header.nVersion));
        return state.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                             "bad-version",
                             "Block version must be positive");
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeader",
        "PASSED hash=" + hash_short + "...");
    return true;
}

bool CheckProofOfWork(const CBlockHeader& header,
                      const Consensus::Params& params) {
    const std::string hash_short = header.GetHash().ToString().substr(0, 16);

    // Get target from nBits
    uint256 target = GetTargetFromBits(header.nBits);

    // Check that target is not above powLimit
    if (target > params.powLimit) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckProofOfWork",
            "REJECTED hash=" + hash_short + "... reason=target-above-powlimit nBits=0x" +
            ([&]() { std::ostringstream ss; ss << std::hex << header.nBits; return ss.str(); })());
        return false;
    }

    // Check that hash meets target
    uint256 hash = header.GetHash();
    if (hash > target) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckProofOfWork",
            "REJECTED hash=" + hash_short + "... reason=hash-above-target hash=" + hash.ToString().substr(0, 16) +
            " target=" + target.ToString().substr(0, 16));
        return false;
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckProofOfWork",
        "PASSED hash=" + hash_short + "... meets target");
    return true;
}

bool CheckBlock(const CBlock& block,
                BlockValidationState& state,
                const Consensus::Params& params,
                int64_t nTimeNow) {
    const std::string hash_short = block.GetHash().ToString().substr(0, 16);

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
        "Starting block validation: hash=" + hash_short + "... tx_count=" + std::to_string(block.vtx.size()));

    // Check header
    if (!CheckBlockHeader(block, state, params, nTimeNow)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=header-check-failed");
        return false;
    }

    // Check that block has at least one transaction
    if (block.vtx.empty()) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=bad-blk-length (no transactions)");
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-length",
                             "Block has no transactions");
    }

    // Check transaction count limit
    // This prevents DoS via blocks with excessive transaction counts which
    // could exhaust memory during validation even within block size limits
    if (block.vtx.size() > params.nMaxBlockTransactions) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=bad-blk-txns-count tx_count=" +
            std::to_string(block.vtx.size()) + " max=" + std::to_string(params.nMaxBlockTransactions));
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-txns-count",
                             "Block has too many transactions");
    }

    // First transaction must be coinbase
    if (!block.vtx[0]->IsCoinBase()) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=bad-cb-missing (first tx not coinbase)");
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-cb-missing",
                             "First transaction is not coinbase");
    }

    // Other transactions must not be coinbase
    for (size_t i = 1; i < block.vtx.size(); i++) {
        if (block.vtx[i]->IsCoinBase()) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-cb-multiple coinbase_at_index=" + std::to_string(i));
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-cb-multiple",
                                 "Multiple coinbase transactions");
        }
    }

    // Check merkle root
    uint256 computedMerkle = BlockMerkleRoot(block);
    if (computedMerkle != block.hashMerkleRoot) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=bad-txnmrklroot computed=" +
            computedMerkle.ToString().substr(0, 16) + " header=" + block.hashMerkleRoot.ToString().substr(0, 16));
        return state.Invalid(BlockValidationResult::BLOCK_MUTATED,
                             "bad-txnmrklroot",
                             "Merkle root mismatch");
    }

    // Check block size
    size_t nBlockSize = GetBlockSerializedSize(block);
    if (nBlockSize > params.nMaxBlockSize) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=bad-blk-size size=" +
            std::to_string(nBlockSize) + " max=" + std::to_string(params.nMaxBlockSize));
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-size",
                             "Block too large");
    }

    // Check each transaction
    int64_t nSigOps = 0;
    for (size_t txIdx = 0; txIdx < block.vtx.size(); ++txIdx) {
        const auto& tx = block.vtx[txIdx];
        TxValidationState txState;
        if (!CheckTransaction(*tx, txState)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-txns tx_index=" + std::to_string(txIdx) +
                " tx_reject_reason=" + txState.GetRejectReason());
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-txns",
                                 txState.GetRejectReason());
        }
        int64_t nTxSigOps = GetTransactionSigOpCount(*tx);

        // CRITICAL: Check for overflow before accumulating sigops
        if (nTxSigOps > params.nMaxBlockSigOps - nSigOps) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-blk-sigops tx_index=" + std::to_string(txIdx) +
                " cumulative_sigops=" + std::to_string(nSigOps) + " tx_sigops=" + std::to_string(nTxSigOps) +
                " max=" + std::to_string(params.nMaxBlockSigOps));
            return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                 "bad-blk-sigops",
                                 "Too many signature operations");
        }
        nSigOps += nTxSigOps;
    }

    // Check sigops limit (already checked incrementally above, but verify final)
    if (nSigOps > params.nMaxBlockSigOps) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
            "REJECTED hash=" + hash_short + "... reason=bad-blk-sigops total_sigops=" +
            std::to_string(nSigOps) + " max=" + std::to_string(params.nMaxBlockSigOps));
        return state.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                             "bad-blk-sigops",
                             "Too many signature operations");
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlock",
        "PASSED hash=" + hash_short + "... tx_count=" + std::to_string(block.vtx.size()) +
        " size=" + std::to_string(nBlockSize) + " sigops=" + std::to_string(nSigOps));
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
    const std::string hash_short = header.GetHash().ToString().substr(0, 16);

    // Skip if already past this stage
    if (stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
            "SKIPPED hash=" + hash_short + "... already passed header validation");
        return true;
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
        "Starting header+PoW validation: hash=" + hash_short + "... version=" + std::to_string(header.nVersion) +
        " time=" + std::to_string(header.nTime) + " skipPoW=" + (skipPoW ? "true" : "false"));

    // Get current time if not provided
    if (nTimeNow == 0) {
        nTimeNow = std::time(nullptr);
    }

    // Check block timestamp not too far in future
    if (static_cast<int64_t>(header.nTime) > nTimeNow + MAX_FUTURE_BLOCK_TIME) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
            "REJECTED hash=" + hash_short + "... reason=time-too-new block_time=" + std::to_string(header.nTime) +
            " current_time=" + std::to_string(nTimeNow) + " max_future=" + std::to_string(MAX_FUTURE_BLOCK_TIME) +
            " (block is " + std::to_string(static_cast<int64_t>(header.nTime) - nTimeNow) + "s in future)");
        return stateMachine.Invalid(BlockValidationResult::BLOCK_TIME_FUTURE,
                                     "time-too-new",
                                     "Block timestamp too far in future");
    }

    // Check version (must be positive)
    if (header.nVersion < 1) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
            "REJECTED hash=" + hash_short + "... reason=bad-version version=" + std::to_string(header.nVersion));
        return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                     "bad-version",
                                     "Block version must be positive");
    }

    // Skip PoW checks if requested (for testing)
    if (!skipPoW) {
        // Check nBits encoding is valid
        if (!IsValidBits(header.nBits)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
                "REJECTED hash=" + hash_short + "... reason=bad-diffbits-encoding nBits=0x" +
                ([&]() { std::ostringstream ss; ss << std::hex << header.nBits; return ss.str(); })());
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "bad-diffbits-encoding",
                                         "Invalid nBits encoding");
        }

        // Check proof-of-work
        uint256 target = GetTargetFromBits(header.nBits);

        // Check that target is not above powLimit
        if (target > params.powLimit) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
                "REJECTED hash=" + hash_short + "... reason=high-target target=" + target.ToString().substr(0, 16) +
                " powLimit=" + params.powLimit.ToString().substr(0, 16));
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "high-target",
                                         "Target above powLimit");
        }

        // Check that target is not zero
        if (target.IsNull()) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
                "REJECTED hash=" + hash_short + "... reason=zero-target nBits=0x" +
                ([&]() { std::ostringstream ss; ss << std::hex << header.nBits; return ss.str(); })());
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "zero-target",
                                         "Target is zero");
        }

        // Check that hash meets target
        uint256 hash = header.GetHash();
        if (hash > target) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
                "REJECTED hash=" + hash_short + "... reason=high-hash hash=" + hash.ToString().substr(0, 32) +
                " target=" + target.ToString().substr(0, 32) + " (PoW insufficient)");
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_POW,
                                         "high-hash",
                                         "Hash does not meet target");
        }

        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
            "PoW check passed: hash=" + hash_short + "...");
    }

    // Header is valid
    stateMachine.AdvanceToStage(BlockValidationStage::HEADER_VALID);
    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockHeaderWithPoW",
        "PASSED hash=" + hash_short + "... advanced to HEADER_VALID stage");
    return true;
}

bool ContextualCheckBlock(const CBlock& block,
                          BlockValidationStateMachine& stateMachine,
                          const Consensus::Params& params,
                          const storage::CBlockIndex* pindexPrev,
                          int64_t nMedianTimePast,
                          int64_t nTimeNow) {
    const std::string hash_short = block.GetHash().ToString().substr(0, 16);
    const int expectedHeight = pindexPrev ? (pindexPrev->nHeight + 1) : 0;

    // Skip if already past this stage
    if (stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
            "SKIPPED hash=" + hash_short + "... already passed contextual validation");
        return true;
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
        "Starting contextual validation: hash=" + hash_short + "... expected_height=" + std::to_string(expectedHeight) +
        " block_time=" + std::to_string(block.nTime) + " mtp=" + std::to_string(nMedianTimePast));

    // Must have passed header validation first
    if (!stateMachine.HasPassedStage(BlockValidationStage::HEADER_VALID)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
            "REJECTED hash=" + hash_short + "... reason=header-not-validated (validation order error)");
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
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
            "REJECTED hash=" + hash_short + "... reason=time-too-old block_time=" + std::to_string(block.nTime) +
            " mtp=" + std::to_string(nMedianTimePast) + " (block must be > MTP)");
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
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                    "REJECTED hash=" + hash_short + "... reason=bad-diffbits block_nBits=0x" +
                    ([&]() { std::ostringstream ss; ss << std::hex << block.nBits; return ss.str(); })() +
                    " expected=0x" +
                    ([&]() { std::ostringstream ss; ss << std::hex << nExpectedBits; return ss.str(); })());
                return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                             "bad-diffbits",
                                             "Incorrect difficulty target");
            }
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "Difficulty mismatch allowed (testnet): hash=" + hash_short + "...");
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
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "REJECTED hash=" + hash_short + "... reason=time-too-old-vs-parent block_time=" +
                std::to_string(block.nTime) + " parent_time=" + std::to_string(nParentTime) +
                " min_allowed=" + std::to_string(minAllowedTime));
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_HEADER,
                                         "time-too-old-vs-parent",
                                         "Block timestamp too early relative to parent");
        }

        // Check that block builds on previous block
        if (block.hashPrevBlock != pindexPrev->GetBlockHash()) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-prevblk block_prev=" +
                block.hashPrevBlock.ToString().substr(0, 16) + " expected=" +
                pindexPrev->GetBlockHash().ToString().substr(0, 16));
            return stateMachine.Invalid(BlockValidationResult::BLOCK_INVALID_PREV,
                                         "bad-prevblk",
                                         "Block does not build on expected previous block");
        }
    }

    // Check block structure (transactions, merkle root, etc.)
    BlockValidationState blockState;
    if (!CheckBlock(block, blockState, params, nTimeNow)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
            "REJECTED hash=" + hash_short + "... reason=CheckBlock-failed reject_reason=" +
            blockState.GetRejectReason());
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
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-height-overflow parent_height=" +
                std::to_string(pindexPrev->nHeight));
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
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-cb-height coinbase scriptSig is empty");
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
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-cb-height invalid height encoding size=" +
                std::to_string(nHeightSize) + " scriptSig_size=" + std::to_string(scriptSig.size()));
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
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                    "REJECTED hash=" + hash_short + "... reason=bad-cb-height-negative decoded_height=" +
                    std::to_string(nCoinbaseHeight) + " msb=0x" +
                    ([&]() { std::ostringstream ss; ss << std::hex << static_cast<int>(msb); return ss.str(); })());
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-cb-height-negative",
                                             "Coinbase height is negative");
            }
        }

        // Verify height matches expected
        if (nCoinbaseHeight != static_cast<int64_t>(nHeight)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
                "REJECTED hash=" + hash_short + "... reason=bad-cb-height coinbase_height=" +
                std::to_string(nCoinbaseHeight) + " expected=" + std::to_string(nHeight));
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-cb-height",
                                         "Coinbase height mismatch: expected " +
                                         std::to_string(nHeight) + ", got " +
                                         std::to_string(nCoinbaseHeight));
        }
    }

    // Contextual validation passed
    stateMachine.AdvanceToStage(BlockValidationStage::CONTEXTUAL_VALID);
    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:ContextualCheckBlock",
        "PASSED hash=" + hash_short + "... height=" + std::to_string(nHeight) +
        " advanced to CONTEXTUAL_VALID stage");
    return true;
}

bool CheckBlockScripts(const CBlock& block,
                       BlockValidationStateMachine& stateMachine,
                       const IUTXOView& utxoView,
                       uint32_t flags,
                       int nHeight,
                       const Consensus::Params& params) {
    const std::string hash_short = block.GetHash().ToString().substr(0, 16);

    // Skip if already past this stage
    if (stateMachine.HasPassedStage(BlockValidationStage::SCRIPTS_VALID)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
            "SKIPPED hash=" + hash_short + "... already passed script validation");
        return true;
    }

    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
        "Starting script validation: hash=" + hash_short + "... height=" + std::to_string(nHeight) +
        " tx_count=" + std::to_string(block.vtx.size()) + " flags=0x" +
        ([&]() { std::ostringstream ss; ss << std::hex << flags; return ss.str(); })());

    // Must have passed contextual validation first
    if (!stateMachine.HasPassedStage(BlockValidationStage::CONTEXTUAL_VALID)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
            "REJECTED hash=" + hash_short + "... reason=contextual-not-validated (validation order error)");
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "contextual-not-validated",
                                     "Contextual validation required before script check");
    }

    // BIP30: Check that no transaction outputs already exist in the UTXO set
    // This prevents duplicate coinbase transactions from overwriting existing UTXOs
    for (size_t txIdx = 0; txIdx < block.vtx.size(); ++txIdx) {
        const auto& tx = block.vtx[txIdx];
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
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                    "REJECTED hash=" + hash_short + "... reason=bad-txns-BIP30 duplicate_output=" +
                    txid.ToString().substr(0, 16) + ":" + std::to_string(i) + " tx_index=" + std::to_string(txIdx));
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
        const std::string txid_short = tx.GetHash().ToString().substr(0, 16);

        // Coinbase doesn't have input scripts to verify
        if (tx.IsCoinBase()) {
            CAmount coinbaseValue = GetTransactionOutputValue(tx);
            // CRITICAL: Check for overflow in coinbase output accumulation
            if (!MoneyRange(coinbaseValue)) {
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                    "REJECTED hash=" + hash_short + "... reason=bad-cb-value-overflow coinbase_value=" +
                    std::to_string(coinbaseValue));
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-cb-value-overflow",
                                             "Coinbase output value overflow");
            }
            if (!MoneyRange(nTotalOutputValue + coinbaseValue)) {
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                    "REJECTED hash=" + hash_short + "... reason=bad-txns-outputvalues-overflow");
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
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                    "REJECTED hash=" + hash_short + "... reason=bad-txns-inputs-missingorspent tx_index=" +
                    std::to_string(txIndex) + " txid=" + txid_short + " input_index=" + std::to_string(inputIndex) +
                    " prevout=" + txin.prevout.hash.ToString().substr(0, 16) + ":" + std::to_string(txin.prevout.n));
                return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                             "bad-txns-inputs-missingorspent",
                                             "Input refers to missing or spent coin");
            }

            // Check coinbase maturity
            if (!utxoView.CheckCoinbaseMaturity(txin.prevout, nHeight, params.nCoinbaseMaturity)) {
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                    "REJECTED hash=" + hash_short + "... reason=bad-txns-premature-spend-of-coinbase tx_index=" +
                    std::to_string(txIndex) + " txid=" + txid_short + " input_index=" + std::to_string(inputIndex) +
                    " prevout=" + txin.prevout.hash.ToString().substr(0, 16) + ":" + std::to_string(txin.prevout.n) +
                    " maturity_required=" + std::to_string(params.nCoinbaseMaturity));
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
                logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                    "REJECTED hash=" + hash_short + "... reason=bad-txns-script-failed tx_index=" +
                    std::to_string(txIndex) + " txid=" + txid_short + " input_index=" + std::to_string(inputIndex) +
                    " script_error=" + ScriptErrorString(serror));
                return stateMachine.Invalid(BlockValidationResult::BLOCK_SCRIPT_FAILED,
                                             "bad-txns-script-failed",
                                             std::string("Script verification failed: ") +
                                             ScriptErrorString(serror));
            }
        }

        CAmount nOutputValue = GetTransactionOutputValue(tx);

        // CRITICAL: Check for overflow before accumulating input/output totals
        if (!MoneyRange(nTotalInputValue + nInputValue)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                "REJECTED hash=" + hash_short + "... reason=bad-txns-inputvalues-overflow tx_index=" +
                std::to_string(txIndex) + " txid=" + txid_short);
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-inputvalues-overflow",
                                         "Total input values overflow");
        }
        if (!MoneyRange(nTotalOutputValue + nOutputValue)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                "REJECTED hash=" + hash_short + "... reason=bad-txns-outputvalues-overflow tx_index=" +
                std::to_string(txIndex) + " txid=" + txid_short);
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-outputvalues-overflow",
                                         "Total output values overflow");
        }

        nTotalInputValue += nInputValue;
        nTotalOutputValue += nOutputValue;

        // Check that inputs >= outputs
        if (nInputValue < nOutputValue) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                "REJECTED hash=" + hash_short + "... reason=bad-txns-in-belowout tx_index=" +
                std::to_string(txIndex) + " txid=" + txid_short + " input_value=" +
                std::to_string(nInputValue) + " output_value=" + std::to_string(nOutputValue));
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-in-belowout",
                                         "Transaction inputs less than outputs");
        }

        CAmount nTxFee = nInputValue - nOutputValue;

        // Check for fee overflow before accumulating
        if (!MoneyRange(nFees + nTxFee)) {
            logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
                "REJECTED hash=" + hash_short + "... reason=bad-txns-fee-overflow tx_index=" +
                std::to_string(txIndex) + " txid=" + txid_short);
            return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                         "bad-txns-fee-overflow",
                                         "Total fees overflow");
        }

        nFees += nTxFee;
    }

    // CRITICAL: Final sanity check on accumulated values
    // This guards against any edge cases missed by incremental checks
    if (!MoneyRange(nFees)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
            "REJECTED hash=" + hash_short + "... reason=bad-txns-fee-outofrange total_fees=" + std::to_string(nFees));
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-txns-fee-outofrange",
                                     "Total fees out of valid money range");
    }
    if (!MoneyRange(nTotalInputValue)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
            "REJECTED hash=" + hash_short + "... reason=bad-txns-total-inputs-outofrange");
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-txns-total-inputs-outofrange",
                                     "Total input values out of valid money range");
    }
    if (!MoneyRange(nTotalOutputValue)) {
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
            "REJECTED hash=" + hash_short + "... reason=bad-txns-total-outputs-outofrange");
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-txns-total-outputs-outofrange",
                                     "Total output values out of valid money range");
    }

    // Verify coinbase value doesn't exceed allowed
    if (!CheckCoinbaseValue(block, nFees, params, nHeight)) {
        CAmount subsidy = GetBlockSubsidy(nHeight, params);
        CAmount coinbaseValue = GetTransactionOutputValue(*block.vtx[0]);
        logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
            "REJECTED hash=" + hash_short + "... reason=bad-cb-amount coinbase_value=" +
            std::to_string(coinbaseValue) + " max_allowed=" + std::to_string(subsidy + nFees) +
            " (subsidy=" + std::to_string(subsidy) + " fees=" + std::to_string(nFees) + ")");
        return stateMachine.Invalid(BlockValidationResult::BLOCK_CONSENSUS,
                                     "bad-cb-amount",
                                     "Coinbase value exceeds allowed");
    }

    // Scripts validated
    stateMachine.AdvanceToStage(BlockValidationStage::SCRIPTS_VALID);
    logging::GetLogger().Debug(logging::Category::VALIDATION, "validation.cpp:CheckBlockScripts",
        "PASSED hash=" + hash_short + "... height=" + std::to_string(nHeight) + " total_fees=" +
        std::to_string(nFees) + " total_inputs=" + std::to_string(nTotalInputValue) +
        " total_outputs=" + std::to_string(nTotalOutputValue) + " advanced to SCRIPTS_VALID stage");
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

    // Delegate to the deterministic integer-based implementation in pow/difficulty.h
    // This ensures consensus matches across all platforms (no floating-point divergence)
    int newHeight = pindexPrev->nHeight + 1;

    // Build callback to retrieve headers by height from the storage::CBlockIndex chain
    auto getBlockHeader = [pindexPrev](int height) -> CBlockHeader {
        const storage::CBlockIndex* pindex = pindexPrev;
        while (pindex && pindex->nHeight > height) {
            pindex = pindex->pprev;
        }
        if (pindex && pindex->nHeight == height) {
            return pindex->GetBlockHeader();
        }
        return CBlockHeader{};
    };

    CBlockHeader prevHeader = pindexPrev->GetBlockHeader();
    return mining::GetNextWorkRequiredV5(&prevHeader, newHeight, params, getBlockHeader);
}
