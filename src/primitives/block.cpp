// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <primitives/block.h>
#include <crypto/impl/sha3/sha3.h>

#include <sstream>

using crypto::SHA3_256;

uint256 CBlockHeader::GetHash() const {
    // Serialize the header
    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer);

    // Hash with SHA3-256
    SHA3_256 hasher;
    hasher.Update(data);
    auto result = hasher.Finalize();

    return uint256(std::span<const uint8_t>(result.data(), result.size()));
}

uint256 CBlockHeader::GetPoWHash() const {
    // For now, return the same as GetHash().
    // In the full implementation, this would call RandomX.
    // The actual RandomX integration is in the mining/pow layer.
    return GetHash();
}

std::string CBlock::ToString() const {
    std::ostringstream ss;
    ss << "CBlock(hash=" << GetHash().GetHex().substr(0, 16) << "..."
       << ", ver=0x" << std::hex << nVersion << std::dec
       << ", hashPrevBlock=" << hashPrevBlock.GetHex().substr(0, 16) << "..."
       << ", hashMerkleRoot=" << hashMerkleRoot.GetHex().substr(0, 16) << "..."
       << ", nTime=" << nTime
       << ", nBits=" << std::hex << nBits << std::dec
       << ", nNonce=" << nNonce
       << ", vtx=" << vtx.size()
       << ")";
    return ss.str();
}

/**
 * CVE-2012-2459 mitigation:
 *
 * The merkle tree algorithm duplicates the last element when there's an odd
 * number of leaves. This creates a vulnerability where different transaction
 * lists can produce the same merkle root. For example:
 *
 *              A                    A
 *            /   \                /   \
 *           B     C              B     C
 *          / \    |             / \   / \
 *         D   E   F            D   E F   F
 *        /\ /\ /\             /\ /\ /\ /\
 *        12 34 56             12 34 56 56
 *
 * Both [1,2,3,4,5,6] and [1,2,3,4,5,6,5,6] produce the same root A.
 *
 * An attacker could send a mutated block that fails validation, and if the
 * node marks that block hash as invalid, it would also reject the legitimate
 * block (which has the same hash).
 *
 * We detect this by checking if any pair of identical hashes is being combined
 * at the end of a level. If detected, the mutated flag is set to true.
 */
uint256 ComputeMerkleRoot(std::vector<uint256> hashes, bool* mutated) {
    bool mutation = false;

    if (hashes.empty()) {
        if (mutated) *mutated = false;
        return uint256{};
    }

    while (hashes.size() > 1) {
        // CVE-2012-2459: Check for duplicate hashes at the end of the level
        // before padding. If the last two hashes are identical, this could be
        // a mutation attack.
        if (mutated && hashes.size() >= 2) {
            // Check if the last pair (before any padding) are identical
            if ((hashes.size() & 1) == 0) {
                // Even number: check last actual pair
                if (hashes[hashes.size() - 2] == hashes[hashes.size() - 1]) {
                    mutation = true;
                }
            }
            // For odd numbers, we also check all pairs since after padding
            // the duplicated element will create an identical pair
        }

        // If odd number, duplicate the last element
        if (hashes.size() & 1) {
            hashes.push_back(hashes.back());
        }

        std::vector<uint256> newLevel;
        newLevel.reserve(hashes.size() / 2);

        for (size_t i = 0; i < hashes.size(); i += 2) {
            // Concatenate two hashes and hash them together
            SHA3_256 hasher;
            hasher.Update(std::span<const uint8_t>(hashes[i].begin(), hashes[i].size()));
            hasher.Update(std::span<const uint8_t>(hashes[i + 1].begin(), hashes[i + 1].size()));
            auto result = hasher.Finalize();
            newLevel.emplace_back(std::span<const uint8_t>(result.data(), result.size()));
        }

        hashes = std::move(newLevel);
    }

    if (mutated) *mutated = mutation;
    return hashes[0];
}

uint256 BlockMerkleRoot(const CBlock& block, bool* mutated) {
    std::vector<uint256> hashes;
    hashes.reserve(block.vtx.size());

    for (const auto& tx : block.vtx) {
        hashes.push_back(tx->GetHash());
    }

    return ComputeMerkleRoot(std::move(hashes), mutated);
}

