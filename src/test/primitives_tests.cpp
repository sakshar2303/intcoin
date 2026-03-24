// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <primitives/address.h>
#include <primitives/uint256.h>
#include <primitives/transaction.h>
#include <primitives/block.h>
#include <script/script.h>
#include <util/serialize.h>

#include <atomic>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

// ============================================================================
// uint256 Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(uint256_tests)

BOOST_AUTO_TEST_CASE(uint256_default_constructor) {
    uint256 hash;
    BOOST_CHECK(hash.IsNull());
    for (size_t i = 0; i < 32; i++) {
        BOOST_CHECK_EQUAL(hash[i], 0);
    }
}

BOOST_AUTO_TEST_CASE(uint256_from_byte) {
    uint256 hash(uint8_t{42});
    BOOST_CHECK(!hash.IsNull());
    BOOST_CHECK_EQUAL(hash[0], 42);
    for (size_t i = 1; i < 32; i++) {
        BOOST_CHECK_EQUAL(hash[i], 0);
    }
}

BOOST_AUTO_TEST_CASE(uint256_from_hex) {
    // All zeros
    uint256 zero("0000000000000000000000000000000000000000000000000000000000000000");
    BOOST_CHECK(zero.IsNull());

    // Simple value
    uint256 one("0000000000000000000000000000000000000000000000000000000000000001");
    BOOST_CHECK(!one.IsNull());
    BOOST_CHECK_EQUAL(one[0], 1);

    // Complex value (genesis block hash style)
    std::string hexStr = "d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58";
    uint256 hash(hexStr);
    BOOST_CHECK_EQUAL(hash.GetHex(), hexStr);
}

BOOST_AUTO_TEST_CASE(uint256_hex_roundtrip) {
    // Create random hash
    std::array<uint8_t, 32> data;
    std::mt19937 rng(12345);
    for (auto& b : data) {
        b = static_cast<uint8_t>(rng() & 0xFF);
    }

    uint256 original{std::span<const uint8_t>(data)};
    std::string hex = original.GetHex();
    uint256 reconstructed(hex);

    BOOST_CHECK(original == reconstructed);
}

BOOST_AUTO_TEST_CASE(uint256_comparison) {
    uint256 a("0000000000000000000000000000000000000000000000000000000000000001");
    uint256 b("0000000000000000000000000000000000000000000000000000000000000002");
    uint256 c("0000000000000000000000000000000000000000000000000000000000000001");

    BOOST_CHECK(a == c);
    BOOST_CHECK(a != b);
    BOOST_CHECK(a < b);
    BOOST_CHECK(b > a);
    BOOST_CHECK(a <= c);
    BOOST_CHECK(a <= b);
    BOOST_CHECK(b >= a);
}

