// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <boost/test/unit_test.hpp>
#include <wallet/hdchain.h>
#include <crypto/crypto.h>

using namespace wallet;

// Test fixture that initializes crypto subsystem
struct HDChainTestSetup {
    HDChainTestSetup() {
        crypto::Initialize();
    }
    ~HDChainTestSetup() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(hdchain_tests, HDChainTestSetup)

// ============================================================================
// HDPath Tests (BIP-32 path parsing and manipulation)
// ============================================================================

BOOST_AUTO_TEST_SUITE(hdpath_tests)

BOOST_AUTO_TEST_CASE(hdpath_parse_simple) {
    // Test parsing a standard BIP-44 path
    auto path = HDPath::Parse("m/44'/2210'/0'/0/0");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK_EQUAL(path->Depth(), 5);
}

BOOST_AUTO_TEST_CASE(hdpath_parse_master_only) {
    // Empty path represents master key
    auto path = HDPath::Parse("m");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK_EQUAL(path->Depth(), 0);
    BOOST_CHECK(path->IsEmpty());
}

BOOST_AUTO_TEST_CASE(hdpath_parse_hardened) {
    // Test parsing hardened components (using ' notation)
    auto path = HDPath::Parse("m/48'/2210'/0'/2'");
    BOOST_REQUIRE(path.has_value());

    const auto& components = path->Components();
    BOOST_CHECK_EQUAL(components.size(), 4);
    BOOST_CHECK(components[0].hardened);  // 48'
    BOOST_CHECK(components[1].hardened);  // 2210'
    BOOST_CHECK(components[2].hardened);  // 0'
    BOOST_CHECK(components[3].hardened);  // 2'
}

BOOST_AUTO_TEST_CASE(hdpath_parse_hardened_h_notation) {
    // Test parsing hardened components using 'h' notation
    auto path = HDPath::Parse("m/44h/2210h/0h");
    BOOST_REQUIRE(path.has_value());

    const auto& components = path->Components();
    BOOST_CHECK_EQUAL(components.size(), 3);
    BOOST_CHECK(components[0].hardened);
    BOOST_CHECK(components[1].hardened);
    BOOST_CHECK(components[2].hardened);
}

BOOST_AUTO_TEST_CASE(hdpath_parse_mixed) {
    // Test path with both hardened and non-hardened components
    auto path = HDPath::Parse("m/44'/2210'/0'/0/5");
    BOOST_REQUIRE(path.has_value());

    const auto& components = path->Components();
    BOOST_CHECK_EQUAL(components.size(), 5);
    BOOST_CHECK(components[0].hardened);   // 44'
    BOOST_CHECK(components[1].hardened);   // 2210'
    BOOST_CHECK(components[2].hardened);   // 0'
    BOOST_CHECK(!components[3].hardened);  // 0
    BOOST_CHECK(!components[4].hardened);  // 5
}

BOOST_AUTO_TEST_CASE(hdpath_bip44) {
    // Test BIP-44 path construction for INTcoin (coin type 2210)
    auto path = HDPath::BIP44(0, 0, 0);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/0'/0/0");
    BOOST_CHECK_EQUAL(path.Depth(), 5);
}

BOOST_AUTO_TEST_CASE(hdpath_bip44_different_indices) {
    // Test BIP-44 with different account, change, and index values
    auto path = HDPath::BIP44(1, 1, 5);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/1'/1/5");
}

BOOST_AUTO_TEST_CASE(hdpath_bip44_large_index) {
    // Test with larger index values
    auto path = HDPath::BIP44(100, 0, 999);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/100'/0/999");
}

BOOST_AUTO_TEST_CASE(hdpath_roundtrip) {
    // Test that parsing and re-serializing produces the same string
    auto original = HDPath::Parse("m/44'/2210'/0'/1/100");
    BOOST_REQUIRE(original.has_value());

    auto parsed = HDPath::Parse(original->ToString());
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->ToString(), original->ToString());
}

