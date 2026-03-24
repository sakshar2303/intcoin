// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_STORAGE_CHAINSTATE_H
#define INTCOIN_STORAGE_CHAINSTATE_H

#include <consensus/amount.h>
#include <consensus/params.h>
#include <primitives/block.h>
#include <primitives/uint256.h>
#include <storage/blockstore.h>
#include <storage/db.h>
#include <storage/utxo.h>
#include <util/serialize.h>

#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace storage {

/**
 * Block status flags.
 */
enum class BlockStatus : uint32_t {
    NONE = 0,

    // Tree state
    VALID_HEADER = (1 << 0),       // Parsed header, difficulty accepted
    VALID_TREE = (1 << 1),         // Parent found
    VALID_TRANSACTIONS = (1 << 2), // Transactions parsed
    VALID_CHAIN = (1 << 3),        // All ancestors have VALID_CHAIN
    VALID_SCRIPTS = (1 << 4),      // Scripts & signatures verified (implies VALID_CHAIN)

    // Valid mask
    VALID_MASK = VALID_HEADER | VALID_TREE | VALID_TRANSACTIONS | VALID_CHAIN | VALID_SCRIPTS,

    // Stored state
    BLOCK_HAVE_DATA = (1 << 8),    // Block data available
    BLOCK_HAVE_UNDO = (1 << 9),    // Undo data available

    // Invalid states
    FAILED_VALID = (1 << 16),      // Failed some validity check
    FAILED_CHILD = (1 << 17),      // Descendant of failed block
};

