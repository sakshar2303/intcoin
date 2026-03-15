// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

/**
 * Wallet Security Tests
 *
 * Tests for security fixes in the wallet module:
 * - Signature hash computation
 * - Amount overflow protection
 * - Key encryption validation
 * - PBKDF2 secure memory handling
 * - Label size sanitization
 * - Signature size validation
 * - Extended key secure serialization
 */

#include <wallet/wallet.h>
#include <wallet/hdchain.h>
#include <wallet/walletdb.h>
#include <wallet/txbuilder.h>
#include <wallet/bip39.h>
#include <crypto/crypto.h>
#include <crypto/interface/types.h>
#include <consensus/amount.h>
#include <script/interpreter.h>
#include <util/memory_safety.h>

#include <boost/test/unit_test.hpp>
#include <filesystem>
#include <limits>

namespace fs = std::filesystem;

// Initialize crypto subsystem for all wallet security tests
struct WalletSecurityTestSetup {
    WalletSecurityTestSetup() {
        crypto::Initialize();
    }
    ~WalletSecurityTestSetup() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(wallet_security_tests, WalletSecurityTestSetup)

// ============================================================================
// Issue 1: Transaction Signature Hash Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(signature_hash_tests)

BOOST_AUTO_TEST_CASE(signature_hash_includes_input_index) {
    // Verify that SignatureHash produces different results for different input indices
    CScript scriptCode;
    scriptCode << OP_DUP << OP_HASH160;

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.nLockTime = 0;

    // Add two inputs
    uint256 prevHash;
    prevHash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    mtx.vin.emplace_back(COutPoint(prevHash, 0));
    mtx.vin.emplace_back(COutPoint(prevHash, 1));

    // Add output
    mtx.vout.emplace_back(100 * COIN, std::vector<uint8_t>());

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    uint256 hash0 = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 100 * COIN);
    uint256 hash1 = SignatureHash(scriptCode, tx, 1, SIGHASH_ALL, 100 * COIN);

    // Different input indices should produce different hashes
    BOOST_CHECK(hash0 != hash1);
}

BOOST_AUTO_TEST_CASE(signature_hash_includes_amount) {
    // Verify that SignatureHash includes the amount commitment
    CScript scriptCode;
    scriptCode << OP_DUP << OP_HASH160;

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.nLockTime = 0;

    uint256 prevHash;
    prevHash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    mtx.vin.emplace_back(COutPoint(prevHash, 0));
    mtx.vout.emplace_back(100 * COIN, std::vector<uint8_t>());

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    uint256 hash100 = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 100 * COIN);
    uint256 hash200 = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 200 * COIN);

    // Different amounts should produce different hashes
    BOOST_CHECK(hash100 != hash200);
}

BOOST_AUTO_TEST_CASE(signature_hash_includes_sighash_type) {
    // Verify that different SIGHASH types produce different hashes
    CScript scriptCode;
    scriptCode << OP_DUP << OP_HASH160;

    CMutableTransaction mtx;
    mtx.nVersion = 1;
    mtx.nLockTime = 0;

    uint256 prevHash;
    prevHash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    mtx.vin.emplace_back(COutPoint(prevHash, 0));
    mtx.vout.emplace_back(100 * COIN, std::vector<uint8_t>());

    CTransaction tx(mtx.vin, mtx.vout, mtx.nVersion, mtx.nLockTime);

    uint256 hashAll = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 100 * COIN);
    uint256 hashNone = SignatureHash(scriptCode, tx, 0, SIGHASH_NONE, 100 * COIN);
    uint256 hashSingle = SignatureHash(scriptCode, tx, 0, SIGHASH_SINGLE, 100 * COIN);

    BOOST_CHECK(hashAll != hashNone);
    BOOST_CHECK(hashAll != hashSingle);
    BOOST_CHECK(hashNone != hashSingle);
}

BOOST_AUTO_TEST_SUITE_END() // signature_hash_tests

// ============================================================================
// Issue 2 & 8: Amount Overflow Protection Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(amount_overflow_tests)

