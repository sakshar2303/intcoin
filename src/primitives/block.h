// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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
 */
uint256 ComputeMerkleRoot(std::vector<uint256> hashes);

/**
 * Compute Merkle root from transactions.
 */
uint256 BlockMerkleRoot(const CBlock& block);

#endif // INTCOIN_PRIMITIVES_BLOCK_H
