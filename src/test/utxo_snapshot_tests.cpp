// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>

#include <consensus/params.h>
#include <crypto/crypto.h>
#include <node/utxo_snapshot.h>
#include <util/serialize.h>

#include <filesystem>
#include <sstream>
#include <vector>

namespace {

struct UTXOSnapshotTestFixture {
    UTXOSnapshotTestFixture() {
        crypto::Initialize();

        // Create a temporary directory for tests
        testdir = std::filesystem::temp_directory_path() / "intcoin_utxo_snapshot_test";
        std::filesystem::create_directories(testdir);
    }

    ~UTXOSnapshotTestFixture() {
        // Cleanup temporary directory
        std::filesystem::remove_all(testdir);
        crypto::Shutdown();
    }

    std::filesystem::path testdir;
};

// Helper class for testing serialization
class TestStream {
public:
    TestStream() = default;
    explicit TestStream(const std::vector<uint8_t>& data) : m_data(data), m_pos(0) {}

    void write(const char* data, size_t len) {
        m_data.insert(m_data.end(), data, data + len);
    }

    void read(char* data, size_t len) {
        if (m_pos + len > m_data.size()) {
            throw std::ios_base::failure("read past end of stream");
        }
        std::memcpy(data, m_data.data() + m_pos, len);
        m_pos += len;
    }

    const std::vector<uint8_t>& data() const { return m_data; }
    void reset() { m_pos = 0; }

private:
    std::vector<uint8_t> m_data;
    size_t m_pos{0};
};

} // anonymous namespace

BOOST_FIXTURE_TEST_SUITE(utxo_snapshot_tests, UTXOSnapshotTestFixture)

// ============================================================================
// AssumeutxoHash Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(assumeutxo_hash_construction)
{
    // Default constructor creates null hash
    node::AssumeutxoHash hash1;
    BOOST_CHECK(hash1.IsNull());

    // Construct from uint256
    uint256 value;
    value.SetHex("1234567890abcdef1234567890abcdef1234567890abcdef1234567890abcdef");
    node::AssumeutxoHash hash2(value);
    BOOST_CHECK(!hash2.IsNull());
    BOOST_CHECK(hash2.GetHash() == value);
}

BOOST_AUTO_TEST_CASE(assumeutxo_hash_comparison)
{
    uint256 value1, value2;
    value1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    value2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    node::AssumeutxoHash hash1(value1);
    node::AssumeutxoHash hash2(value2);
    node::AssumeutxoHash hash1_copy(value1);

    BOOST_CHECK(hash1 == hash1_copy);
    BOOST_CHECK(hash1 != hash2);
    BOOST_CHECK(hash1 < hash2);
}

BOOST_AUTO_TEST_CASE(assumeutxo_hash_serialization)
{
    uint256 value;
    value.SetHex("abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890");

    node::AssumeutxoHash original(value);

    // Serialize
    TestStream stream;
    original.Serialize(stream);

    // Deserialize
    stream.reset();
    node::AssumeutxoHash deserialized;
    deserialized.Unserialize(stream);

    BOOST_CHECK(original == deserialized);
}

BOOST_AUTO_TEST_CASE(assumeutxo_hash_tostring)
{
    uint256 value;
    value.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    node::AssumeutxoHash hash(value);
    std::string str = hash.ToString();

    BOOST_CHECK(!str.empty());
    BOOST_CHECK_EQUAL(str.length(), 64);  // 32 bytes = 64 hex chars
}

// ============================================================================
// AssumeutxoData Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(assumeutxo_data_default_construction)
{
    node::AssumeutxoData data;

    BOOST_CHECK_EQUAL(data.height, 0);
    BOOST_CHECK(data.blockhash.IsNull());
    BOOST_CHECK(data.utxo_hash.IsNull());
    BOOST_CHECK_EQUAL(data.nCoins, 0);
    BOOST_CHECK_EQUAL(data.nChainTx, 0);
}

BOOST_AUTO_TEST_CASE(assumeutxo_data_full_construction)
{
    uint256 blockhash;
    blockhash.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");

    uint256 utxo_hash_value;
    utxo_hash_value.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    node::AssumeutxoHash utxo_hash(utxo_hash_value);

    node::AssumeutxoData data(100000, blockhash, utxo_hash, 50000000, 75000000);

    BOOST_CHECK_EQUAL(data.height, 100000);
    BOOST_CHECK(data.blockhash == blockhash);
    BOOST_CHECK(data.utxo_hash == utxo_hash);
    BOOST_CHECK_EQUAL(data.nCoins, 50000000);
    BOOST_CHECK_EQUAL(data.nChainTx, 75000000);
}

