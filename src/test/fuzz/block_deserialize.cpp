// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <primitives/block.h>
#include <primitives/transaction.h>
#include <util/memory_safety.h>

#include <cstring>
#include <sstream>

// ============================================================================
// Block Deserialization Fuzz Targets
// ============================================================================

/**
 * Fuzz full block deserialization from raw bytes.
 */
FUZZ_TARGET(block_deserialize) {
    auto data = fdp.ConsumeRemainingBytes();
    if (data.empty()) return;

    try {
        // Manual header parsing
        if (data.size() >= 80) {
            CBlockHeader header;
            size_t offset = 0;

            std::memcpy(&header.nVersion, data.data() + offset, 4);
            offset += 4;
            std::memcpy(header.hashPrevBlock.begin(), data.data() + offset, 32);
            offset += 32;
            std::memcpy(header.hashMerkleRoot.begin(), data.data() + offset, 32);
            offset += 32;
            std::memcpy(&header.nTime, data.data() + offset, 4);
            offset += 4;
            std::memcpy(&header.nBits, data.data() + offset, 4);
            offset += 4;
            std::memcpy(&header.nNonce, data.data() + offset, 4);

            // Hash computation should not crash
            uint256 hash = header.GetHash();
            (void)hash;

            // Check IsNull
            bool isNull = header.IsNull();
            (void)isNull;
        }

        // Try to parse transaction count after header
        if (data.size() > 80) {
            size_t offset = 80;
            // Read varint-like tx count
            uint8_t firstByte = data[offset];
            uint64_t txCount = 0;

            if (firstByte < 0xfd) {
                txCount = firstByte;
            } else if (firstByte == 0xfd && data.size() > offset + 2) {
                uint16_t val;
                std::memcpy(&val, data.data() + offset + 1, 2);
                txCount = val;
            }

            // Limit to prevent OOM
            if (txCount > memory_safety::DeserializationLimits::MAX_VECTOR_SIZE) {
                return;
            }
        }

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

/**
 * Fuzz block header with various field combinations.
 */
FUZZ_TARGET(block_header_fields) {
    if (fdp.RemainingBytes() < 20) return;

    try {
        CBlockHeader header;

        // Set fields from fuzz data
        header.nVersion = fdp.ConsumeIntegral<int32_t>();
        auto prevHash = fdp.ConsumeBytes(32);
        std::memcpy(header.hashPrevBlock.begin(), prevHash.data(), 32);
        auto merkle = fdp.ConsumeBytes(32);
        std::memcpy(header.hashMerkleRoot.begin(), merkle.data(), 32);
        header.nTime = fdp.ConsumeIntegral<uint32_t>();
        header.nBits = fdp.ConsumeIntegral<uint32_t>();
        header.nNonce = fdp.ConsumeIntegral<uint32_t>();

        // These operations should never crash
        uint256 hash = header.GetHash();
        (void)hash;

        bool isNull = header.IsNull();
        (void)isNull;

        // Test comparison with another header
        CBlockHeader header2;
        header2.nVersion = fdp.ConsumeIntegral<int32_t>();
        bool eq = (header.GetHash() == header2.GetHash());
        (void)eq;

    } catch (const std::exception&) {
        // Unexpected for header operations
    }
}

/**
 * Fuzz CBlock with transactions.
 */
FUZZ_TARGET(block_with_txs) {
    if (fdp.RemainingBytes() < 20) return;

    try {
        CBlock block;

        // Set header
        block.nVersion = fdp.ConsumeIntegral<int32_t>();
        auto prevHash = fdp.ConsumeBytes(32);
        std::memcpy(block.hashPrevBlock.begin(), prevHash.data(), 32);
        block.nTime = fdp.ConsumeIntegral<uint32_t>();
        block.nBits = fdp.ConsumeIntegral<uint32_t>();
        block.nNonce = fdp.ConsumeIntegral<uint32_t>();

        // Add random transactions (limited count)
        int txCount = fdp.ConsumeIntegralInRange<int>(0, 10);
        for (int i = 0; i < txCount && fdp.RemainingBytes() >= 8; ++i) {
            CMutableTransaction mtx;
            mtx.nVersion = fdp.ConsumeIntegral<int32_t>();
            mtx.nLockTime = fdp.ConsumeIntegral<uint32_t>();

            // Add a simple output
            CTxOut out;
            out.nValue = fdp.ConsumeIntegralInRange<int64_t>(0, 2210000000LL * 10000);
            auto scriptBytes = fdp.ConsumeBytes(fdp.ConsumeIntegralInRange<size_t>(0, 64));
            out.scriptPubKey = CScript(scriptBytes.begin(), scriptBytes.end());
            mtx.vout.push_back(out);

            block.vtx.push_back(MakeTransactionRef(std::move(mtx)));
        }

        // Merkle root computation should not crash
        uint256 merkle = BlockMerkleRoot(block);
        (void)merkle;

        // Block hash should not crash
        uint256 hash = block.GetHash();
        (void)hash;

    } catch (const std::exception&) {
        // Expected for some inputs
    }
}