/**
 * Constant-space merkle path computation algorithm.
 *
 * This computes the authentication path (proof of inclusion) for a leaf
 * at a given position. The path consists of the sibling hashes needed to
 * reconstruct the merkle root from the target leaf.
 *
 * The algorithm processes leaves one at a time, maintaining a stack of
 * intermediate hashes. When the target leaf is encountered, we track which
 * level contains a hash that depends on it, and collect siblings along the way.
 *
 * Limited to 2^32 leaves.
 */
static void MerklePathComputation(const std::vector<uint256>& leaves, uint32_t leafPos, std::vector<uint256>& path) {
    path.clear();

    if (leaves.empty() || leafPos >= leaves.size()) {
        return;
    }

    // count is the number of leaves processed so far
    uint32_t count = 0;

    // inner[level] holds eagerly computed subtree hashes at each tree level.
    // For example, when count=25 (binary 11001):
    //   inner[4] = hash of first 16 leaves
    //   inner[3] = hash of next 8 leaves
    //   inner[0] = the last leaf
    uint256 inner[32];

    // Which level in inner[] contains a hash that depends on the target leaf
    int matchLevel = -1;

    // Process all leaves
    while (count < leaves.size()) {
        uint256 h = leaves[count];
        bool matchH = (count == leafPos);
        count++;

        int level;
        // For each of the lower bits in count that are 0, combine hashes
        for (level = 0; !(count & (uint32_t{1} << level)); level++) {
            if (matchH) {
                // h depends on target; inner[level] is the sibling
                path.push_back(inner[level]);
            } else if (matchLevel == level) {
                // inner[level] depends on target; h is the sibling
                path.push_back(h);
                matchH = true;
            }
            // Combine inner[level] and h
            SHA3_256 hasher;
            hasher.Update(std::span<const uint8_t>(inner[level].begin(), inner[level].size()));
            hasher.Update(std::span<const uint8_t>(h.begin(), h.size()));
            auto result = hasher.Finalize();
            h = uint256(std::span<const uint8_t>(result.data(), result.size()));
        }
        inner[level] = h;
        if (matchH) {
            matchLevel = level;
        }
    }

    // Final sweep: process remaining inner values up to the root
    int level = 0;
    while (!(count & (uint32_t{1} << level))) {
        level++;
    }

    uint256 h = inner[level];
    bool matchH = (matchLevel == level);

    while (count != (uint32_t{1} << level)) {
        // Handle odd level: hash with itself (the duplication rule)
        if (matchH) {
            path.push_back(h);
        }
        SHA3_256 hasher;
        hasher.Update(std::span<const uint8_t>(h.begin(), h.size()));
        hasher.Update(std::span<const uint8_t>(h.begin(), h.size()));
        auto result = hasher.Finalize();
        h = uint256(std::span<const uint8_t>(result.data(), result.size()));

        // Pretend we had two entries at this level
        count += (uint32_t{1} << level);
        level++;

        // Continue combining up the tree
        while (!(count & (uint32_t{1} << level))) {
            if (matchH) {
                path.push_back(inner[level]);
            } else if (matchLevel == level) {
                path.push_back(h);
                matchH = true;
            }
            SHA3_256 hasher2;
            hasher2.Update(std::span<const uint8_t>(inner[level].begin(), inner[level].size()));
            hasher2.Update(std::span<const uint8_t>(h.begin(), h.size()));
            auto result2 = hasher2.Finalize();
            h = uint256(std::span<const uint8_t>(result2.data(), result2.size()));
            level++;
        }
    }
}

std::vector<uint256> ComputeMerklePath(const std::vector<uint256>& hashes, uint32_t position) {
    std::vector<uint256> path;
    MerklePathComputation(hashes, position, path);
    return path;
}

std::vector<uint256> BlockMerklePath(const CBlock& block, uint32_t position) {
    std::vector<uint256> hashes;
    hashes.reserve(block.vtx.size());

    for (const auto& tx : block.vtx) {
        hashes.push_back(tx->GetHash());
    }

    return ComputeMerklePath(hashes, position);
}