BOOST_AUTO_TEST_CASE(assumeutxo_data_equality)
{
    uint256 hash1, hash2;
    hash1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    hash2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    node::AssumeutxoData data1(100, hash1, node::AssumeutxoHash(hash1), 1000, 2000);
    node::AssumeutxoData data1_copy(100, hash1, node::AssumeutxoHash(hash1), 1000, 2000);
    node::AssumeutxoData data2(100, hash2, node::AssumeutxoHash(hash2), 1000, 2000);

    BOOST_CHECK(data1 == data1_copy);
    BOOST_CHECK(!(data1 == data2));
}

// ============================================================================
// SnapshotMetadata Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(snapshot_metadata_construction)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};

    // Read-only constructor
    node::SnapshotMetadata metadata1(magic);
    BOOST_CHECK(metadata1.GetBaseBlockHash().IsNull());
    BOOST_CHECK_EQUAL(metadata1.GetCoinsCount(), 0);

    // Full constructor
    uint256 blockhash;
    blockhash.SetHex("cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc");

    node::SnapshotMetadata metadata2(magic, blockhash, 12345678);
    BOOST_CHECK(metadata2.GetBaseBlockHash() == blockhash);
    BOOST_CHECK_EQUAL(metadata2.GetCoinsCount(), 12345678);
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_serialization_roundtrip)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 blockhash;
    blockhash.SetHex("dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");

    node::SnapshotMetadata original(magic, blockhash, 99999999);

    // Serialize
    TestStream stream;
    original.Serialize(stream);

    // Deserialize
    stream.reset();
    node::SnapshotMetadata deserialized(magic);
    deserialized.Unserialize(stream);

    BOOST_CHECK(deserialized.GetBaseBlockHash() == blockhash);
    BOOST_CHECK_EQUAL(deserialized.GetCoinsCount(), 99999999);
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_invalid_magic)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};

    // Create invalid data with wrong magic bytes
    std::vector<uint8_t> bad_data = {'b', 'a', 'd', 'm', 0x00};  // Wrong magic

    TestStream stream(bad_data);
    node::SnapshotMetadata metadata(magic);

    BOOST_CHECK_THROW(metadata.Unserialize(stream), std::ios_base::failure);
}

BOOST_AUTO_TEST_CASE(snapshot_metadata_network_mismatch)
{
    std::array<uint8_t, 4> magic_mainnet = {0xf9, 0xbe, 0xb4, 0xd9};
    std::array<uint8_t, 4> magic_testnet = {0x0b, 0x11, 0x09, 0x07};

    uint256 blockhash;
    blockhash.SetHex("eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");

    // Create snapshot with mainnet magic
    node::SnapshotMetadata mainnet_snapshot(magic_mainnet, blockhash, 1000);

    TestStream stream;
    mainnet_snapshot.Serialize(stream);

    // Try to read with testnet magic - should fail
    stream.reset();
    node::SnapshotMetadata testnet_reader(magic_testnet);

    BOOST_CHECK_THROW(testnet_reader.Unserialize(stream), std::ios_base::failure);
}

// ============================================================================
// File Operations Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(write_and_read_snapshot_base_blockhash)
{
    uint256 blockhash;
    blockhash.SetHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");

    std::filesystem::path chaindir = testdir / "chainstate_test";

    // Write blockhash
    BOOST_CHECK(node::WriteSnapshotBaseBlockhash(chaindir, blockhash));

    // Read it back
    auto result = node::ReadSnapshotBaseBlockhash(chaindir);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result.value() == blockhash);
}

