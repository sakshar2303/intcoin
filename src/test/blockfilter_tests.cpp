// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <blockfilter/blockfilter.h>
#include <consensus/amount.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/script.h>

#include <set>

using namespace blockfilter;

// ============================================================================
// GCS Filter Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(blockfilter_tests)

BOOST_AUTO_TEST_CASE(gcs_empty_filter) {
    GCSFilter::Params params = GCSFilter::Params::Basic();
    uint8_t key[16] = {0};
    std::set<std::vector<uint8_t>> elements;

    GCSFilter filter(params, key, elements);

    BOOST_CHECK(filter.IsEmpty());
    BOOST_CHECK_EQUAL(filter.GetN(), 0);
    BOOST_CHECK(filter.GetEncoded().empty());
}

BOOST_AUTO_TEST_CASE(gcs_single_element) {
    GCSFilter::Params params = GCSFilter::Params::Basic();
    uint8_t key[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

    std::set<std::vector<uint8_t>> elements;
    elements.insert({0xde, 0xad, 0xbe, 0xef});

    GCSFilter filter(params, key, elements);

    BOOST_CHECK(!filter.IsEmpty());
    BOOST_CHECK_EQUAL(filter.GetN(), 1);
    BOOST_CHECK(!filter.GetEncoded().empty());

    // Element should match
    BOOST_CHECK(filter.Match(key, {0xde, 0xad, 0xbe, 0xef}));

    // Different element should not match (with high probability)
    BOOST_CHECK(!filter.Match(key, {0xca, 0xfe, 0xba, 0xbe}));
}

BOOST_AUTO_TEST_CASE(gcs_multiple_elements) {
    GCSFilter::Params params = GCSFilter::Params::Basic();
    uint8_t key[16] = {0};

    std::set<std::vector<uint8_t>> elements;
    for (int i = 0; i < 100; ++i) {
        elements.insert({static_cast<uint8_t>(i)});
    }

    GCSFilter filter(params, key, elements);

    BOOST_CHECK_EQUAL(filter.GetN(), 100);

    // All inserted elements should match
    for (int i = 0; i < 100; ++i) {
        BOOST_CHECK(filter.Match(key, {static_cast<uint8_t>(i)}));
    }
}

BOOST_AUTO_TEST_CASE(gcs_match_any) {
    GCSFilter::Params params = GCSFilter::Params::Basic();
    uint8_t key[16] = {0};

    std::set<std::vector<uint8_t>> filterElements;
    filterElements.insert({1});
    filterElements.insert({2});
    filterElements.insert({3});

    GCSFilter filter(params, key, filterElements);

    // Query with one matching element
    std::set<std::vector<uint8_t>> queryMatch;
    queryMatch.insert({2});
    queryMatch.insert({99});
    BOOST_CHECK(filter.MatchAny(key, queryMatch));

    // Query with no matching elements
    std::set<std::vector<uint8_t>> queryNoMatch;
    queryNoMatch.insert({98});
    queryNoMatch.insert({99});
    BOOST_CHECK(!filter.MatchAny(key, queryNoMatch));
}

BOOST_AUTO_TEST_CASE(gcs_decode_roundtrip) {
    GCSFilter::Params params = GCSFilter::Params::Basic();
    uint8_t key[16] = {42};

    std::set<std::vector<uint8_t>> elements;
    elements.insert({0x11, 0x22});
    elements.insert({0x33, 0x44});
    elements.insert({0x55, 0x66});

    // Create filter
    GCSFilter original(params, key, elements);

    // Create from encoded data
    GCSFilter decoded(params, original.GetEncoded(), original.GetN());

    // Both should match the same elements
    BOOST_CHECK(decoded.Match(key, {0x11, 0x22}));
    BOOST_CHECK(decoded.Match(key, {0x33, 0x44}));
    BOOST_CHECK(decoded.Match(key, {0x55, 0x66}));
}

// ============================================================================
// Block Filter Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(block_filter_type_name) {
    BOOST_CHECK_EQUAL(std::string(GetFilterTypeName(FilterType::BASIC)), "basic");
}

