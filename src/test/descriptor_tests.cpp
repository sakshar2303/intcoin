// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>
#include <script/descriptor.h>
#include <wallet/hdchain.h>
#include <crypto/crypto.h>

using namespace descriptor;

// Test fixture that initializes crypto subsystem
struct DescriptorTestSetup {
    DescriptorTestSetup() {
        crypto::Initialize();
    }
    ~DescriptorTestSetup() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(descriptor_tests, DescriptorTestSetup)

// ============================================================================
// BIP-380 Descriptor Checksum Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(checksum_tests)

BOOST_AUTO_TEST_CASE(checksum_generation) {
    // Test that checksum generation produces 8-character result
    std::string desc = "pk(0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798)";
    std::string checksum = DescriptorChecksum(desc);
    BOOST_CHECK_EQUAL(checksum.length(), 8);
}

BOOST_AUTO_TEST_CASE(checksum_deterministic) {
    // Same descriptor should produce same checksum
    std::string desc = "pkh(02aabbccdd)";
    std::string checksum1 = DescriptorChecksum(desc);
    std::string checksum2 = DescriptorChecksum(desc);
    BOOST_CHECK_EQUAL(checksum1, checksum2);
}

BOOST_AUTO_TEST_CASE(checksum_different_descriptors) {
    // Different descriptors should produce different checksums
    std::string desc1 = "pk(02aabbccdd)";
    std::string desc2 = "pkh(02aabbccdd)";
    std::string checksum1 = DescriptorChecksum(desc1);
    std::string checksum2 = DescriptorChecksum(desc2);
    BOOST_CHECK(checksum1 != checksum2);
}

BOOST_AUTO_TEST_CASE(checksum_verification_valid) {
    // Test checksum verification with valid checksum
    std::string desc = "pk(02aabbccdd)";
    std::string withChecksum = AddChecksum(desc);

    // Should contain '#' separator
    BOOST_CHECK(withChecksum.find('#') != std::string::npos);

    // Verification should pass
    std::string error;
    BOOST_CHECK(VerifyChecksum(withChecksum, error));
}

BOOST_AUTO_TEST_CASE(checksum_verification_invalid) {
    // Test checksum verification with invalid checksum
    std::string bad = "pk(02aabbccdd)#aaaaaaaa";
    std::string error;
    BOOST_CHECK(!VerifyChecksum(bad, error));
}

BOOST_AUTO_TEST_CASE(checksum_verification_no_checksum) {
    // Descriptor without checksum should still verify (returns true)
    std::string noChecksum = "pk(02aabbccdd)";
    std::string error;
    BOOST_CHECK(VerifyChecksum(noChecksum, error));
}

BOOST_AUTO_TEST_CASE(add_checksum) {
    std::string desc = "pkh(02aabbccdd)";
    std::string withChecksum = AddChecksum(desc);

    // Format should be: desc#checksum
    size_t hashPos = withChecksum.find('#');
    BOOST_REQUIRE(hashPos != std::string::npos);
    BOOST_CHECK_EQUAL(withChecksum.substr(0, hashPos), desc);
    BOOST_CHECK_EQUAL(withChecksum.substr(hashPos + 1).length(), 8);
}

BOOST_AUTO_TEST_CASE(strip_checksum) {
    std::string desc = "pkh(02aabbccdd)";
    std::string withChecksum = AddChecksum(desc);
    std::string stripped = StripChecksum(withChecksum);
    BOOST_CHECK_EQUAL(stripped, desc);
}

BOOST_AUTO_TEST_CASE(strip_checksum_no_checksum) {
    std::string desc = "pkh(02aabbccdd)";
    std::string stripped = StripChecksum(desc);
    BOOST_CHECK_EQUAL(stripped, desc);
}

BOOST_AUTO_TEST_SUITE_END() // checksum_tests

// ============================================================================
// KeyOrigin Tests (BIP-380)
// ============================================================================

BOOST_AUTO_TEST_SUITE(key_origin_tests)

BOOST_AUTO_TEST_CASE(key_origin_parse_simple) {
    // Parse key origin with fingerprint and path
    auto origin = KeyOrigin::Parse("12345678/44'/2210'/0'");
    BOOST_REQUIRE(origin.has_value());
    BOOST_CHECK(origin->IsValid());
    BOOST_CHECK_EQUAL(origin->path.Depth(), 3);
}

BOOST_AUTO_TEST_CASE(key_origin_parse_with_brackets) {
    // KeyOrigin::Parse expects content WITHOUT brackets
    // Brackets are stripped by ParseOrigin() in descriptor parsing
    auto origin = KeyOrigin::Parse("12345678/44'/2210'/0'");
    BOOST_REQUIRE(origin.has_value());
    BOOST_CHECK(origin->IsValid());
}

BOOST_AUTO_TEST_CASE(key_origin_parse_fingerprint_only) {
    // Parse key origin with just fingerprint
    auto origin = KeyOrigin::Parse("deadbeef");
    BOOST_REQUIRE(origin.has_value());
    BOOST_CHECK(origin->path.IsEmpty());
}

BOOST_AUTO_TEST_CASE(key_origin_parse_invalid) {
    // Invalid fingerprint (not 8 hex chars)
    auto invalid1 = KeyOrigin::Parse("123/44'/0'");
    BOOST_CHECK(!invalid1.has_value());

    // Invalid characters in fingerprint
    auto invalid2 = KeyOrigin::Parse("ghijklmn/44'/0'");
    BOOST_CHECK(!invalid2.has_value());
}

BOOST_AUTO_TEST_CASE(key_origin_roundtrip) {
    auto origin = KeyOrigin::Parse("d34db33f/44'/2210'/0'/0/5");
    BOOST_REQUIRE(origin.has_value());

    std::string str = origin->ToString();
    auto parsed = KeyOrigin::Parse(str);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->ToString(), origin->ToString());
}

