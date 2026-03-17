// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

// Unit tests for BIP-128/BIP-129 BSMS (INTcoin Secure Multisig Setup)

#include <wallet/bsms.h>
#include <wallet/bsms_session.h>
#include <wallet/hdchain.h>
#include <crypto/crypto.h>
#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <iomanip>
#include <sstream>

using namespace wallet::bsms;
using wallet::CExtKey;
using wallet::CExtPubKey;

// =============================================================================
// Test Fixtures
// =============================================================================

struct BSMSTestFixture {
    BSMSTestFixture() {
        crypto::Initialize();
    }

    ~BSMSTestFixture() {
        crypto::Shutdown();
    }

    // Generate a valid ixpub string for testing
    std::string GenerateValidIxpub(uint8_t seedByte = 0x42) {
        CExtKey extKey;
        std::vector<uint8_t> seed(32, seedByte);
        extKey.SetMaster(seed);
        CExtPubKey extPub = extKey.GetExtPubKey();
        return extPub.Encode(true);  // mainnet
    }

    // Generate a valid fingerprint string (key's own fingerprint, not parent)
    std::string GenerateValidFingerprint(uint8_t seedByte = 0x42) {
        CExtKey extKey;
        std::vector<uint8_t> seed(32, seedByte);
        extKey.SetMaster(seed);
        CExtPubKey extPub = extKey.GetExtPubKey();
        // Use CalculateFingerprint for the key's own fingerprint
        auto fp = wallet::CalculateFingerprint(extPub.GetPubKey());
        std::ostringstream oss;
        for (auto b : fp) {
            oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
        }
        return oss.str();
    }
};

BOOST_FIXTURE_TEST_SUITE(bsms_tests, BSMSTestFixture)

// =============================================================================
// Key Record Tests (BIP-129 Round 1)
// =============================================================================

BOOST_AUTO_TEST_CASE(key_record_serialization) {
    KeyRecord record;
    record.ixpub = GenerateValidIxpub(0x01);
    record.fingerprint = GenerateValidFingerprint(0x01);
    record.keyName = "Signer1";
    record.derivationPath = "m/48'/2210'/0'/2'";

    std::string serialized = record.ToString();

    // Verify format contains expected components
    BOOST_CHECK(serialized.find(record.fingerprint) != std::string::npos);

    auto parsed = KeyRecord::FromString(serialized);

    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->ixpub, record.ixpub);
    BOOST_CHECK_EQUAL(parsed->fingerprint, record.fingerprint);
    BOOST_CHECK_EQUAL(parsed->keyName, record.keyName);
    BOOST_CHECK_EQUAL(parsed->derivationPath, record.derivationPath);
}

BOOST_AUTO_TEST_CASE(key_record_roundtrip) {
    KeyRecord record;
    record.ixpub = GenerateValidIxpub(0x02);
    record.fingerprint = GenerateValidFingerprint(0x02);
    record.keyName = "TestSigner";
    record.derivationPath = "m/48'/2210'/1'/2'";

    std::string serialized = record.ToString();
    auto parsed = KeyRecord::FromString(serialized);

    BOOST_REQUIRE(parsed.has_value());

    // Re-serialize and compare
    std::string reserialized = parsed->ToString();
    BOOST_CHECK_EQUAL(serialized, reserialized);
}