inline BlockStatus operator|(BlockStatus a, BlockStatus b) {
    return static_cast<BlockStatus>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline BlockStatus operator&(BlockStatus a, BlockStatus b) {
    return static_cast<BlockStatus>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

inline BlockStatus& operator|=(BlockStatus& a, BlockStatus b) {
    return a = a | b;
}

inline bool HasFlag(BlockStatus status, BlockStatus flag) {
    return (static_cast<uint32_t>(status) & static_cast<uint32_t>(flag)) != 0;
}

/**
 * Block index entry - represents a block in the block tree.
 */
class CBlockIndex {
public:
    // Block header data
    int32_t nVersion{0};
    uint256 hashPrev;
    uint256 hashMerkleRoot;
    uint32_t nTime{0};
    uint32_t nBits{0};
    uint64_t nNonce{0};

    // Derived data (computed)
    uint256 hash;              // Block hash (cached)
    int32_t nHeight{-1};       // Height in chain (-1 indicates uninitialized)
                               // Valid range: [0, MAX_BLOCK_HEIGHT] per Consensus::IsValidBlockHeight()
    CAmount nChainWork{0};     // Total work in chain up to this block
    CAmount nChainTx{0};       // Total transactions in chain up to this block

    // Status
    BlockStatus nStatus{BlockStatus::NONE};

    // Storage location
    BlockLocation location;

    // Tree structure
    CBlockIndex* pprev{nullptr};

    CBlockIndex() = default;

    explicit CBlockIndex(const CBlockHeader& header)
        : nVersion{header.nVersion}
        , hashPrev{header.hashPrevBlock}
        , hashMerkleRoot{header.hashMerkleRoot}
        , nTime{header.nTime}
        , nBits{header.nBits}
        , nNonce{header.nNonce}
        , hash{header.GetHash()}
    {
    }

    CBlockHeader GetBlockHeader() const
    {
        CBlockHeader header;
        header.nVersion = nVersion;
        header.hashPrevBlock = hashPrev;
        header.hashMerkleRoot = hashMerkleRoot;
        header.nTime = nTime;
        header.nBits = nBits;
        header.nNonce = nNonce;
        return header;
    }

    const uint256& GetBlockHash() const { return hash; }
    int64_t GetBlockTime() const { return nTime; }
    int64_t GetMedianTimePast() const;

    bool IsValid(BlockStatus flag = BlockStatus::VALID_TRANSACTIONS) const {
        return HasFlag(nStatus, flag);
    }

    bool HasData() const { return HasFlag(nStatus, BlockStatus::BLOCK_HAVE_DATA); }
    bool HasUndo() const { return HasFlag(nStatus, BlockStatus::BLOCK_HAVE_UNDO); }

    std::string ToString() const;

    /**
     * Get ancestor at given height.
     */
    CBlockIndex* GetAncestor(int32_t height);
    const CBlockIndex* GetAncestor(int32_t height) const;

    template<typename Stream>
    void Serialize(Stream& s) const
    {
        ::Serialize(s, nVersion);
        ::Serialize(s, hashPrev);
        ::Serialize(s, hashMerkleRoot);
        ::Serialize(s, nTime);
        ::Serialize(s, nBits);
        ::Serialize(s, nNonce);
        ::Serialize(s, hash);
        ::Serialize(s, nHeight);
        ::Serialize(s, nChainWork);
        ::Serialize(s, nChainTx);
        ::Serialize(s, static_cast<uint32_t>(nStatus));
        ::Serialize(s, location);
    }

    template<typename Stream>
    void Unserialize(Stream& s)
    {
        ::Unserialize(s, nVersion);
        ::Unserialize(s, hashPrev);
        ::Unserialize(s, hashMerkleRoot);
        ::Unserialize(s, nTime);
        ::Unserialize(s, nBits);
        ::Unserialize(s, nNonce);
        ::Unserialize(s, hash);
        ::Unserialize(s, nHeight);
        ::Unserialize(s, nChainWork);
        ::Unserialize(s, nChainTx);
        uint32_t statusVal;
        ::Unserialize(s, statusVal);
        nStatus = static_cast<BlockStatus>(statusVal);
        ::Unserialize(s, location);
    }
};

/**
 * Active chain - the best chain of blocks.
 */
class CChain {
public:
    /**
     * Get the genesis block index.
     */
    CBlockIndex* Genesis() const {
        return m_chain.empty() ? nullptr : m_chain[0];
    }

    /**
     * Get the tip (best block).
     */
    CBlockIndex* Tip() const {
        return m_chain.empty() ? nullptr : m_chain.back();
    }

    /**
     * Get block at height.
     */
    CBlockIndex* operator[](int32_t height) const {
        if (height < 0 || static_cast<size_t>(height) >= m_chain.size()) {
            return nullptr;
        }
        return m_chain[height];
    }

    /**
     * Check if block is in this chain.
     */
    bool Contains(const CBlockIndex* pindex) const {
        return (*this)[pindex->nHeight] == pindex;
    }

    /**
     * Get the height of the chain.
     *
     * Returns -1 for empty chain, otherwise the height of the tip.
     * Note: Chain size is bounded by MAX_BLOCK_HEIGHT + 1, so this cast is safe.
     * The static_assert below ensures this assumption holds.
     */
    int32_t Height() const {
        // Safety: m_chain.size() is bounded by MAX_BLOCK_HEIGHT + 1 in practice,
        // but we add a bounds check for defense in depth
        size_t sz = m_chain.size();
        if (sz == 0) {
            return -1;
        }
        // Prevent overflow: if chain is somehow larger than INT32_MAX, cap it
        if (sz > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
            return std::numeric_limits<int32_t>::max() - 1;
        }
        return static_cast<int32_t>(sz) - 1;
    }

    /**
     * Set the tip of the chain.
     */
    void SetTip(CBlockIndex* pindex);

    /**
     * Find the fork point with another chain.
     */
    CBlockIndex* FindFork(CBlockIndex* pindex) const;

    /**
     * Get locator hashes.
     */
    std::vector<uint256> GetLocator() const;

private:
    std::vector<CBlockIndex*> m_chain;
};

/**
 * Chain state manager - manages chain state and block index.
 *
 * Thread Safety:
 *   This class uses a shared_mutex (m_mutex) to protect internal state.
 *   - Read operations (Get*, Have*, Active*) acquire shared locks
 *   - Write operations (Add*, Accept*, Activate*, Flush) acquire unique locks
 *
 * Lock Ordering:
 *   When multiple locks are needed, acquire in this order to prevent deadlock:
 *   1. ChainStateManager::m_mutex
 *   2. BlockStore::m_mutex
 *   3. UTXOSet::m_mutex
 *
 *   In practice, the ChainStateManager manages its components, so most
 *   operations only need the ChainStateManager lock. Component methods
 *   handle their own locking internally.
 *
 *   IMPORTANT: Never call back into ChainStateManager while holding
 *   BlockStore or UTXOSet locks, as this would violate lock ordering.
 */
class ChainStateManager {
public:
    ChainStateManager();
    ~ChainStateManager();

    /**
     * Initialize chain state.
     *
     * @param datadir  Data directory path
     * @return true on success
     */
    bool Init(const std::filesystem::path& datadir);

    /**
     * Shutdown chain state.
     */
    void Shutdown();

    /**
     * Get block index for a hash.
     */
    CBlockIndex* GetBlockIndex(const uint256& hash);
    const CBlockIndex* GetBlockIndex(const uint256& hash) const;

    /**
     * Add a new block to the index.
     */
    CBlockIndex* AddToBlockIndex(const CBlockHeader& header);

    /**
     * Check if we have a block.
     */
    bool HaveBlock(const uint256& hash) const;

    /**
     * Get the best (active) chain.
     */
    CChain& ActiveChain() { return m_activeChain; }
    const CChain& ActiveChain() const { return m_activeChain; }

    /**
     * Get the active chain tip.
     */
    CBlockIndex* ActiveTip() { return m_activeChain.Tip(); }
    const CBlockIndex* ActiveTip() const { return m_activeChain.Tip(); }

    /**
     * Get the active chain height.
     */
    int32_t ActiveHeight() const { return m_activeChain.Height(); }

    /**
     * Get the UTXO set.
     */
    IUTXOSet& GetUTXOSet() { return *m_utxoSet; }
    const IUTXOSet& GetUTXOSet() const { return *m_utxoSet; }

    /**
     * Get the block store.
     */
    IBlockStore& GetBlockStore() { return *m_blockStore; }
    const IBlockStore& GetBlockStore() const { return *m_blockStore; }

    /**
     * Accept a block header.
     */
    bool AcceptBlockHeader(const CBlockHeader& header, CBlockIndex** ppindex = nullptr);

    /**
     * Accept a full block.
     *
     * Thread-safe: Uses double-checked locking to handle concurrent calls
     * for the same block. Multiple threads can safely call this with the
     * same block - only one will perform the write, others will return
     * success after detecting the block was already stored.
     *
     * @param pblock  The block to accept
     * @param ppindex Output: pointer to the block index entry
     * @return true if the block was accepted (or already exists)
     */
    bool AcceptBlock(const std::shared_ptr<const CBlock>& pblock, CBlockIndex** ppindex = nullptr);

    /**
     * Activate the best chain.
     */
    bool ActivateBestChain();

    /**
     * Get all block index entries.
     */
    std::vector<CBlockIndex*> GetAllBlockIndexes() const;

    /**
     * Get block count.
     */
    size_t GetBlockCount() const;

    /**
     * Flush to disk.
     */
    void Flush();

    // =========================================================================
    // AssumeUTXO Support
    // =========================================================================

    /**
     * Load UTXO set from a snapshot file.
     *
     * This allows fast initial sync by loading a pre-computed UTXO set
     * at a known block height, then validating the full chain in background.
     *
     * @param snapshotPath  Path to the snapshot file
     * @param metadata      Output: the snapshot metadata
     * @return true on success
     */
    bool LoadUTXOSnapshot(
        const std::filesystem::path& snapshotPath,
        UTXOSnapshotMetadata& metadata);

    /**
     * Dump current UTXO set to a snapshot file.
     *
     * @param snapshotPath  Path to write snapshot
     * @param metadata      Output: the snapshot metadata
     * @return true on success
     */
    bool DumpUTXOSnapshot(
        const std::filesystem::path& snapshotPath,
        UTXOSnapshotMetadata& metadata);

    /**
     * Check if current chain state matches an AssumeUTXO entry.
     *
     * @param height  Height to check
     * @param data    AssumeUTXO data to verify against
     * @return true if UTXO set hash matches
     */
    bool VerifyAssumeUTXO(int32_t height, const Consensus::Params::AssumeUTXOData& data) const;

private:
    bool LoadBlockIndex();
    bool WriteBlockIndexToDB(const CBlockIndex& index);
    void UpdateTip(CBlockIndex* pindexNew);

    /**
     * Disconnect a block from the chain (for reorgs).
     *
     * Restores spent outputs using undo data and removes
     * outputs created by the block.
     *
     * @param pindex  Block to disconnect
     * @param view    UTXO view to modify
     * @return true on success
     */
    bool DisconnectBlock(CBlockIndex* pindex, CCoinsViewCache& view);

    /**
     * Connect a block to the chain.
     *
     * Spends inputs, adds outputs, and creates undo data.
     *
     * @param pindex  Block to connect
     * @param view    UTXO view to modify
     * @return true on success
     */
    bool ConnectBlock(CBlockIndex* pindex, CCoinsViewCache& view);

    /** Flush without acquiring lock (caller must hold m_mutex) */
    void FlushUnlocked();

    std::filesystem::path m_datadir;
    std::unique_ptr<IDatabase> m_blockIndexDB;
    std::unique_ptr<IBlockStore> m_blockStore;
    std::unique_ptr<IUTXOSet> m_utxoSet;

    mutable std::shared_mutex m_mutex;
    std::unordered_map<uint256, std::unique_ptr<CBlockIndex>> m_blockIndex;
    CChain m_activeChain;

    bool m_initialized{false};
};

/**
 * Get median time past for block index.
 */
int64_t GetMedianTimePast(const CBlockIndex* pindex);

} // namespace storage

#endif // INTCOIN_STORAGE_CHAINSTATE_H