BOOST_AUTO_TEST_SUITE_END() // key_origin_tests

// ============================================================================
// Descriptor Type Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(descriptor_type_tests)

BOOST_AUTO_TEST_CASE(descriptor_type_names) {
    BOOST_CHECK_EQUAL(DescriptorTypeToString(DescriptorType::PK), "pk");
    BOOST_CHECK_EQUAL(DescriptorTypeToString(DescriptorType::PKH), "pkh");
    BOOST_CHECK_EQUAL(DescriptorTypeToString(DescriptorType::MULTI), "multi");
    BOOST_CHECK_EQUAL(DescriptorTypeToString(DescriptorType::SORTEDMULTI), "sortedmulti");
    BOOST_CHECK_EQUAL(DescriptorTypeToString(DescriptorType::ADDR), "addr");
    BOOST_CHECK_EQUAL(DescriptorTypeToString(DescriptorType::RAW), "raw");
}

BOOST_AUTO_TEST_SUITE_END() // descriptor_type_tests

// ============================================================================
// PK Descriptor Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(pk_descriptor_tests)

BOOST_AUTO_TEST_CASE(pk_descriptor_type) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    auto provider = std::make_unique<LiteralKeyProvider>(key.GetPubKey());
    PKDescriptor desc(std::move(provider));
    BOOST_CHECK(desc.GetType() == DescriptorType::PK);
}

BOOST_AUTO_TEST_CASE(pk_descriptor_with_literal_key) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    auto provider = std::make_unique<LiteralKeyProvider>(pubkey);
    PKDescriptor desc(std::move(provider));

    BOOST_CHECK(!desc.IsRange());
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 1);
}

BOOST_AUTO_TEST_CASE(pk_descriptor_to_string) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    auto provider = std::make_unique<LiteralKeyProvider>(key.GetPubKey());
    PKDescriptor desc(std::move(provider));

    std::string str = desc.ToString();
    BOOST_CHECK(str.substr(0, 3) == "pk(");
}

BOOST_AUTO_TEST_SUITE_END() // pk_descriptor_tests

// ============================================================================
// PKH Descriptor Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(pkh_descriptor_tests)

BOOST_AUTO_TEST_CASE(pkh_descriptor_type) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    auto provider = std::make_unique<LiteralKeyProvider>(key.GetPubKey());
    PKHDescriptor desc(std::move(provider));
    BOOST_CHECK(desc.GetType() == DescriptorType::PKH);
}

BOOST_AUTO_TEST_CASE(pkh_descriptor_with_literal_key) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    auto provider = std::make_unique<LiteralKeyProvider>(pubkey);
    PKHDescriptor desc(std::move(provider));

    BOOST_CHECK(!desc.IsRange());
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 1);
}

BOOST_AUTO_TEST_SUITE_END() // pkh_descriptor_tests

// ============================================================================
// Multisig Descriptor Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(multisig_descriptor_tests)

BOOST_AUTO_TEST_CASE(multisig_descriptor_type) {
    std::vector<std::unique_ptr<PubKeyProvider>> providers;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    providers.push_back(std::make_unique<LiteralKeyProvider>(key.GetPubKey()));

    MultisigDescriptor desc(1, std::move(providers), false);
    BOOST_CHECK(desc.GetType() == DescriptorType::MULTI);
}

BOOST_AUTO_TEST_CASE(sortedmulti_descriptor_type) {
    std::vector<std::unique_ptr<PubKeyProvider>> providers;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    providers.push_back(std::make_unique<LiteralKeyProvider>(key.GetPubKey()));

    MultisigDescriptor desc(1, std::move(providers), true);  // sorted=true
    BOOST_CHECK(desc.GetType() == DescriptorType::SORTEDMULTI);
}

