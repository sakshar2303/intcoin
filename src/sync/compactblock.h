// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_COMPACTBLOCK_H
#define INTCOIN_SYNC_COMPACTBLOCK_H

#include <primitives/block.h>
#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

// Forward declarations
namespace mempool {
class Mempool;
}

namespace blocksync {

/**
 * Short transaction ID size.
 *
 * BIP152 uses 6-byte short IDs, which provides sufficient collision resistance
 * for typical block sizes. The probability of collision is approximately
 * n^2 / (2 * 2^48) where n is the number of transactions.
 */
static constexpr size_t SHORT_TXID_SIZE = 6;

/**
 * PrefilledTransaction - A transaction that is sent in full within a compact block.
 *
 * Used for:
 * - Coinbase transaction (always at index 0)
 * - High-priority transactions the sender expects receiver won't have
 * - Transactions that would cause short ID collisions
 */
struct PrefilledTransaction {
    // Differentially encoded index (relative to previous prefilled tx)
    uint16_t index{0};

    // The full transaction
    CTransactionRef tx;

    PrefilledTransaction() = default;
    PrefilledTransaction(uint16_t idx, CTransactionRef txIn)
        : index(idx), tx(std::move(txIn)) {}

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, index);
        tx->Serialize(s);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, index);
        CMutableTransaction mtx;
        mtx.Unserialize(s);
        tx = MakeTransactionRef(mtx);
    }

    bool operator==(const PrefilledTransaction& other) const {
        return index == other.index && tx->GetHash() == other.tx->GetHash();
    }
};

/**
 * CompactBlock - Efficient block relay structure.
 *
 * Instead of sending full transactions, compact blocks send:
 * 1. Block header
 * 2. A nonce for short ID calculation
 * 3. Short (6-byte) transaction IDs
 * 4. Prefilled transactions (coinbase + any the sender expects are missing)
 *
 * This is particularly valuable for INTcoin where Dilithium5 signatures
 * are 4627 bytes each - compact blocks avoid re-transmitting these large
 * signatures for transactions already in the receiver's mempool.
 *
 * BIP152 specifies two modes:
 * - Low-bandwidth mode: Send inv, wait for getdata, send cmpctblock
 * - High-bandwidth mode: Send cmpctblock directly on new block
 */
struct CompactBlock {
    // Block header (80 bytes)
    CBlockHeader header;

    // Nonce for short ID calculation (8 bytes)
    // Combined with block hash to create unique short ID key per block
    uint64_t nonce{0};

    // Short transaction IDs (6 bytes each)
    // Truncated SipHash of txid, keyed by header hash + nonce
    std::vector<uint64_t> shortTxIds;

    // Prefilled transactions (coinbase + any expected to be missing)
    // Indexes are differentially encoded
    std::vector<PrefilledTransaction> prefilledTxs;

    CompactBlock() = default;

    SERIALIZE_METHODS(CompactBlock, obj) {
        READWRITE(obj.header, obj.nonce, obj.shortTxIds, obj.prefilledTxs);
    }

    // Get the block hash
    uint256 GetHash() const { return header.GetHash(); }

    // Check if this is a valid compact block structure
    bool IsValid() const;

    // Get total number of transactions (short IDs + prefilled)
    size_t GetTxCount() const;
};

/**
 * BlockTransactionsRequest - Request for specific transactions.
 *
 * Sent when a node receives a compact block but is missing some transactions.
 * The sender should respond with BlockTransactions containing the requested txs.
 */
struct BlockTransactionsRequest {
    // Block hash identifying which block these transactions belong to
    uint256 blockHash;

    // Indexes of transactions we need (0 = coinbase, 1 = first tx after coinbase, etc.)
    // Differentially encoded in serialization
    std::vector<uint16_t> indexes;

    BlockTransactionsRequest() = default;
    explicit BlockTransactionsRequest(const uint256& hash) : blockHash(hash) {}

    template<typename Stream>
    void Serialize(Stream& s) const {
        ::Serialize(s, blockHash);
        // Differential encoding for indexes
        std::vector<uint16_t> encoded;
        encoded.reserve(indexes.size());
        uint16_t prev = 0;
        for (uint16_t idx : indexes) {
            encoded.push_back(idx - prev);
            prev = idx + 1;  // +1 because next diff is from idx+1
        }
        ::Serialize(s, encoded);
    }

    template<typename Stream>
    void Unserialize(Stream& s) {
        ::Unserialize(s, blockHash);
        std::vector<uint16_t> encoded;
        ::Unserialize(s, encoded);
        indexes.clear();
        indexes.reserve(encoded.size());
        uint16_t prev = 0;
        for (uint16_t diff : encoded) {
            uint16_t idx = prev + diff;
            indexes.push_back(idx);
            prev = idx + 1;
        }
    }
};

/**
 * BlockTransactions - Response with requested transactions.
 *
 * Sent in response to BlockTransactionsRequest, contains the full transactions
 * that were requested.
 */
struct BlockTransactions {
    // Block hash these transactions belong to
    uint256 blockHash;

    // The requested transactions, in order
    std::vector<CTransactionRef> txs;

    BlockTransactions() = default;
    explicit BlockTransactions(const uint256& hash) : blockHash(hash) {}

    SERIALIZE_METHODS(BlockTransactions, obj) {
        READWRITE(obj.blockHash, obj.txs);
    }
};

/**
 * Reconstruction state for tracking progress.
 */
enum class ReconstructionState {
    WAITING_FOR_TRANSACTIONS,  // Missing some transactions
    COMPLETE,                   // All transactions available, block ready
    FAILED                      // Reconstruction failed (collision, invalid data)
};