BOOST_AUTO_TEST_CASE(read_nonexistent_blockhash)
{
    std::filesystem::path chaindir = testdir / "nonexistent_chainstate";

    auto result = node::ReadSnapshotBaseBlockhash(chaindir);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(is_snapshot_chainstate_by_suffix)
{
    std::filesystem::path snapshot_dir = testdir / "chainstate_snapshot";
    std::filesystem::create_directories(snapshot_dir);

    BOOST_CHECK(node::IsSnapshotChainstate(snapshot_dir));

    std::filesystem::path regular_dir = testdir / "chainstate";
    std::filesystem::create_directories(regular_dir);

    BOOST_CHECK(!node::IsSnapshotChainstate(regular_dir));
}

BOOST_AUTO_TEST_CASE(is_snapshot_chainstate_by_file)
{
    std::filesystem::path chaindir = testdir / "chainstate_with_file";
    std::filesystem::create_directories(chaindir);

    // Initially not a snapshot chainstate
    BOOST_CHECK(!node::IsSnapshotChainstate(chaindir));

    // Write blockhash file
    uint256 blockhash;
    BOOST_CHECK(node::WriteSnapshotBaseBlockhash(chaindir, blockhash));

    // Now it should be recognized
    BOOST_CHECK(node::IsSnapshotChainstate(chaindir));
}

BOOST_AUTO_TEST_CASE(find_snapshot_chainstate_dir)
{
    // Create a data directory with snapshot chainstate
    std::filesystem::path data_dir = testdir / "find_test";
    std::filesystem::create_directories(data_dir);

    // Initially no snapshot chainstate
    auto result = node::FindSnapshotChainstateDir(data_dir);
    BOOST_CHECK(!result.has_value());

    // Create snapshot chainstate directory
    std::filesystem::path snapshot_dir = data_dir / "chainstate_snapshot";
    std::filesystem::create_directories(snapshot_dir);

    result = node::FindSnapshotChainstateDir(data_dir);
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result.value() == snapshot_dir);
}

BOOST_AUTO_TEST_CASE(get_snapshot_chainstate_dir)
{
    std::filesystem::path data_dir = testdir / "get_dir_test";

    auto result = node::GetSnapshotChainstateDir(data_dir);
    BOOST_CHECK(result == data_dir / "chainstate_snapshot");
}

// ============================================================================
// Validation Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(snapshot_validation_result_to_string)
{
    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::SUCCESS), "success");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::INVALID_MAGIC), "invalid magic bytes");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::NETWORK_MISMATCH), "network mismatch");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::UNKNOWN_BLOCKHASH), "unknown blockhash - not in assumeutxo data");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::HASH_MISMATCH), "UTXO hash mismatch");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::COINS_COUNT_MISMATCH), "coins count mismatch");

    BOOST_CHECK_EQUAL(node::SnapshotValidationResultToString(
        node::SnapshotValidationResult::FILE_ERROR), "file I/O error");
}

BOOST_AUTO_TEST_CASE(validate_snapshot_metadata_unknown_blockhash)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 unknown_blockhash;
    unknown_blockhash.SetHex("abcdef1234567890abcdef1234567890abcdef1234567890abcdef1234567890");

    node::SnapshotMetadata metadata(magic, unknown_blockhash, 1000);

    // Create params with no assumeutxo data
    Consensus::Params params = Consensus::MainnetParams();
    params.assumeutxo.clear();

    auto result = node::ValidateSnapshotMetadata(metadata, params);
    BOOST_CHECK(result == node::SnapshotValidationResult::UNKNOWN_BLOCKHASH);
}

BOOST_AUTO_TEST_CASE(validate_snapshot_metadata_coins_count_mismatch)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 blockhash;
    blockhash.SetHex("1111111111111111111111111111111111111111111111111111111111111111");

    // Create params with assumeutxo entry
    Consensus::Params params = Consensus::MainnetParams();
    params.assumeutxo.clear();
    params.assumeutxo.push_back({100, blockhash, uint256::ZERO, 5000, 10000});

    // Create metadata with wrong coins count
    node::SnapshotMetadata metadata(magic, blockhash, 9999);  // Wrong count

    auto result = node::ValidateSnapshotMetadata(metadata, params);
    BOOST_CHECK(result == node::SnapshotValidationResult::COINS_COUNT_MISMATCH);
}

BOOST_AUTO_TEST_CASE(validate_snapshot_metadata_success)
{
    std::array<uint8_t, 4> magic = {0xf9, 0xbe, 0xb4, 0xd9};
    uint256 blockhash;
    blockhash.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    // Create params with matching assumeutxo entry
    Consensus::Params params = Consensus::MainnetParams();
    params.assumeutxo.clear();
    params.assumeutxo.push_back({200, blockhash, uint256::ZERO, 7500, 15000});

    // Create metadata with matching coins count
    node::SnapshotMetadata metadata(magic, blockhash, 7500);

    auto result = node::ValidateSnapshotMetadata(metadata, params);
    BOOST_CHECK(result == node::SnapshotValidationResult::SUCCESS);
}