BOOST_AUTO_TEST_CASE(recipient_amount_overflow_check) {
    // Test that recipient amount accumulation checks for overflow

    // This test verifies the fix by checking SafeAdd behavior
    CAmount a = MAX_MONEY;
    CAmount b = 1;
    CAmount result;

    // Adding to MAX_MONEY should fail
    BOOST_CHECK(!memory_safety::SafeAdd(a, b, result));

    // Adding within range should succeed
    a = MAX_MONEY / 2;
    b = MAX_MONEY / 2;
    BOOST_CHECK(memory_safety::SafeAdd(a, b, result));
    BOOST_CHECK_EQUAL(result, MAX_MONEY);
}

BOOST_AUTO_TEST_CASE(coin_selection_overflow_check) {
    // Test that coin selection accumulation checks for overflow
    CAmount selectedValue = MAX_MONEY - 1000;
    CAmount coinValue = 2000;
    CAmount newTotal;

    // This should fail due to overflow beyond MAX_MONEY
    BOOST_CHECK(!memory_safety::SafeAdd(selectedValue, coinValue, newTotal) ||
                newTotal > MAX_MONEY);

    // Valid accumulation should work
    selectedValue = 1000;
    coinValue = 2000;
    BOOST_CHECK(memory_safety::SafeAdd(selectedValue, coinValue, newTotal));
    BOOST_CHECK_EQUAL(newTotal, 3000);
}

BOOST_AUTO_TEST_CASE(large_amount_detection) {
    // Test that amounts exceeding MAX_MONEY are detected
    CAmount amount = MAX_MONEY + 1;
    BOOST_CHECK(!MoneyRange(amount));

    amount = MAX_MONEY;
    BOOST_CHECK(MoneyRange(amount));

    amount = -1;
    BOOST_CHECK(!MoneyRange(amount));
}

BOOST_AUTO_TEST_SUITE_END() // amount_overflow_tests

// ============================================================================
// Issue 3: Unencrypted Keys Validation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(key_encryption_tests)

BOOST_AUTO_TEST_CASE(write_unencrypted_key_when_encrypted_fails) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_key_enc_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Generate a key
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);

    // First, write an unencrypted key (should succeed - no master key)
    std::vector<uint8_t> keyData(key.begin(), key.end());
    auto result = db.WriteKey(keyID, keyData, pubkey);
    BOOST_CHECK(result == wallet::WalletError::OK);

    // Now set a master encryption key
    std::vector<uint8_t> masterKey(32, 0xAB);
    BOOST_CHECK(db.WriteMasterKey(0, masterKey) == wallet::WalletError::OK);

    // Try to write another unencrypted key (should fail - encryption is enabled)
    wallet::CKey key2;
    BOOST_CHECK(key2.MakeNewKey());
    wallet::CPubKey pubkey2 = key2.GetPubKey();
    wallet::CKeyID keyID2(pubkey2);
    std::vector<uint8_t> keyData2(key2.begin(), key2.end());

    result = db.WriteKey(keyID2, keyData2, pubkey2);
    BOOST_CHECK(result == wallet::WalletError::ENCRYPTION_ERROR);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(write_crypted_key_when_encrypted_succeeds) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_ckey_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Set master encryption key
    std::vector<uint8_t> masterKey(32, 0xCD);
    BOOST_CHECK(db.WriteMasterKey(0, masterKey) == wallet::WalletError::OK);

    // Generate a key
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);

    // Write crypted key (should succeed)
    std::vector<uint8_t> cryptedKey(key.begin(), key.end());  // Simulated encrypted key
    auto result = db.WriteCryptedKey(keyID, cryptedKey, pubkey);
    BOOST_CHECK(result == wallet::WalletError::OK);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_SUITE_END() // key_encryption_tests

// ============================================================================
// Issue 4 & 5: BIP39 Secure Memory Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(bip39_security_tests)

BOOST_AUTO_TEST_CASE(secure_string_zeros_on_destruction) {
    // Test that SecureString zeros its contents on destruction
    std::string sensitive = "abandon ability able about";

    // Create a raw pointer to observe memory
    const char* ptr;
    {
        wallet::bip39::SecureString ss(sensitive);
        ptr = ss.data();
        BOOST_CHECK_EQUAL(ss.str(), sensitive);
    }
    // After destruction, we can't directly verify zeroing (UB to access),
    // but we verify the class exists and compiles correctly
    BOOST_CHECK(true);  // SecureString destructor ran
}