BOOST_AUTO_TEST_CASE(block_filter_parse_type) {
    auto basic = ParseFilterType("basic");
    BOOST_CHECK(basic.has_value());
    BOOST_CHECK(basic.value() == FilterType::BASIC);

    auto numeric = ParseFilterType("0");
    BOOST_CHECK(numeric.has_value());
    BOOST_CHECK(numeric.value() == FilterType::BASIC);

    auto invalid = ParseFilterType("invalid");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(block_filter_params) {
    auto params = GetFilterParams(FilterType::BASIC);
    BOOST_CHECK_EQUAL(params.m, BasicFilterParams::M);
    BOOST_CHECK_EQUAL(params.p, BasicFilterParams::P);
}

BOOST_AUTO_TEST_CASE(block_filter_element_extraction) {
    // Normal P2PKH script should be included
    CScript p2pkh;
    p2pkh << OP_DUP << OP_HASH160;
    for (int i = 0; i < 20; ++i) p2pkh << static_cast<uint8_t>(i);
    p2pkh << OP_EQUALVERIFY << OP_CHECKSIG;

    auto elem1 = GetFilterElement(p2pkh);
    BOOST_CHECK(!elem1.empty());

    // OP_RETURN should be excluded
    CScript opReturn;
    opReturn << OP_RETURN;
    for (int i = 0; i < 20; ++i) opReturn << static_cast<uint8_t>(i);

    auto elem2 = GetFilterElement(opReturn);
    BOOST_CHECK(elem2.empty());
}

BOOST_AUTO_TEST_CASE(block_filter_serialize_deserialize) {
    // Create a simple block with one transaction
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;
    block.nBits = 0x1f00ffff;
    block.nNonce = 0;
    block.hashPrevBlock = uint256();

    // Create coinbase transaction
    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash = uint256();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;

    CScript scriptPubKey;
    scriptPubKey << OP_DUP << OP_HASH160;
    for (int i = 0; i < 20; ++i) scriptPubKey << static_cast<uint8_t>(i);
    scriptPubKey << OP_EQUALVERIFY << OP_CHECKSIG;

    mtx.vout.emplace_back(5000 * COIN, scriptPubKey);

    auto tx = std::make_shared<const CTransaction>(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
    block.vtx.push_back(tx);
    block.hashMerkleRoot = BlockMerkleRoot(block);

    // Create filter
    std::vector<CScript> undoData;  // No spent scripts for coinbase-only block
    BlockFilter filter(FilterType::BASIC, block, undoData);

    // Serialize
    std::vector<uint8_t> serialized = filter.Serialize();
    BOOST_CHECK(!serialized.empty());

    // Deserialize
    BlockFilter deserialized = BlockFilter::Deserialize(
        FilterType::BASIC, block.GetHash(), serialized);

    // Verify filter matches the scriptPubKey
    std::vector<uint8_t> scriptBytes(scriptPubKey.begin(), scriptPubKey.end());
    BOOST_CHECK(deserialized.Match(scriptBytes));
}

BOOST_AUTO_TEST_CASE(block_filter_hash_and_header) {
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;
    block.nBits = 0x1f00ffff;

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash = uint256();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;
    mtx.vout.emplace_back(5000 * COIN, CScript());

    auto tx = std::make_shared<const CTransaction>(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
    block.vtx.push_back(tx);
    block.hashMerkleRoot = BlockMerkleRoot(block);

    std::vector<CScript> undoData;
    BlockFilter filter(FilterType::BASIC, block, undoData);

    // Filter hash should be non-null
    uint256 filterHash = filter.ComputeFilterHash();
    BOOST_CHECK(!filterHash.IsNull());

    // Header with null prev should be non-null
    uint256 header = filter.ComputeHeader(uint256());
    BOOST_CHECK(!header.IsNull());

    // Header should be different from filter hash
    BOOST_CHECK(header != filterHash);
}

// ============================================================================
// Block Filter Index Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(block_filter_index_basic) {
    BlockFilterIndex index(FilterType::BASIC);

    BOOST_CHECK_EQUAL(index.Height(), -1);
    BOOST_CHECK_EQUAL(index.GetFilterType(), FilterType::BASIC);

    // Create a dummy block and filter
    CBlock block;
    block.nVersion = 1;
    block.nTime = 1234567890;

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.n = 0xFFFFFFFF;
    mtx.vout.emplace_back(5000 * COIN, CScript());

    auto tx = std::make_shared<const CTransaction>(
        std::vector<CTxIn>(mtx.vin),
        std::vector<CTxOut>(mtx.vout),
        mtx.nVersion,
        mtx.nLockTime
    );
    block.vtx.push_back(tx);
    block.hashMerkleRoot = BlockMerkleRoot(block);

    std::vector<CScript> undoData;
    BlockFilter filter(FilterType::BASIC, block, undoData);

    // Add filter at height 0
    BOOST_CHECK(index.AddFilter(0, filter));
    BOOST_CHECK_EQUAL(index.Height(), 0);

    // Get header at height 0
    uint256 header = index.GetFilterHeader(0);
    BOOST_CHECK(!header.IsNull());

    // Invalid height should return null
    uint256 invalidHeader = index.GetFilterHeader(100);
    BOOST_CHECK(invalidHeader.IsNull());
}

BOOST_AUTO_TEST_CASE(block_filter_index_rewind) {
    BlockFilterIndex index(FilterType::BASIC);

    // Add multiple filters
    for (int i = 0; i < 10; ++i) {
        CBlock block;
        block.nVersion = 1;
        block.nTime = 1234567890 + i;

        CMutableTransaction mtx;
        mtx.nVersion = 1;
        mtx.vin.emplace_back();
        mtx.vin[0].prevout.n = 0xFFFFFFFF;
        mtx.vout.emplace_back(5000 * COIN, CScript());

        auto tx = std::make_shared<const CTransaction>(
            std::vector<CTxIn>(mtx.vin),
            std::vector<CTxOut>(mtx.vout),
            mtx.nVersion,
            mtx.nLockTime
        );
        block.vtx.push_back(tx);
        block.hashMerkleRoot = BlockMerkleRoot(block);

        std::vector<CScript> undoData;
        BlockFilter filter(FilterType::BASIC, block, undoData);
        BOOST_CHECK(index.AddFilter(i, filter));
    }

    BOOST_CHECK_EQUAL(index.Height(), 9);

    // Rewind to height 5
    index.Rewind(5);
    BOOST_CHECK_EQUAL(index.Height(), 5);

    // Height 5 should still be accessible
    BOOST_CHECK(!index.GetFilterHeader(5).IsNull());

    // Height 6 should no longer exist
    BOOST_CHECK(index.GetFilterHeader(6).IsNull());
}

BOOST_AUTO_TEST_SUITE_END()