// ============================================================================
// Constants Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(snapshot_constants)
{
    // Verify magic bytes
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES.size(), 5);
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[0], 'u');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[1], 't');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[2], 'x');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[3], 'o');
    BOOST_CHECK_EQUAL(node::SNAPSHOT_MAGIC_BYTES[4], 0xff);

    // Verify version
    BOOST_CHECK_EQUAL(node::SNAPSHOT_VERSION, 2);

    // Verify suffix
    BOOST_CHECK_EQUAL(node::SNAPSHOT_CHAINSTATE_SUFFIX, "_snapshot");

    // Verify filename
    BOOST_CHECK_EQUAL(node::SNAPSHOT_BLOCKHASH_FILENAME.string(), "base_blockhash");
}

// ============================================================================
// Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(full_snapshot_workflow)
{
    // This test simulates the full workflow of creating and loading a snapshot

    std::array<uint8_t, 4> magic = {0x49, 0x4e, 0x54, 0x43};  // "INTC"
    uint256 blockhash;
    blockhash.SetHex("3333333333333333333333333333333333333333333333333333333333333333");
    uint64_t coins_count = 50000000;

    // Step 1: Create snapshot metadata
    node::SnapshotMetadata write_metadata(magic, blockhash, coins_count);

    // Step 2: Serialize it
    TestStream stream;
    write_metadata.Serialize(stream);

    // Verify serialized size is reasonable
    // Magic (5) + Version (2) + Network magic (4) + Blockhash (32) + Coins count (8) = 51
    BOOST_CHECK_EQUAL(stream.data().size(), 51);

    // Step 3: Create chainstate directory
    std::filesystem::path chaindir = node::GetSnapshotChainstateDir(testdir);
    BOOST_CHECK(node::WriteSnapshotBaseBlockhash(chaindir, blockhash));

    // Step 4: Verify chainstate is recognized as snapshot
    BOOST_CHECK(node::IsSnapshotChainstate(chaindir));

    // Step 5: Read back blockhash
    auto read_blockhash = node::ReadSnapshotBaseBlockhash(chaindir);
    BOOST_REQUIRE(read_blockhash.has_value());
    BOOST_CHECK(read_blockhash.value() == blockhash);

    // Step 6: Find snapshot chainstate
    auto found_dir = node::FindSnapshotChainstateDir(testdir);
    BOOST_REQUIRE(found_dir.has_value());
    BOOST_CHECK(found_dir.value() == chaindir);

    // Step 7: Deserialize metadata
    stream.reset();
    node::SnapshotMetadata read_metadata(magic);
    BOOST_CHECK_NO_THROW(read_metadata.Unserialize(stream));
    BOOST_CHECK(read_metadata.GetBaseBlockHash() == blockhash);
    BOOST_CHECK_EQUAL(read_metadata.GetCoinsCount(), coins_count);
}

// ============================================================================
// Consensus Params Integration Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(consensus_params_assumeutxo_lookup)
{
    Consensus::Params params = Consensus::MainnetParams();

    // Add some test entries
    params.assumeutxo.clear();

    uint256 hash1, hash2;
    hash1.SetHex("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    hash2.SetHex("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

    params.assumeutxo.push_back({100000, hash1, uint256::ZERO, 1000000, 2000000});
    params.assumeutxo.push_back({200000, hash2, uint256::ZERO, 2000000, 4000000});

    // Test lookup by height
    const Consensus::Params::AssumeUTXOData* data1 = params.GetAssumeUTXO(100000);
    BOOST_REQUIRE(data1 != nullptr);
    BOOST_CHECK_EQUAL(data1->height, 100000);
    BOOST_CHECK(data1->blockhash == hash1);
    BOOST_CHECK_EQUAL(data1->nCoins, 1000000);
    BOOST_CHECK_EQUAL(data1->nTxs, 2000000);

    const Consensus::Params::AssumeUTXOData* data2 = params.GetAssumeUTXO(200000);
    BOOST_REQUIRE(data2 != nullptr);
    BOOST_CHECK_EQUAL(data2->height, 200000);

    // Test non-existent height
    const Consensus::Params::AssumeUTXOData* data3 = params.GetAssumeUTXO(150000);
    BOOST_CHECK(data3 == nullptr);
}

BOOST_AUTO_TEST_SUITE_END()