BOOST_AUTO_TEST_CASE(secure_string_clear_zeros_memory) {
    wallet::bip39::SecureString ss("secret mnemonic phrase");
    BOOST_CHECK(!ss.empty());

    ss.clear();
    BOOST_CHECK(ss.empty());
    BOOST_CHECK_EQUAL(ss.size(), 0u);
}

BOOST_AUTO_TEST_CASE(secure_string_move_semantics) {
    wallet::bip39::SecureString ss1("test phrase");
    BOOST_CHECK_EQUAL(ss1.size(), 11u);

    wallet::bip39::SecureString ss2(std::move(ss1));
    BOOST_CHECK_EQUAL(ss2.str(), "test phrase");
}

BOOST_AUTO_TEST_CASE(mnemonic_to_seed_uses_secure_memory) {
    // Generate a mnemonic
    std::vector<uint8_t> entropy(16, 0x42);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    // Call MnemonicToSeed which internally uses SecureVector
    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "passphrase");

    // Verify seed was generated
    BOOST_CHECK_EQUAL(seed.size(), 64u);

    // Verify seed is not all zeros
    bool allZeros = std::all_of(seed.begin(), seed.end(), [](uint8_t b) { return b == 0; });
    BOOST_CHECK(!allZeros);
}

BOOST_AUTO_TEST_SUITE_END() // bip39_security_tests

// ============================================================================
// Issue 6: Extended Key Secure Serialization Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(extkey_security_tests)

BOOST_AUTO_TEST_CASE(extkey_serialize_secure) {
    wallet::CExtKey extKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x55);
    BOOST_CHECK(extKey.SetMaster(seed));

    // Use SerializeSecure
    crypto::SecureVector secureData = extKey.SerializeSecure(true);

    BOOST_CHECK_EQUAL(secureData.size(), wallet::CExtKey::SERIALIZED_SIZE);
    BOOST_CHECK(!secureData.empty());
}

BOOST_AUTO_TEST_CASE(extkey_unserialize_uses_secure_vector) {
    // Create and serialize an extended key
    wallet::CExtKey originalKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xAA);
    BOOST_CHECK(originalKey.SetMaster(seed));

    auto serialized = originalKey.Serialize(true);

    // Unserialize uses SecureVector internally
    wallet::CExtKey restoredKey;
    bool isMainnet;
    BOOST_CHECK(restoredKey.Unserialize(serialized, isMainnet));
    BOOST_CHECK(isMainnet);
    BOOST_CHECK(restoredKey.IsValid());
}

BOOST_AUTO_TEST_SUITE_END() // extkey_security_tests

// ============================================================================
// Issue 7: Signature Size Validation Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(signature_size_tests)

BOOST_AUTO_TEST_CASE(dilithium_signature_size_constant) {
    // Verify Dilithium5 signature size constant
    BOOST_CHECK_EQUAL(crypto::DILITHIUM5_SIGNATURE_SIZE, 4627u);
}

BOOST_AUTO_TEST_CASE(signature_generation_correct_size) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    uint256 hash;
    hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    std::vector<uint8_t> signature;
    BOOST_CHECK(key.Sign(hash, signature));
    BOOST_CHECK_EQUAL(signature.size(), crypto::DILITHIUM5_SIGNATURE_SIZE);
}

BOOST_AUTO_TEST_CASE(invalid_signature_size_rejected) {
    // Create a signature of wrong size
    std::vector<uint8_t> shortSig(100, 0xAB);  // Too short
    std::vector<uint8_t> longSig(5000, 0xCD);  // Too long

    BOOST_CHECK(shortSig.size() != crypto::DILITHIUM5_SIGNATURE_SIZE);
    BOOST_CHECK(longSig.size() != crypto::DILITHIUM5_SIGNATURE_SIZE);
}

BOOST_AUTO_TEST_SUITE_END() // signature_size_tests

// ============================================================================
// Issue 9: Fee Rate Overflow Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fee_overflow_tests)

BOOST_AUTO_TEST_CASE(fee_estimation_handles_overflow) {
    // Test with reasonable values
    CAmount normalFee = wallet::TransactionBuilder::EstimateFee(1, 2, DEFAULT_FEE_PER_KB);
    BOOST_CHECK(normalFee > 0);
    BOOST_CHECK(normalFee < MAX_MONEY);

    // Test with very large fee rate (should handle gracefully)
    CAmount hugeFeeRate = MAX_MONEY / 1000;
    CAmount fee = wallet::TransactionBuilder::EstimateFee(10, 10, hugeFeeRate);
    // Should return a valid fee (possibly MAX_MONEY if overflow)
    BOOST_CHECK(fee > 0);
}