BOOST_AUTO_TEST_CASE(hdpath_invalid_no_master) {
    // Path must start with 'm'
    auto invalid = HDPath::Parse("44/2210/0/0/0");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(hdpath_invalid_non_numeric) {
    // Path components must be numeric
    auto invalid = HDPath::Parse("m/abc/0");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(hdpath_empty_string) {
    // Empty string is valid (represents master)
    auto path = HDPath::Parse("");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK(path->IsEmpty());
}

BOOST_AUTO_TEST_CASE(hdpath_component_index) {
    // Test HDPathComponent::ToIndex() with hardened flag
    HDPathComponent comp(44, true);
    uint32_t index = comp.ToIndex();
    BOOST_CHECK(IsHardened(index));
    BOOST_CHECK_EQUAL(index & ~HARDENED_FLAG, 44);
}

BOOST_AUTO_TEST_CASE(hdpath_hardened_helper) {
    // Test Hardened() helper function
    uint32_t hardened44 = Hardened(44);
    BOOST_CHECK(IsHardened(hardened44));
    BOOST_CHECK_EQUAL(hardened44 & ~HARDENED_FLAG, 44);

    uint32_t nonHardened44 = 44;
    BOOST_CHECK(!IsHardened(nonHardened44));
}

BOOST_AUTO_TEST_SUITE_END() // hdpath_tests

// ============================================================================
// CExtKey Tests (BIP-32 extended private keys)
// ============================================================================

BOOST_AUTO_TEST_SUITE(extkey_tests)

BOOST_AUTO_TEST_CASE(extkey_from_seed) {
    // Test creating master key from seed
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    CExtKey master;
    BOOST_CHECK(master.SetMaster(seed));
    BOOST_CHECK(master.IsValid());
    BOOST_CHECK_EQUAL(master.GetDepth(), 0);
    BOOST_CHECK_EQUAL(master.nDepth, 0);
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_min_length) {
    // Test minimum seed length (16 bytes = 128 bits)
    std::vector<uint8_t> seed(16);
    std::fill(seed.begin(), seed.end(), 0x42);

    CExtKey master;
    BOOST_CHECK(master.SetMaster(seed));
    BOOST_CHECK(master.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_max_length) {
    // Test maximum seed length (64 bytes = 512 bits)
    std::vector<uint8_t> seed(64);
    std::fill(seed.begin(), seed.end(), 0x42);

    CExtKey master;
    BOOST_CHECK(master.SetMaster(seed));
    BOOST_CHECK(master.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_too_short) {
    // Test seed too short (< 16 bytes)
    std::vector<uint8_t> seed(15);

    CExtKey master;
    BOOST_CHECK(!master.SetMaster(seed));
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_too_long) {
    // Test seed too long (> 64 bytes)
    std::vector<uint8_t> seed(65);

    CExtKey master;
    BOOST_CHECK(!master.SetMaster(seed));
}

BOOST_AUTO_TEST_CASE(extkey_derive_hardened_child) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    // Derive hardened child at index 44'
    CExtKey child;
    BOOST_CHECK(master.Derive(child, HARDENED_FLAG | 44));
    BOOST_CHECK(child.IsValid());
    BOOST_CHECK_EQUAL(child.GetDepth(), 1);
    BOOST_CHECK_EQUAL(child.nDepth, 1);
}

BOOST_AUTO_TEST_CASE(extkey_derive_non_hardened_child) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    // Derive non-hardened child
    CExtKey child;
    BOOST_CHECK(master.Derive(child, 0));
    BOOST_CHECK(child.IsValid());
    BOOST_CHECK_EQUAL(child.nDepth, 1);
}

BOOST_AUTO_TEST_CASE(extkey_derive_chain) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0xAA);

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    // Derive m/44'/2210'/0' step by step
    CExtKey child44, child2210, child0;
    BOOST_CHECK(master.Derive(child44, Hardened(44)));
    BOOST_CHECK(child44.Derive(child2210, Hardened(2210)));
    BOOST_CHECK(child2210.Derive(child0, Hardened(0)));

    BOOST_CHECK_EQUAL(child0.nDepth, 3);
    BOOST_CHECK(child0.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_deterministic) {
    // Same seed should produce same master key
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    CExtKey master1, master2;
    BOOST_REQUIRE(master1.SetMaster(seed));
    BOOST_REQUIRE(master2.SetMaster(seed));

    // Chain codes should be identical
    BOOST_CHECK(master1.chaincode == master2.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_encode_decode) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    // Encode to ixprv format
    std::string encoded = master.Encode(true);  // mainnet
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 6) == "ixprv1");  // Bech32 prefix + separator

    // Decode
    auto decoded = CExtKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_encode_testnet) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x77);

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    // Encode as testnet
    std::string encoded = master.Encode(false);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 11) == "ixprv_test1");
}

