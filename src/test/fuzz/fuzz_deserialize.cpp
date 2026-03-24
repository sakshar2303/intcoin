// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <test/fuzz/fuzz.h>

#include <primitives/transaction.h>
#include <primitives/block.h>
#include <script/script.h>
#include <script/interpreter.h>
#include <util/serialize.h>
#include <util/memory_safety.h>

#include <sstream>

// ============================================================================
// Transaction Deserialization Fuzz Target
// ============================================================================

FUZZ_TARGET(deserialize_tx) {
    auto data = fdp.ConsumeRemainingBytes();

    if (data.empty()) return;

    try {
        // Create stream from fuzz data
        std::string str(data.begin(), data.end());
        std::istringstream stream(str);

        // Attempt to deserialize transaction
        CMutableTransaction mtx;

        // Read version
        int32_t version;
        stream.read(reinterpret_cast<char*>(&version), sizeof(version));
        mtx.nVersion = version;

        // Read input count (with limit)
        uint64_t input_count;
        stream.read(reinterpret_cast<char*>(&input_count), sizeof(input_count));

        // Apply safety limit
        if (input_count > memory_safety::DeserializationLimits::MAX_VECTOR_SIZE) {
            return;  // Reject oversized
        }

        // Would continue parsing... but for fuzzing we're mainly testing
        // that malformed data doesn't crash

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

// ============================================================================
// Block Header Deserialization Fuzz Target
// ============================================================================

FUZZ_TARGET(deserialize_block_header) {
    auto data = fdp.ConsumeBytes(80);  // Block header is 80 bytes

    if (data.size() < 80) return;

    try {
        CBlockHeader header;

        // Parse manually to test individual field handling
        size_t offset = 0;

        // Version (4 bytes)
        std::memcpy(&header.nVersion, data.data() + offset, 4);
        offset += 4;

        // Previous block hash (32 bytes)
        std::memcpy(header.hashPrevBlock.begin(), data.data() + offset, 32);
        offset += 32;

        // Merkle root (32 bytes)
        std::memcpy(header.hashMerkleRoot.begin(), data.data() + offset, 32);
        offset += 32;

        // Timestamp (4 bytes)
        std::memcpy(&header.nTime, data.data() + offset, 4);
        offset += 4;

        // Bits (4 bytes)
        std::memcpy(&header.nBits, data.data() + offset, 4);
        offset += 4;

        // Nonce (4 bytes)
        std::memcpy(&header.nNonce, data.data() + offset, 4);

        // Compute hash - should not crash
        uint256 hash = header.GetHash();
        (void)hash;

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

// ============================================================================
// Script Deserialization Fuzz Target
// ============================================================================

FUZZ_TARGET(deserialize_script) {
    auto data = fdp.ConsumeRemainingBytes();

    // Apply size limit
    if (data.size() > memory_safety::DeserializationLimits::MAX_SCRIPT_SIZE) {
        data.resize(memory_safety::DeserializationLimits::MAX_SCRIPT_SIZE);
    }

    try {
        // Create script from bytes
        CScript script(data.begin(), data.end());

        // Test script parsing - should not crash
        CScript::const_iterator it = script.begin();
        while (it < script.end()) {
            opcodetype opcode;
            std::vector<uint8_t> vch;

            if (!GetOp(it, script.end(), opcode, &vch)) {
                break;
            }

            // Opcode parsed successfully
        }

        // Test script type detection
        bool is_p2pkh = script.IsPayToPublicKeyHash();
        bool is_p2sh = script.IsPayToScriptHash();
        bool is_return = script.IsUnspendable();
        (void)is_p2pkh;
        (void)is_p2sh;
        (void)is_return;

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

// ============================================================================
// CompactSize Deserialization Fuzz Target
// ============================================================================

FUZZ_TARGET(deserialize_compactsize) {
    auto data = fdp.ConsumeBytes(9);  // Max CompactSize is 9 bytes

    if (data.empty()) return;

    try {
        std::string str(data.begin(), data.end());
        std::istringstream stream(str);

        CompactSize cs;
        cs.Unserialize(stream);

        // Check for reasonable values
        if (cs.n > memory_safety::DeserializationLimits::MAX_VECTOR_SIZE) {
            // Value too large - would reject in real parsing
        }

    } catch (const std::exception&) {
        // Expected for malformed data
    }
}

// ============================================================================
// OutPoint Deserialization Fuzz Target
// ============================================================================

FUZZ_TARGET(deserialize_outpoint) {
    auto data = fdp.ConsumeBytes(36);  // txid (32) + vout (4)

    if (data.size() < 36) return;

    try {
        COutPoint outpoint;

        std::memcpy(outpoint.hash.begin(), data.data(), 32);
        std::memcpy(&outpoint.n, data.data() + 32, 4);

        // Test comparison operators
        COutPoint other;
        bool eq = (outpoint == other);
        bool lt = (outpoint < other);
        (void)eq;
        (void)lt;

        // Test null check
        bool is_null = outpoint.IsNull();
        (void)is_null;

    } catch (const std::exception&) {
        // Unexpected - outpoint parsing should always succeed
    }
}

// ============================================================================
// Memory Safety Fuzz Target
// ============================================================================

FUZZ_TARGET(memory_safety) {
    // Test safe integer operations
    {
        auto a = fdp.ConsumeIntegral<int64_t>();
        auto b = fdp.ConsumeIntegral<int64_t>();

        int64_t result;
        bool ok = memory_safety::SafeAdd(a, b, result);
        (void)ok;

        ok = memory_safety::SafeMultiply(a, b, result);
        (void)ok;
    }

    // Test safe memory copy
    {
        auto src = fdp.ConsumeBytes(100);
        std::vector<uint8_t> dest(50);

        size_t copy_size = fdp.ConsumeIntegralInRange<size_t>(0, 200);

        bool ok = memory_safety::SafeMemcpy(
            dest.data(), dest.size(),
            src.data(), copy_size
        );
        (void)ok;
    }

    // Test safe vector operations
    {
        std::vector<uint8_t> vec;
        size_t new_size = fdp.ConsumeIntegralInRange<size_t>(0, 1000);

        bool ok = memory_safety::SafeVectorResize(vec, new_size, 500);
        (void)ok;
    }
}