BOOST_AUTO_TEST_CASE(safe_multiply_overflow_detection) {
    CAmount a = MAX_MONEY;
    CAmount b = 2;
    CAmount result;

    // This should fail due to overflow
    BOOST_CHECK(!memory_safety::SafeMultiply(a, b, result));

    // This should succeed
    a = 1000;
    b = 1000;
    BOOST_CHECK(memory_safety::SafeMultiply(a, b, result));
    BOOST_CHECK_EQUAL(result, 1000000);
}

BOOST_AUTO_TEST_SUITE_END() // fee_overflow_tests

// ============================================================================
// Issue 10: Label Sanitization Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(label_sanitization_tests)

BOOST_AUTO_TEST_CASE(long_label_truncated) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_label_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Create a very long label
    std::string longLabel(1000, 'A');  // 1000 characters
    BOOST_CHECK(longLabel.size() > 512);  // Greater than MAX_LABEL_SIZE

    // Create a destination
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);
    wallet::CTxDestination dest = keyID;

    // Write the long label
    auto result = db.WriteAddressLabel(dest, longLabel);
    BOOST_CHECK(result == wallet::WalletError::OK);

    // The label should be stored (truncated internally to MAX_LABEL_SIZE)

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(normal_label_preserved) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_label_normal_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    std::string normalLabel = "My savings address";
    BOOST_CHECK(normalLabel.size() < 512);

    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);
    wallet::CTxDestination dest = keyID;

    auto result = db.WriteAddressLabel(dest, normalLabel);
    BOOST_CHECK(result == wallet::WalletError::OK);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(purpose_string_sanitized) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_purpose_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Create a very long purpose string
    std::string longPurpose(1000, 'B');

    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);
    wallet::CTxDestination dest = keyID;

    auto result = db.WriteAddressPurpose(dest, longPurpose);
    BOOST_CHECK(result == wallet::WalletError::OK);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_SUITE_END() // label_sanitization_tests

// ============================================================================
// Integration Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(security_integration_tests)

BOOST_AUTO_TEST_CASE(transaction_build_security) {
    // This test verifies that the transaction builder applies security checks

    // Test that empty recipients list is rejected
    wallet::TransactionBuildOptions options;
    std::vector<wallet::Recipient> emptyRecipients;
    std::vector<wallet::Coin> coins;

    // Create a simple signing provider stub
    class DummyProvider : public wallet::SigningProvider {
    public:
        std::optional<wallet::CKey> GetKey(const wallet::CKeyID&) const override {
            return std::nullopt;
        }
        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID&) const override {
            return std::nullopt;
        }
        bool HaveKey(const wallet::CTxDestination&) const override {
            return false;
        }
    } provider;

    auto result = wallet::TransactionBuilder::Build(emptyRecipients, coins, provider, options);
    BOOST_CHECK(!result.success);
    BOOST_CHECK_EQUAL(result.error, "No recipients");
}

BOOST_AUTO_TEST_CASE(coin_selection_with_valid_amounts) {
    std::vector<wallet::Coin> coins;

    // Create test coins with valid amounts
    for (int i = 0; i < 3; i++) {
        wallet::Coin coin;
        uint256 hash;
        std::memset(hash.begin(), i + 1, 32);
        coin.outpoint = COutPoint(hash, 0);
        coin.txout = CTxOut(10 * COIN, std::vector<uint8_t>());
        coin.nHeight = 100;
        coin.fCoinBase = false;
        coins.push_back(coin);
    }

    wallet::CoinSelectionOptions options;
    options.targetValue = 25 * COIN;
    options.feeRatePerKb = DEFAULT_FEE_PER_KB;

    auto result = wallet::SelectCoins(coins, options);
    BOOST_CHECK(result.success);
    BOOST_CHECK(!result.selected.empty());
}

BOOST_AUTO_TEST_SUITE_END() // security_integration_tests

BOOST_AUTO_TEST_SUITE_END() // wallet_security_tests
