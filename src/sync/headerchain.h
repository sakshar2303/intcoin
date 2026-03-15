// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_SYNC_HEADERCHAIN_H
#define INTCOIN_SYNC_HEADERCHAIN_H

#include <primitives/block.h>
#include <primitives/uint256.h>
#include <consensus/params.h>

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace blocksync {

/**
 * A block index entry - contains header data and chain position.
 */
class CBlockIndex {
public:
    // Header data
    int32_t nVersion{0};
    uint256 hashPrevBlock;
    uint256 hashMerkleRoot;
    uint32_t nTime{0};
    uint32_t nBits{0};
    uint32_t nNonce{0};

    // Chain state
    int nHeight{-1};
    uint256 nChainWork;  // Cumulative work
    CBlockIndex* pprev{nullptr};

    CBlockIndex() = default;
    explicit CBlockIndex(const CBlockHeader& header);

    // Get block hash
    uint256 GetBlockHash() const;

    // Get header
    CBlockHeader GetBlockHeader() const;

    // Comparison (by chain work)
    bool operator<(const CBlockIndex& other) const {
        return nChainWork < other.nChainWork;
    }
};

/**
 * Header chain manager.
 *
 * Maintains the chain of block headers and tracks the best chain.
 * Implements header-first synchronization where headers are downloaded
 * and validated before blocks.
 */
class HeaderChain {
public:
    HeaderChain();
    ~HeaderChain();

    // Non-copyable
    HeaderChain(const HeaderChain&) = delete;
    HeaderChain& operator=(const HeaderChain&) = delete;

    /**
     * Initialize with genesis block.
     */
    bool Initialize(const CBlockHeader& genesis, const Consensus::Params& params);

    /**
     * Add a header to the chain.
     *
     * @param header    Header to add
     * @param error     Error message if failed
     * @return The block index, or nullptr if invalid
     */
    CBlockIndex* AddHeader(const CBlockHeader& header, std::string& error);

    /**
     * Add multiple headers.
     *
     * @param headers   Headers to add (must be in order)
     * @param error     Error message if any failed
     * @return Number of headers accepted
     */
    size_t AddHeaders(const std::vector<CBlockHeader>& headers, std::string& error);

    /**
     * Get block index by hash.
     */
    CBlockIndex* GetBlockIndex(const uint256& hash) const;

    /**
     * Get best (tip) block index.
     */
    CBlockIndex* GetBestHeader() const { return m_bestHeader; }

    /**
     * Get genesis block index.
     */
    CBlockIndex* GetGenesisIndex() const { return m_genesisIndex; }

    /**
     * Get header height.
     */
    int GetHeight() const;

    /**
     * Get total chain work.
     */
    const uint256& GetChainWork() const;

    /**
     * Find common ancestor between two headers.
     */
    CBlockIndex* FindCommonAncestor(CBlockIndex* a, CBlockIndex* b) const;

    /**
     * Get header locator (for getheaders).
     *
     * Returns block hashes at exponentially spaced heights:
     * tip, tip-1, tip-2, tip-4, tip-8, ..., genesis
     */
    std::vector<uint256> GetLocator() const;
    std::vector<uint256> GetLocator(const CBlockIndex* index) const;

    /**
     * Find fork point from locator.
     */
    CBlockIndex* FindForkPoint(const std::vector<uint256>& locator) const;

    /**
     * Check if header chain contains a hash.
     */
    bool Contains(const uint256& hash) const;

    /**
     * Get number of headers.
     */
    size_t Size() const { return m_blockIndex.size(); }

    /**
     * Get headers from a starting point.
     *
     * @param start     Starting block (exclusive)
     * @param maxCount  Maximum headers to return
     * @return Vector of headers
     */
    std::vector<CBlockHeader> GetHeaders(const CBlockIndex* start, size_t maxCount) const;

private:
    /**
     * Validate header against consensus rules.
     */
    bool CheckHeader(const CBlockHeader& header, std::string& error) const;

    /**
     * Calculate work for a header.
     */
    uint256 GetBlockProof(const CBlockHeader& header) const;

    /**
     * Evict oldest headers when chain exceeds MAX_HEADER_CHAIN_SIZE.
     *
     * SECURITY: Prevents unbounded memory growth from header spam.
     * Evicts headers furthest from the current tip first.
     *
     * @param targetSize Target size after eviction
     */
    void EvictOldHeaders(size_t targetSize);

    mutable std::mutex m_mutex;
    std::map<uint256, std::unique_ptr<CBlockIndex>> m_blockIndex;
    CBlockIndex* m_genesisIndex{nullptr};
    CBlockIndex* m_bestHeader{nullptr};
    Consensus::Params m_params;
};

/**
 * Maximum headers per getheaders message.
 */
static constexpr size_t MAX_HEADERS_RESULTS = 2000;

/**
 * Maximum headers to store in the header chain.
 *
 * SECURITY: Limits memory usage to prevent DoS attacks from peers sending
 * unlimited headers. At ~200 bytes per CBlockIndex, 500,000 headers = ~100MB.
 * This allows approximately 2 years of blocks at 2-minute intervals.
 *
 * When limit is reached, oldest headers (furthest from tip) are evicted.
 */
static constexpr size_t MAX_HEADER_CHAIN_SIZE = 500000;

/**
 * Maximum reasonable block height for validation.
 *
 * SECURITY: Prevents integer overflow and unreasonable peer claims.
 * At 2-minute blocks, 10 million blocks = ~38 years.
 */
static constexpr int MAX_REASONABLE_HEIGHT = 10000000;

} // namespace blocksync

#endif // INTCOIN_SYNC_HEADERCHAIN_H
