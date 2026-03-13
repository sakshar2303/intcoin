// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <consensus/validation.h>
#include <util/serialize.h>

#include <algorithm>
#include <ctime>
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
        nTotal += txout.nValue;
    }
    return nTotal;
}

// ============================================================================
// Block Validation
// ============================================================================

uint256 GetTargetFromBits(uint32_t nBits) {
    // Extract exponent and mantissa
    int nShift = (nBits >> 24) & 0xFF;
    uint32_t nWord = nBits & 0x007FFFFF;

    // Handle negative encoding
    if (nBits & 0x00800000) {
        nWord = 0;  // Negative values are invalid
    }

    uint256 target;
    if (nShift <= 3) {
        nWord >>= 8 * (3 - nShift);
        target = uint256(static_cast<uint8_t>(nWord & 0xFF));
    } else {
        target = uint256(static_cast<uint8_t>(nWord & 0xFF));
        for (int i = 1; i < 3 && nWord > 0; i++) {
            nWord >>= 8;
            // Shift target left by 8 bits and add next byte
            std::array<uint8_t, 32> data{};
            for (size_t j = 0; j < 32; j++) {
                data[j] = target[j];
            }
            // Shift left by 8
            for (int j = 31; j > 0; j--) {
                data[j] = data[j - 1];
            }
            data[0] = static_cast<uint8_t>(nWord & 0xFF);
            target = uint256(std::span<const uint8_t>(data));
        }
        // Shift left by remaining bytes
        int nLeftShift = 8 * (nShift - 3);
        for (int i = 0; i < nLeftShift / 8; i++) {
            std::array<uint8_t, 32> data{};
            for (size_t j = 0; j < 32; j++) {
                data[j] = target[j];
            }
            for (int j = 31; j > 0; j--) {
                data[j] = data[j - 1];
            }
            data[0] = 0;
            target = uint256(std::span<const uint8_t>(data));
        }
    }

    return target;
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
        nSigOps += GetTransactionSigOpCount(*tx);
    }

    // Check sigops limit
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

int64_t GetTransactionSigOpCount(const CTransaction& tx) {
    // Count signature operations in outputs
    // For post-quantum, each CHECKSIG is 1 sigop
    int64_t nSigOps = 0;

    // Simple counting: each output with CHECKSIG counts as 1
    for (const auto& txout : tx.vout) {
        // Check for OP_CHECKSIG (0xac) or OP_CHECKSIG_DILITHIUM (0xc0)
        for (uint8_t byte : txout.scriptPubKey) {
            if (byte == 0xac || byte == 0xc0) {
                nSigOps++;
            }
        }
    }

    // Also count in inputs (scriptSig doesn't contain CHECKSIG, but count anyway)
    for (const auto& txin : tx.vin) {
        for (uint8_t byte : txin.scriptSig) {
            if (byte == 0xac || byte == 0xc0) {
                nSigOps++;
            }
        }
    }

    return nSigOps;
}

size_t GetBlockSerializedSize(const CBlock& block) {
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    block.Serialize(writer);
    return data.size();
}