BOOST_AUTO_TEST_CASE(uint256_set_null) {
    uint256 hash("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    BOOST_CHECK(!hash.IsNull());

    hash.SetNull();
    BOOST_CHECK(hash.IsNull());
}

BOOST_AUTO_TEST_CASE(uint256_serialization) {
    uint256 original("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    original.Serialize(writer);

    BOOST_CHECK_EQUAL(data.size(), 32u);

    VectorReader reader(data);
    uint256 reconstructed;
    reconstructed.Unserialize(reader);

    BOOST_CHECK_EQUAL(original, reconstructed);
}

BOOST_AUTO_TEST_CASE(uint256_cheap_hash) {
    uint256 hash("0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20");
    uint64_t cheap = hash.GetCheapHash();
    // First 8 bytes in little-endian: 01 02 03 04 05 06 07 08
    BOOST_CHECK_NE(cheap, 0u);
}

BOOST_AUTO_TEST_CASE(uint160_basic) {
    uint160 hash;
    BOOST_CHECK(hash.IsNull());
    BOOST_CHECK_EQUAL(uint160::size(), 20u);

    uint160 nonNull(uint8_t{1});
    BOOST_CHECK(!nonNull.IsNull());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Serialization Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(serialization_tests)

BOOST_AUTO_TEST_CASE(compact_size_small) {
    for (uint64_t i = 0; i < 253; i++) {
        std::vector<uint8_t> data;
        VectorWriter writer(data);
        CompactSize(i).Serialize(writer);

        BOOST_CHECK_EQUAL(data.size(), 1u);

        VectorReader reader(data);
        CompactSize result;
        result.Unserialize(reader);
        BOOST_CHECK_EQUAL(result.n, i);
    }
}

BOOST_AUTO_TEST_CASE(compact_size_medium) {
    std::vector<uint64_t> testValues = {253, 254, 255, 256, 1000, 0xFFFF};

    for (uint64_t val : testValues) {
        std::vector<uint8_t> data;
        VectorWriter writer(data);
        CompactSize(val).Serialize(writer);

        BOOST_CHECK_EQUAL(data.size(), 3u);

        VectorReader reader(data);
        CompactSize result;
        result.Unserialize(reader);
        BOOST_CHECK_EQUAL(result.n, val);
    }
}

BOOST_AUTO_TEST_CASE(compact_size_large) {
    std::vector<uint64_t> testValues = {0x10000, 0xFFFFFF, 0xFFFFFFFF};

    for (uint64_t val : testValues) {
        std::vector<uint8_t> data;
        VectorWriter writer(data);
        CompactSize(val).Serialize(writer);

        BOOST_CHECK_EQUAL(data.size(), 5u);

        VectorReader reader(data);
        CompactSize result;
        result.Unserialize(reader);
        BOOST_CHECK_EQUAL(result.n, val);
    }
}

BOOST_AUTO_TEST_CASE(compact_size_very_large) {
    std::vector<uint64_t> testValues = {0x100000000ULL, 0xFFFFFFFFFFFFFFFFULL};

    for (uint64_t val : testValues) {
        std::vector<uint8_t> data;
        VectorWriter writer(data);
        CompactSize(val).Serialize(writer);

        BOOST_CHECK_EQUAL(data.size(), 9u);

        VectorReader reader(data);
        CompactSize result;
        result.Unserialize(reader);
        BOOST_CHECK_EQUAL(result.n, val);
    }
}

BOOST_AUTO_TEST_CASE(serialize_primitives) {
    std::vector<uint8_t> data;
    VectorWriter writer(data);

    uint8_t u8 = 0x12;
    uint16_t u16 = 0x3456;
    uint32_t u32 = 0x789ABCDE;
    uint64_t u64 = 0x0123456789ABCDEFULL;
    int32_t i32 = -12345;

    Serialize(writer, u8);
    Serialize(writer, u16);
    Serialize(writer, u32);
    Serialize(writer, u64);
    Serialize(writer, i32);

    BOOST_CHECK_EQUAL(data.size(), 1u + 2u + 4u + 8u + 4u);

    VectorReader reader(data);
    uint8_t r_u8;
    uint16_t r_u16;
    uint32_t r_u32;
    uint64_t r_u64;
    int32_t r_i32;

    Unserialize(reader, r_u8);
    Unserialize(reader, r_u16);
    Unserialize(reader, r_u32);
    Unserialize(reader, r_u64);
    Unserialize(reader, r_i32);

    BOOST_CHECK_EQUAL(r_u8, u8);
    BOOST_CHECK_EQUAL(r_u16, u16);
    BOOST_CHECK_EQUAL(r_u32, u32);
    BOOST_CHECK_EQUAL(r_u64, u64);
    BOOST_CHECK_EQUAL(r_i32, i32);
}

BOOST_AUTO_TEST_CASE(serialize_vector) {
    std::vector<uint32_t> original = {1, 2, 3, 4, 5};

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    VectorReader reader(data);
    std::vector<uint32_t> result;
    Unserialize(reader, result);

    BOOST_CHECK_EQUAL(result.size(), original.size());
    for (size_t i = 0; i < original.size(); i++) {
        BOOST_CHECK_EQUAL(result[i], original[i]);
    }
}

BOOST_AUTO_TEST_CASE(serialize_vector_bytes) {
    std::vector<uint8_t> original = {0xDE, 0xAD, 0xBE, 0xEF};

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    // CompactSize (1 byte for size 4) + 4 bytes
    BOOST_CHECK_EQUAL(data.size(), 5u);

    VectorReader reader(data);
    std::vector<uint8_t> result;
    Unserialize(reader, result);

    BOOST_CHECK(result == original);
}

BOOST_AUTO_TEST_CASE(serialize_string) {
    std::string original = "Hello, INTcoin!";

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    VectorReader reader(data);
    std::string result;
    Unserialize(reader, result);

    BOOST_CHECK_EQUAL(result, original);
}

BOOST_AUTO_TEST_CASE(serialize_optional) {
    std::optional<uint32_t> some = 42;
    std::optional<uint32_t> none = std::nullopt;

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, some);
    Serialize(writer, none);

    VectorReader reader(data);
    std::optional<uint32_t> r_some;
    std::optional<uint32_t> r_none;
    Unserialize(reader, r_some);
    Unserialize(reader, r_none);

    BOOST_CHECK(r_some.has_value());
    BOOST_CHECK_EQUAL(*r_some, 42);
    BOOST_CHECK(!r_none.has_value());
}

BOOST_AUTO_TEST_CASE(serialize_map) {
    std::map<uint32_t, std::string> original = {
        {1, "one"},
        {2, "two"},
        {3, "three"}
    };

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    VectorReader reader(data);
    std::map<uint32_t, std::string> result;
    Unserialize(reader, result);

    BOOST_CHECK_EQUAL(result.size(), original.size());
    for (const auto& [k, v] : original) {
        BOOST_CHECK_EQUAL(result[k], v);
    }
}

BOOST_AUTO_TEST_CASE(get_serialize_size) {
    uint256 hash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    size_t size = GetSerializeSize(hash);
    BOOST_CHECK_EQUAL(size, 32u);

    std::vector<uint8_t> vec = {1, 2, 3, 4, 5};
    size = GetSerializeSize(vec);
    BOOST_CHECK_EQUAL(size, 1u + 5u);  // CompactSize + data
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Transaction Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(transaction_tests)

BOOST_AUTO_TEST_CASE(outpoint_default) {
    COutPoint outpoint;
    BOOST_CHECK(outpoint.IsNull());
    BOOST_CHECK(outpoint.hash.IsNull());
    BOOST_CHECK_EQUAL(outpoint.n, COutPoint::NULL_INDEX);
}

BOOST_AUTO_TEST_CASE(outpoint_construct) {
    uint256 hash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    COutPoint outpoint(hash, 0);

    BOOST_CHECK(!outpoint.IsNull());
    BOOST_CHECK_EQUAL(outpoint.hash, hash);
    BOOST_CHECK_EQUAL(outpoint.n, 0u);
}

BOOST_AUTO_TEST_CASE(outpoint_serialization) {
    uint256 hash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    COutPoint original(hash, 42);

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    BOOST_CHECK_EQUAL(data.size(), 36u);  // 32 + 4

    VectorReader reader(data);
    COutPoint result;
    Unserialize(reader, result);

    BOOST_CHECK_EQUAL(original, result);
}

BOOST_AUTO_TEST_CASE(outpoint_comparison) {
    uint256 hash1("0000000000000000000000000000000000000000000000000000000000000001");
    uint256 hash2("0000000000000000000000000000000000000000000000000000000000000002");

    COutPoint a(hash1, 0);
    COutPoint b(hash1, 1);
    COutPoint c(hash2, 0);
    COutPoint d(hash1, 0);

    BOOST_CHECK(a == d);
    BOOST_CHECK(a != b);
    BOOST_CHECK(a < b);  // Same hash, different index
    BOOST_CHECK(a < c);  // Different hash
}

BOOST_AUTO_TEST_CASE(txin_default) {
    CTxIn txin;
    BOOST_CHECK(txin.prevout.IsNull());
    BOOST_CHECK(txin.scriptSig.empty());
    BOOST_CHECK_EQUAL(txin.nSequence, CTxIn::SEQUENCE_FINAL);
}

BOOST_AUTO_TEST_CASE(txin_construct) {
    uint256 hash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    std::vector<uint8_t> scriptSig = {0x01, 0x02, 0x03};

    CTxIn txin(hash, 0, scriptSig, 0xFFFFFFFE);

    BOOST_CHECK_EQUAL(txin.prevout.hash, hash);
    BOOST_CHECK_EQUAL(txin.prevout.n, 0u);
    BOOST_CHECK(txin.scriptSig == scriptSig);
    BOOST_CHECK_EQUAL(txin.nSequence, 0xFFFFFFFEu);
}

BOOST_AUTO_TEST_CASE(txin_serialization) {
    uint256 hash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    CTxIn original(hash, 5, {0xAA, 0xBB, 0xCC}, 12345);

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    VectorReader reader(data);
    CTxIn result;
    Unserialize(reader, result);

    BOOST_CHECK(original == result);
}

BOOST_AUTO_TEST_CASE(txout_default) {
    CTxOut txout;
    BOOST_CHECK(txout.IsNull());
    BOOST_CHECK_EQUAL(txout.nValue, -1);
}

BOOST_AUTO_TEST_CASE(txout_construct) {
    std::vector<uint8_t> scriptPubKey = {0x76, 0xa9}; // OP_DUP OP_HASH160...
    CTxOut txout(50000, scriptPubKey);

    BOOST_CHECK(!txout.IsNull());
    BOOST_CHECK_EQUAL(txout.nValue, 50000);
    BOOST_CHECK(txout.scriptPubKey == scriptPubKey);
}

BOOST_AUTO_TEST_CASE(txout_serialization) {
    CTxOut original(123456789, {0x01, 0x02, 0x03, 0x04});

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    Serialize(writer, original);

    VectorReader reader(data);
    CTxOut result;
    Unserialize(reader, result);

    BOOST_CHECK(original == result);
}

BOOST_AUTO_TEST_CASE(transaction_coinbase) {
    // Create a coinbase transaction
    std::vector<CTxIn> vin;
    vin.emplace_back();  // Null prevout = coinbase

    std::vector<CTxOut> vout;
    vout.emplace_back(5000000000, std::vector<uint8_t>{0x51}); // OP_1

    CTransaction tx(std::move(vin), std::move(vout));

    BOOST_CHECK(tx.IsCoinBase());
    BOOST_CHECK_EQUAL(tx.vin.size(), 1u);
    BOOST_CHECK_EQUAL(tx.vout.size(), 1u);
}

BOOST_AUTO_TEST_CASE(transaction_regular) {
    uint256 prevHash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    std::vector<CTxIn> vin;
    vin.emplace_back(prevHash, 0, std::vector<uint8_t>{0x01, 0x02});

    std::vector<CTxOut> vout;
    vout.emplace_back(4900000000, std::vector<uint8_t>{0x76, 0xa9});

    CTransaction tx(std::move(vin), std::move(vout));

    BOOST_CHECK(!tx.IsCoinBase());
    BOOST_CHECK_EQUAL(tx.nVersion, CTransaction::CURRENT_VERSION);
    BOOST_CHECK_EQUAL(tx.nLockTime, 0u);
}

BOOST_AUTO_TEST_CASE(transaction_hash_consistency) {
    uint256 prevHash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    std::vector<CTxIn> vin;
    vin.emplace_back(prevHash, 0);

    std::vector<CTxOut> vout;
    vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    CTransaction tx(std::move(vin), std::move(vout));

    // Hash should be consistent
    const uint256& hash1 = tx.GetHash();
    const uint256& hash2 = tx.GetHash();
    BOOST_CHECK_EQUAL(hash1, hash2);
    BOOST_CHECK(!hash1.IsNull());
}

BOOST_AUTO_TEST_CASE(mutable_transaction) {
    CMutableTransaction mtx;
    BOOST_CHECK_EQUAL(mtx.nVersion, CTransaction::CURRENT_VERSION);
    BOOST_CHECK_EQUAL(mtx.nLockTime, 0u);

    // Add input
    mtx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);

    // Add output
    mtx.vout.emplace_back(1000, std::vector<uint8_t>{0x51});

    // Compute hash
    uint256 hash = mtx.GetHash();
    BOOST_CHECK(!hash.IsNull());

    // Convert to immutable
    CTransactionRef txRef = MakeTransactionRef(mtx);
    BOOST_CHECK_EQUAL(txRef->GetHash(), hash);
}

BOOST_AUTO_TEST_CASE(transaction_serialization) {
    uint256 prevHash("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 500000;
    mtx.vin.emplace_back(prevHash, 0, std::vector<uint8_t>{0xAA, 0xBB}, 0xFFFFFFFE);
    mtx.vout.emplace_back(4900000000, std::vector<uint8_t>{0x76, 0xa9, 0x14});

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    mtx.Serialize(writer);

    VectorReader reader(data);
    CMutableTransaction result;
    result.Unserialize(reader);

    BOOST_CHECK_EQUAL(result.nVersion, mtx.nVersion);
    BOOST_CHECK_EQUAL(result.nLockTime, mtx.nLockTime);
    BOOST_CHECK_EQUAL(result.vin.size(), mtx.vin.size());
    BOOST_CHECK_EQUAL(result.vout.size(), mtx.vout.size());
    BOOST_CHECK_EQUAL(result.GetHash(), mtx.GetHash());
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Block Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(block_tests)

BOOST_AUTO_TEST_CASE(block_header_default) {
    CBlockHeader header;
    BOOST_CHECK(header.IsNull());
    BOOST_CHECK_EQUAL(header.nVersion, 0);
    BOOST_CHECK_EQUAL(header.nTime, 0u);
    BOOST_CHECK_EQUAL(header.nBits, 0u);
    BOOST_CHECK_EQUAL(header.nNonce, 0u);
}

BOOST_AUTO_TEST_CASE(block_header_hash) {
    CBlockHeader header;
    header.nVersion = 1;
    header.hashPrevBlock = uint256("0000000000000000000000000000000000000000000000000000000000000000");
    header.hashMerkleRoot = uint256("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
    header.nTime = 1769299200;
    header.nBits = 0x1f007fff;
    header.nNonce = 122280;

    uint256 hash = header.GetHash();
    BOOST_CHECK(!hash.IsNull());
    BOOST_CHECK(!header.IsNull());
}

BOOST_AUTO_TEST_CASE(block_header_serialization) {
    CBlockHeader original;
    original.nVersion = 1;
    original.hashPrevBlock = uint256("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    original.hashMerkleRoot = uint256("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
    original.nTime = 1700000000;
    original.nBits = 0x1d00ffff;
    original.nNonce = 12345;

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    original.Serialize(writer);

    // Header size: 4 + 32 + 32 + 4 + 4 + 4 = 80 bytes
    BOOST_CHECK_EQUAL(data.size(), 80u);

    VectorReader reader(data);
    CBlockHeader result;
    result.Unserialize(reader);

    BOOST_CHECK_EQUAL(result.nVersion, original.nVersion);
    BOOST_CHECK_EQUAL(result.hashPrevBlock, original.hashPrevBlock);
    BOOST_CHECK_EQUAL(result.hashMerkleRoot, original.hashMerkleRoot);
    BOOST_CHECK_EQUAL(result.nTime, original.nTime);
    BOOST_CHECK_EQUAL(result.nBits, original.nBits);
    BOOST_CHECK_EQUAL(result.nNonce, original.nNonce);
}

BOOST_AUTO_TEST_CASE(block_with_transactions) {
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock.SetNull();
    block.nTime = 1700000000;
    block.nBits = 0x1f007fff;
    block.nNonce = 0;

    // Add coinbase transaction
    CMutableTransaction coinbase;
    coinbase.vin.emplace_back();  // Null prevout
    coinbase.vout.emplace_back(5000000000, std::vector<uint8_t>{0x51});
    block.vtx.push_back(MakeTransactionRef(coinbase));

    // Compute merkle root
    block.hashMerkleRoot = BlockMerkleRoot(block);

    BOOST_CHECK(!block.hashMerkleRoot.IsNull());
    BOOST_CHECK_EQUAL(block.vtx.size(), 1u);
}

BOOST_AUTO_TEST_CASE(merkle_root_single) {
    std::vector<uint256> hashes;
    hashes.emplace_back("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");

    uint256 root = ComputeMerkleRoot(hashes);
    BOOST_CHECK_EQUAL(root, hashes[0]);
}

BOOST_AUTO_TEST_CASE(merkle_root_two) {
    std::vector<uint256> hashes;
    hashes.emplace_back("0000000000000000000000000000000000000000000000000000000000000001");
    hashes.emplace_back("0000000000000000000000000000000000000000000000000000000000000002");

    uint256 root = ComputeMerkleRoot(hashes);
    BOOST_CHECK(!root.IsNull());
    BOOST_CHECK(root != hashes[0]);
    BOOST_CHECK(root != hashes[1]);
}

BOOST_AUTO_TEST_CASE(merkle_root_odd) {
    std::vector<uint256> hashes;
    hashes.emplace_back("0000000000000000000000000000000000000000000000000000000000000001");
    hashes.emplace_back("0000000000000000000000000000000000000000000000000000000000000002");
    hashes.emplace_back("0000000000000000000000000000000000000000000000000000000000000003");

    uint256 root = ComputeMerkleRoot(hashes);
    BOOST_CHECK(!root.IsNull());
}

BOOST_AUTO_TEST_CASE(merkle_root_empty) {
    std::vector<uint256> hashes;
    uint256 root = ComputeMerkleRoot(hashes);
    BOOST_CHECK(root.IsNull());
}

BOOST_AUTO_TEST_CASE(block_get_header) {
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock = uint256("d47c30248e91c62c06eec2a698c1a2da0929d473189a88a5fea95cf5f7c60d58");
    block.hashMerkleRoot = uint256("19277e91cd237dd15285d3c7eaaf546a178b7c5cb6698334454d9662748529a4");
    block.nTime = 1700000000;
    block.nBits = 0x1d00ffff;
    block.nNonce = 12345;

    CBlockHeader header = block.GetBlockHeader();

    BOOST_CHECK_EQUAL(header.nVersion, block.nVersion);
    BOOST_CHECK_EQUAL(header.hashPrevBlock, block.hashPrevBlock);
    BOOST_CHECK_EQUAL(header.hashMerkleRoot, block.hashMerkleRoot);
    BOOST_CHECK_EQUAL(header.nTime, block.nTime);
    BOOST_CHECK_EQUAL(header.nBits, block.nBits);
    BOOST_CHECK_EQUAL(header.nNonce, block.nNonce);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Script Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(script_tests)

BOOST_AUTO_TEST_CASE(script_empty) {
    CScript script;
    BOOST_CHECK(script.empty());
    BOOST_CHECK(script.IsPushOnly());
}

BOOST_AUTO_TEST_CASE(script_push_small) {
    CScript script;
    script << OP_0;
    BOOST_CHECK_EQUAL(script.size(), 1u);
    BOOST_CHECK_EQUAL(script[0], OP_0);

    script << OP_1;
    BOOST_CHECK_EQUAL(script.size(), 2u);
}

BOOST_AUTO_TEST_CASE(script_push_data) {
    CScript script;
    std::vector<uint8_t> data = {0x01, 0x02, 0x03};
    script << data;

    // Size byte + data
    BOOST_CHECK_EQUAL(script.size(), 4u);
    BOOST_CHECK_EQUAL(script[0], 3);  // Push 3 bytes
}

BOOST_AUTO_TEST_CASE(script_push_large_data) {
    CScript script;
    std::vector<uint8_t> data(256, 0xAA);  // More than 255 bytes
    script << data;

    // OP_PUSHDATA2 + 2 size bytes + data
    BOOST_CHECK_EQUAL(script.size(), 3u + 256u);
    BOOST_CHECK_EQUAL(script[0], OP_PUSHDATA2);
}

BOOST_AUTO_TEST_CASE(script_p2pkh) {
    // OP_DUP OP_HASH160 <20 bytes> OP_EQUALVERIFY OP_CHECKSIG
    CScript script;
    script << OP_DUP << OP_HASH160;
    std::vector<uint8_t> hash(20, 0x00);
    script << hash;
    script << OP_EQUALVERIFY << OP_CHECKSIG;

    BOOST_CHECK(script.IsPayToPublicKeyHash());
    BOOST_CHECK(!script.IsPayToScriptHash());
    BOOST_CHECK(!script.IsUnspendable());
}

BOOST_AUTO_TEST_CASE(script_p2sh) {
    // OP_HASH160 <20 bytes> OP_EQUAL
    CScript script;
    script << OP_HASH160;
    std::vector<uint8_t> hash(20, 0x00);
    script << hash;
    script << OP_EQUAL;

    BOOST_CHECK(script.IsPayToScriptHash());
    BOOST_CHECK(!script.IsPayToPublicKeyHash());
}

BOOST_AUTO_TEST_CASE(script_op_return) {
    CScript script;
    script << OP_RETURN;
    std::vector<uint8_t> data = {0x01, 0x02, 0x03};
    script << data;

    BOOST_CHECK(script.IsUnspendable());
}

BOOST_AUTO_TEST_CASE(script_push_only) {
    CScript pushOnly;
    pushOnly << std::vector<uint8_t>{0x01, 0x02};
    pushOnly << std::vector<uint8_t>{0x03, 0x04};
    BOOST_CHECK(pushOnly.IsPushOnly());

    CScript notPushOnly;
    notPushOnly << std::vector<uint8_t>{0x01};
    notPushOnly << OP_DUP;
    BOOST_CHECK(!notPushOnly.IsPushOnly());
}

BOOST_AUTO_TEST_CASE(script_serialization) {
    CScript original;
    original << OP_DUP << OP_HASH160;
    std::vector<uint8_t> hash(20, 0xAB);
    original << hash;
    original << OP_EQUALVERIFY << OP_CHECKSIG;

    std::vector<uint8_t> data;
    VectorWriter writer(data);
    original.Serialize(writer);

    VectorReader reader(data);
    CScript result;
    result.Unserialize(reader);

    BOOST_CHECK(result == original);
}

BOOST_AUTO_TEST_CASE(script_solver_p2pkh) {
    CScript script;
    script << OP_DUP << OP_HASH160;
    std::vector<uint8_t> hash(20, 0xAB);
    script << hash;
    script << OP_EQUALVERIFY << OP_CHECKSIG;

    std::vector<std::vector<uint8_t>> solutions;
    TxoutType type = Solver(script, solutions);

    BOOST_CHECK_EQUAL(static_cast<int>(type), static_cast<int>(TxoutType::PUBKEYHASH));
    BOOST_CHECK_EQUAL(solutions.size(), 1u);
    BOOST_CHECK(solutions[0] == hash);
}

BOOST_AUTO_TEST_CASE(script_solver_null_data) {
    CScript script;
    script << OP_RETURN;
    script << std::vector<uint8_t>{0x01, 0x02, 0x03};

    std::vector<std::vector<uint8_t>> solutions;
    TxoutType type = Solver(script, solutions);

    BOOST_CHECK_EQUAL(static_cast<int>(type), static_cast<int>(TxoutType::NULL_DATA));
}

BOOST_AUTO_TEST_CASE(opcode_names) {
    BOOST_CHECK_EQUAL(GetOpName(OP_0), "OP_0");
    BOOST_CHECK_EQUAL(GetOpName(OP_DUP), "OP_DUP");
    BOOST_CHECK_EQUAL(GetOpName(OP_CHECKSIG), "OP_CHECKSIG");
    BOOST_CHECK_EQUAL(GetOpName(OP_CHECKSIG_DILITHIUM), "OP_CHECKSIG_DILITHIUM");
    BOOST_CHECK_EQUAL(GetOpName(OP_RETURN), "OP_RETURN");
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Integration Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(integration_tests)

BOOST_AUTO_TEST_CASE(full_block_construction) {
    // Create coinbase transaction
    CMutableTransaction coinbase;
    coinbase.vin.emplace_back();
    coinbase.vin[0].scriptSig = std::vector<uint8_t>{0x04, 0xff, 0xff, 0x00, 0x1d};  // Block height etc.
    coinbase.vout.emplace_back(5000000000, std::vector<uint8_t>{0x51}); // OP_1

    // Create a regular transaction
    CMutableTransaction tx;
    tx.vin.emplace_back(uint256("0000000000000000000000000000000000000000000000000000000000000001"), 0);
    tx.vout.emplace_back(4900000000, std::vector<uint8_t>{0x76, 0xa9});

    // Create block
    CBlock block;
    block.nVersion = 1;
    block.hashPrevBlock.SetNull();
    block.nTime = 1700000000;
    block.nBits = 0x1f007fff;
    block.nNonce = 0;

    block.vtx.push_back(MakeTransactionRef(coinbase));
    block.vtx.push_back(MakeTransactionRef(tx));

    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Verify structure
    BOOST_CHECK_EQUAL(block.vtx.size(), 2u);
    BOOST_CHECK(block.vtx[0]->IsCoinBase());
    BOOST_CHECK(!block.vtx[1]->IsCoinBase());
    BOOST_CHECK(!block.hashMerkleRoot.IsNull());
    BOOST_CHECK(!block.GetHash().IsNull());
}

BOOST_AUTO_TEST_CASE(transaction_chain) {
    // Create initial transaction
    CMutableTransaction tx1;
    tx1.vin.emplace_back();  // Coinbase
    tx1.vout.emplace_back(5000000000, std::vector<uint8_t>{0x51});
    CTransactionRef txRef1 = MakeTransactionRef(tx1);

    // Create spending transaction
    CMutableTransaction tx2;
    tx2.vin.emplace_back(txRef1->GetHash(), 0);
    tx2.vout.emplace_back(2500000000, std::vector<uint8_t>{0x52});
    tx2.vout.emplace_back(2400000000, std::vector<uint8_t>{0x53});
    CTransactionRef txRef2 = MakeTransactionRef(tx2);

    // Verify chain
    BOOST_CHECK_EQUAL(tx2.vin[0].prevout.hash, txRef1->GetHash());
    BOOST_CHECK_EQUAL(tx2.vin[0].prevout.n, 0u);

    // Third transaction spending second output
    CMutableTransaction tx3;
    tx3.vin.emplace_back(txRef2->GetHash(), 1);
    tx3.vout.emplace_back(2300000000, std::vector<uint8_t>{0x54});

    BOOST_CHECK_EQUAL(tx3.vin[0].prevout.hash, txRef2->GetHash());
    BOOST_CHECK_EQUAL(tx3.vin[0].prevout.n, 1u);
}

BOOST_AUTO_TEST_SUITE_END()

// ============================================================================
// Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(security_tests)

// base_blob span constructor tests
BOOST_AUTO_TEST_CASE(base_blob_span_exact_size)
{
    std::vector<uint8_t> data(32, 0xAB);
    uint256 blob{std::span<const uint8_t>(data)};
    BOOST_CHECK(blob.data()[0] == 0xAB);
    BOOST_CHECK(blob.data()[31] == 0xAB);
}

BOOST_AUTO_TEST_CASE(base_blob_span_wrong_size_throws)
{
    std::vector<uint8_t> small(16, 0xAB);
    BOOST_CHECK_THROW(
        uint256{std::span<const uint8_t>(small)},
        std::invalid_argument);

    std::vector<uint8_t> large(64, 0xAB);
    BOOST_CHECK_THROW(
        uint256{std::span<const uint8_t>(large)},
        std::invalid_argument);

    std::vector<uint8_t> empty;
    BOOST_CHECK_THROW(
        uint256{std::span<const uint8_t>(empty)},
        std::invalid_argument);
}

BOOST_AUTO_TEST_CASE(base_blob_uint160_span_validation)
{
    std::vector<uint8_t> correct(20, 0xCD);
    BOOST_CHECK_NO_THROW(uint160{std::span<const uint8_t>(correct)});

    std::vector<uint8_t> wrong(19, 0xCD);
    BOOST_CHECK_THROW(
        uint160{std::span<const uint8_t>(wrong)},
        std::invalid_argument);
}

// Address encoding/decoding tests
BOOST_AUTO_TEST_CASE(address_decode_exact_size)
{
    uint160 original;
    for (int i = 0; i < 20; ++i) {
        original.begin()[i] = static_cast<uint8_t>(i);
    }

    std::string encoded = EncodeHash160(original, "int1q");

    uint160 decoded;
    bool isPubkeyHash = false;
    BOOST_CHECK(DecodeHash160(encoded, decoded, isPubkeyHash));
    BOOST_CHECK(isPubkeyHash);
    BOOST_CHECK(decoded == original);
}

BOOST_AUTO_TEST_CASE(address_decode_rejects_short)
{
    uint160 hash;
    bool isPubkeyHash = false;

    BOOST_CHECK(!DecodeHash160("int", hash, isPubkeyHash));
    BOOST_CHECK(!DecodeHash160("int1", hash, isPubkeyHash));
    BOOST_CHECK(!DecodeHash160("btc1qtest", hash, isPubkeyHash));
}

BOOST_AUTO_TEST_CASE(address_decode_rejects_invalid_chars)
{
    uint160 hash;
    bool isPubkeyHash = false;

    BOOST_CHECK(!DecodeHash160("int1qb000000000000000000000000000000", hash, isPubkeyHash));
}

BOOST_AUTO_TEST_CASE(address_checksum_detects_errors)
{
    uint160 original;
    for (int i = 0; i < 20; ++i) {
        original.begin()[i] = static_cast<uint8_t>(i * 7);
    }

    std::string encoded = EncodeHash160(original, "int1q");

    uint160 decoded;
    bool isPubkeyHash = false;
    BOOST_CHECK(DecodeHash160(encoded, decoded, isPubkeyHash));
    BOOST_CHECK(decoded == original);

    if (encoded.length() > 10) {
        std::string corrupted = encoded;
        size_t pos = 6;
        char orig = corrupted[pos];
        corrupted[pos] = (orig == 'q') ? 'p' : 'q';
        BOOST_CHECK(!DecodeHash160(corrupted, decoded, isPubkeyHash));
    }

    {
        std::string corrupted = encoded;
        char last = corrupted.back();
        corrupted.back() = (last == 'q') ? 'p' : 'q';
        BOOST_CHECK(!DecodeHash160(corrupted, decoded, isPubkeyHash));
    }
}

BOOST_AUTO_TEST_CASE(address_roundtrip_testnet)
{
    uint160 original;
    for (int i = 0; i < 20; ++i) {
        original.begin()[i] = static_cast<uint8_t>(0xFF - i);
    }

    std::string encoded = EncodeHash160(original, "tint1q");
    uint160 decoded;
    bool isPubkeyHash = false;
    BOOST_CHECK(DecodeHash160(encoded, decoded, isPubkeyHash));
    BOOST_CHECK(isPubkeyHash);
    BOOST_CHECK(decoded == original);

    std::string encodedSH = EncodeHash160(original, "tint1s");
    BOOST_CHECK(DecodeHash160(encodedSH, decoded, isPubkeyHash));
    BOOST_CHECK(!isPubkeyHash);
    BOOST_CHECK(decoded == original);
}

// Transaction hash caching thread safety tests
BOOST_AUTO_TEST_CASE(transaction_hash_deterministic)
{
    CTxIn txin(COutPoint(uint256(), 0), CScript());
    CTxOut txout(1000, CScript() << OP_TRUE);
    CTransaction tx({txin}, {txout}, 2, 0);

    const uint256& hash1 = tx.GetHash();
    const uint256& hash2 = tx.GetHash();
    const uint256& hash3 = tx.GetHash();

    BOOST_CHECK(hash1 == hash2);
    BOOST_CHECK(hash2 == hash3);
}

BOOST_AUTO_TEST_CASE(transaction_hash_concurrent)
{
    CTxIn txin(COutPoint(uint256(), 0), CScript());
    CTxOut txout(1000, CScript() << OP_TRUE);
    CTransaction tx({txin}, {txout}, 2, 0);

    constexpr int NUM_THREADS = 10;
    std::vector<uint256> hashes(NUM_THREADS);
    std::vector<std::thread> threads;

    for (int i = 0; i < NUM_THREADS; ++i) {
        threads.emplace_back([&tx, &hashes, i]() {
            for (int j = 0; j < 100; ++j) {
                hashes[i] = tx.GetHash();
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    for (int i = 1; i < NUM_THREADS; ++i) {
        BOOST_CHECK(hashes[0] == hashes[i]);
    }
}

BOOST_AUTO_TEST_CASE(transaction_copy_preserves_hash)
{
    CTxIn txin(COutPoint(uint256(), 0), CScript());
    CTxOut txout(1000, CScript() << OP_TRUE);
    CTransaction tx1({txin}, {txout}, 2, 0);

    const uint256& hash1 = tx1.GetHash();

    CTransaction tx2(tx1);

    BOOST_CHECK(tx2.GetHash() == hash1);
}

BOOST_AUTO_TEST_SUITE_END()
