// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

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

uint256 ComputeMerkleRoot(std::vector<uint256> hashes) {
    if (hashes.empty()) {
        return uint256{};
    }

    while (hashes.size() > 1) {
        // If odd number, duplicate the last element
        if (hashes.size() % 2 != 0) {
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

    return hashes[0];
}

uint256 BlockMerkleRoot(const CBlock& block) {
    std::vector<uint256> hashes;
    hashes.reserve(block.vtx.size());

    for (const auto& tx : block.vtx) {
        hashes.push_back(tx->GetHash());
    }

    return ComputeMerkleRoot(std::move(hashes));
}