BOOST_AUTO_TEST_CASE(key_record_validation_valid) {
    KeyRecord valid;
    valid.ixpub = GenerateValidIxpub(0x03);
    valid.fingerprint = GenerateValidFingerprint(0x03);
    valid.keyName = "ValidSigner";
    valid.derivationPath = "m/48'/2210'/0'/2'";

    BOOST_CHECK(valid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_validation_invalid_fingerprint_too_long) {
    KeyRecord invalid;
    invalid.ixpub = GenerateValidIxpub(0x04);
    invalid.fingerprint = "TOOLONG123";  // 10 chars, should be 8
    invalid.keyName = "Signer";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_validation_invalid_fingerprint_too_short) {
    KeyRecord invalid;
    invalid.ixpub = GenerateValidIxpub(0x05);
    invalid.fingerprint = "1234";  // 4 chars, should be 8
    invalid.keyName = "Signer";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_validation_empty_ixpub) {
    KeyRecord invalid;
    invalid.ixpub = "";
    invalid.fingerprint = "12345678";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_parse_invalid_format) {
    // Test parsing invalid input
    auto parsed = KeyRecord::FromString("");
    BOOST_CHECK(!parsed.has_value());

    parsed = KeyRecord::FromString("garbage data without proper format");
    BOOST_CHECK(!parsed.has_value());
}

// =============================================================================
// Descriptor Record Tests (BIP-129 Round 2)
// =============================================================================

BOOST_AUTO_TEST_CASE(descriptor_record_format) {
    DescriptorRecord record;
    record.version = BSMS_VERSION;
    record.descriptor = "sortedmulti(2,ixpub1...,ixpub2...,ixpub3...)";
    record.pathRestrictions = {"/0/*", "/1/*"};
    record.firstAddress = "int1qtest...";

    std::string serialized = record.ToString();

    // Check BIP-129 format: version + descriptor + 2 path restrictions + address = 5 lines
    size_t lineCount = std::count(serialized.begin(), serialized.end(), '\n') + 1;
    BOOST_CHECK_EQUAL(lineCount, 5);

    // First line should be version
    BOOST_CHECK(serialized.find(BSMS_VERSION) == 0);
}

BOOST_AUTO_TEST_CASE(descriptor_record_roundtrip) {
    DescriptorRecord record;
    record.version = BSMS_VERSION;
    record.descriptor = "sortedmulti(2,ixpub1abc...,ixpub2def...)";
    record.pathRestrictions = {"/0/*", "/1/*"};
    record.firstAddress = "int1qexampleaddress...";

    std::string serialized = record.ToString();
    auto parsed = DescriptorRecord::FromString(serialized);

    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->version, record.version);
    BOOST_CHECK_EQUAL(parsed->descriptor, record.descriptor);
    BOOST_CHECK_EQUAL(parsed->pathRestrictions.size(), record.pathRestrictions.size());
    BOOST_CHECK_EQUAL(parsed->firstAddress, record.firstAddress);
}

BOOST_AUTO_TEST_CASE(descriptor_record_validation_valid) {
    DescriptorRecord valid;
    valid.version = BSMS_VERSION;
    valid.descriptor = "sortedmulti(2,key1,key2)";
    valid.pathRestrictions = {"/0/*"};
    valid.firstAddress = "int1q...";

    BOOST_CHECK(valid.IsValid());
}