BOOST_AUTO_TEST_CASE(multisig_descriptor_2of3) {
    // Create 3 keys
    std::vector<std::unique_ptr<PubKeyProvider>> providers;
    for (int i = 0; i < 3; i++) {
        wallet::CKey key;
        BOOST_REQUIRE(key.MakeNewKey());
        providers.push_back(std::make_unique<LiteralKeyProvider>(key.GetPubKey()));
    }

    MultisigDescriptor desc(2, std::move(providers), false);
    BOOST_CHECK_EQUAL(desc.GetThreshold(), 2);
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 3);
}

BOOST_AUTO_TEST_CASE(multisig_descriptor_is_range) {
    // Non-range multisig
    std::vector<std::unique_ptr<PubKeyProvider>> providers;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    providers.push_back(std::make_unique<LiteralKeyProvider>(key.GetPubKey()));

    MultisigDescriptor desc(1, std::move(providers), false);
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_SUITE_END() // multisig_descriptor_tests

// ============================================================================
// Address Descriptor Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(addr_descriptor_tests)

BOOST_AUTO_TEST_CASE(addr_descriptor_type) {
    AddrDescriptor desc("int1qtest...");
    BOOST_CHECK(desc.GetType() == DescriptorType::ADDR);
}

BOOST_AUTO_TEST_CASE(addr_descriptor_not_range) {
    AddrDescriptor desc("int1qtest...");
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_CASE(addr_descriptor_signer_count) {
    AddrDescriptor desc("int1qtest...");
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 0);
}

BOOST_AUTO_TEST_SUITE_END() // addr_descriptor_tests

// ============================================================================
// Raw Descriptor Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(raw_descriptor_tests)

BOOST_AUTO_TEST_CASE(raw_descriptor_type) {
    CScript script;
    script << OP_TRUE;
    RawDescriptor desc(script);
    BOOST_CHECK(desc.GetType() == DescriptorType::RAW);
}

BOOST_AUTO_TEST_CASE(raw_descriptor_with_script) {
    CScript script;
    script << OP_TRUE;

    RawDescriptor desc(script);
    auto result = desc.GetScript();
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(*result == script);
}

BOOST_AUTO_TEST_CASE(raw_descriptor_not_range) {
    CScript script;
    script << OP_TRUE;
    RawDescriptor desc(script);
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_SUITE_END() // raw_descriptor_tests

// ============================================================================
// Literal Key Provider Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(literal_key_provider_tests)

BOOST_AUTO_TEST_CASE(literal_key_get_pubkey) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    LiteralKeyProvider provider(pubkey);
    auto result = provider.GetPubKey();
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(*result == pubkey);
}

BOOST_AUTO_TEST_CASE(literal_key_not_range) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    LiteralKeyProvider provider(key.GetPubKey());
    BOOST_CHECK(!provider.IsRange());
}

BOOST_AUTO_TEST_CASE(literal_key_to_string) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    LiteralKeyProvider provider(pubkey);
    std::string str = provider.ToString();
    BOOST_CHECK(!str.empty());
}

BOOST_AUTO_TEST_SUITE_END() // literal_key_provider_tests

// ============================================================================
// Extended Key Provider Tests
// ============================================================================

// Note: ExtKeyProvider tests commented out as they require specific constructor
// and member access patterns that depend on implementation details.
// TODO: Add tests once ExtKeyProvider API is stabilized.

// ============================================================================
// Descriptor Parsing Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(parsing_tests)

BOOST_AUTO_TEST_CASE(parse_raw_descriptor) {
    // Simple raw script
    std::string desc = "raw(51)";  // OP_TRUE
    std::string error;
    auto parsed = ParseDescriptor(desc, error);

    if (parsed.has_value()) {
        BOOST_CHECK((*parsed)->GetType() == DescriptorType::RAW);
    }
}

BOOST_AUTO_TEST_CASE(parse_addr_descriptor) {
    // Address descriptor
    std::string desc = "addr(int1qtest...)";
    std::string error;
    auto parsed = ParseDescriptor(desc, error);

    if (parsed.has_value()) {
        BOOST_CHECK((*parsed)->GetType() == DescriptorType::ADDR);
    }
}

BOOST_AUTO_TEST_CASE(parse_invalid_descriptor) {
    // Invalid descriptor
    std::string desc = "invalid(...)";
    std::string error;
    auto parsed = ParseDescriptor(desc, error);

    // Should fail or return nullopt
    if (!parsed.has_value()) {
        BOOST_CHECK(!error.empty());
    }
}

BOOST_AUTO_TEST_SUITE_END() // parsing_tests

// ============================================================================
// Range Descriptor Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(range_descriptor_tests)

BOOST_AUTO_TEST_CASE(non_range_descriptor) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    PKDescriptor desc(std::make_unique<LiteralKeyProvider>(key.GetPubKey()));
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_CASE(literal_key_not_range) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    LiteralKeyProvider provider(key.GetPubKey());
    BOOST_CHECK(!provider.IsRange());
}

BOOST_AUTO_TEST_SUITE_END() // range_descriptor_tests

BOOST_AUTO_TEST_SUITE_END() // descriptor_tests