BOOST_AUTO_TEST_CASE(extkey_serialization_roundtrip) {
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x55);

    CExtKey original;
    BOOST_REQUIRE(original.SetMaster(seed));

    // Serialize
    auto serialized = original.Serialize(true);
    BOOST_CHECK_EQUAL(serialized.size(), CExtKey::SERIALIZED_SIZE);

    // Deserialize
    CExtKey restored;
    bool isMainnet;
    BOOST_CHECK(restored.Unserialize(serialized, isMainnet));
    BOOST_CHECK(isMainnet);
    BOOST_CHECK(restored.IsValid());
    BOOST_CHECK(restored.chaincode == original.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_neuter) {
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x77);

    CExtKey extKey;
    BOOST_REQUIRE(extKey.SetMaster(seed));

    // Neuter to get extended public key
    CExtPubKey extPub = extKey.Neuter();
    BOOST_CHECK(extPub.IsValid());
    BOOST_CHECK_EQUAL(extPub.nDepth, extKey.nDepth);
    BOOST_CHECK_EQUAL(extPub.nFingerprint, extKey.nFingerprint);
    BOOST_CHECK_EQUAL(extPub.nChild, extKey.nChild);
    BOOST_CHECK(extPub.chaincode == extKey.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_invalid_decode) {
    // Invalid HRP
    auto result1 = CExtKey::Decode("xprv1qabcd");
    BOOST_CHECK(!result1.has_value());

    // Empty string
    auto result2 = CExtKey::Decode("");
    BOOST_CHECK(!result2.has_value());

    // Invalid Bech32 characters (O, I, L not in charset)
    auto result3 = CExtKey::Decode("ixprv1qOIL");
    BOOST_CHECK(!result3.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // extkey_tests

// ============================================================================
// CExtPubKey Tests (BIP-32 extended public keys)
// ============================================================================

BOOST_AUTO_TEST_SUITE(extpubkey_tests)

BOOST_AUTO_TEST_CASE(extpubkey_from_extkey) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    CExtPubKey pubKey = master.GetExtPubKey();
    BOOST_CHECK(pubKey.IsValid());
    BOOST_CHECK_EQUAL(pubKey.GetDepth(), 0);
}

BOOST_AUTO_TEST_CASE(extpubkey_encode_decode) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    CExtPubKey pubKey = master.GetExtPubKey();

    // Encode to ixpub format
    std::string encoded = pubKey.Encode(true);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 6) == "ixpub1");

    // Decode
    auto decoded = CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
}

BOOST_AUTO_TEST_CASE(extpubkey_testnet_encoding) {
    CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    CPubKey pubkey = key.GetPubKey();

    CExtPubKey extPub;
    extPub.nDepth = 1;
    extPub.nFingerprint = 0xDEADBEEF;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xFF);

    // Encode as testnet
    std::string encoded = extPub.Encode(false);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 11) == "ixpub_test1");

    // Decode
    auto decoded = CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK_EQUAL(decoded->nDepth, 1);
}