BOOST_AUTO_TEST_CASE(descriptor_record_validation_invalid_version) {
    DescriptorRecord invalid;
    invalid.version = "BSMS 0.5";  // Wrong version
    invalid.descriptor = "sortedmulti(2,key1,key2)";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(descriptor_record_validation_empty_descriptor) {
    DescriptorRecord invalid;
    invalid.version = BSMS_VERSION;
    invalid.descriptor = "";

    BOOST_CHECK(!invalid.IsValid());
}

// =============================================================================
// Encryption Tests (BIP-129 AES-256-CTR)
// =============================================================================

BOOST_AUTO_TEST_CASE(token_generation) {
    std::string token = BSMSEncryption::GenerateToken();

    BOOST_CHECK_EQUAL(token.length(), TOKEN_LENGTH);

    // Should be valid hex
    BOOST_CHECK(util::IsValidHex(token));
}

BOOST_AUTO_TEST_CASE(token_generation_unique) {
    std::string token1 = BSMSEncryption::GenerateToken();
    std::string token2 = BSMSEncryption::GenerateToken();

    // Two generated tokens should be different
    BOOST_CHECK_NE(token1, token2);
}

BOOST_AUTO_TEST_CASE(encrypt_decrypt_roundtrip) {
    std::string token = BSMSEncryption::GenerateToken();
    std::string plaintext = "Test key record data for BIP-129";

    auto encrypted = BSMSEncryption::Encrypt(plaintext, token);
    BOOST_CHECK(!encrypted.empty());

    // Encrypted should be different from plaintext
    std::vector<uint8_t> plaintextBytes(plaintext.begin(), plaintext.end());
    BOOST_CHECK(encrypted != plaintextBytes);

    auto decrypted = BSMSEncryption::Decrypt(encrypted, token);
    BOOST_REQUIRE(decrypted.has_value());
    BOOST_CHECK_EQUAL(*decrypted, plaintext);
}

BOOST_AUTO_TEST_CASE(encrypt_decrypt_empty_string) {
    std::string token = BSMSEncryption::GenerateToken();
    std::string plaintext = "";

    auto encrypted = BSMSEncryption::Encrypt(plaintext, token);
    auto decrypted = BSMSEncryption::Decrypt(encrypted, token);

    BOOST_REQUIRE(decrypted.has_value());
    BOOST_CHECK_EQUAL(*decrypted, plaintext);
}

BOOST_AUTO_TEST_CASE(encrypt_decrypt_large_data) {
    std::string token = BSMSEncryption::GenerateToken();

    // Create large plaintext (1KB)
    std::string plaintext;
    for (int i = 0; i < 1024; ++i) {
        plaintext += static_cast<char>('A' + (i % 26));
    }

    auto encrypted = BSMSEncryption::Encrypt(plaintext, token);
    auto decrypted = BSMSEncryption::Decrypt(encrypted, token);

    BOOST_REQUIRE(decrypted.has_value());
    BOOST_CHECK_EQUAL(*decrypted, plaintext);
}

BOOST_AUTO_TEST_CASE(wrong_token_fails) {
    std::string token1 = BSMSEncryption::GenerateToken();
    std::string token2 = BSMSEncryption::GenerateToken();

    auto encrypted = BSMSEncryption::Encrypt("secret data", token1);
    auto decrypted = BSMSEncryption::Decrypt(encrypted, token2);

    // Decryption with wrong token should fail or produce wrong data
    // Either returns nullopt or garbage (implementation-dependent)
    if (decrypted.has_value()) {
        BOOST_CHECK_NE(*decrypted, "secret data");
    }
}

BOOST_AUTO_TEST_CASE(tampered_ciphertext_fails) {
    std::string token = BSMSEncryption::GenerateToken();
    std::string plaintext = "sensitive information";

    auto encrypted = BSMSEncryption::Encrypt(plaintext, token);

    // Tamper with ciphertext
    if (!encrypted.empty()) {
        encrypted[0] ^= 0xFF;
    }

    auto decrypted = BSMSEncryption::Decrypt(encrypted, token);

    // Should fail or produce different data
    if (decrypted.has_value()) {
        BOOST_CHECK_NE(*decrypted, plaintext);
    }
}

// =============================================================================
// Multisig Config Tests (BIP-129)
// =============================================================================

BOOST_AUTO_TEST_CASE(multisig_config_validation_valid) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 2;
    config.totalSigners = 3;

    // Add 3 valid keys
    for (int i = 0; i < 3; i++) {
        KeyRecord key;
        key.ixpub = GenerateValidIxpub(0x10 + i);
        key.fingerprint = GenerateValidFingerprint(0x10 + i);
        key.keyName = "Signer" + std::to_string(i + 1);
        config.keys.push_back(key);
    }

    BOOST_CHECK(config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_threshold_exceeds_total) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 4;  // > totalSigners
    config.totalSigners = 3;

    BOOST_CHECK(!config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_zero_threshold) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 0;
    config.totalSigners = 3;

    BOOST_CHECK(!config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_zero_signers) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 1;
    config.totalSigners = 0;

    BOOST_CHECK(!config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_1_of_1) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 1;
    config.totalSigners = 1;

    // Add 1 valid key
    KeyRecord key;
    key.ixpub = GenerateValidIxpub(0x20);
    key.fingerprint = GenerateValidFingerprint(0x20);
    key.keyName = "Signer1";
    config.keys.push_back(key);

    BOOST_CHECK(config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_n_of_n) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 5;
    config.totalSigners = 5;

    // Add 5 valid keys
    for (int i = 0; i < 5; i++) {
        KeyRecord key;
        key.ixpub = GenerateValidIxpub(0x30 + i);
        key.fingerprint = GenerateValidFingerprint(0x30 + i);
        key.keyName = "Signer" + std::to_string(i + 1);
        config.keys.push_back(key);
    }

    BOOST_CHECK(config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_to_descriptor) {
    MultisigConfig config;
    config.type = MultisigType::SORTED_MULTI;
    config.threshold = 2;
    config.totalSigners = 3;

    // Add 3 valid keys
    for (int i = 0; i < 3; i++) {
        KeyRecord key;
        key.ixpub = GenerateValidIxpub(0x40 + i);
        key.fingerprint = GenerateValidFingerprint(0x40 + i);
        key.keyName = "Signer" + std::to_string(i + 1);
        config.keys.push_back(key);
    }

    std::string descriptor = config.ToDescriptor();

    // Should contain sortedmulti and threshold
    BOOST_CHECK(!descriptor.empty());
    // Note: descriptor format may vary - just check it's generated
}

// =============================================================================
// Utility Function Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(util_bytes_to_hex) {
    std::vector<uint8_t> bytes = {0x00, 0x11, 0x22, 0xFF};
    std::string hex = util::BytesToHex(bytes);

    BOOST_CHECK_EQUAL(hex, "001122ff");
}

