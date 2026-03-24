// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#ifndef INTCOIN_PRIMITIVES_BLOCK_H
#define INTCOIN_PRIMITIVES_BLOCK_H

#include <primitives/transaction.h>
#include <primitives/uint256.h>
#include <util/serialize.h>

#include <vector>

/**
 * Block header.
 *
 * Contains all the metadata about a block except for the transactions.
 * This is what gets hashed for proof-of-work.
 */
class CBlockHeader {
public:
    // Header version
    int32_t nVersion;

    // Hash of the previous block header
    uint256 hashPrevBlock;

    // Merkle root of all transactions in this block
    uint256 hashMerkleRoot;

    // Unix timestamp of when the block was mined
    uint32_t nTime;

    // Difficulty target in compact format
    uint32_t nBits;

    // Nonce used for proof-of-work
    uint32_t nNonce;

    CBlockHeader() { SetNull(); }

    SERIALIZE_METHODS(CBlockHeader, obj) {
        READWRITE(obj.nVersion, obj.hashPrevBlock, obj.hashMerkleRoot,
                  obj.nTime, obj.nBits, obj.nNonce);
    }

    void SetNull() {
        nVersion = 0;
        hashPrevBlock.SetNull();
        hashMerkleRoot.SetNull();
        nTime = 0;
        nBits = 0;
        nNonce = 0;
    }

    bool IsNull() const {
        return nBits == 0;
    }

    // Get the block hash (SHA3-256 of header)
    uint256 GetHash() const;

    // Get the block hash for PoW (RandomX)
    // This is different from GetHash() - RandomX takes the header as input
    uint256 GetPoWHash() const;

    int64_t GetBlockTime() const { return static_cast<int64_t>(nTime); }
};

/**
 * A block consists of a header and a list of transactions.
 */
class CBlock : public CBlockHeader {
public:
    // Transactions in this block
    std::vector<CTransactionRef> vtx;

    // Memory-only flag for blocks received from network
    mutable bool fChecked = false;

    CBlock() { SetNull(); }

    CBlock(const CBlockHeader& header) : CBlockHeader{header} {}

    SERIALIZE_METHODS(CBlock, obj) {
        READWRITE(AsBase<CBlockHeader>(obj), obj.vtx);
    }

    void SetNull() {
        CBlockHeader::SetNull();
        vtx.clear();
        fChecked = false;
    }

    // Get header without transactions
    CBlockHeader GetBlockHeader() const {
        CBlockHeader header;
        header.nVersion = nVersion;
        header.hashPrevBlock = hashPrevBlock;
        header.hashMerkleRoot = hashMerkleRoot;
        header.nTime = nTime;
        header.nBits = nBits;
        header.nNonce = nNonce;
        return header;
    }

    std::string ToString() const;
};

/**
 * Serialization helper for AsBase pattern.
 * Allows serializing the base class portion of a derived class.
 */
template<typename Base, typename Derived>
Base& AsBase(Derived& d) {
    return static_cast<Base&>(d);
}

template<typename Base, typename Derived>
const Base& AsBase(const Derived& d) {
    return static_cast<const Base&>(d);
}

/**
 * Custom serialization for CTransactionRef (shared_ptr).
 */
template<typename Stream>
void Serialize(Stream& s, const CTransactionRef& txRef) {
    txRef->Serialize(s);
}

template<typename Stream>
void Unserialize(Stream& s, CTransactionRef& txRef) {
    CMutableTransaction mtx;
    mtx.Unserialize(s);
    txRef = MakeTransactionRef(mtx);
}

/**
 * Compute Merkle root from a list of transaction hashes.
 *
 * If the list is empty, returns null hash.
 * If odd number of elements, duplicates the last element.
 * Recursively hashes pairs until a single root remains.
 *
 * CVE-2012-2459 mitigation: If mutated is non-null, it will be set to true
 * if a mutation was detected. A mutation occurs when two identical hashes
 * are paired at the end of a level, which can allow different transaction
 * lists to produce the same merkle root.
 *
 * @param hashes   Vector of transaction hashes (consumed/moved)
 * @param mutated  Optional output flag set to true if mutation detected
 * @return         The computed merkle root
 */
uint256 ComputeMerkleRoot(std::vector<uint256> hashes, bool* mutated = nullptr);

/**
 * Compute Merkle root from transactions.
 *
 * @param block    Block containing transactions
 * @param mutated  Optional output flag set to true if mutation detected
 * @return         The computed merkle root
 */
uint256 BlockMerkleRoot(const CBlock& block, bool* mutated = nullptr);

/**
 * Compute the merkle path (proof) for a transaction at a given position.
 *
 * The returned path allows SPV clients to verify that a transaction is
 * included in a block without downloading all transactions.
 *
 * @param block     Block containing the transaction
 * @param position  Index of the transaction in the block (0 = coinbase)
 * @return          Vector of sibling hashes from leaf to root
 */
std::vector<uint256> BlockMerklePath(const CBlock& block, uint32_t position);

/**
 * Compute the merkle path for a given position in a list of hashes.
 *
 * @param hashes    Vector of hashes (leaves of the merkle tree)
 * @param position  Index of the target hash
 * @return          Vector of sibling hashes from leaf to root
 */
std::vector<uint256> ComputeMerklePath(const std::vector<uint256>& hashes, uint32_t position);

/**
 * Describes a place in the block chain to another node.
 *
 * If the other node doesn't have the same branch, it can use this
 * to find a recent common trunk. The further back it is, the further
 * before the fork it may be.
 *
 * Used in getblocks and getheaders P2P messages.
 */
struct CBlockLocator {
    /**
     * Version field for serialization compatibility.
     * Hard-coded to a fixed value since the field has never been used.
     */
    static constexpr int DUMMY_VERSION = 70016;

    /** Block hashes, from tip back towards genesis with exponential spacing. */
    std::vector<uint256> vHave;

    CBlockLocator() = default;

    explicit CBlockLocator(std::vector<uint256>&& have) : vHave(std::move(have)) {}

    explicit CBlockLocator(const std::vector<uint256>& have) : vHave(have) {}

    SERIALIZE_METHODS(CBlockLocator, obj) {
        int nVersion = DUMMY_VERSION;
        READWRITE(nVersion);
        READWRITE(obj.vHave);
    }

    void SetNull() {
        vHave.clear();
    }

    bool IsNull() const {
        return vHave.empty();
    }

    /**
     * Build a block locator from a chain tip.
     *
     * Includes the tip, then exponentially spaced blocks back to genesis:
     * tip, tip-1, tip-2, tip-3, tip-4, tip-5, tip-6, tip-7, tip-8, tip-9,
     * tip-11, tip-15, tip-23, tip-39, tip-71, ...
     *
     * This gives O(log N) hashes for a chain of length N.
     *
     * @param getHash Function that returns block hash at given height
     * @param tipHeight Height of the chain tip
     * @return Block locator from tip to genesis
     */
    template <typename GetHashFunc>
    static CBlockLocator Build(GetHashFunc getHash, int tipHeight) {
        std::vector<uint256> have;
        int step = 1;
        for (int height = tipHeight; height >= 0; height -= step) {
            have.push_back(getHash(height));
            // After 10 blocks, exponentially increase step
            if (have.size() > 10) {
                step *= 2;
            }
        }
        // Always include genesis
        if (have.empty() || have.back() != getHash(0)) {
            have.push_back(getHash(0));
        }
        return CBlockLocator(std::move(have));
    }
};

#endif // INTCOIN_PRIMITIVES_BLOCK_H