BOOST_AUTO_TEST_CASE(extpubkey_serialization_roundtrip) {
    CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    CPubKey pubkey = key.GetPubKey();

    CExtPubKey original;
    original.nDepth = 3;
    original.nFingerprint = 0x12345678;
    original.nChild = 0x80000001;  // Hardened child 1
    original.pubkey = pubkey;
    std::fill(original.chaincode.begin(), original.chaincode.end(), 0xAB);

    // Serialize
    auto serialized = original.Serialize(true);
    BOOST_CHECK_EQUAL(serialized.size(), CExtPubKey::SERIALIZED_SIZE);

    // Deserialize
    CExtPubKey restored;
    bool isMainnet;
    BOOST_CHECK(restored.Unserialize(serialized, isMainnet));
    BOOST_CHECK(isMainnet);

    BOOST_CHECK_EQUAL(restored.nDepth, original.nDepth);
    BOOST_CHECK_EQUAL(restored.nFingerprint, original.nFingerprint);
    BOOST_CHECK_EQUAL(restored.nChild, original.nChild);
    BOOST_CHECK(restored.chaincode == original.chaincode);
    BOOST_CHECK(restored.pubkey == original.pubkey);
}

BOOST_AUTO_TEST_CASE(extpubkey_derive_fails_for_hardened) {
    // Extended public key cannot derive hardened children
    // (Dilithium5 limitation - private key required)
    CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    CPubKey pubkey = key.GetPubKey();

    CExtPubKey extPub;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0x00);

    CExtPubKey child;
    BOOST_CHECK(!extPub.Derive(child, Hardened(0)));
}

BOOST_AUTO_TEST_CASE(extpubkey_invalid_decode) {
    // Invalid HRP (xpub instead of ixpub)
    auto result1 = CExtPubKey::Decode("xpub1qabcd");
    BOOST_CHECK(!result1.has_value());

    // Empty string
    auto result2 = CExtPubKey::Decode("");
    BOOST_CHECK(!result2.has_value());
}

BOOST_AUTO_TEST_CASE(extpubkey_equality) {
    // Test equality using serialization round-trip (uses internal fields)
    CExtKey extKey1;
    std::vector<uint8_t> seed(32, 0x42);
    extKey1.SetMaster(seed);

    CExtPubKey pub1 = extKey1.GetExtPubKey();

    // Copy should be equal
    CExtPubKey pub2 = pub1;
    BOOST_CHECK(pub1 == pub2);
    BOOST_CHECK(!(pub1 != pub2));

    // Different key should be unequal
    CExtKey extKey2;
    std::vector<uint8_t> seed2(32, 0x43);
    extKey2.SetMaster(seed2);
    CExtPubKey pub3 = extKey2.GetExtPubKey();

    BOOST_CHECK(pub1 != pub3);
}

BOOST_AUTO_TEST_SUITE_END() // extpubkey_tests

// ============================================================================
// HDMasterKey Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(hdmasterkey_tests)

BOOST_AUTO_TEST_CASE(hdmaster_generate) {
    HDMasterKey master;
    BOOST_CHECK(!master.IsValid());

    BOOST_CHECK(master.Generate());
    BOOST_CHECK(master.IsValid());

    auto seed = master.GetSeed();
    BOOST_CHECK_EQUAL(seed.size(), MASTER_SEED_SIZE);
}

BOOST_AUTO_TEST_CASE(hdmaster_from_seed) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));
    BOOST_CHECK(master.IsValid());
}

BOOST_AUTO_TEST_CASE(hdmaster_derive_key) {
    HDMasterKey master;
    BOOST_CHECK(master.Generate());

    auto path = HDPath::BIP44(0, 0, 0);
    CKey key;

    BOOST_CHECK(master.DeriveKey(path, key));
    BOOST_CHECK(key.IsValid());

    CPubKey pubkey = key.GetPubKey();
    BOOST_CHECK(pubkey.IsValid());
}

BOOST_AUTO_TEST_CASE(hdmaster_derive_different_paths) {
    HDMasterKey master;
    BOOST_CHECK(master.Generate());

    // Derive keys at different paths
    CKey key1, key2;
    auto path1 = HDPath::BIP44(0, 0, 0);
    auto path2 = HDPath::BIP44(0, 0, 1);

    BOOST_CHECK(master.DeriveKey(path1, key1));
    BOOST_CHECK(master.DeriveKey(path2, key2));

    // Keys at different paths should be different
    BOOST_CHECK(key1.GetPubKey() != key2.GetPubKey());
}