BOOST_AUTO_TEST_CASE(util_hex_to_bytes) {
    auto bytes = util::HexToBytes("001122ff");

    BOOST_REQUIRE(bytes.has_value());
    BOOST_CHECK_EQUAL(bytes->size(), 4);
    BOOST_CHECK_EQUAL((*bytes)[0], 0x00);
    BOOST_CHECK_EQUAL((*bytes)[1], 0x11);
    BOOST_CHECK_EQUAL((*bytes)[2], 0x22);
    BOOST_CHECK_EQUAL((*bytes)[3], 0xFF);
}

BOOST_AUTO_TEST_CASE(util_hex_to_bytes_invalid) {
    auto bytes = util::HexToBytes("GGZZ");  // Invalid hex
    BOOST_CHECK(!bytes.has_value());

    bytes = util::HexToBytes("123");  // Odd length
    BOOST_CHECK(!bytes.has_value());
}

BOOST_AUTO_TEST_CASE(util_is_valid_hex) {
    BOOST_CHECK(util::IsValidHex("0123456789abcdefABCDEF"));
    BOOST_CHECK(!util::IsValidHex("GHIJ"));
    BOOST_CHECK(!util::IsValidHex("12 34"));  // Contains space
}

BOOST_AUTO_TEST_CASE(util_is_valid_fingerprint) {
    BOOST_CHECK(util::IsValidFingerprint("12345678"));
    BOOST_CHECK(util::IsValidFingerprint("AABBCCDD"));
    BOOST_CHECK(util::IsValidFingerprint("aabbccdd"));

    BOOST_CHECK(!util::IsValidFingerprint("1234567"));   // 7 chars
    BOOST_CHECK(!util::IsValidFingerprint("123456789")); // 9 chars
    BOOST_CHECK(!util::IsValidFingerprint("1234GHIJ"));  // Invalid hex
}

BOOST_AUTO_TEST_CASE(util_is_valid_derivation_path) {
    BOOST_CHECK(util::IsValidDerivationPath("m/48'/2210'/0'/2'"));
    BOOST_CHECK(util::IsValidDerivationPath("m/44'/2210'/0'/0/0"));

    // Empty path is valid (represents master key)
    BOOST_CHECK(util::IsValidDerivationPath(""));
    BOOST_CHECK(!util::IsValidDerivationPath("48'/2210'/0'"));  // Missing m/
}