/**
 * CompactBlockReconstructor - Reconstructs full blocks from compact blocks.
 *
 * When a compact block is received:
 * 1. Call InitFromCompactBlock() with the compact block and mempool
 * 2. Check IsComplete() - if true, GetBlock() returns the full block
 * 3. If not complete, GetMissingIndexes() returns which txs to request
 * 4. When BlockTransactions arrives, call AddTransactions()
 * 5. Check IsComplete() again
 */
class CompactBlockReconstructor {
public:
    CompactBlockReconstructor() = default;

    /**
     * Initialize reconstruction from a compact block.
     *
     * Attempts to match short IDs against transactions in the mempool.
     * Prefilled transactions are directly used.
     *
     * @param cmpct   The compact block to reconstruct
     * @param mempool The mempool to search for transactions (may be nullptr for testing)
     * @return true if initialization succeeded (does not mean complete)
     */
    bool InitFromCompactBlock(const CompactBlock& cmpct, const mempool::Mempool* mempool);

    /**
     * Add missing transactions received from peer.
     *
     * @param txs Transactions received in response to BlockTransactionsRequest
     * @return true if all provided transactions were valid and matched
     */
    bool AddTransactions(const BlockTransactions& txs);

    /**
     * Check if reconstruction is complete.
     */
    bool IsComplete() const { return m_state == ReconstructionState::COMPLETE; }

    /**
     * Check if reconstruction failed.
     */
    bool IsFailed() const { return m_state == ReconstructionState::FAILED; }

    /**
     * Get current reconstruction state.
     */
    ReconstructionState GetState() const { return m_state; }

    /**
     * Get the reconstructed block.
     *
     * @return Full block if complete, nullptr otherwise
     */
    std::shared_ptr<CBlock> GetBlock() const;

    /**
     * Get indexes of missing transactions.
     *
     * Use this to create a BlockTransactionsRequest.
     */
    std::vector<uint16_t> GetMissingIndexes() const;

    /**
     * Get block hash.
     */
    const uint256& GetBlockHash() const { return m_blockHash; }

    /**
     * Get number of transactions found in mempool.
     */
    size_t GetMempoolHits() const { return m_mempoolHits; }

    /**
     * Get number of transactions that were prefilled.
     */
    size_t GetPrefilledCount() const { return m_prefilledCount; }

    /**
     * Get total transaction count.
     */
    size_t GetTotalTxCount() const { return m_txs.size(); }

    /**
     * Get error message if failed.
     */
    const std::string& GetError() const { return m_error; }

private:
    // Try to find transaction by short ID in mempool
    CTransactionRef FindInMempool(uint64_t shortId, const mempool::Mempool* mempool);

    // Finalize block reconstruction
    bool FinalizeBlock();

    // Block data
    uint256 m_blockHash;
    CBlockHeader m_header;
    uint64_t m_nonce{0};

    // Transaction slots (nullptr = missing)
    std::vector<CTransactionRef> m_txs;

    // Short IDs for missing transactions (index -> short ID)
    std::map<size_t, uint64_t> m_missingShortIds;

    // SipHash keys derived from header + nonce
    uint64_t m_sipKey0{0};
    uint64_t m_sipKey1{0};

    // State
    ReconstructionState m_state{ReconstructionState::WAITING_FOR_TRANSACTIONS};
    std::string m_error;

    // Statistics
    size_t m_mempoolHits{0};
    size_t m_prefilledCount{0};
};

// ============================================================================
// Helper Functions
// ============================================================================

/**
 * Create a compact block from a full block.
 *
 * @param block  The full block
 * @param nonce  Random nonce for short ID calculation
 * @return Compact block representation
 */
CompactBlock CreateCompactBlock(const CBlock& block, uint64_t nonce);

/**
 * Calculate short transaction ID.
 *
 * Uses SipHash-2-4 with keys derived from block header hash and nonce.
 * The result is truncated to 6 bytes (48 bits).
 *
 * @param txid    Transaction ID
 * @param header  Block header (for deriving SipHash key)
 * @param nonce   Compact block nonce
 * @return 6-byte short ID (stored in lower 48 bits of uint64_t)
 */
uint64_t CalculateShortTxId(const uint256& txid, const CBlockHeader& header, uint64_t nonce);

/**
 * Derive SipHash keys from block header and nonce.
 *
 * k0, k1 = SHA3(header_hash || nonce)
 *
 * @param header Block header
 * @param nonce  Compact block nonce
 * @param k0     Output: first 64-bit key
 * @param k1     Output: second 64-bit key
 */
void DeriveSipHashKeys(const CBlockHeader& header, uint64_t nonce, uint64_t& k0, uint64_t& k1);

/**
 * Compute short ID using pre-computed SipHash keys.
 *
 * @param txid Transaction ID
 * @param k0   First SipHash key
 * @param k1   Second SipHash key
 * @return 6-byte short ID
 */
uint64_t ComputeShortTxId(const uint256& txid, uint64_t k0, uint64_t k1);

/**
 * SipHash-2-4 implementation.
 *
 * Used for computing short transaction IDs.
 *
 * @param k0    First 64-bit key
 * @param k1    Second 64-bit key
 * @param data  Data to hash
 * @param len   Length of data
 * @return 64-bit hash result
 */
uint64_t SipHash24(uint64_t k0, uint64_t k1, const uint8_t* data, size_t len);

/**
 * Convenience overload for uint256.
 */
inline uint64_t SipHash24(uint64_t k0, uint64_t k1, const uint256& hash) {
    return SipHash24(k0, k1, hash.begin(), 32);
}

} // namespace blocksync

#endif // INTCOIN_SYNC_COMPACTBLOCK_H