BOOST_AUTO_TEST_CASE(hdmaster_deterministic_derivation) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x55);

    HDMasterKey master1, master2;
    BOOST_CHECK(master1.SetSeed(seed));
    BOOST_CHECK(master2.SetSeed(seed));

    auto path = HDPath::BIP44(0, 0, 0);
    CKey key1, key2;

    BOOST_CHECK(master1.DeriveKey(path, key1));
    BOOST_CHECK(master2.DeriveKey(path, key2));

    // Same seed + path should produce same keys
    BOOST_CHECK(key1.GetPubKey() == key2.GetPubKey());
}

BOOST_AUTO_TEST_CASE(hdmaster_chain_code) {
    HDMasterKey master;
    BOOST_CHECK(master.Generate());

    const uint256& chainCode = master.GetChainCode();
    BOOST_CHECK(!chainCode.IsNull());
}

BOOST_AUTO_TEST_SUITE_END() // hdmasterkey_tests

// ============================================================================
// Fingerprint Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fingerprint_tests)

BOOST_AUTO_TEST_CASE(key_fingerprint_calculation) {
    CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    CPubKey pubkey = key.GetPubKey();

    uint32_t fingerprint = GetKeyFingerprint(pubkey);

    // Fingerprint should not be zero for a valid key
    // (technically could be zero by chance, but extremely unlikely)
    BOOST_CHECK(fingerprint != 0 || pubkey.GetID().IsNull());
}

BOOST_AUTO_TEST_CASE(key_fingerprint_deterministic) {
    CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    CPubKey pubkey = key.GetPubKey();

    // Same pubkey should produce same fingerprint
    uint32_t fp1 = GetKeyFingerprint(pubkey);
    uint32_t fp2 = GetKeyFingerprint(pubkey);
    BOOST_CHECK_EQUAL(fp1, fp2);
}

BOOST_AUTO_TEST_CASE(key_fingerprint_different_keys) {
    CKey key1, key2;
    BOOST_REQUIRE(key1.MakeNewKey());
    BOOST_REQUIRE(key2.MakeNewKey());

    uint32_t fp1 = GetKeyFingerprint(key1.GetPubKey());
    uint32_t fp2 = GetKeyFingerprint(key2.GetPubKey());

    // Different keys should (almost always) have different fingerprints
    // There's a small collision chance, but for test purposes this is fine
    BOOST_CHECK(fp1 != fp2);
}

BOOST_AUTO_TEST_CASE(key_fingerprint_invalid_pubkey) {
    CPubKey invalidPubkey;
    BOOST_CHECK(!invalidPubkey.IsValid());

    uint32_t fingerprint = GetKeyFingerprint(invalidPubkey);
    BOOST_CHECK_EQUAL(fingerprint, 0);
}

BOOST_AUTO_TEST_SUITE_END() // fingerprint_tests

// ============================================================================
// Convenience Function Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(convenience_tests)

BOOST_AUTO_TEST_CASE(encode_extpubkey_function) {
    CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    CPubKey pubkey = key.GetPubKey();

    CExtPubKey extPub;
    extPub.nDepth = 0;
    extPub.nFingerprint = 0;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xCC);

    std::string encoded = EncodeExtPubKey(extPub, true);
    BOOST_CHECK(!encoded.empty());

    auto decoded = DecodeExtPubKey(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->pubkey == extPub.pubkey);
}

BOOST_AUTO_TEST_CASE(encode_extkey_function) {
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xDD);

    CExtKey extKey;
    BOOST_REQUIRE(extKey.SetMaster(seed));

    std::string encoded = EncodeExtKey(extKey, true);
    BOOST_CHECK(!encoded.empty());

    auto decoded = DecodeExtKey(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
    BOOST_CHECK(decoded->chaincode == extKey.chaincode);
}

BOOST_AUTO_TEST_SUITE_END() // convenience_tests

BOOST_AUTO_TEST_SUITE_END() // hdchain_tests