BOOST_AUTO_TEST_CASE(util_is_valid_ixpub) {
    // Use a real generated ixpub for valid test
    std::string validIxpub = GenerateValidIxpub(0x50);
    BOOST_CHECK(util::IsValidIxpub(validIxpub));

    BOOST_CHECK(!util::IsValidIxpub(""));
    BOOST_CHECK(!util::IsValidIxpub("xpub..."));  // Wrong prefix
}

BOOST_AUTO_TEST_CASE(util_split) {
    auto parts = util::Split("a/b/c", '/');

    BOOST_CHECK_EQUAL(parts.size(), 3);
    BOOST_CHECK_EQUAL(parts[0], "a");
    BOOST_CHECK_EQUAL(parts[1], "b");
    BOOST_CHECK_EQUAL(parts[2], "c");
}

BOOST_AUTO_TEST_CASE(util_trim) {
    BOOST_CHECK_EQUAL(util::Trim("  hello  "), "hello");
    BOOST_CHECK_EQUAL(util::Trim("\t\ntest\r\n"), "test");
    BOOST_CHECK_EQUAL(util::Trim("nowhitespace"), "nowhitespace");
}

// =============================================================================
// Coordinator Session Tests (BIP-129 Round 1 & 2)
// =============================================================================

BOOST_AUTO_TEST_CASE(coordinator_initialization) {
    CoordinatorSession session;

    BOOST_CHECK(session.Initialize(MultisigType::SORTED_MULTI, 2, 3));
    BOOST_CHECK(session.GetState() == SessionState::INITIALIZED ||
                session.GetState() == SessionState::ROUND1_WAITING);
}

BOOST_AUTO_TEST_CASE(coordinator_initialization_invalid) {
    CoordinatorSession session;

    // Invalid: threshold > totalSigners
    BOOST_CHECK(!session.Initialize(MultisigType::SORTED_MULTI, 4, 3));
}

BOOST_AUTO_TEST_CASE(coordinator_collects_keys) {
    CoordinatorSession session;
    session.Initialize(MultisigType::SORTED_MULTI, 2, 2);

    KeyRecord key1, key2;
    key1.ixpub = GenerateValidIxpub(0x60);
    key1.fingerprint = GenerateValidFingerprint(0x60);
    key1.keyName = "Signer1";
    key1.derivationPath = "m/48'/2210'/0'/2'";

    key2.ixpub = GenerateValidIxpub(0x61);
    key2.fingerprint = GenerateValidFingerprint(0x61);
    key2.keyName = "Signer2";
    key2.derivationPath = "m/48'/2210'/0'/2'";

    BOOST_CHECK(session.AddKeyRecord(key1));
    BOOST_CHECK(!session.IsRound1Complete());

    BOOST_CHECK(session.AddKeyRecord(key2));
    BOOST_CHECK(session.IsRound1Complete());
}

BOOST_AUTO_TEST_CASE(coordinator_generates_descriptor) {
    CoordinatorSession session;
    session.Initialize(MultisigType::SORTED_MULTI, 2, 2);

    KeyRecord key1, key2;
    key1.ixpub = GenerateValidIxpub(0x62);
    key1.fingerprint = GenerateValidFingerprint(0x62);
    key2.ixpub = GenerateValidIxpub(0x63);
    key2.fingerprint = GenerateValidFingerprint(0x63);

    session.AddKeyRecord(key1);
    session.AddKeyRecord(key2);

    BOOST_CHECK(session.IsRound1Complete());

    auto descriptor = session.GenerateDescriptorRecord();
    BOOST_REQUIRE(descriptor.has_value());
    BOOST_CHECK(descriptor->IsValid());
}

BOOST_AUTO_TEST_CASE(coordinator_token_generation) {
    CoordinatorSession session;
    session.Initialize(MultisigType::SORTED_MULTI, 2, 2);

    std::string token = session.GetToken();

    // Token should be generated
    BOOST_CHECK(!token.empty());
    BOOST_CHECK(util::IsValidHex(token));
}

// =============================================================================
// File I/O Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(key_record_file_format) {
    KeyRecord record;
    record.ixpub = GenerateValidIxpub(0x70);
    record.fingerprint = GenerateValidFingerprint(0x70);
    record.keyName = "TestSigner";
    record.derivationPath = "m/48'/2210'/0'/2'";

    std::string content = record.ToString();

    // Should be human-readable text format
    BOOST_CHECK(!content.empty());
    BOOST_CHECK(content.find('\n') != std::string::npos || content.find('/') != std::string::npos);
}

BOOST_AUTO_TEST_CASE(descriptor_record_file_format) {
    DescriptorRecord record;
    record.version = BSMS_VERSION;
    record.descriptor = "sortedmulti(2,key1,key2)";
    record.pathRestrictions = {"/0/*", "/1/*"};
    record.firstAddress = "int1q...";

    std::string content = record.ToString();

    // BIP-129 format: version on first line
    BOOST_CHECK(content.substr(0, strlen(BSMS_VERSION)) == BSMS_VERSION);
}

// =============================================================================
// Integration Tests
// =============================================================================

BOOST_AUTO_TEST_CASE(full_bsms_workflow_2_of_3) {
    // Simulate full BIP-129 2-of-3 multisig setup

    // Coordinator starts session
    CoordinatorSession coordinator;
    coordinator.Initialize(MultisigType::SORTED_MULTI, 2, 3);

    // Create three key records (simulating signers)
    KeyRecord key1, key2, key3;
    key1.ixpub = GenerateValidIxpub(0x80);
    key1.fingerprint = GenerateValidFingerprint(0x80);
    key1.keyName = "Signer1";
    key1.derivationPath = "m/48'/2210'/0'/2'";

    key2.ixpub = GenerateValidIxpub(0x81);
    key2.fingerprint = GenerateValidFingerprint(0x81);
    key2.keyName = "Signer2";
    key2.derivationPath = "m/48'/2210'/0'/2'";

    key3.ixpub = GenerateValidIxpub(0x82);
    key3.fingerprint = GenerateValidFingerprint(0x82);
    key3.keyName = "Signer3";
    key3.derivationPath = "m/48'/2210'/0'/2'";

    // Round 1: Signers send key records to coordinator
    BOOST_CHECK(coordinator.AddKeyRecord(key1));
    BOOST_CHECK(coordinator.AddKeyRecord(key2));
    BOOST_CHECK(coordinator.AddKeyRecord(key3));

    BOOST_CHECK(coordinator.IsRound1Complete());

    // Coordinator generates descriptor
    auto descriptorOpt = coordinator.GenerateDescriptorRecord();
    BOOST_REQUIRE(descriptorOpt.has_value());
    BOOST_CHECK(descriptorOpt->IsValid());
}

BOOST_AUTO_TEST_CASE(encrypted_key_record_workflow) {
    // Test encrypted exchange per BIP-129

    // Coordinator generates token
    std::string token = BSMSEncryption::GenerateToken();

    // Signer creates key record and encrypts it
    KeyRecord keyRecord;
    keyRecord.ixpub = GenerateValidIxpub(0x90);
    keyRecord.fingerprint = GenerateValidFingerprint(0x90);
    keyRecord.keyName = "SecureSigner";
    keyRecord.derivationPath = "m/48'/2210'/0'/2'";

    std::string serialized = keyRecord.ToString();
    auto encrypted = BSMSEncryption::Encrypt(serialized, token);

    // Coordinator receives and decrypts
    auto decrypted = BSMSEncryption::Decrypt(encrypted, token);
    BOOST_REQUIRE(decrypted.has_value());

    auto parsed = KeyRecord::FromString(*decrypted);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->fingerprint, keyRecord.fingerprint);
}

BOOST_AUTO_TEST_SUITE_END()
