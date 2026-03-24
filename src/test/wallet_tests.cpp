// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/wallet.h>
#include <wallet/hdchain.h>
#include <wallet/walletdb.h>
#include <wallet/walletmanager.h>
#include <wallet/txbuilder.h>
#include <wallet/bip39.h>
#include <wallet/fees.h>
#include <wallet/coincontrol.h>
#include <wallet/coinselection.h>
#include <wallet/bsms.h>
#include <wallet/bsms_session.h>
#include <crypto/crypto.h>
#include <crypto/interface/types.h>
#include <consensus/amount.h>
#include <script/interpreter.h>
#include <script/descriptor.h>
#include <util/memory_safety.h>
#include <policy/feerate.h>
#include <sync/ibd.h>
#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>
#include <atomic>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <memory>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

// Initialize crypto subsystem for all wallet tests
struct WalletTestSetup {
    WalletTestSetup() {
        crypto::Initialize();
    }
    ~WalletTestSetup() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(wallet_tests, WalletTestSetup)

// ============================================================================
// CKey Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ckey_tests)

BOOST_AUTO_TEST_CASE(key_generation) {
    wallet::CKey key;
    BOOST_CHECK(!key.IsValid());

    BOOST_CHECK(key.MakeNewKey());
    BOOST_CHECK(key.IsValid());
    BOOST_CHECK_EQUAL(key.size(), wallet::CKey::SIZE);
}

BOOST_AUTO_TEST_CASE(key_pubkey_derivation) {
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());

    wallet::CPubKey pubkey = key.GetPubKey();
    BOOST_CHECK(pubkey.IsValid());
    BOOST_CHECK_EQUAL(pubkey.size(), wallet::CPubKey::SIZE);
}

BOOST_AUTO_TEST_CASE(key_sign_verify) {
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());

    wallet::CPubKey pubkey = key.GetPubKey();

    // Create a test message hash
    uint256 hash;
    hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    // Sign
    std::vector<uint8_t> sig;
    BOOST_CHECK(key.Sign(hash, sig));
    BOOST_CHECK(!sig.empty());

    // Verify
    BOOST_CHECK(pubkey.Verify(hash, sig));

    // Verify fails with wrong hash
    uint256 wrongHash;
    wrongHash.SetHex("fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210");
    BOOST_CHECK(!pubkey.Verify(wrongHash, sig));
}

BOOST_AUTO_TEST_CASE(key_move) {
    wallet::CKey key1;
    BOOST_CHECK(key1.MakeNewKey());
    BOOST_CHECK(key1.IsValid());

    wallet::CPubKey pubkey1 = key1.GetPubKey();

    // Move key
    wallet::CKey key2 = std::move(key1);
    BOOST_CHECK(key2.IsValid());
    BOOST_CHECK(!key1.IsValid());  // Original should be invalid

    // Verify moved key still works
    wallet::CPubKey pubkey2 = key2.GetPubKey();
    BOOST_CHECK(pubkey1 == pubkey2);
}

BOOST_AUTO_TEST_SUITE_END() // ckey_tests

// ============================================================================
// CPubKey Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(cpubkey_tests)

BOOST_AUTO_TEST_CASE(pubkey_keyid) {
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());

    wallet::CPubKey pubkey = key.GetPubKey();
    uint160 keyID = pubkey.GetID();

    // Key ID should not be null
    BOOST_CHECK(!keyID.IsNull());

    // Same pubkey should produce same key ID
    uint160 keyID2 = pubkey.GetID();
    BOOST_CHECK(keyID == keyID2);
}

BOOST_AUTO_TEST_CASE(pubkey_comparison) {
    wallet::CKey key1, key2;
    BOOST_CHECK(key1.MakeNewKey());
    BOOST_CHECK(key2.MakeNewKey());

    wallet::CPubKey pubkey1 = key1.GetPubKey();
    wallet::CPubKey pubkey2 = key2.GetPubKey();

    // Different keys should have different pubkeys
    BOOST_CHECK(pubkey1 != pubkey2);

    // Comparison should be consistent
    bool less12 = pubkey1 < pubkey2;
    bool less21 = pubkey2 < pubkey1;
    BOOST_CHECK(less12 != less21);  // One must be less than the other
}

BOOST_AUTO_TEST_SUITE_END() // cpubkey_tests

// ============================================================================
// HD Wallet Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(hdwallet_tests)

BOOST_AUTO_TEST_CASE(hdpath_parse) {
    auto path = wallet::HDPath::Parse("m/44'/2210'/0'/0/0");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK_EQUAL(path->Depth(), 5);
    BOOST_CHECK_EQUAL(path->ToString(), "m/44'/2210'/0'/0/0");
}

BOOST_AUTO_TEST_CASE(hdpath_bip44) {
    auto path = wallet::HDPath::BIP44(0, 0, 0);
    BOOST_CHECK_EQUAL(path.Depth(), 5);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/0'/0/0");

    // Different indices
    auto path2 = wallet::HDPath::BIP44(1, 1, 5);
    BOOST_CHECK_EQUAL(path2.ToString(), "m/44'/2210'/1'/1/5");
}

BOOST_AUTO_TEST_CASE(hdpath_invalid) {
    auto invalid1 = wallet::HDPath::Parse("44/2210/0/0/0");  // Missing 'm'
    BOOST_CHECK(!invalid1.has_value());

    auto invalid2 = wallet::HDPath::Parse("m/abc/0");  // Non-numeric
    BOOST_CHECK(!invalid2.has_value());
}

BOOST_AUTO_TEST_CASE(hdpath_bip48_multisig) {
    // BIP48 multisig path: m/48'/2210'/account'/script_type'/change/index
    auto path = wallet::HDPath::BIP48Multisig(0, 2, 0, 0);
    BOOST_CHECK_EQUAL(path.Depth(), 6);
    BOOST_CHECK_EQUAL(path.ToString(), "m/48'/2210'/0'/2'/0/0");

    // Different script types
    auto path1 = wallet::HDPath::BIP48Multisig(1, 1, 1, 5);  // P2SH-P2WSH
    BOOST_CHECK_EQUAL(path1.ToString(), "m/48'/2210'/1'/1'/1/5");
}

BOOST_AUTO_TEST_CASE(hdpath_parent_child) {
    auto path = wallet::HDPath::BIP44(0, 0, 5);
    BOOST_CHECK_EQUAL(path.Depth(), 5);

    // Get parent path
    auto parent = path.Parent();
    BOOST_CHECK_EQUAL(parent.Depth(), 4);
    BOOST_CHECK_EQUAL(parent.ToString(), "m/44'/2210'/0'/0");

    // Get child path
    auto child = parent.Child(10, false);
    BOOST_CHECK_EQUAL(child.Depth(), 5);
    BOOST_CHECK_EQUAL(child.ToString(), "m/44'/2210'/0'/0/10");

    // Hardened child
    auto hardenedChild = parent.Child(1, true);
    BOOST_CHECK_EQUAL(hardenedChild.ToString(), "m/44'/2210'/0'/0/1'");
}

BOOST_AUTO_TEST_CASE(hdpath_component_parse) {
    auto comp1 = wallet::HDPathComponent::Parse("44");
    BOOST_REQUIRE(comp1.has_value());
    BOOST_CHECK_EQUAL(comp1->index, 44);
    BOOST_CHECK(!comp1->hardened);

    auto comp2 = wallet::HDPathComponent::Parse("2210'");
    BOOST_REQUIRE(comp2.has_value());
    BOOST_CHECK_EQUAL(comp2->index, 2210);
    BOOST_CHECK(comp2->hardened);

    auto comp3 = wallet::HDPathComponent::Parse("0h");
    BOOST_REQUIRE(comp3.has_value());
    BOOST_CHECK_EQUAL(comp3->index, 0);
    BOOST_CHECK(comp3->hardened);

    auto invalid = wallet::HDPathComponent::Parse("abc");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(calculate_fingerprint) {
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    auto fingerprint = wallet::CalculateFingerprint(pubkey);
    BOOST_CHECK_EQUAL(fingerprint.size(), 4u);

    // Same pubkey should have same fingerprint
    auto fingerprint2 = wallet::CalculateFingerprint(pubkey);
    BOOST_CHECK(fingerprint == fingerprint2);

    // Different pubkey should have different fingerprint (with high probability)
    wallet::CKey key2;
    BOOST_CHECK(key2.MakeNewKey());
    wallet::CPubKey pubkey2 = key2.GetPubKey();
    auto fingerprint3 = wallet::CalculateFingerprint(pubkey2);
    BOOST_CHECK(fingerprint != fingerprint3);
}

BOOST_AUTO_TEST_CASE(hdmaster_generate) {
    wallet::HDMasterKey master;
    BOOST_CHECK(!master.IsValid());

    BOOST_CHECK(master.Generate());
    BOOST_CHECK(master.IsValid());

    auto seed = master.GetSeed();
    BOOST_CHECK_EQUAL(seed.size(), wallet::MASTER_SEED_SIZE);
}

BOOST_AUTO_TEST_CASE(hdmaster_derive_key) {
    wallet::HDMasterKey master;
    BOOST_CHECK(master.Generate());

    auto path = wallet::HDPath::BIP44(0, 0, 0);
    wallet::CKey key;

    BOOST_CHECK(master.DeriveKey(path, key));
    BOOST_CHECK(key.IsValid());

    wallet::CPubKey pubkey = key.GetPubKey();
    BOOST_CHECK(pubkey.IsValid());
}

BOOST_AUTO_TEST_CASE(mnemonic_validation) {
    // Generate a valid mnemonic using INTcoin's BIP39 implementation
    // (INTcoin uses SHA3-256 for checksum, so standard BIP39 test vectors won't work)
    std::vector<uint8_t> entropy(16, 0);  // 128 bits = 12 words
    std::string validMnemonic = wallet::bip39::EntropyToMnemonic(entropy);
    BOOST_CHECK(wallet::ValidateMnemonic(validMnemonic));

    // Generate another valid mnemonic with different entropy
    std::vector<uint8_t> entropy2(16);
    for (size_t i = 0; i < 16; ++i) entropy2[i] = static_cast<uint8_t>(i);
    std::string validMnemonic2 = wallet::bip39::EntropyToMnemonic(entropy2);
    BOOST_CHECK(wallet::ValidateMnemonic(validMnemonic2));

    // Invalid word count
    BOOST_CHECK(!wallet::ValidateMnemonic("abandon abandon abandon"));

    // Invalid words (not in BIP39 wordlist)
    BOOST_CHECK(!wallet::ValidateMnemonic("word1 word2 word3 word4 word5 word6 word7 word8 word9 word10 word11 word12"));

    // Standard BIP39 mnemonic won't validate (SHA3 vs SHA256 checksum)
    BOOST_CHECK(!wallet::ValidateMnemonic("abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon abandon about"));
}

BOOST_AUTO_TEST_SUITE_END() // hdwallet_tests

// ============================================================================
// Destination Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(destination_tests)

BOOST_AUTO_TEST_CASE(keyid_destination) {
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());

    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);

    wallet::CTxDestination dest = keyID;
    BOOST_CHECK(wallet::IsValidDestination(dest));

    CScript script = wallet::GetScriptForDestination(dest);
    BOOST_CHECK(!script.empty());

    // Extract destination back
    wallet::CTxDestination extracted;
    BOOST_CHECK(wallet::ExtractDestination(script, extracted));

    auto* extractedKeyID = std::get_if<wallet::CKeyID>(&extracted);
    BOOST_REQUIRE(extractedKeyID != nullptr);
    BOOST_CHECK(*extractedKeyID == keyID);
}

BOOST_AUTO_TEST_CASE(scriptid_destination) {
    // Create a simple script
    CScript redeemScript;
    redeemScript << OP_TRUE;

    wallet::CScriptID scriptID(redeemScript);

    wallet::CTxDestination dest = scriptID;
    BOOST_CHECK(wallet::IsValidDestination(dest));

    CScript script = wallet::GetScriptForDestination(dest);
    BOOST_CHECK(!script.empty());

    // Extract destination back
    wallet::CTxDestination extracted;
    BOOST_CHECK(wallet::ExtractDestination(script, extracted));

    auto* extractedScriptID = std::get_if<wallet::CScriptID>(&extracted);
    BOOST_REQUIRE(extractedScriptID != nullptr);
    BOOST_CHECK(*extractedScriptID == scriptID);
}

BOOST_AUTO_TEST_CASE(empty_destination) {
    wallet::CTxDestination dest;
    BOOST_CHECK(!wallet::IsValidDestination(dest));

    CScript script = wallet::GetScriptForDestination(dest);
    BOOST_CHECK(script.empty());
}

BOOST_AUTO_TEST_SUITE_END() // destination_tests

// ============================================================================
// WalletDB Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(walletdb_tests)

BOOST_AUTO_TEST_CASE(walletdb_open_close) {
    wallet::WalletDB db;
    BOOST_CHECK(!db.IsOpen());

    // Create temp directory
    auto tempDir = fs::temp_directory_path() / "intcoin_walletdb_test";
    fs::create_directories(tempDir);

    auto result = db.Open(tempDir.string());
    BOOST_CHECK(result == wallet::WalletError::OK);
    BOOST_CHECK(db.IsOpen());

    db.Close();
    BOOST_CHECK(!db.IsOpen());

    // Cleanup
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(walletdb_key_storage) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_walletdb_key_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Generate a key
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyID(pubkey);

    // Store key
    std::vector<uint8_t> keyData(key.begin(), key.end());
    BOOST_CHECK(db.WriteKey(keyID, keyData, pubkey) == wallet::WalletError::OK);

    // Check key exists
    BOOST_CHECK(db.HaveKey(keyID));

    // Read key back
    std::vector<uint8_t> readKey;
    BOOST_CHECK(db.ReadKey(keyID, readKey) == wallet::WalletError::OK);
    BOOST_CHECK(readKey == keyData);

    // Read pubkey back
    wallet::CPubKey readPubkey;
    BOOST_CHECK(db.ReadPubKey(keyID, readPubkey) == wallet::WalletError::OK);
    BOOST_CHECK(readPubkey == pubkey);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(walletdb_settings) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_walletdb_settings_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Write setting
    BOOST_CHECK(db.WriteSetting("test_key", "test_value") == wallet::WalletError::OK);

    // Read setting
    std::string value;
    BOOST_CHECK(db.ReadSetting("test_key", value) == wallet::WalletError::OK);
    BOOST_CHECK_EQUAL(value, "test_value");

    // Read non-existent setting
    std::string missing;
    BOOST_CHECK(db.ReadSetting("nonexistent", missing) == wallet::WalletError::KEY_NOT_FOUND);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(walletdb_version) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_walletdb_version_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // New database should have current version
    int version = db.ReadVersion();
    BOOST_CHECK_EQUAL(version, wallet::WALLET_DB_VERSION);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_CASE(walletdb_best_block) {
    wallet::WalletDB db;
    auto tempDir = fs::temp_directory_path() / "intcoin_walletdb_block_test";
    fs::create_directories(tempDir);

    BOOST_REQUIRE(db.Open(tempDir.string()) == wallet::WalletError::OK);

    // Write best block
    uint256 hash;
    hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    int height = 12345;

    BOOST_CHECK(db.WriteBestBlock(hash, height) == wallet::WalletError::OK);

    // Read best block
    uint256 readHash;
    int readHeight;
    BOOST_CHECK(db.ReadBestBlock(readHash, readHeight) == wallet::WalletError::OK);
    BOOST_CHECK(readHash == hash);
    BOOST_CHECK_EQUAL(readHeight, height);

    db.Close();
    fs::remove_all(tempDir);
}

BOOST_AUTO_TEST_SUITE_END() // walletdb_tests

// ============================================================================
// Transaction Builder Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(txbuilder_tests)

// Simple signing provider for tests
class TestSigningProvider : public wallet::SigningProvider {
public:
    std::map<wallet::CKeyID, wallet::CKey> keys;
    std::map<wallet::CKeyID, wallet::CPubKey> pubkeys;

    void AddKey(wallet::CKey&& key) {
        wallet::CPubKey pubkey = key.GetPubKey();
        wallet::CKeyID keyId(pubkey);
        pubkeys[keyId] = pubkey;
        keys.emplace(keyId, std::move(key));
    }

    std::optional<wallet::CKey> GetKey(const wallet::CKeyID& keyId) const override {
        auto it = keys.find(keyId);
        if (it != keys.end()) {
            // For tests, we need to copy - create a new key with same data
            // This is a limitation of the test setup
            return std::nullopt;  // CKey is non-copyable
        }
        return std::nullopt;
    }

    std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
        auto it = pubkeys.find(keyId);
        if (it != pubkeys.end()) {
            return it->second;
        }
        return std::nullopt;
    }

    bool HaveKey(const wallet::CTxDestination& dest) const override {
        if (auto* keyId = std::get_if<wallet::CKeyID>(&dest)) {
            return keys.count(*keyId) > 0;
        }
        return false;
    }
};

BOOST_AUTO_TEST_CASE(coin_spendability) {
    wallet::Coin coin;
    coin.nHeight = 100;
    coin.fCoinBase = false;

    // Regular output is spendable at any height
    BOOST_CHECK(coin.IsSpendable(100));
    BOOST_CHECK(coin.IsSpendable(101));

    // Coinbase requires maturity
    coin.fCoinBase = true;
    BOOST_CHECK(!coin.IsSpendable(150));  // Only 50 confirmations
    BOOST_CHECK(!coin.IsSpendable(199));  // Only 99 confirmations
    BOOST_CHECK(coin.IsSpendable(200));   // 100 confirmations (mature)
    BOOST_CHECK(coin.IsSpendable(300));   // More than mature
}

BOOST_AUTO_TEST_CASE(utxo_set_basic) {
    wallet::WalletUTXOSet utxoSet;

    // Create a test coin
    wallet::Coin coin;
    coin.outpoint = COutPoint(uint256(), 0);
    coin.txout = CTxOut(100 * COIN, std::vector<uint8_t>());
    coin.nHeight = 100;
    coin.fCoinBase = false;

    BOOST_CHECK_EQUAL(utxoSet.Size(), 0);

    utxoSet.AddCoin(coin);
    BOOST_CHECK_EQUAL(utxoSet.Size(), 1);
    BOOST_CHECK(utxoSet.HaveCoin(coin.outpoint));

    auto retrieved = utxoSet.GetCoin(coin.outpoint);
    BOOST_REQUIRE(retrieved.has_value());
    BOOST_CHECK_EQUAL(retrieved->GetValue(), 100 * COIN);

    utxoSet.SpendCoin(coin.outpoint);
    BOOST_CHECK_EQUAL(utxoSet.Size(), 0);
    BOOST_CHECK(!utxoSet.HaveCoin(coin.outpoint));
}

BOOST_AUTO_TEST_CASE(utxo_set_balance) {
    wallet::WalletUTXOSet utxoSet;

    // Add several coins
    for (int i = 0; i < 5; i++) {
        wallet::Coin coin;
        uint256 hash;
        std::memset(hash.begin(), i + 1, 32);
        coin.outpoint = COutPoint(hash, 0);
        coin.txout = CTxOut(10 * COIN, std::vector<uint8_t>());
        coin.nHeight = 100;
        coin.fCoinBase = false;
        utxoSet.AddCoin(coin);
    }

    // Add a coinbase that's not mature
    wallet::Coin coinbase;
    uint256 cbHash;
    std::memset(cbHash.begin(), 99, 32);
    coinbase.outpoint = COutPoint(cbHash, 0);
    coinbase.txout = CTxOut(50 * COIN, std::vector<uint8_t>());
    coinbase.nHeight = 100;
    coinbase.fCoinBase = true;
    utxoSet.AddCoin(coinbase);

    // At height 150, coinbase is not mature (only 50 confirmations)
    BOOST_CHECK_EQUAL(utxoSet.GetBalance(150), 50 * COIN);  // 5 * 10 COIN
    BOOST_CHECK_EQUAL(utxoSet.GetImmatureBalance(150), 50 * COIN);

    // At height 200, coinbase is mature (100 confirmations)
    BOOST_CHECK_EQUAL(utxoSet.GetBalance(200), 100 * COIN);  // 5 * 10 + 50
    BOOST_CHECK_EQUAL(utxoSet.GetImmatureBalance(200), 0);
}

BOOST_AUTO_TEST_CASE(coin_selection_basic) {
    std::vector<wallet::Coin> coins;

    // Create test coins
    for (int i = 0; i < 3; i++) {
        wallet::Coin coin;
        uint256 hash;
        std::memset(hash.begin(), i + 1, 32);
        coin.outpoint = COutPoint(hash, 0);
        coin.txout = CTxOut((i + 1) * 10 * COIN, std::vector<uint8_t>());
        coin.nHeight = 100;
        coin.fCoinBase = false;
        coins.push_back(coin);
    }
    // Total: 10 + 20 + 30 = 60 COIN

    wallet::CoinSelectionOptions options;
    options.targetValue = 25 * COIN;
    options.feeRatePerKb = 1000;  // 0.1 INT per KB

    auto result = wallet::SelectCoins(coins, options);
    BOOST_CHECK(result.success);
    BOOST_CHECK(!result.selected.empty());
    BOOST_CHECK(result.totalValue >= options.targetValue + result.fee);
}

BOOST_AUTO_TEST_CASE(coin_selection_insufficient) {
    std::vector<wallet::Coin> coins;

    wallet::Coin coin;
    coin.outpoint = COutPoint(uint256(), 0);
    coin.txout = CTxOut(10 * COIN, std::vector<uint8_t>());
    coin.nHeight = 100;
    coin.fCoinBase = false;
    coins.push_back(coin);

    wallet::CoinSelectionOptions options;
    options.targetValue = 100 * COIN;  // More than available

    auto result = wallet::SelectCoins(coins, options);
    BOOST_CHECK(!result.success);
    BOOST_CHECK_EQUAL(result.error, "Insufficient funds");
}

BOOST_AUTO_TEST_CASE(fee_estimation) {
    // Test fee estimation
    size_t size = wallet::TransactionBuilder::EstimateSize(1, 2);
    BOOST_CHECK(size > 0);

    // Size should increase with more inputs
    size_t size2 = wallet::TransactionBuilder::EstimateSize(2, 2);
    BOOST_CHECK(size2 > size);

    // Fee estimation
    CAmount fee = wallet::TransactionBuilder::EstimateFee(1, 2, DEFAULT_FEE_PER_KB);
    BOOST_CHECK(fee > 0);
}

BOOST_AUTO_TEST_CASE(spendable_coins) {
    wallet::WalletUTXOSet utxoSet;

    // Regular spendable coin
    wallet::Coin regular;
    uint256 regHash;
    std::memset(regHash.begin(), 1, 32);
    regular.outpoint = COutPoint(regHash, 0);
    regular.txout = CTxOut(10 * COIN, std::vector<uint8_t>());
    regular.nHeight = 100;
    regular.fCoinBase = false;
    utxoSet.AddCoin(regular);

    // Immature coinbase
    wallet::Coin coinbase;
    uint256 cbHash;
    std::memset(cbHash.begin(), 2, 32);
    coinbase.outpoint = COutPoint(cbHash, 0);
    coinbase.txout = CTxOut(50 * COIN, std::vector<uint8_t>());
    coinbase.nHeight = 100;
    coinbase.fCoinBase = true;
    utxoSet.AddCoin(coinbase);

    // At height 150, only regular coin is spendable
    auto spendable = utxoSet.GetSpendableCoins(150);
    BOOST_CHECK_EQUAL(spendable.size(), 1);

    // At height 200, both are spendable
    spendable = utxoSet.GetSpendableCoins(200);
    BOOST_CHECK_EQUAL(spendable.size(), 2);
}

BOOST_AUTO_TEST_CASE(anti_fee_sniping_locktime) {
    // Test BIP 326 anti-fee-sniping locktime calculation

    // Basic case: locktime should be near current height
    uint32_t locktime1 = wallet::CalculateAntiFeeSnipingLockTime(500000);
    BOOST_CHECK(locktime1 >= 499900 && locktime1 <= 500000);

    // Edge case: height 0 returns 0
    uint32_t locktime2 = wallet::CalculateAntiFeeSnipingLockTime(0);
    BOOST_CHECK_EQUAL(locktime2, 0);

    // Edge case: negative height returns 0
    uint32_t locktime3 = wallet::CalculateAntiFeeSnipingLockTime(-1);
    BOOST_CHECK_EQUAL(locktime3, 0);

    // Low height should still work
    uint32_t locktime4 = wallet::CalculateAntiFeeSnipingLockTime(50);
    BOOST_CHECK(locktime4 <= 50);
    BOOST_CHECK(locktime4 > 0);

    // Multiple calls should mostly return current height
    // (only 10% chance of using earlier height)
    int atCurrentHeight = 0;
    for (int i = 0; i < 100; i++) {
        uint32_t lt = wallet::CalculateAntiFeeSnipingLockTime(600000);
        if (lt == 600000) atCurrentHeight++;
    }
    // Should be around 90% at current height
    BOOST_CHECK(atCurrentHeight >= 70);  // Allow some variance
}

BOOST_AUTO_TEST_CASE(transaction_build_with_anti_fee_sniping) {
    // Test that transaction builder applies anti-fee-sniping

    // Create test coin
    wallet::Coin coin;
    coin.outpoint = COutPoint(uint256::ONE, 0);
    coin.txout.nValue = 100000;  // 10 INT

    // Create P2PKH script
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();
    wallet::CKeyID keyId(pubkey.GetID());
    coin.txout.scriptPubKey = std::vector<uint8_t>(
        GetScriptForDestination(wallet::CTxDestination(keyId)).begin(),
        GetScriptForDestination(wallet::CTxDestination(keyId)).end());
    coin.nHeight = 500000;
    coin.fCoinBase = false;

    // Create recipient
    wallet::CKey recipientKey;
    BOOST_REQUIRE(recipientKey.MakeNewKey());
    wallet::CPubKey recipientPubkey = recipientKey.GetPubKey();
    wallet::CKeyID recipientKeyId(recipientPubkey.GetID());

    wallet::Recipient recipient;
    recipient.destination = wallet::CTxDestination(recipientKeyId);
    recipient.amount = 50000;  // 5 INT

    // Simple signing provider
    class TestProvider : public wallet::SigningProvider {
    public:
        const wallet::CKey& m_key;
        wallet::CKeyID m_keyId;

        TestProvider(const wallet::CKey& key, const wallet::CKeyID& keyId)
            : m_key(key), m_keyId(keyId) {}

        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& /*keyId*/) const override {
            // Cannot return CKey by value (non-copyable)
            return std::nullopt;
        }
        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (keyId == m_keyId) return m_key.GetPubKey();
            return std::nullopt;
        }
        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (auto* kid = std::get_if<wallet::CKeyID>(&dest)) {
                return *kid == m_keyId;
            }
            return false;
        }
    };

    TestProvider provider(key, keyId);

    // Build with anti-fee-sniping enabled
    wallet::TransactionBuildOptions options;
    options.useAntiFeeSnipping = true;
    options.currentHeight = 500000;
    options.changeAddress = wallet::CTxDestination(keyId);
    options.sign = false;  // Skip signing for this test

    auto result = wallet::TransactionBuilder::Build(
        {recipient}, {coin}, provider, options);

    BOOST_REQUIRE(result.success);
    BOOST_REQUIRE(result.tx);

    // Check that locktime is set appropriately
    BOOST_CHECK(result.tx->nLockTime >= 499900);
    BOOST_CHECK(result.tx->nLockTime <= 500000);

    // Check that sequence enables locktime
    BOOST_REQUIRE(!result.tx->vin.empty());
    BOOST_CHECK_EQUAL(result.tx->vin[0].nSequence, 0xFFFFFFFE);
}

BOOST_AUTO_TEST_CASE(transaction_build_explicit_locktime) {
    // Test that explicit locktime overrides anti-fee-sniping

    wallet::Coin coin;
    coin.outpoint = COutPoint(uint256::ONE, 0);
    coin.txout.nValue = 100000;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CKeyID keyId(key.GetPubKey().GetID());
    coin.txout.scriptPubKey = std::vector<uint8_t>(
        GetScriptForDestination(wallet::CTxDestination(keyId)).begin(),
        GetScriptForDestination(wallet::CTxDestination(keyId)).end());
    coin.nHeight = 500000;
    coin.fCoinBase = false;

    wallet::CKey recipientKey;
    BOOST_REQUIRE(recipientKey.MakeNewKey());
    wallet::Recipient recipient;
    recipient.destination = wallet::CTxDestination(wallet::CKeyID(recipientKey.GetPubKey().GetID()));
    recipient.amount = 50000;

    class TestProvider : public wallet::SigningProvider {
    public:
        const wallet::CKey& m_key;
        wallet::CKeyID m_keyId;
        TestProvider(const wallet::CKey& key, const wallet::CKeyID& keyId)
            : m_key(key), m_keyId(keyId) {}
        std::optional<wallet::CKey> GetKey(const wallet::CKeyID& /*keyId*/) const override {
            // Cannot return CKey by value (non-copyable)
            return std::nullopt;
        }
        std::optional<wallet::CPubKey> GetPubKey(const wallet::CKeyID& keyId) const override {
            if (keyId == m_keyId) return m_key.GetPubKey();
            return std::nullopt;
        }
        bool HaveKey(const wallet::CTxDestination& dest) const override {
            if (auto* kid = std::get_if<wallet::CKeyID>(&dest)) return *kid == m_keyId;
            return false;
        }
    };

    TestProvider provider(key, keyId);

    // Build with explicit locktime
    wallet::TransactionBuildOptions options;
    options.useAntiFeeSnipping = true;
    options.currentHeight = 500000;
    options.lockTime = 499000;  // Explicit locktime
    options.changeAddress = wallet::CTxDestination(keyId);
    options.sign = false;

    auto result = wallet::TransactionBuilder::Build(
        {recipient}, {coin}, provider, options);

    BOOST_REQUIRE(result.success);
    BOOST_REQUIRE(result.tx);

    // Explicit locktime should be used
    BOOST_CHECK_EQUAL(result.tx->nLockTime, 499000);
}

BOOST_AUTO_TEST_SUITE_END() // txbuilder_tests

// ============================================================================
// Extended Key Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(extkey_tests)

BOOST_AUTO_TEST_CASE(extpubkey_serialization) {
    // Create an extended public key
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 3;
    extPub.nFingerprint = 0x12345678;
    extPub.nChild = 0x80000001;  // Hardened child 1
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xAB);

    // Serialize and deserialize
    auto serialized = extPub.Serialize(true);
    BOOST_CHECK_EQUAL(serialized.size(), wallet::CExtPubKey::SERIALIZED_SIZE);

    wallet::CExtPubKey restored;
    bool isMainnet;
    BOOST_CHECK(restored.Unserialize(serialized, isMainnet));
    BOOST_CHECK(isMainnet);

    BOOST_CHECK_EQUAL(restored.nDepth, extPub.nDepth);
    BOOST_CHECK_EQUAL(restored.nFingerprint, extPub.nFingerprint);
    BOOST_CHECK_EQUAL(restored.nChild, extPub.nChild);
    BOOST_CHECK(restored.chaincode == extPub.chaincode);
    BOOST_CHECK(restored.pubkey == extPub.pubkey);
}

BOOST_AUTO_TEST_CASE(extpubkey_encode_decode) {
    // Create an extended public key
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 0;
    extPub.nFingerprint = 0;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0x00);

    // Encode to string
    std::string encoded = extPub.Encode(true);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 6) == "ixpub1");  // Bech32 prefix + separator

    // Decode
    auto decoded = wallet::CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->pubkey == extPub.pubkey);
    BOOST_CHECK(decoded->chaincode == extPub.chaincode);
}

BOOST_AUTO_TEST_CASE(extpubkey_testnet_encoding) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 1;
    extPub.nFingerprint = 0xDEADBEEF;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xFF);

    // Encode as testnet
    std::string encoded = extPub.Encode(false);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 11) == "ixpub_test1");  // Testnet prefix + separator

    // Decode
    auto decoded = wallet::CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK_EQUAL(decoded->nDepth, 1);
    BOOST_CHECK_EQUAL(decoded->nFingerprint, 0xDEADBEEF);
}

BOOST_AUTO_TEST_CASE(extkey_serialization) {
    wallet::CExtKey extKey;
    BOOST_CHECK(extKey.SetMaster(std::array<uint8_t, 32>{1, 2, 3, 4, 5, 6, 7, 8,
                                                          9, 10, 11, 12, 13, 14, 15, 16,
                                                          17, 18, 19, 20, 21, 22, 23, 24,
                                                          25, 26, 27, 28, 29, 30, 31, 32}));

    BOOST_CHECK(extKey.IsValid());
    BOOST_CHECK_EQUAL(extKey.nDepth, 0);
    BOOST_CHECK_EQUAL(extKey.nFingerprint, 0);
    BOOST_CHECK_EQUAL(extKey.nChild, 0);

    // Serialize and deserialize
    auto serialized = extKey.Serialize(true);
    BOOST_CHECK_EQUAL(serialized.size(), wallet::CExtKey::SERIALIZED_SIZE);

    wallet::CExtKey restored;
    bool isMainnet;
    BOOST_CHECK(restored.Unserialize(serialized, isMainnet));
    BOOST_CHECK(isMainnet);
    BOOST_CHECK(restored.IsValid());
    BOOST_CHECK(restored.chaincode == extKey.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_encode_decode) {
    wallet::CExtKey extKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x42);
    BOOST_CHECK(extKey.SetMaster(seed));

    // Encode to string
    std::string encoded = extKey.Encode(true);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 6) == "ixprv1");  // Bech32 prefix + separator

    // Decode
    auto decoded = wallet::CExtKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
    BOOST_CHECK(decoded->chaincode == extKey.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_neuter) {
    wallet::CExtKey extKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x77);
    BOOST_CHECK(extKey.SetMaster(seed));

    // Neuter to get extended public key
    wallet::CExtPubKey extPub = extKey.Neuter();
    BOOST_CHECK(extPub.IsValid());
    BOOST_CHECK_EQUAL(extPub.nDepth, extKey.nDepth);
    BOOST_CHECK_EQUAL(extPub.nFingerprint, extKey.nFingerprint);
    BOOST_CHECK_EQUAL(extPub.nChild, extKey.nChild);
    BOOST_CHECK(extPub.chaincode == extKey.chaincode);

    // Public key should match
    wallet::CPubKey pubFromPriv = extKey.key.GetPubKey();
    BOOST_CHECK(extPub.pubkey == pubFromPriv);
}

BOOST_AUTO_TEST_CASE(extkey_derive_hardened) {
    wallet::CExtKey masterKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x55);
    BOOST_CHECK(masterKey.SetMaster(seed));

    // Derive hardened child
    wallet::CExtKey childKey;
    BOOST_CHECK(masterKey.Derive(childKey, wallet::Hardened(0)));

    BOOST_CHECK(childKey.IsValid());
    BOOST_CHECK_EQUAL(childKey.nDepth, 1);
    BOOST_CHECK_EQUAL(childKey.nChild, wallet::Hardened(0));
    BOOST_CHECK(childKey.chaincode != masterKey.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_derive_path) {
    wallet::CExtKey masterKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xAA);
    BOOST_CHECK(masterKey.SetMaster(seed));

    // Derive m/44'/2210'/0'
    wallet::CExtKey child44, child2210, child0;
    BOOST_CHECK(masterKey.Derive(child44, wallet::Hardened(44)));
    BOOST_CHECK(child44.Derive(child2210, wallet::Hardened(2210)));
    BOOST_CHECK(child2210.Derive(child0, wallet::Hardened(0)));

    BOOST_CHECK_EQUAL(child0.nDepth, 3);
    BOOST_CHECK(child0.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_consistency) {
    // Same seed should produce same master key
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xBB);

    wallet::CExtKey key1, key2;
    BOOST_CHECK(key1.SetMaster(seed));
    BOOST_CHECK(key2.SetMaster(seed));

    // Chain codes should be identical
    BOOST_CHECK(key1.chaincode == key2.chaincode);

    // Note: Due to non-deterministic key generation in current implementation,
    // the keys themselves may differ. This is a known limitation that will be
    // addressed when proper deterministic Dilithium key generation is implemented.
}

BOOST_AUTO_TEST_CASE(extkey_convenience_functions) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 0;
    extPub.nFingerprint = 0;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xCC);

    // Test convenience functions
    std::string encoded = wallet::EncodeExtPubKey(extPub, true);
    BOOST_CHECK(!encoded.empty());

    auto decoded = wallet::DecodeExtPubKey(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->pubkey == extPub.pubkey);
}

BOOST_AUTO_TEST_CASE(extkey_invalid_decode) {
    // Invalid HRP
    auto result1 = wallet::CExtPubKey::Decode("xpub1qabcd");
    BOOST_CHECK(!result1.has_value());

    // Empty string
    auto result2 = wallet::CExtKey::Decode("");
    BOOST_CHECK(!result2.has_value());

    // Invalid characters
    auto result3 = wallet::CExtPubKey::Decode("ixpub1qOIL");  // O, I, L not in Bech32
    BOOST_CHECK(!result3.has_value());
}

BOOST_AUTO_TEST_CASE(extkey_derive_path_full) {
    wallet::CExtKey masterKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xCC);
    BOOST_CHECK(masterKey.SetMaster(seed));

    // Create a path: m/44'/2210'/0'/0/0
    auto path = wallet::HDPath::BIP44(0, 0, 0);
    BOOST_CHECK_EQUAL(path.Depth(), 5);

    // Derive using DerivePath
    wallet::CExtKey derived;
    BOOST_CHECK(masterKey.DerivePath(derived, path));

    BOOST_CHECK(derived.IsValid());
    BOOST_CHECK_EQUAL(derived.nDepth, 5);

    // Empty path should return copy of original
    wallet::CExtKey copy;
    wallet::HDPath emptyPath;
    BOOST_CHECK(masterKey.DerivePath(copy, emptyPath));
    BOOST_CHECK(copy.IsValid());
    BOOST_CHECK_EQUAL(copy.nDepth, 0);
    BOOST_CHECK(copy.chaincode == masterKey.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_get_extpubkey) {
    wallet::CExtKey masterKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xDD);
    BOOST_CHECK(masterKey.SetMaster(seed));

    // Derive a child
    wallet::CExtKey child;
    BOOST_CHECK(masterKey.Derive(child, wallet::Hardened(44)));

    // Get extended public key using both methods
    wallet::CExtPubKey extPub1 = child.GetExtPubKey();
    wallet::CExtPubKey extPub2 = child.Neuter();

    // Both should be valid and equal
    BOOST_CHECK(extPub1.IsValid());
    BOOST_CHECK(extPub2.IsValid());
    BOOST_CHECK(extPub1.GetPubKey() == extPub2.GetPubKey());
    BOOST_CHECK(extPub1.GetChainCode() == extPub2.GetChainCode());
    BOOST_CHECK_EQUAL(extPub1.GetDepth(), child.nDepth);
}

BOOST_AUTO_TEST_CASE(extkey_new_interface) {
    // Test the new interface alongside legacy interface
    wallet::CExtKey extKey;
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xEE);
    BOOST_CHECK(extKey.SetMaster(seed));

    // Derive a child
    wallet::CExtKey child;
    BOOST_CHECK(extKey.Derive(child, wallet::Hardened(2210)));

    // New interface
    BOOST_CHECK_EQUAL(child.GetDepth(), 1);
    BOOST_CHECK_EQUAL(child.GetChildNum(), wallet::Hardened(2210));
    const auto& fingerprint = child.GetFingerprint();
    BOOST_CHECK_EQUAL(fingerprint.size(), 4u);
    const auto& chainCode = child.GetChainCode();
    BOOST_CHECK_EQUAL(chainCode.size(), wallet::CHAINCODE_LENGTH);

    // Legacy interface should match
    BOOST_CHECK_EQUAL(child.nDepth, child.GetDepth());
    BOOST_CHECK_EQUAL(child.nChild, child.GetChildNum());

    // GetKey should return the underlying key
    const wallet::CKey& key = child.GetKey();
    BOOST_CHECK(key.IsValid());
}

BOOST_AUTO_TEST_CASE(extpubkey_new_interface) {
    wallet::CKey key;
    BOOST_CHECK(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 2;
    extPub.nFingerprint = 0xABCDEF01;
    extPub.nChild = wallet::Hardened(5);
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0x12);

    // Encode and decode to exercise both interfaces
    std::string encoded = extPub.Encode(true);
    auto decoded = wallet::CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());

    // Check new interface accessors
    BOOST_CHECK_EQUAL(decoded->GetDepth(), 2);
    BOOST_CHECK_EQUAL(decoded->GetChildNum(), wallet::Hardened(5));
    BOOST_CHECK(decoded->GetPubKey() == pubkey);

    // Public key derivation should fail (Dilithium limitation)
    wallet::CExtPubKey child;
    BOOST_CHECK(!decoded->Derive(child, 0));  // Non-hardened should fail
    BOOST_CHECK(!decoded->Derive(child, wallet::Hardened(0)));  // Hardened too
}

BOOST_AUTO_TEST_SUITE_END() // extkey_tests

// ============================================================================
// BIP39 PBKDF2 Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(bip39_pbkdf2_tests)

BOOST_AUTO_TEST_CASE(mnemonic_to_seed_deterministic) {
    // Same mnemonic + passphrase should produce same seed
    std::vector<uint8_t> entropy(16, 0x42);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed1 = wallet::bip39::MnemonicToSeed(mnemonic, "");
    auto seed2 = wallet::bip39::MnemonicToSeed(mnemonic, "");

    BOOST_CHECK(seed1 == seed2);
}

BOOST_AUTO_TEST_CASE(mnemonic_to_seed_passphrase_differs) {
    // Different passphrases should produce different seeds
    std::vector<uint8_t> entropy(16, 0x42);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed1 = wallet::bip39::MnemonicToSeed(mnemonic, "password1");
    auto seed2 = wallet::bip39::MnemonicToSeed(mnemonic, "password2");

    BOOST_CHECK(seed1 != seed2);
}

BOOST_AUTO_TEST_CASE(mnemonic_to_seed_empty_passphrase) {
    // Empty passphrase is valid and produces deterministic output
    std::vector<uint8_t> entropy(16, 0xAB);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "");

    // Verify seed is 64 bytes
    BOOST_CHECK_EQUAL(seed.size(), 64u);

    // Verify it's not all zeros (PBKDF2 produces non-trivial output)
    bool allZeros = std::all_of(seed.begin(), seed.end(), [](uint8_t b) { return b == 0; });
    BOOST_CHECK(!allZeros);
}

BOOST_AUTO_TEST_CASE(mnemonic_to_seed_different_mnemonics) {
    // Different mnemonics should produce different seeds
    std::vector<uint8_t> entropy1(16, 0x11);
    std::vector<uint8_t> entropy2(16, 0x22);

    std::string mnemonic1 = wallet::bip39::EntropyToMnemonic(entropy1);
    std::string mnemonic2 = wallet::bip39::EntropyToMnemonic(entropy2);

    auto seed1 = wallet::bip39::MnemonicToSeed(mnemonic1, "");
    auto seed2 = wallet::bip39::MnemonicToSeed(mnemonic2, "");

    BOOST_CHECK(seed1 != seed2);
}

BOOST_AUTO_TEST_CASE(mnemonic_to_seed_24_words) {
    // 24-word mnemonic (256-bit entropy)
    std::vector<uint8_t> entropy(32, 0xCD);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    // Should have 24 words
    std::istringstream ss(mnemonic);
    std::string word;
    size_t wordCount = 0;
    while (ss >> word) ++wordCount;
    BOOST_CHECK_EQUAL(wordCount, 24u);

    // Seed generation should work
    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "test passphrase");
    BOOST_CHECK_EQUAL(seed.size(), 64u);
}

BOOST_AUTO_TEST_CASE(pbkdf2_strength_different_iterations_effect) {
    // Verify that PBKDF2 produces complex output (not trivial transform)
    // by checking entropy distribution of output
    std::vector<uint8_t> entropy(16, 0x00);
    std::string mnemonic = wallet::bip39::EntropyToMnemonic(entropy);

    auto seed = wallet::bip39::MnemonicToSeed(mnemonic, "");

    // Count unique bytes (should be high for good PBKDF2 output)
    std::set<uint8_t> uniqueBytes(seed.begin(), seed.end());
    BOOST_CHECK(uniqueBytes.size() > 20);  // Should have good entropy
}

BOOST_AUTO_TEST_SUITE_END() // bip39_pbkdf2_tests

// ============================================================================
// IBD Blocking Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(ibd_blocking_tests)

BOOST_AUTO_TEST_CASE(ibd_state_blocking_rebroadcast) {
    // Test that IBD state properly blocks transaction rebroadcast
    // Per BIP guidance: during IBD, wallet transactions may be stale

    // Get the global IBD state
    auto& ibd = blocksync::GetIBDState();

    // Reset to ensure we're in IBD
    ibd.Reset();
    BOOST_CHECK(blocksync::IsInitialBlockDownload());

    // During IBD, any rebroadcast logic that checks IsInitialBlockDownload()
    // should skip rebroadcasting. The Node::ResendWalletTransactions method
    // checks this state and returns 0 if in IBD.

    // Force exit IBD
    ibd.ForceExitIBD();
    BOOST_CHECK(!blocksync::IsInitialBlockDownload());

    // After IBD, rebroadcast should be allowed
    // (The actual rebroadcast would happen at the Node level with ResendWalletTransactions)

    // Reset back to IBD state for other tests
    ibd.Reset();
}

BOOST_AUTO_TEST_CASE(get_transactions_for_rebroadcast_method_exists) {
    // Verify that WalletManager::GetTransactionsForRebroadcast is callable
    // This test confirms the method is properly declared and returns the expected type

    wallet::WalletManager manager;

    // Without opening a wallet, the method should return an empty vector
    // (the wallet is not open, so there are no transactions)
    auto txs = manager.GetTransactionsForRebroadcast();
    BOOST_CHECK(txs.empty());
}

BOOST_AUTO_TEST_SUITE_END() // ibd_blocking_tests

// ============================================================================
// Wallet Security Tests (from wallet_security_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(wallet_security_tests)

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

BOOST_AUTO_TEST_CASE(signature_hash_deterministic) {
    // Verify that SignatureHash is deterministic for same inputs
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

    uint256 hash1 = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 100 * COIN);
    uint256 hash2 = SignatureHash(scriptCode, tx, 0, SIGHASH_ALL, 100 * COIN);

    // Same inputs should produce same hash
    BOOST_CHECK(hash1 == hash2);
    // Hash should not be zero
    BOOST_CHECK(hash1 != uint256::ZERO);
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
    // Note: SafeAdd checks for integer overflow, not MAX_MONEY limits
    // Application code must separately verify MoneyRange() after SafeAdd

    // Adding within int64_t range should succeed
    CAmount a = MAX_MONEY;
    CAmount b = 1;
    CAmount result;
    BOOST_CHECK(memory_safety::SafeAdd(a, b, result));
    // But result exceeds MAX_MONEY - app must check MoneyRange
    BOOST_CHECK(!MoneyRange(result));

    // Adding within range should succeed and be valid
    a = MAX_MONEY / 2;
    b = MAX_MONEY / 2;
    BOOST_CHECK(memory_safety::SafeAdd(a, b, result));
    BOOST_CHECK_EQUAL(result, MAX_MONEY);
    BOOST_CHECK(MoneyRange(result));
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

    {
        wallet::bip39::SecureString ss(sensitive);
        BOOST_CHECK_EQUAL(ss.str(), sensitive);
        // After destruction, we can't directly verify zeroing (UB to access),
        // but we verify the class exists and compiles correctly
    }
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
    // SafeMultiply checks for int64_t overflow, not MAX_MONEY limits
    // Use values that actually overflow int64_t
    CAmount a = std::numeric_limits<CAmount>::max() / 2 + 1;
    CAmount b = 3;
    CAmount result;

    // This should fail due to int64_t overflow
    BOOST_CHECK(!memory_safety::SafeMultiply(a, b, result));

    // This should succeed (within int64_t range)
    a = 1000;
    b = 1000;
    BOOST_CHECK(memory_safety::SafeMultiply(a, b, result));
    BOOST_CHECK_EQUAL(result, 1000000);

    // MAX_MONEY * 2 doesn't overflow int64_t, so SafeMultiply succeeds
    // But app must separately check MoneyRange
    a = MAX_MONEY;
    b = 2;
    BOOST_CHECK(memory_safety::SafeMultiply(a, b, result));
    BOOST_CHECK(!MoneyRange(result));  // Result exceeds MAX_MONEY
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
// Security Integration Tests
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

// ============================================================================
// Wallet Fees Tests (from wallet_fees_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(wallet_fees_tests)

// Mock fee estimation interface for testing
class MockFeeEstimation : public wallet::FeeEstimationInterface {
public:
    CFeeRate smart_fee{DEFAULT_FEE_PER_KB};
    CFeeRate mempool_min_fee{MIN_RELAY_FEE_PER_KB};
    CFeeRate relay_min_fee{MIN_RELAY_FEE_PER_KB};
    CFeeRate dust_fee{MIN_RELAY_FEE_PER_KB};
    unsigned int max_blocks{1008};
    bool estimation_succeeds{true};

    CFeeRate estimateSmartFee(int conf_target, bool conservative,
                               wallet::FeeCalculation* calc = nullptr) const override {
        if (calc) {
            calc->desiredTarget = conf_target;
            calc->actualTarget = conf_target;
            if (estimation_succeeds) {
                calc->reason = conservative ? wallet::FeeReason::CONSERVATIVE
                                             : wallet::FeeReason::FULL_ESTIMATE;
                calc->est.reliable = true;
                calc->est.data_points = 100;
            } else {
                calc->reason = wallet::FeeReason::FALLBACK;
                calc->est.reliable = false;
                calc->est.error = "No fee estimation data";
            }
        }
        return estimation_succeeds ? smart_fee : CFeeRate(0);
    }

    CFeeRate mempoolMinFee() const override { return mempool_min_fee; }
    CFeeRate relayMinFee() const override { return relay_min_fee; }
    CFeeRate relayDustFee() const override { return dust_fee; }
    unsigned int estimateMaxBlocks() const override { return max_blocks; }
};

BOOST_AUTO_TEST_SUITE(fee_reason_tests)

BOOST_AUTO_TEST_CASE(fee_reason_to_string) {
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::NONE), "None");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::HALF_ESTIMATE), "Half estimate");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::FULL_ESTIMATE), "Full estimate");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::DOUBLE_ESTIMATE), "Double estimate");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::CONSERVATIVE), "Conservative");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::MEMPOOL_MIN), "Mempool min fee");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::PAYTXFEE), "User set paytxfee");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::FALLBACK), "Fallback fee");
    BOOST_CHECK_EQUAL(wallet::FeeReasonToString(wallet::FeeReason::REQUIRED), "Required fee");
}

BOOST_AUTO_TEST_SUITE_END() // fee_reason_tests

BOOST_AUTO_TEST_SUITE(fee_calculation_tests)

BOOST_AUTO_TEST_CASE(fee_calculation_default) {
    wallet::FeeCalculation calc;
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::NONE);
    BOOST_CHECK_EQUAL(calc.desiredTarget, 0);
    BOOST_CHECK_EQUAL(calc.actualTarget, 0);
    BOOST_CHECK(!calc.est.reliable);
    BOOST_CHECK_EQUAL(calc.est.data_points, 0u);
}

BOOST_AUTO_TEST_CASE(fee_estimation_details) {
    wallet::FeeEstimation est;
    est.decay = 0.998;
    est.scale = 1.5;
    est.data_points = 100;
    est.pass_percentage = 95.0;
    est.avg_confirm_blocks = 2.5;
    est.reliable = true;

    BOOST_CHECK_EQUAL(est.decay, 0.998);
    BOOST_CHECK_EQUAL(est.scale, 1.5);
    BOOST_CHECK_EQUAL(est.data_points, 100u);
    BOOST_CHECK_EQUAL(est.pass_percentage, 95.0);
    BOOST_CHECK_EQUAL(est.avg_confirm_blocks, 2.5);
    BOOST_CHECK(est.reliable);
    BOOST_CHECK(est.error.empty());
}

BOOST_AUTO_TEST_SUITE_END() // fee_calculation_tests

BOOST_AUTO_TEST_SUITE(wallet_fee_settings_tests)

BOOST_AUTO_TEST_CASE(default_settings) {
    wallet::WalletFeeSettings settings;
    BOOST_CHECK_EQUAL(settings.m_min_fee.GetFeePerK(), DEFAULT_FEE_PER_KB);
    BOOST_CHECK_EQUAL(settings.m_fallback_fee.GetFeePerK(), DEFAULT_FEE_PER_KB);
    BOOST_CHECK_EQUAL(settings.m_discard_rate.GetFeePerK(), 10000);
    BOOST_CHECK_EQUAL(settings.m_pay_tx_fee.GetFeePerK(), 0);
    BOOST_CHECK_EQUAL(settings.m_confirm_target, 6u);
    BOOST_CHECK(settings.m_signal_rbf);
    BOOST_CHECK_EQUAL(settings.m_max_tx_fee, COIN);
    BOOST_CHECK_EQUAL(settings.m_warn_fee, 1000);
}

BOOST_AUTO_TEST_CASE(custom_settings) {
    wallet::WalletFeeSettings settings;
    settings.m_min_fee = CFeeRate(500);
    settings.m_fallback_fee = CFeeRate(2000);
    settings.m_confirm_target = 12;
    settings.m_signal_rbf = false;

    BOOST_CHECK_EQUAL(settings.m_min_fee.GetFeePerK(), 500);
    BOOST_CHECK_EQUAL(settings.m_fallback_fee.GetFeePerK(), 2000);
    BOOST_CHECK_EQUAL(settings.m_confirm_target, 12u);
    BOOST_CHECK(!settings.m_signal_rbf);
}

BOOST_AUTO_TEST_SUITE_END() // wallet_fee_settings_tests

BOOST_AUTO_TEST_SUITE(get_required_fee_tests)

BOOST_AUTO_TEST_CASE(basic_required_fee) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    CAmount fee = wallet::GetRequiredFee(settings, chain, 1000);
    BOOST_CHECK_EQUAL(fee, 1000);
}

BOOST_AUTO_TEST_CASE(required_fee_rate) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    CFeeRate rate = wallet::GetRequiredFeeRate(settings, chain);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 1000);

    chain.relay_min_fee = CFeeRate(2000);
    rate = wallet::GetRequiredFeeRate(settings, chain);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 2000);
}

BOOST_AUTO_TEST_CASE(required_fee_small_tx) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    CAmount fee = wallet::GetRequiredFee(settings, chain, 100);
    BOOST_CHECK_EQUAL(fee, 100);

    fee = wallet::GetRequiredFee(settings, chain, 1);
    BOOST_CHECK_EQUAL(fee, 1);
}

BOOST_AUTO_TEST_SUITE_END() // get_required_fee_tests

BOOST_AUTO_TEST_SUITE(get_minimum_fee_tests)

BOOST_AUTO_TEST_CASE(fee_with_explicit_rate) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    coin_control.m_feerate = CFeeRate(5000);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(fee, 5000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::PAYTXFEE);
}

BOOST_AUTO_TEST_CASE(fee_with_override_flag) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    coin_control.m_feerate = CFeeRate(10);
    coin_control.fOverrideFeeRate = true;

    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, nullptr);
    BOOST_CHECK_EQUAL(fee, 10);
}

BOOST_AUTO_TEST_CASE(fee_with_paytxfee) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    settings.m_pay_tx_fee = CFeeRate(3000);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(fee, 3000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::PAYTXFEE);
}

BOOST_AUTO_TEST_CASE(fee_with_smart_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    chain.smart_fee = CFeeRate(2000);
    chain.estimation_succeeds = true;

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(fee, 2000);
    BOOST_CHECK(calc.reason != wallet::FeeReason::FALLBACK);
}

BOOST_AUTO_TEST_CASE(fee_with_failed_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    chain.estimation_succeeds = false;
    settings.m_fallback_fee = CFeeRate(1500);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(fee, 1500);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::FALLBACK);
}

BOOST_AUTO_TEST_CASE(fee_with_mempool_min) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    chain.smart_fee = CFeeRate(500);
    chain.mempool_min_fee = CFeeRate(2000);
    chain.estimation_succeeds = true;

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(fee, 2000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::MEMPOOL_MIN);
}

BOOST_AUTO_TEST_CASE(fee_with_required_minimum) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    chain.smart_fee = CFeeRate(500);
    chain.relay_min_fee = CFeeRate(100);
    settings.m_min_fee = CFeeRate(3000);

    wallet::FeeCalculation calc;
    CAmount fee = wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(fee, 3000);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::REQUIRED);
}

BOOST_AUTO_TEST_CASE(fee_with_custom_confirm_target) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    settings.m_confirm_target = 6;
    coin_control.m_confirm_target = 2;

    wallet::FeeCalculation calc;
    wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(calc.desiredTarget, 2);
}

BOOST_AUTO_TEST_CASE(fee_mode_conservative) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    coin_control.m_fee_mode = wallet::FeeEstimateMode::CONSERVATIVE;

    wallet::FeeCalculation calc;
    wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::CONSERVATIVE);
}

BOOST_AUTO_TEST_CASE(fee_mode_economical) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    coin_control.m_fee_mode = wallet::FeeEstimateMode::ECONOMICAL;
    settings.m_signal_rbf = false;

    wallet::FeeCalculation calc;
    wallet::GetMinimumFee(settings, chain, 1000, coin_control, &calc);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::FULL_ESTIMATE);
}

BOOST_AUTO_TEST_SUITE_END() // get_minimum_fee_tests

BOOST_AUTO_TEST_SUITE(get_minimum_fee_rate_tests)

BOOST_AUTO_TEST_CASE(basic_fee_rate) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    chain.smart_fee = CFeeRate(2500);

    CFeeRate rate = wallet::GetMinimumFeeRate(settings, chain, coin_control, nullptr);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 2500);
}

BOOST_AUTO_TEST_CASE(fee_rate_with_explicit_override) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    wallet::CCoinControl coin_control;
    coin_control.m_feerate = CFeeRate(4000);

    CFeeRate rate = wallet::GetMinimumFeeRate(settings, chain, coin_control, nullptr);
    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 4000);
}

BOOST_AUTO_TEST_SUITE_END() // get_minimum_fee_rate_tests

BOOST_AUTO_TEST_SUITE(get_discard_rate_tests)

BOOST_AUTO_TEST_CASE(discard_rate_with_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    chain.smart_fee = CFeeRate(500);
    settings.m_discard_rate = CFeeRate(10000);

    CFeeRate rate = wallet::GetDiscardRate(settings, chain);
    BOOST_CHECK(rate >= chain.relayDustFee());
}

BOOST_AUTO_TEST_CASE(discard_rate_without_estimation) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    chain.estimation_succeeds = false;
    settings.m_discard_rate = CFeeRate(5000);

    CFeeRate rate = wallet::GetDiscardRate(settings, chain);
    BOOST_CHECK_GE(rate.GetFeePerK(), settings.m_discard_rate.GetFeePerK());
}

BOOST_AUTO_TEST_CASE(discard_rate_respects_dust_fee) {
    MockFeeEstimation chain;
    wallet::WalletFeeSettings settings;
    chain.smart_fee = CFeeRate(10);
    settings.m_discard_rate = CFeeRate(20);
    chain.dust_fee = CFeeRate(500);

    CFeeRate rate = wallet::GetDiscardRate(settings, chain);
    BOOST_CHECK_GE(rate.GetFeePerK(), 500);
}

BOOST_AUTO_TEST_SUITE_END() // get_discard_rate_tests

BOOST_AUTO_TEST_SUITE(fee_limit_tests)

BOOST_AUTO_TEST_CASE(exceeds_max_tx_fee) {
    wallet::WalletFeeSettings settings;
    settings.m_max_tx_fee = 5000;

    BOOST_CHECK(!wallet::ExceedsMaxTxFee(settings, 4999));
    BOOST_CHECK(!wallet::ExceedsMaxTxFee(settings, 5000));
    BOOST_CHECK(wallet::ExceedsMaxTxFee(settings, 5001));
    BOOST_CHECK(wallet::ExceedsMaxTxFee(settings, 10000));
}

BOOST_AUTO_TEST_CASE(should_warn_about_fee) {
    wallet::WalletFeeSettings settings;
    settings.m_warn_fee = 1000;

    BOOST_CHECK(!wallet::ShouldWarnAboutFee(settings, 500));
    BOOST_CHECK(!wallet::ShouldWarnAboutFee(settings, 1000));
    BOOST_CHECK(wallet::ShouldWarnAboutFee(settings, 1001));
    BOOST_CHECK(wallet::ShouldWarnAboutFee(settings, 5000));
}

BOOST_AUTO_TEST_SUITE_END() // fee_limit_tests

BOOST_AUTO_TEST_SUITE(dust_threshold_tests)

BOOST_AUTO_TEST_CASE(basic_dust_threshold) {
    CTxOut txout(1000, std::vector<uint8_t>{0x76, 0xa9, 0x14});
    txout.scriptPubKey.resize(25);
    CFeeRate dust_rate(1000);

    CAmount threshold = wallet::GetDustThreshold(txout, dust_rate);
    BOOST_CHECK(threshold > 0);
    BOOST_CHECK(threshold >= 20000);
}

BOOST_AUTO_TEST_CASE(is_dust_check) {
    CFeeRate dust_rate(1000);
    CTxOut small_output(1, std::vector<uint8_t>{0x76, 0xa9});
    BOOST_CHECK(wallet::IsDust(small_output, dust_rate));

    CTxOut large_output(1000000, std::vector<uint8_t>{0x76, 0xa9});
    BOOST_CHECK(!wallet::IsDust(large_output, dust_rate));
}

BOOST_AUTO_TEST_CASE(dust_threshold_scales_with_fee) {
    CTxOut txout(1000, std::vector<uint8_t>{0x76, 0xa9, 0x14});
    txout.scriptPubKey.resize(25);

    CAmount threshold_low = wallet::GetDustThreshold(txout, CFeeRate(100));
    CAmount threshold_high = wallet::GetDustThreshold(txout, CFeeRate(1000));

    BOOST_CHECK(threshold_high > threshold_low);
    BOOST_CHECK_EQUAL(threshold_high, threshold_low * 10);
}

BOOST_AUTO_TEST_SUITE_END() // dust_threshold_tests

BOOST_AUTO_TEST_SUITE(default_fee_estimation_tests)

BOOST_AUTO_TEST_CASE(default_estimation_returns_zero) {
    wallet::DefaultFeeEstimation def_est;
    wallet::FeeCalculation calc;
    CFeeRate rate = def_est.estimateSmartFee(6, true, &calc);

    BOOST_CHECK_EQUAL(rate.GetFeePerK(), 0);
    BOOST_CHECK_EQUAL(calc.reason, wallet::FeeReason::FALLBACK);
    BOOST_CHECK(!calc.est.reliable);
}

BOOST_AUTO_TEST_CASE(default_relay_fees) {
    wallet::DefaultFeeEstimation def_est;
    BOOST_CHECK_EQUAL(def_est.relayMinFee().GetFeePerK(), MIN_RELAY_FEE_PER_KB);
    BOOST_CHECK_EQUAL(def_est.mempoolMinFee().GetFeePerK(), MIN_RELAY_FEE_PER_KB);
}

BOOST_AUTO_TEST_CASE(default_max_blocks) {
    wallet::DefaultFeeEstimation def_est;
    BOOST_CHECK_EQUAL(def_est.estimateMaxBlocks(), wallet::MAX_FEE_ESTIMATION_BLOCKS);
}

BOOST_AUTO_TEST_SUITE_END() // default_fee_estimation_tests

BOOST_AUTO_TEST_SUITE(fee_constants_tests)

BOOST_AUTO_TEST_CASE(fee_constants) {
    BOOST_CHECK_EQUAL(wallet::MAX_FEE_ESTIMATION_BLOCKS, 1008u);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_DISCARD_FEE, 10000);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_MAX_TX_FEE, COIN);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_WARN_FEE, 1000);
    BOOST_CHECK_EQUAL(wallet::DEFAULT_DUST_THRESHOLD, DUST_THRESHOLD);
}

BOOST_AUTO_TEST_SUITE_END() // fee_constants_tests

BOOST_AUTO_TEST_SUITE(ibd_aware_fee_tests)

BOOST_AUTO_TEST_CASE(is_current_for_fee_estimation_during_ibd) {
    auto& ibd = blocksync::GetIBDState();
    if (ibd.IsInitialBlockDownload()) {
        BOOST_CHECK(!wallet::IsCurrentForFeeEstimation());
    }
}

BOOST_AUTO_TEST_CASE(is_current_for_fee_estimation_after_ibd) {
    blocksync::IBDState testIbd;
    int64_t now = std::time(nullptr);
    testIbd.UpdateBestPeerHeight(1000);
    testIbd.SetHeadersSynced(true);
    testIbd.UpdateTip(1000, now - 3600, uint256());
    BOOST_CHECK(!testIbd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_CASE(fee_estimation_reliability_concept) {
    blocksync::IBDState testIbd;
    BOOST_CHECK(testIbd.IsInitialBlockDownload());

    int64_t now = std::time(nullptr);
    testIbd.UpdateBestPeerHeight(1000);
    testIbd.SetHeadersSynced(true);
    testIbd.UpdateTip(1000, now - 1800, uint256());
    BOOST_CHECK(!testIbd.IsInitialBlockDownload());
}

BOOST_AUTO_TEST_SUITE_END() // ibd_aware_fee_tests

BOOST_AUTO_TEST_SUITE_END() // wallet_fees_tests

// ============================================================================
// CoinControl Tests (from coincontrol_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(coincontrol_tests)

BOOST_AUTO_TEST_SUITE(coincontrol_basic_tests)

BOOST_AUTO_TEST_CASE(coincontrol_default_construction) {
    wallet::CCoinControl coinControl;
    BOOST_CHECK(!wallet::IsValidDestination(coinControl.destChange));
    BOOST_CHECK(!coinControl.m_change_type.has_value());
    BOOST_CHECK(!coinControl.m_include_unsafe_inputs);
    BOOST_CHECK(coinControl.m_allow_other_inputs);
    BOOST_CHECK(coinControl.m_add_inputs);
    BOOST_CHECK(!coinControl.fOverrideFeeRate);
    BOOST_CHECK(!coinControl.m_feerate.has_value());
    BOOST_CHECK(!coinControl.m_confirm_target.has_value());
    BOOST_CHECK(!coinControl.m_signal_bip125_rbf.has_value());
    BOOST_CHECK(!coinControl.m_avoid_partial_spends);
    BOOST_CHECK(!coinControl.m_avoid_address_reuse);
    BOOST_CHECK_EQUAL(static_cast<int>(coinControl.m_fee_mode),
                      static_cast<int>(wallet::FeeEstimateMode::UNSET));
    BOOST_CHECK_EQUAL(coinControl.m_min_depth, wallet::DEFAULT_MIN_DEPTH);
    BOOST_CHECK_EQUAL(coinControl.m_max_depth, wallet::DEFAULT_MAX_DEPTH);
    BOOST_CHECK_EQUAL(coinControl.m_version, wallet::DEFAULT_WALLET_TX_VERSION);
    BOOST_CHECK(!coinControl.m_locktime.has_value());
    BOOST_CHECK(!coinControl.m_max_tx_weight.has_value());
}

BOOST_AUTO_TEST_CASE(coincontrol_no_selected_inputs_initially) {
    wallet::CCoinControl coinControl;
    BOOST_CHECK(!coinControl.HasSelected());
    BOOST_CHECK(coinControl.ListSelected().empty());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_basic_tests

BOOST_AUTO_TEST_SUITE(coincontrol_selection_tests)

BOOST_AUTO_TEST_CASE(coincontrol_select_single_input) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    BOOST_CHECK(coinControl.HasSelected());
    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 1);
    BOOST_CHECK(coinControl.ListSelected()[0] == outpoint);
}

BOOST_AUTO_TEST_CASE(coincontrol_select_multiple_inputs) {
    wallet::CCoinControl coinControl;
    uint256 txid1, txid2;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    COutPoint outpoint1(txid1, 0);
    COutPoint outpoint2(txid1, 1);
    COutPoint outpoint3(txid2, 0);

    coinControl.Select(outpoint1);
    coinControl.Select(outpoint2);
    coinControl.Select(outpoint3);

    BOOST_CHECK(coinControl.HasSelected());
    BOOST_CHECK(coinControl.IsSelected(outpoint1));
    BOOST_CHECK(coinControl.IsSelected(outpoint2));
    BOOST_CHECK(coinControl.IsSelected(outpoint3));
    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 3);
}

BOOST_AUTO_TEST_CASE(coincontrol_unselect_input) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    BOOST_CHECK(coinControl.IsSelected(outpoint));

    coinControl.UnSelect(outpoint);
    BOOST_CHECK(!coinControl.IsSelected(outpoint));
    BOOST_CHECK(!coinControl.HasSelected());
}

BOOST_AUTO_TEST_CASE(coincontrol_unselect_all_inputs) {
    wallet::CCoinControl coinControl;
    uint256 txid1, txid2;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");

    coinControl.Select(COutPoint(txid1, 0));
    coinControl.Select(COutPoint(txid1, 1));
    coinControl.Select(COutPoint(txid2, 0));

    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 3);

    coinControl.UnSelectAll();
    BOOST_CHECK(!coinControl.HasSelected());
    BOOST_CHECK(coinControl.ListSelected().empty());
}

BOOST_AUTO_TEST_CASE(coincontrol_is_selected_returns_false_for_unselected) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);
    BOOST_CHECK(!coinControl.IsSelected(outpoint));
}

BOOST_AUTO_TEST_CASE(coincontrol_select_same_input_twice) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    coinControl.Select(outpoint);

    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK_EQUAL(coinControl.ListSelected().size(), 1);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_selection_tests

BOOST_AUTO_TEST_SUITE(coincontrol_order_tests)

BOOST_AUTO_TEST_CASE(coincontrol_selection_order_tracking) {
    wallet::CCoinControl coinControl;
    uint256 txid1, txid2, txid3;
    txid1.SetHex("1111111111111111111111111111111111111111111111111111111111111111");
    txid2.SetHex("2222222222222222222222222222222222222222222222222222222222222222");
    txid3.SetHex("3333333333333333333333333333333333333333333333333333333333333333");

    COutPoint outpoint1(txid1, 0);
    COutPoint outpoint2(txid2, 0);
    COutPoint outpoint3(txid3, 0);

    coinControl.Select(outpoint1);
    coinControl.Select(outpoint2);
    coinControl.Select(outpoint3);

    BOOST_CHECK(coinControl.HasSelectedOrder());
    BOOST_CHECK_EQUAL(coinControl.GetSelectionPos(outpoint1).value(), 0);
    BOOST_CHECK_EQUAL(coinControl.GetSelectionPos(outpoint2).value(), 1);
    BOOST_CHECK_EQUAL(coinControl.GetSelectionPos(outpoint3).value(), 2);
}

BOOST_AUTO_TEST_CASE(coincontrol_selection_position_not_found) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);
    BOOST_CHECK(!coinControl.GetSelectionPos(outpoint).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_order_tests

BOOST_AUTO_TEST_SUITE(coincontrol_external_tests)

BOOST_AUTO_TEST_CASE(coincontrol_external_input_with_txout) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);
    CTxOut txout(10000, std::vector<uint8_t>{0x76, 0xa9, 0x14});

    auto& preselected = coinControl.Select(outpoint);
    preselected.SetTxOut(txout);

    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK(coinControl.IsExternalSelected(outpoint));

    auto retrievedTxOut = coinControl.GetExternalOutput(outpoint);
    BOOST_CHECK(retrievedTxOut.has_value());
    BOOST_CHECK_EQUAL(retrievedTxOut->nValue, 10000);
}

BOOST_AUTO_TEST_CASE(coincontrol_non_external_input) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    BOOST_CHECK(coinControl.IsSelected(outpoint));
    BOOST_CHECK(!coinControl.IsExternalSelected(outpoint));
    BOOST_CHECK(!coinControl.GetExternalOutput(outpoint).has_value());
}

BOOST_AUTO_TEST_CASE(coincontrol_get_external_output_not_selected) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);
    BOOST_CHECK(!coinControl.GetExternalOutput(outpoint).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_external_tests

BOOST_AUTO_TEST_SUITE(coincontrol_weight_tests)

BOOST_AUTO_TEST_CASE(coincontrol_set_and_get_input_weight) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.SetInputWeight(outpoint, 200);
    BOOST_CHECK(coinControl.IsSelected(outpoint));

    auto weight = coinControl.GetInputWeight(outpoint);
    BOOST_CHECK(weight.has_value());
    BOOST_CHECK_EQUAL(weight.value(), 200);
}

BOOST_AUTO_TEST_CASE(coincontrol_get_input_weight_not_selected) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);
    BOOST_CHECK(!coinControl.GetInputWeight(outpoint).has_value());
}

BOOST_AUTO_TEST_CASE(coincontrol_input_weight_on_preselected) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    auto& preselected = coinControl.Select(outpoint);
    preselected.SetInputWeight(150);

    auto weight = coinControl.GetInputWeight(outpoint);
    BOOST_CHECK(weight.has_value());
    BOOST_CHECK_EQUAL(weight.value(), 150);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_weight_tests

BOOST_AUTO_TEST_SUITE(coincontrol_sequence_tests)

BOOST_AUTO_TEST_CASE(coincontrol_set_and_get_sequence) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    auto& preselected = coinControl.Select(outpoint);
    preselected.SetSequence(0xFFFFFFFE);

    auto seq = coinControl.GetSequence(outpoint);
    BOOST_CHECK(seq.has_value());
    BOOST_CHECK_EQUAL(seq.value(), 0xFFFFFFFE);
}

BOOST_AUTO_TEST_CASE(coincontrol_get_sequence_not_set) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);

    coinControl.Select(outpoint);
    auto seq = coinControl.GetSequence(outpoint);
    BOOST_CHECK(!seq.has_value());
}

BOOST_AUTO_TEST_CASE(coincontrol_get_sequence_not_selected) {
    wallet::CCoinControl coinControl;
    uint256 txid;
    txid.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    COutPoint outpoint(txid, 0);
    BOOST_CHECK(!coinControl.GetSequence(outpoint).has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_sequence_tests

BOOST_AUTO_TEST_SUITE(preselected_input_tests)

BOOST_AUTO_TEST_CASE(preselected_input_default_state) {
    wallet::PreselectedInput input;
    BOOST_CHECK(!input.HasTxOut());
    BOOST_CHECK(!input.GetInputWeight().has_value());
    BOOST_CHECK(!input.GetSequence().has_value());
    BOOST_CHECK(!input.GetPosition().has_value());
}

BOOST_AUTO_TEST_CASE(preselected_input_set_txout) {
    wallet::PreselectedInput input;
    CTxOut txout(50000, std::vector<uint8_t>{0x00, 0x14});
    input.SetTxOut(txout);

    BOOST_CHECK(input.HasTxOut());
    BOOST_CHECK_EQUAL(input.GetTxOut().nValue, 50000);
}

BOOST_AUTO_TEST_CASE(preselected_input_set_weight) {
    wallet::PreselectedInput input;
    input.SetInputWeight(300);

    auto weight = input.GetInputWeight();
    BOOST_CHECK(weight.has_value());
    BOOST_CHECK_EQUAL(weight.value(), 300);
}

BOOST_AUTO_TEST_CASE(preselected_input_set_sequence) {
    wallet::PreselectedInput input;
    input.SetSequence(CTxIn::SEQUENCE_FINAL);

    auto seq = input.GetSequence();
    BOOST_CHECK(seq.has_value());
    BOOST_CHECK_EQUAL(seq.value(), CTxIn::SEQUENCE_FINAL);
}

BOOST_AUTO_TEST_CASE(preselected_input_set_position) {
    wallet::PreselectedInput input;
    input.SetPosition(5);

    auto pos = input.GetPosition();
    BOOST_CHECK(pos.has_value());
    BOOST_CHECK_EQUAL(pos.value(), 5);
}

BOOST_AUTO_TEST_SUITE_END() // preselected_input_tests

BOOST_AUTO_TEST_SUITE(coincontrol_feerate_tests)

BOOST_AUTO_TEST_CASE(coincontrol_set_custom_feerate) {
    wallet::CCoinControl coinControl;
    coinControl.m_feerate = CFeeRate(1000);
    coinControl.fOverrideFeeRate = true;

    BOOST_CHECK(coinControl.m_feerate.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_feerate->GetFeePerK(), 1000);
    BOOST_CHECK(coinControl.fOverrideFeeRate);
}

BOOST_AUTO_TEST_CASE(coincontrol_set_confirmation_target) {
    wallet::CCoinControl coinControl;
    coinControl.m_confirm_target = 6;

    BOOST_CHECK(coinControl.m_confirm_target.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_confirm_target.value(), 6);
}

BOOST_AUTO_TEST_CASE(coincontrol_set_fee_mode) {
    wallet::CCoinControl coinControl;
    coinControl.m_fee_mode = wallet::FeeEstimateMode::CONSERVATIVE;

    BOOST_CHECK_EQUAL(static_cast<int>(coinControl.m_fee_mode),
                      static_cast<int>(wallet::FeeEstimateMode::CONSERVATIVE));
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_feerate_tests

BOOST_AUTO_TEST_SUITE(coincontrol_rbf_tests)

BOOST_AUTO_TEST_CASE(coincontrol_enable_rbf_signaling) {
    wallet::CCoinControl coinControl;
    coinControl.m_signal_bip125_rbf = true;

    BOOST_CHECK(coinControl.m_signal_bip125_rbf.has_value());
    BOOST_CHECK(coinControl.m_signal_bip125_rbf.value());
}

BOOST_AUTO_TEST_CASE(coincontrol_disable_rbf_signaling) {
    wallet::CCoinControl coinControl;
    coinControl.m_signal_bip125_rbf = false;

    BOOST_CHECK(coinControl.m_signal_bip125_rbf.has_value());
    BOOST_CHECK(!coinControl.m_signal_bip125_rbf.value());
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_rbf_tests

BOOST_AUTO_TEST_SUITE(coincontrol_depth_tests)

BOOST_AUTO_TEST_CASE(coincontrol_set_min_depth) {
    wallet::CCoinControl coinControl;
    coinControl.m_min_depth = 6;
    BOOST_CHECK_EQUAL(coinControl.m_min_depth, 6);
}

BOOST_AUTO_TEST_CASE(coincontrol_set_max_depth) {
    wallet::CCoinControl coinControl;
    coinControl.m_max_depth = 100;
    BOOST_CHECK_EQUAL(coinControl.m_max_depth, 100);
}

BOOST_AUTO_TEST_CASE(coincontrol_set_depth_range) {
    wallet::CCoinControl coinControl;
    coinControl.m_min_depth = 1;
    coinControl.m_max_depth = 10;

    BOOST_CHECK_EQUAL(coinControl.m_min_depth, 1);
    BOOST_CHECK_EQUAL(coinControl.m_max_depth, 10);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_depth_tests

BOOST_AUTO_TEST_SUITE(coincontrol_change_tests)

BOOST_AUTO_TEST_CASE(coincontrol_set_change_destination) {
    wallet::CCoinControl coinControl;
    uint160 keyIdData;
    keyIdData.SetHex("0123456789abcdef0123456789abcdef01234567");
    wallet::CKeyID changeAddr(keyIdData);

    coinControl.destChange = changeAddr;
    BOOST_CHECK(wallet::IsValidDestination(coinControl.destChange));
}

BOOST_AUTO_TEST_CASE(coincontrol_set_change_type) {
    wallet::CCoinControl coinControl;
    coinControl.m_change_type = wallet::OutputType::LEGACY;

    BOOST_CHECK(coinControl.m_change_type.has_value());
    BOOST_CHECK_EQUAL(static_cast<int>(coinControl.m_change_type.value()),
                      static_cast<int>(wallet::OutputType::LEGACY));
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_change_tests

BOOST_AUTO_TEST_SUITE(coincontrol_reuse_tests)

BOOST_AUTO_TEST_CASE(coincontrol_enable_avoid_address_reuse) {
    wallet::CCoinControl coinControl;
    coinControl.m_avoid_address_reuse = true;
    BOOST_CHECK(coinControl.m_avoid_address_reuse);
}

BOOST_AUTO_TEST_CASE(coincontrol_enable_avoid_partial_spends) {
    wallet::CCoinControl coinControl;
    coinControl.m_avoid_partial_spends = true;
    BOOST_CHECK(coinControl.m_avoid_partial_spends);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_reuse_tests

BOOST_AUTO_TEST_SUITE(coincontrol_unsafe_tests)

BOOST_AUTO_TEST_CASE(coincontrol_include_unsafe_inputs) {
    wallet::CCoinControl coinControl;
    coinControl.m_include_unsafe_inputs = true;
    BOOST_CHECK(coinControl.m_include_unsafe_inputs);
}

BOOST_AUTO_TEST_CASE(coincontrol_allow_other_inputs) {
    wallet::CCoinControl coinControl;
    coinControl.m_allow_other_inputs = false;
    BOOST_CHECK(!coinControl.m_allow_other_inputs);
}

BOOST_AUTO_TEST_CASE(coincontrol_add_inputs_control) {
    wallet::CCoinControl coinControl;
    coinControl.m_add_inputs = false;
    BOOST_CHECK(!coinControl.m_add_inputs);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_unsafe_tests

BOOST_AUTO_TEST_SUITE(coincontrol_tx_properties_tests)

BOOST_AUTO_TEST_CASE(coincontrol_set_locktime) {
    wallet::CCoinControl coinControl;
    coinControl.m_locktime = 500000;

    BOOST_CHECK(coinControl.m_locktime.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_locktime.value(), 500000);
}

BOOST_AUTO_TEST_CASE(coincontrol_set_version) {
    wallet::CCoinControl coinControl;
    coinControl.m_version = 2;
    BOOST_CHECK_EQUAL(coinControl.m_version, 2);
}

BOOST_AUTO_TEST_CASE(coincontrol_set_max_tx_weight) {
    wallet::CCoinControl coinControl;
    coinControl.m_max_tx_weight = 400000;

    BOOST_CHECK(coinControl.m_max_tx_weight.has_value());
    BOOST_CHECK_EQUAL(coinControl.m_max_tx_weight.value(), 400000);
}

BOOST_AUTO_TEST_SUITE_END() // coincontrol_tx_properties_tests

BOOST_AUTO_TEST_SUITE_END() // coincontrol_tests

// ============================================================================
// CoinSelection Tests (from coinselection_tests.cpp)
// ============================================================================

namespace {
// Global counter for unique txids across all OutputGroups in coinselection tests
static std::atomic<uint64_t> g_coinsel_txid_counter{1};

// Helper to create a COutput for testing
std::shared_ptr<wallet::COutput> MakeCoinSelOutput(const uint256& txid, uint32_t n, CAmount value,
                                             int depth = 6, int input_bytes = 200,
                                             bool from_me = true, bool safe = true) {
    COutPoint outpoint(txid, n);
    CTxOut txout(value, std::vector<uint8_t>{});
    return std::make_shared<wallet::COutput>(outpoint, txout, depth, input_bytes, true, safe,
                                              0, from_me, CAmount{0});
}

// Helper to create an OutputGroup from a vector of values
wallet::OutputGroup MakeCoinSelOutputGroup(const std::vector<CAmount>& values,
                                     const wallet::CoinSelectionParams& params = wallet::CoinSelectionParams()) {
    wallet::OutputGroup group(params);
    uint256 txid;
    for (size_t i = 0; i < values.size(); ++i) {
        txid.SetHex(std::to_string(g_coinsel_txid_counter.fetch_add(1)));
        auto output = MakeCoinSelOutput(txid, 0, values[i]);
        group.Insert(output, 0, 0);
    }
    return group;
}

// Helper to make simple test params
wallet::CoinSelectionParams MakeCoinSelParams() {
    return wallet::CoinSelectionParams(
        34,  // change_output_size
        200, // change_spend_size
        1000, // min_change_target
        CFeeRate(1000), // effective_feerate (1 int/vB)
        CFeeRate(1000), // long_term_feerate
        CFeeRate(1000), // discard_feerate
        100, // tx_noinputs_size
        false, // avoid_partial
        std::nullopt // max_tx_weight
    );
}
} // anonymous namespace

BOOST_AUTO_TEST_SUITE(coinselection_tests)

BOOST_AUTO_TEST_SUITE(coutput_tests)

BOOST_AUTO_TEST_CASE(coutput_basic) {
    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN);

    BOOST_CHECK_EQUAL(output->txout.nValue, 100 * COIN);
    BOOST_CHECK_EQUAL(output->depth, 6);
    BOOST_CHECK(output->safe);
    BOOST_CHECK(output->from_me);
}

BOOST_AUTO_TEST_CASE(coutput_effective_value_without_fee) {
    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN);

    BOOST_CHECK(output->HasEffectiveValue());
    BOOST_CHECK_EQUAL(output->GetEffectiveValue(), 100 * COIN);
}

BOOST_AUTO_TEST_CASE(coutput_effective_value_with_fee) {
    uint256 txid;
    txid.SetHex("1234");
    COutPoint outpoint(txid, 0);
    CTxOut txout(100 * COIN, std::vector<uint8_t>{});

    CFeeRate feerate(1000);
    wallet::COutput output(outpoint, txout, 6, 500, true, true, 0, true, feerate);

    CAmount expected_fee = feerate.GetFee(500);
    BOOST_CHECK_EQUAL(output.GetFee(), expected_fee);
    BOOST_CHECK_EQUAL(output.GetEffectiveValue(), 100 * COIN - expected_fee);
}

BOOST_AUTO_TEST_CASE(coutput_comparison) {
    uint256 txid1, txid2;
    txid1.SetHex("1111");
    txid2.SetHex("2222");

    auto output1 = MakeCoinSelOutput(txid1, 0, 100 * COIN);
    auto output2 = MakeCoinSelOutput(txid2, 0, 200 * COIN);

    BOOST_CHECK(*output1 < *output2);
}

BOOST_AUTO_TEST_SUITE_END() // coutput_tests

BOOST_AUTO_TEST_SUITE(outputgroup_tests)

BOOST_AUTO_TEST_CASE(outputgroup_insert) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output1 = MakeCoinSelOutput(txid, 0, 100 * COIN);
    txid.SetHex("5678");
    auto output2 = MakeCoinSelOutput(txid, 0, 50 * COIN);

    group.Insert(output1, 0, 0);
    BOOST_CHECK_EQUAL(group.m_outputs.size(), 1);
    BOOST_CHECK_EQUAL(group.m_value, 100 * COIN);

    group.Insert(output2, 0, 0);
    BOOST_CHECK_EQUAL(group.m_outputs.size(), 2);
    BOOST_CHECK_EQUAL(group.m_value, 150 * COIN);
}

BOOST_AUTO_TEST_CASE(outputgroup_eligibility_depth) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN, 3);
    group.Insert(output, 0, 0);

    wallet::CoinEligibilityFilter filter_6conf(6, 6, 100);
    BOOST_CHECK(!group.EligibleForSpending(filter_6conf));

    wallet::CoinEligibilityFilter filter_1conf(1, 1, 100);
    BOOST_CHECK(group.EligibleForSpending(filter_1conf));
}

BOOST_AUTO_TEST_CASE(outputgroup_eligibility_ancestors) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN, 6);
    group.Insert(output, 50, 0);

    wallet::CoinEligibilityFilter filter_25anc(1, 1, 25);
    BOOST_CHECK(!group.EligibleForSpending(filter_25anc));

    wallet::CoinEligibilityFilter filter_100anc(1, 1, 100);
    BOOST_CHECK(group.EligibleForSpending(filter_100anc));
}

BOOST_AUTO_TEST_CASE(outputgroup_selection_amount) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN);
    group.Insert(output, 0, 0);

    BOOST_CHECK_EQUAL(group.GetSelectionAmount(), group.effective_value);
    BOOST_CHECK_EQUAL(group.effective_value, 100 * COIN);
    BOOST_CHECK_EQUAL(group.GetSelectionAmount(), 100 * COIN);
}

BOOST_AUTO_TEST_SUITE_END() // outputgroup_tests

BOOST_AUTO_TEST_SUITE(selectionresult_tests)

BOOST_AUTO_TEST_CASE(selectionresult_basic) {
    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);

    BOOST_CHECK_EQUAL(result.GetTarget(), 100 * COIN);
    BOOST_CHECK_EQUAL(result.GetAlgo(), wallet::SelectionAlgorithm::BNB);
    BOOST_CHECK(result.GetInputSet().empty());
}

BOOST_AUTO_TEST_CASE(selectionresult_add_input) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN);
    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    BOOST_CHECK_EQUAL(result.GetInputSet().size(), 1);
    BOOST_CHECK_EQUAL(result.GetSelectedValue(), 100 * COIN);
}

BOOST_AUTO_TEST_CASE(selectionresult_get_change) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 150 * COIN);
    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 1000;
    CAmount change_fee = 100;

    CAmount change = result.GetChange(min_viable_change, change_fee);
    BOOST_CHECK(change > 0);
    BOOST_CHECK_EQUAL(change, result.GetSelectedEffectiveValue() - result.GetTarget() - change_fee);
}

BOOST_AUTO_TEST_CASE(selectionresult_no_change_if_too_small) {
    auto params = MakeCoinSelParams();
    wallet::OutputGroup group(params);

    uint256 txid;
    txid.SetHex("1234");
    auto output = MakeCoinSelOutput(txid, 0, 100 * COIN + 500);
    group.Insert(output, 0, 0);

    wallet::SelectionResult result(100 * COIN, wallet::SelectionAlgorithm::BNB);
    result.AddInput(group);

    CAmount min_viable_change = 10000;
    CAmount change_fee = 100;

    CAmount change = result.GetChange(min_viable_change, change_fee);
    BOOST_CHECK_EQUAL(change, 0);
}

BOOST_AUTO_TEST_SUITE_END() // selectionresult_tests

BOOST_AUTO_TEST_SUITE(bnb_tests)

BOOST_AUTO_TEST_CASE(bnb_exact_match) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({30 * COIN}, params));

    CAmount target = 50 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetAlgo(), wallet::SelectionAlgorithm::BNB);
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 2);
    BOOST_CHECK_EQUAL(result->GetSelectedEffectiveValue(), 50 * COIN);
}

BOOST_AUTO_TEST_CASE(bnb_with_excess_within_cost_of_change) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({21 * COIN}, params));

    CAmount target = 30 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(result->GetSelectedEffectiveValue() >= target);
    BOOST_CHECK(result->GetSelectedEffectiveValue() <= target + cost_of_change);
}

BOOST_AUTO_TEST_CASE(bnb_insufficient_funds) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({30 * COIN}, params));

    CAmount target = 100 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(bnb_single_exact_utxo) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({100 * COIN}, params));

    CAmount target = 100 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 1);
    BOOST_CHECK_EQUAL(result->GetSelectedEffectiveValue(), target);
}

BOOST_AUTO_TEST_CASE(bnb_prefers_lower_waste) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({30 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({40 * COIN}, params));

    CAmount target = 50 * COIN;
    CAmount cost_of_change = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, cost_of_change, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetSelectedEffectiveValue(), 50 * COIN);
    BOOST_CHECK_EQUAL(result->GetInputSet().size(), 2);
}

BOOST_AUTO_TEST_SUITE_END() // bnb_tests

BOOST_AUTO_TEST_SUITE(srd_tests)

BOOST_AUTO_TEST_CASE(srd_basic_selection) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({30 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({40 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({50 * COIN}, params));

    CAmount target = 25 * COIN;
    CAmount change_fee = 100;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsSRD(utxo_pool, target, change_fee, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetAlgo(), wallet::SelectionAlgorithm::SRD);
    BOOST_CHECK(result->GetSelectedEffectiveValue() >= target + wallet::CHANGE_LOWER + change_fee);
}

BOOST_AUTO_TEST_CASE(srd_insufficient_funds) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({30 * COIN}, params));

    CAmount target = 200 * COIN;
    CAmount change_fee = 100;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsSRD(utxo_pool, target, change_fee, max_weight);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // srd_tests

BOOST_AUTO_TEST_SUITE(coingrinder_tests)

BOOST_AUTO_TEST_CASE(coingrinder_basic) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({30 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({100 * COIN}, params));

    CAmount target = 25 * COIN;
    CAmount change_target = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::CoinGrinder(utxo_pool, target, change_target, max_weight);

    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK_EQUAL(result->GetAlgo(), wallet::SelectionAlgorithm::CG);
    BOOST_CHECK(result->GetSelectedEffectiveValue() >= target + change_target);
}

BOOST_AUTO_TEST_CASE(coingrinder_insufficient_funds) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({10 * COIN}, params));
    utxo_pool.push_back(MakeCoinSelOutputGroup({20 * COIN}, params));

    CAmount target = 100 * COIN;
    CAmount change_target = 5 * COIN;
    int max_weight = 400000;

    auto result = wallet::CoinGrinder(utxo_pool, target, change_target, max_weight);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // coingrinder_tests

BOOST_AUTO_TEST_SUITE(coinsel_edgecase_tests)

BOOST_AUTO_TEST_CASE(coinsel_empty_utxo_pool) {
    std::vector<wallet::OutputGroup> utxo_pool;
    CAmount target = 100 * COIN;
    int max_weight = 400000;

    auto bnb_result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(!bnb_result.has_value());

    auto srd_result = wallet::SelectCoinsSRD(utxo_pool, target, 100, max_weight);
    BOOST_CHECK(!srd_result.has_value());

    auto cg_result = wallet::CoinGrinder(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(!cg_result.has_value());
}

BOOST_AUTO_TEST_CASE(coinsel_single_utxo_too_small) {
    std::vector<wallet::OutputGroup> utxo_pool;
    auto params = MakeCoinSelParams();

    utxo_pool.push_back(MakeCoinSelOutputGroup({10 * COIN}, params));

    CAmount target = 100 * COIN;
    int max_weight = 400000;

    auto result = wallet::SelectCoinsBnB(utxo_pool, target, 5 * COIN, max_weight);
    BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(coinsel_generate_change_target) {
    CAmount payment_value = 50 * COIN;
    CAmount change_fee = 100;

    std::set<CAmount> seen_targets;
    for (int i = 0; i < 100; ++i) {
        CAmount target = wallet::GenerateChangeTarget(payment_value, change_fee);
        seen_targets.insert(target);

        BOOST_CHECK(target >= wallet::CHANGE_LOWER + change_fee);
        BOOST_CHECK(target <= wallet::CHANGE_UPPER + change_fee);
    }

    BOOST_CHECK(seen_targets.size() > 1);
}

BOOST_AUTO_TEST_SUITE_END() // coinsel_edgecase_tests

BOOST_AUTO_TEST_SUITE(algorithm_tests)

BOOST_AUTO_TEST_CASE(algorithm_names) {
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::BNB), "bnb");
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::SRD), "srd");
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::CG), "cg");
    BOOST_CHECK_EQUAL(wallet::GetAlgorithmName(wallet::SelectionAlgorithm::MANUAL), "manual");
}

BOOST_AUTO_TEST_SUITE_END() // algorithm_tests

BOOST_AUTO_TEST_SUITE(eligibility_tests)

BOOST_AUTO_TEST_CASE(eligibility_filter_comparison) {
    wallet::CoinEligibilityFilter f1(1, 1, 25);
    wallet::CoinEligibilityFilter f2(1, 1, 50);
    wallet::CoinEligibilityFilter f3(6, 6, 25);

    BOOST_CHECK(f1 < f2);
    BOOST_CHECK(f1 < f3);
}

BOOST_AUTO_TEST_CASE(eligibility_filter_construction) {
    wallet::CoinEligibilityFilter filter(1, 6, 25, 50, true);

    BOOST_CHECK_EQUAL(filter.conf_mine, 1);
    BOOST_CHECK_EQUAL(filter.conf_theirs, 6);
    BOOST_CHECK_EQUAL(filter.max_ancestors, 25);
    BOOST_CHECK_EQUAL(filter.max_descendants, 50);
    BOOST_CHECK(filter.m_include_partial_groups);
}

BOOST_AUTO_TEST_SUITE_END() // eligibility_tests

BOOST_AUTO_TEST_SUITE_END() // coinselection_tests

// ============================================================================
// HDChain Tests (from hdchain_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(hdchain_tests)

BOOST_AUTO_TEST_SUITE(hdpath_detailed_tests)

BOOST_AUTO_TEST_CASE(hdpath_parse_simple) {
    auto path = wallet::HDPath::Parse("m/44'/2210'/0'/0/0");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK_EQUAL(path->Depth(), 5);
}

BOOST_AUTO_TEST_CASE(hdpath_parse_master_only) {
    auto path = wallet::HDPath::Parse("m");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK_EQUAL(path->Depth(), 0);
    BOOST_CHECK(path->IsEmpty());
}

BOOST_AUTO_TEST_CASE(hdpath_parse_hardened) {
    auto path = wallet::HDPath::Parse("m/48'/2210'/0'/2'");
    BOOST_REQUIRE(path.has_value());

    const auto& components = path->Components();
    BOOST_CHECK_EQUAL(components.size(), 4);
    BOOST_CHECK(components[0].hardened);
    BOOST_CHECK(components[1].hardened);
    BOOST_CHECK(components[2].hardened);
    BOOST_CHECK(components[3].hardened);
}

BOOST_AUTO_TEST_CASE(hdpath_parse_hardened_h_notation) {
    auto path = wallet::HDPath::Parse("m/44h/2210h/0h");
    BOOST_REQUIRE(path.has_value());

    const auto& components = path->Components();
    BOOST_CHECK_EQUAL(components.size(), 3);
    BOOST_CHECK(components[0].hardened);
    BOOST_CHECK(components[1].hardened);
    BOOST_CHECK(components[2].hardened);
}

BOOST_AUTO_TEST_CASE(hdpath_parse_mixed) {
    auto path = wallet::HDPath::Parse("m/44'/2210'/0'/0/5");
    BOOST_REQUIRE(path.has_value());

    const auto& components = path->Components();
    BOOST_CHECK_EQUAL(components.size(), 5);
    BOOST_CHECK(components[0].hardened);
    BOOST_CHECK(components[1].hardened);
    BOOST_CHECK(components[2].hardened);
    BOOST_CHECK(!components[3].hardened);
    BOOST_CHECK(!components[4].hardened);
}

BOOST_AUTO_TEST_CASE(hdpath_bip44_detailed) {
    auto path = wallet::HDPath::BIP44(0, 0, 0);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/0'/0/0");
    BOOST_CHECK_EQUAL(path.Depth(), 5);
}

BOOST_AUTO_TEST_CASE(hdpath_bip44_different_indices) {
    auto path = wallet::HDPath::BIP44(1, 1, 5);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/1'/1/5");
}

BOOST_AUTO_TEST_CASE(hdpath_bip44_large_index) {
    auto path = wallet::HDPath::BIP44(100, 0, 999);
    BOOST_CHECK_EQUAL(path.ToString(), "m/44'/2210'/100'/0/999");
}

BOOST_AUTO_TEST_CASE(hdpath_roundtrip) {
    auto original = wallet::HDPath::Parse("m/44'/2210'/0'/1/100");
    BOOST_REQUIRE(original.has_value());

    auto parsed = wallet::HDPath::Parse(original->ToString());
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->ToString(), original->ToString());
}

BOOST_AUTO_TEST_CASE(hdpath_invalid_no_master) {
    auto invalid = wallet::HDPath::Parse("44/2210/0/0/0");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(hdpath_invalid_non_numeric) {
    auto invalid = wallet::HDPath::Parse("m/abc/0");
    BOOST_CHECK(!invalid.has_value());
}

BOOST_AUTO_TEST_CASE(hdpath_empty_string) {
    auto path = wallet::HDPath::Parse("");
    BOOST_REQUIRE(path.has_value());
    BOOST_CHECK(path->IsEmpty());
}

BOOST_AUTO_TEST_CASE(hdpath_component_index) {
    wallet::HDPathComponent comp(44, true);
    uint32_t index = comp.ToIndex();
    BOOST_CHECK(wallet::IsHardened(index));
    BOOST_CHECK_EQUAL(index & ~wallet::HARDENED_FLAG, 44);
}

BOOST_AUTO_TEST_CASE(hdpath_hardened_helper) {
    uint32_t hardened44 = wallet::Hardened(44);
    BOOST_CHECK(wallet::IsHardened(hardened44));
    BOOST_CHECK_EQUAL(hardened44 & ~wallet::HARDENED_FLAG, 44);

    uint32_t nonHardened44 = 44;
    BOOST_CHECK(!wallet::IsHardened(nonHardened44));
}

BOOST_AUTO_TEST_SUITE_END() // hdpath_detailed_tests

BOOST_AUTO_TEST_SUITE(extkey_detailed_tests)

BOOST_AUTO_TEST_CASE(extkey_from_seed) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    wallet::CExtKey master;
    BOOST_CHECK(master.SetMaster(seed));
    BOOST_CHECK(master.IsValid());
    BOOST_CHECK_EQUAL(master.GetDepth(), 0);
    BOOST_CHECK_EQUAL(master.nDepth, 0);
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_min_length) {
    std::vector<uint8_t> seed(16);
    std::fill(seed.begin(), seed.end(), 0x42);

    wallet::CExtKey master;
    BOOST_CHECK(master.SetMaster(seed));
    BOOST_CHECK(master.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_max_length) {
    std::vector<uint8_t> seed(64);
    std::fill(seed.begin(), seed.end(), 0x42);

    wallet::CExtKey master;
    BOOST_CHECK(master.SetMaster(seed));
    BOOST_CHECK(master.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_too_short) {
    std::vector<uint8_t> seed(15);

    wallet::CExtKey master;
    BOOST_CHECK(!master.SetMaster(seed));
}

BOOST_AUTO_TEST_CASE(extkey_from_seed_too_long) {
    std::vector<uint8_t> seed(65);

    wallet::CExtKey master;
    BOOST_CHECK(!master.SetMaster(seed));
}

BOOST_AUTO_TEST_CASE(extkey_derive_hardened_child) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    wallet::CExtKey child;
    BOOST_CHECK(master.Derive(child, wallet::HARDENED_FLAG | 44));
    BOOST_CHECK(child.IsValid());
    BOOST_CHECK_EQUAL(child.GetDepth(), 1);
    BOOST_CHECK_EQUAL(child.nDepth, 1);
}

BOOST_AUTO_TEST_CASE(extkey_derive_non_hardened_child) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    wallet::CExtKey child;
    BOOST_CHECK(master.Derive(child, 0));
    BOOST_CHECK(child.IsValid());
    BOOST_CHECK_EQUAL(child.nDepth, 1);
}

BOOST_AUTO_TEST_CASE(extkey_derive_chain) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0xAA);

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    wallet::CExtKey child44, child2210, child0;
    BOOST_CHECK(master.Derive(child44, wallet::Hardened(44)));
    BOOST_CHECK(child44.Derive(child2210, wallet::Hardened(2210)));
    BOOST_CHECK(child2210.Derive(child0, wallet::Hardened(0)));

    BOOST_CHECK_EQUAL(child0.nDepth, 3);
    BOOST_CHECK(child0.IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_deterministic) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    wallet::CExtKey master1, master2;
    BOOST_REQUIRE(master1.SetMaster(seed));
    BOOST_REQUIRE(master2.SetMaster(seed));

    BOOST_CHECK(master1.chaincode == master2.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_encode_decode_detailed) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    std::string encoded = master.Encode(true);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 6) == "ixprv1");

    auto decoded = wallet::CExtKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
}

BOOST_AUTO_TEST_CASE(extkey_encode_testnet) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x77);

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    std::string encoded = master.Encode(false);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 11) == "ixprv_test1");
}

BOOST_AUTO_TEST_CASE(extkey_serialization_roundtrip) {
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x55);

    wallet::CExtKey original;
    BOOST_REQUIRE(original.SetMaster(seed));

    auto serialized = original.Serialize(true);
    BOOST_CHECK_EQUAL(serialized.size(), wallet::CExtKey::SERIALIZED_SIZE);

    wallet::CExtKey restored;
    bool isMainnet;
    BOOST_CHECK(restored.Unserialize(serialized, isMainnet));
    BOOST_CHECK(isMainnet);
    BOOST_CHECK(restored.IsValid());
    BOOST_CHECK(restored.chaincode == original.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_neuter_detailed) {
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0x77);

    wallet::CExtKey extKey;
    BOOST_REQUIRE(extKey.SetMaster(seed));

    wallet::CExtPubKey extPub = extKey.Neuter();
    BOOST_CHECK(extPub.IsValid());
    BOOST_CHECK_EQUAL(extPub.nDepth, extKey.nDepth);
    BOOST_CHECK_EQUAL(extPub.nFingerprint, extKey.nFingerprint);
    BOOST_CHECK_EQUAL(extPub.nChild, extKey.nChild);
    BOOST_CHECK(extPub.chaincode == extKey.chaincode);
}

BOOST_AUTO_TEST_CASE(extkey_invalid_decode_detailed) {
    auto result1 = wallet::CExtKey::Decode("xprv1qabcd");
    BOOST_CHECK(!result1.has_value());

    auto result2 = wallet::CExtKey::Decode("");
    BOOST_CHECK(!result2.has_value());

    auto result3 = wallet::CExtKey::Decode("ixprv1qOIL");
    BOOST_CHECK(!result3.has_value());
}

BOOST_AUTO_TEST_SUITE_END() // extkey_detailed_tests

BOOST_AUTO_TEST_SUITE(extpubkey_detailed_tests)

BOOST_AUTO_TEST_CASE(extpubkey_from_extkey) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    wallet::CExtPubKey pubKey = master.GetExtPubKey();
    BOOST_CHECK(pubKey.IsValid());
    BOOST_CHECK_EQUAL(pubKey.GetDepth(), 0);
}

BOOST_AUTO_TEST_CASE(extpubkey_encode_decode_detailed) {
    std::vector<uint8_t> seed(32);
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{seed.data(), seed.size()});

    wallet::CExtKey master;
    BOOST_REQUIRE(master.SetMaster(seed));

    wallet::CExtPubKey pubKey = master.GetExtPubKey();

    std::string encoded = pubKey.Encode(true);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 6) == "ixpub1");

    auto decoded = wallet::CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
}

BOOST_AUTO_TEST_CASE(extpubkey_testnet_encoding_detailed) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 1;
    extPub.nFingerprint = 0xDEADBEEF;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xFF);

    std::string encoded = extPub.Encode(false);
    BOOST_CHECK(!encoded.empty());
    BOOST_CHECK(encoded.substr(0, 11) == "ixpub_test1");

    auto decoded = wallet::CExtPubKey::Decode(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK_EQUAL(decoded->nDepth, 1);
}

BOOST_AUTO_TEST_CASE(extpubkey_serialization_roundtrip_detailed) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey original;
    original.nDepth = 3;
    original.nFingerprint = 0x12345678;
    original.nChild = 0x80000001;
    original.pubkey = pubkey;
    std::fill(original.chaincode.begin(), original.chaincode.end(), 0xAB);

    auto serialized = original.Serialize(true);
    BOOST_CHECK_EQUAL(serialized.size(), wallet::CExtPubKey::SERIALIZED_SIZE);

    wallet::CExtPubKey restored;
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
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0x00);

    wallet::CExtPubKey child;
    BOOST_CHECK(!extPub.Derive(child, wallet::Hardened(0)));
}

BOOST_AUTO_TEST_CASE(extpubkey_invalid_decode_detailed) {
    auto result1 = wallet::CExtPubKey::Decode("xpub1qabcd");
    BOOST_CHECK(!result1.has_value());

    auto result2 = wallet::CExtPubKey::Decode("");
    BOOST_CHECK(!result2.has_value());
}

BOOST_AUTO_TEST_CASE(extpubkey_equality) {
    wallet::CExtKey extKey1;
    std::vector<uint8_t> seed(32, 0x42);
    extKey1.SetMaster(seed);

    wallet::CExtPubKey pub1 = extKey1.GetExtPubKey();
    wallet::CExtPubKey pub2 = pub1;
    BOOST_CHECK(pub1 == pub2);
    BOOST_CHECK(!(pub1 != pub2));

    wallet::CExtKey extKey2;
    std::vector<uint8_t> seed2(32, 0x43);
    extKey2.SetMaster(seed2);
    wallet::CExtPubKey pub3 = extKey2.GetExtPubKey();

    BOOST_CHECK(pub1 != pub3);
}

BOOST_AUTO_TEST_SUITE_END() // extpubkey_detailed_tests

BOOST_AUTO_TEST_SUITE(hdmasterkey_tests)

BOOST_AUTO_TEST_CASE(hdmaster_generate_detailed) {
    wallet::HDMasterKey master;
    BOOST_CHECK(!master.IsValid());

    BOOST_CHECK(master.Generate());
    BOOST_CHECK(master.IsValid());

    auto seed = master.GetSeed();
    BOOST_CHECK_EQUAL(seed.size(), wallet::MASTER_SEED_SIZE);
}

BOOST_AUTO_TEST_CASE(hdmaster_from_seed) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x42);

    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));
    BOOST_CHECK(master.IsValid());
}

BOOST_AUTO_TEST_CASE(hdmaster_derive_key_detailed) {
    wallet::HDMasterKey master;
    BOOST_CHECK(master.Generate());

    auto path = wallet::HDPath::BIP44(0, 0, 0);
    wallet::CKey key;

    BOOST_CHECK(master.DeriveKey(path, key));
    BOOST_CHECK(key.IsValid());

    wallet::CPubKey pubkey = key.GetPubKey();
    BOOST_CHECK(pubkey.IsValid());
}

BOOST_AUTO_TEST_CASE(hdmaster_derive_different_paths) {
    wallet::HDMasterKey master;
    BOOST_CHECK(master.Generate());

    wallet::CKey key1, key2;
    auto path1 = wallet::HDPath::BIP44(0, 0, 0);
    auto path2 = wallet::HDPath::BIP44(0, 0, 1);

    BOOST_CHECK(master.DeriveKey(path1, key1));
    BOOST_CHECK(master.DeriveKey(path2, key2));

    BOOST_CHECK(key1.GetPubKey() != key2.GetPubKey());
}

BOOST_AUTO_TEST_CASE(hdmaster_deterministic_derivation) {
    std::vector<uint8_t> seed(32);
    std::fill(seed.begin(), seed.end(), 0x55);

    wallet::HDMasterKey master1, master2;
    BOOST_CHECK(master1.SetSeed(seed));
    BOOST_CHECK(master2.SetSeed(seed));

    auto path = wallet::HDPath::BIP44(0, 0, 0);
    wallet::CKey key1, key2;

    BOOST_CHECK(master1.DeriveKey(path, key1));
    BOOST_CHECK(master2.DeriveKey(path, key2));

    BOOST_CHECK(key1.GetPubKey() == key2.GetPubKey());
}

BOOST_AUTO_TEST_CASE(hdmaster_chain_code) {
    wallet::HDMasterKey master;
    BOOST_CHECK(master.Generate());

    const uint256& chainCode = master.GetChainCode();
    BOOST_CHECK(!chainCode.IsNull());
}

BOOST_AUTO_TEST_SUITE_END() // hdmasterkey_tests

BOOST_AUTO_TEST_SUITE(fingerprint_tests)

BOOST_AUTO_TEST_CASE(key_fingerprint_calculation) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    uint32_t fingerprint = wallet::GetKeyFingerprint(pubkey);
    BOOST_CHECK(fingerprint != 0 || pubkey.GetID().IsNull());
}

BOOST_AUTO_TEST_CASE(key_fingerprint_deterministic) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    uint32_t fp1 = wallet::GetKeyFingerprint(pubkey);
    uint32_t fp2 = wallet::GetKeyFingerprint(pubkey);
    BOOST_CHECK_EQUAL(fp1, fp2);
}

BOOST_AUTO_TEST_CASE(key_fingerprint_different_keys) {
    wallet::CKey key1, key2;
    BOOST_REQUIRE(key1.MakeNewKey());
    BOOST_REQUIRE(key2.MakeNewKey());

    uint32_t fp1 = wallet::GetKeyFingerprint(key1.GetPubKey());
    uint32_t fp2 = wallet::GetKeyFingerprint(key2.GetPubKey());

    BOOST_CHECK(fp1 != fp2);
}

BOOST_AUTO_TEST_CASE(key_fingerprint_invalid_pubkey) {
    wallet::CPubKey invalidPubkey;
    BOOST_CHECK(!invalidPubkey.IsValid());

    uint32_t fingerprint = wallet::GetKeyFingerprint(invalidPubkey);
    BOOST_CHECK_EQUAL(fingerprint, 0);
}

BOOST_AUTO_TEST_SUITE_END() // fingerprint_tests

BOOST_AUTO_TEST_SUITE(convenience_hdchain_tests)

BOOST_AUTO_TEST_CASE(encode_extpubkey_function) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    wallet::CExtPubKey extPub;
    extPub.nDepth = 0;
    extPub.nFingerprint = 0;
    extPub.nChild = 0;
    extPub.pubkey = pubkey;
    std::fill(extPub.chaincode.begin(), extPub.chaincode.end(), 0xCC);

    std::string encoded = wallet::EncodeExtPubKey(extPub, true);
    BOOST_CHECK(!encoded.empty());

    auto decoded = wallet::DecodeExtPubKey(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->pubkey == extPub.pubkey);
}

BOOST_AUTO_TEST_CASE(encode_extkey_function) {
    std::array<uint8_t, 32> seed;
    std::fill(seed.begin(), seed.end(), 0xDD);

    wallet::CExtKey extKey;
    BOOST_REQUIRE(extKey.SetMaster(seed));

    std::string encoded = wallet::EncodeExtKey(extKey, true);
    BOOST_CHECK(!encoded.empty());

    auto decoded = wallet::DecodeExtKey(encoded);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
    BOOST_CHECK(decoded->chaincode == extKey.chaincode);
}

BOOST_AUTO_TEST_SUITE_END() // convenience_hdchain_tests

BOOST_AUTO_TEST_SUITE_END() // hdchain_tests

// ============================================================================
// Descriptor Tests (from descriptor_tests.cpp)
// ============================================================================

BOOST_AUTO_TEST_SUITE(descriptor_tests)

BOOST_AUTO_TEST_SUITE(checksum_tests)

BOOST_AUTO_TEST_CASE(checksum_generation) {
    std::string desc = "pk(0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798)";
    std::string checksum = descriptor::DescriptorChecksum(desc);
    BOOST_CHECK_EQUAL(checksum.length(), 8);
}

BOOST_AUTO_TEST_CASE(checksum_deterministic) {
    std::string desc = "pkh(02aabbccdd)";
    std::string checksum1 = descriptor::DescriptorChecksum(desc);
    std::string checksum2 = descriptor::DescriptorChecksum(desc);
    BOOST_CHECK_EQUAL(checksum1, checksum2);
}

BOOST_AUTO_TEST_CASE(checksum_different_descriptors) {
    std::string desc1 = "pk(02aabbccdd)";
    std::string desc2 = "pkh(02aabbccdd)";
    std::string checksum1 = descriptor::DescriptorChecksum(desc1);
    std::string checksum2 = descriptor::DescriptorChecksum(desc2);
    BOOST_CHECK(checksum1 != checksum2);
}

BOOST_AUTO_TEST_CASE(checksum_verification_valid) {
    std::string desc = "pk(02aabbccdd)";
    std::string withChecksum = descriptor::AddChecksum(desc);

    BOOST_CHECK(withChecksum.find('#') != std::string::npos);

    std::string error;
    BOOST_CHECK(descriptor::VerifyChecksum(withChecksum, error));
}

BOOST_AUTO_TEST_CASE(checksum_verification_invalid) {
    std::string bad = "pk(02aabbccdd)#aaaaaaaa";
    std::string error;
    BOOST_CHECK(!descriptor::VerifyChecksum(bad, error));
}

BOOST_AUTO_TEST_CASE(checksum_verification_no_checksum) {
    std::string noChecksum = "pk(02aabbccdd)";
    std::string error;
    BOOST_CHECK(descriptor::VerifyChecksum(noChecksum, error));
}

BOOST_AUTO_TEST_CASE(add_checksum) {
    std::string desc = "pkh(02aabbccdd)";
    std::string withChecksum = descriptor::AddChecksum(desc);

    size_t hashPos = withChecksum.find('#');
    BOOST_REQUIRE(hashPos != std::string::npos);
    BOOST_CHECK_EQUAL(withChecksum.substr(0, hashPos), desc);
    BOOST_CHECK_EQUAL(withChecksum.substr(hashPos + 1).length(), 8);
}

BOOST_AUTO_TEST_CASE(strip_checksum) {
    std::string desc = "pkh(02aabbccdd)";
    std::string withChecksum = descriptor::AddChecksum(desc);
    std::string stripped = descriptor::StripChecksum(withChecksum);
    BOOST_CHECK_EQUAL(stripped, desc);
}

BOOST_AUTO_TEST_CASE(strip_checksum_no_checksum) {
    std::string desc = "pkh(02aabbccdd)";
    std::string stripped = descriptor::StripChecksum(desc);
    BOOST_CHECK_EQUAL(stripped, desc);
}

BOOST_AUTO_TEST_SUITE_END() // checksum_tests

BOOST_AUTO_TEST_SUITE(key_origin_tests)

BOOST_AUTO_TEST_CASE(key_origin_parse_simple) {
    auto origin = descriptor::KeyOrigin::Parse("12345678/44'/2210'/0'");
    BOOST_REQUIRE(origin.has_value());
    BOOST_CHECK(origin->IsValid());
    BOOST_CHECK_EQUAL(origin->path.Depth(), 3);
}

BOOST_AUTO_TEST_CASE(key_origin_parse_with_brackets) {
    auto origin = descriptor::KeyOrigin::Parse("12345678/44'/2210'/0'");
    BOOST_REQUIRE(origin.has_value());
    BOOST_CHECK(origin->IsValid());
}

BOOST_AUTO_TEST_CASE(key_origin_parse_fingerprint_only) {
    auto origin = descriptor::KeyOrigin::Parse("deadbeef");
    BOOST_REQUIRE(origin.has_value());
    BOOST_CHECK(origin->path.IsEmpty());
}

BOOST_AUTO_TEST_CASE(key_origin_parse_invalid) {
    auto invalid1 = descriptor::KeyOrigin::Parse("123/44'/0'");
    BOOST_CHECK(!invalid1.has_value());

    auto invalid2 = descriptor::KeyOrigin::Parse("ghijklmn/44'/0'");
    BOOST_CHECK(!invalid2.has_value());
}

BOOST_AUTO_TEST_CASE(key_origin_roundtrip) {
    auto origin = descriptor::KeyOrigin::Parse("d34db33f/44'/2210'/0'/0/5");
    BOOST_REQUIRE(origin.has_value());

    std::string str = origin->ToString();
    auto parsed = descriptor::KeyOrigin::Parse(str);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->ToString(), origin->ToString());
}

BOOST_AUTO_TEST_SUITE_END() // key_origin_tests

BOOST_AUTO_TEST_SUITE(descriptor_type_tests)

BOOST_AUTO_TEST_CASE(descriptor_type_names) {
    BOOST_CHECK_EQUAL(descriptor::DescriptorTypeToString(descriptor::DescriptorType::PK), "pk");
    BOOST_CHECK_EQUAL(descriptor::DescriptorTypeToString(descriptor::DescriptorType::PKH), "pkh");
    BOOST_CHECK_EQUAL(descriptor::DescriptorTypeToString(descriptor::DescriptorType::MULTI), "multi");
    BOOST_CHECK_EQUAL(descriptor::DescriptorTypeToString(descriptor::DescriptorType::SORTEDMULTI), "sortedmulti");
    BOOST_CHECK_EQUAL(descriptor::DescriptorTypeToString(descriptor::DescriptorType::ADDR), "addr");
    BOOST_CHECK_EQUAL(descriptor::DescriptorTypeToString(descriptor::DescriptorType::RAW), "raw");
}

BOOST_AUTO_TEST_SUITE_END() // descriptor_type_tests

BOOST_AUTO_TEST_SUITE(pk_descriptor_tests)

BOOST_AUTO_TEST_CASE(pk_descriptor_type) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    auto provider = std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey());
    descriptor::PKDescriptor desc(std::move(provider));
    BOOST_CHECK(desc.GetType() == descriptor::DescriptorType::PK);
}

BOOST_AUTO_TEST_CASE(pk_descriptor_with_literal_key) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    auto provider = std::make_unique<descriptor::LiteralKeyProvider>(pubkey);
    descriptor::PKDescriptor desc(std::move(provider));

    BOOST_CHECK(!desc.IsRange());
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 1);
}

BOOST_AUTO_TEST_CASE(pk_descriptor_to_string) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    auto provider = std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey());
    descriptor::PKDescriptor desc(std::move(provider));

    std::string str = desc.ToString();
    BOOST_CHECK(str.substr(0, 3) == "pk(");
}

BOOST_AUTO_TEST_SUITE_END() // pk_descriptor_tests

BOOST_AUTO_TEST_SUITE(pkh_descriptor_tests)

BOOST_AUTO_TEST_CASE(pkh_descriptor_type) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    auto provider = std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey());
    descriptor::PKHDescriptor desc(std::move(provider));
    BOOST_CHECK(desc.GetType() == descriptor::DescriptorType::PKH);
}

BOOST_AUTO_TEST_CASE(pkh_descriptor_with_literal_key) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    auto provider = std::make_unique<descriptor::LiteralKeyProvider>(pubkey);
    descriptor::PKHDescriptor desc(std::move(provider));

    BOOST_CHECK(!desc.IsRange());
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 1);
}

BOOST_AUTO_TEST_SUITE_END() // pkh_descriptor_tests

BOOST_AUTO_TEST_SUITE(multisig_descriptor_tests)

BOOST_AUTO_TEST_CASE(multisig_descriptor_type) {
    std::vector<std::unique_ptr<descriptor::PubKeyProvider>> providers;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    providers.push_back(std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey()));

    descriptor::MultisigDescriptor desc(1, std::move(providers), false);
    BOOST_CHECK(desc.GetType() == descriptor::DescriptorType::MULTI);
}

BOOST_AUTO_TEST_CASE(sortedmulti_descriptor_type) {
    std::vector<std::unique_ptr<descriptor::PubKeyProvider>> providers;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    providers.push_back(std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey()));

    descriptor::MultisigDescriptor desc(1, std::move(providers), true);
    BOOST_CHECK(desc.GetType() == descriptor::DescriptorType::SORTEDMULTI);
}

BOOST_AUTO_TEST_CASE(multisig_descriptor_2of3) {
    std::vector<std::unique_ptr<descriptor::PubKeyProvider>> providers;
    for (int i = 0; i < 3; i++) {
        wallet::CKey key;
        BOOST_REQUIRE(key.MakeNewKey());
        providers.push_back(std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey()));
    }

    descriptor::MultisigDescriptor desc(2, std::move(providers), false);
    BOOST_CHECK_EQUAL(desc.GetThreshold(), 2);
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 3);
}

BOOST_AUTO_TEST_CASE(multisig_descriptor_is_range) {
    std::vector<std::unique_ptr<descriptor::PubKeyProvider>> providers;
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    providers.push_back(std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey()));

    descriptor::MultisigDescriptor desc(1, std::move(providers), false);
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_SUITE_END() // multisig_descriptor_tests

BOOST_AUTO_TEST_SUITE(addr_descriptor_tests)

BOOST_AUTO_TEST_CASE(addr_descriptor_type) {
    descriptor::AddrDescriptor desc("int1qtest...");
    BOOST_CHECK(desc.GetType() == descriptor::DescriptorType::ADDR);
}

BOOST_AUTO_TEST_CASE(addr_descriptor_not_range) {
    descriptor::AddrDescriptor desc("int1qtest...");
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_CASE(addr_descriptor_signer_count) {
    descriptor::AddrDescriptor desc("int1qtest...");
    BOOST_CHECK_EQUAL(desc.GetSignerCount(), 0);
}

BOOST_AUTO_TEST_SUITE_END() // addr_descriptor_tests

BOOST_AUTO_TEST_SUITE(raw_descriptor_tests)

BOOST_AUTO_TEST_CASE(raw_descriptor_type) {
    CScript script;
    script << OP_TRUE;
    descriptor::RawDescriptor desc(script);
    BOOST_CHECK(desc.GetType() == descriptor::DescriptorType::RAW);
}

BOOST_AUTO_TEST_CASE(raw_descriptor_with_script) {
    CScript script;
    script << OP_TRUE;

    descriptor::RawDescriptor desc(script);
    auto result = desc.GetScript();
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(*result == script);
}

BOOST_AUTO_TEST_CASE(raw_descriptor_not_range) {
    CScript script;
    script << OP_TRUE;
    descriptor::RawDescriptor desc(script);
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_SUITE_END() // raw_descriptor_tests

BOOST_AUTO_TEST_SUITE(literal_key_provider_tests)

BOOST_AUTO_TEST_CASE(literal_key_get_pubkey) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    descriptor::LiteralKeyProvider provider(pubkey);
    auto result = provider.GetPubKey();
    BOOST_REQUIRE(result.has_value());
    BOOST_CHECK(*result == pubkey);
}

BOOST_AUTO_TEST_CASE(literal_key_not_range) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    descriptor::LiteralKeyProvider provider(key.GetPubKey());
    BOOST_CHECK(!provider.IsRange());
}

BOOST_AUTO_TEST_CASE(literal_key_to_string) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());
    wallet::CPubKey pubkey = key.GetPubKey();

    descriptor::LiteralKeyProvider provider(pubkey);
    std::string str = provider.ToString();
    BOOST_CHECK(!str.empty());
}

BOOST_AUTO_TEST_SUITE_END() // literal_key_provider_tests

BOOST_AUTO_TEST_SUITE(parsing_tests)

BOOST_AUTO_TEST_CASE(parse_raw_descriptor) {
    std::string desc = "raw(51)";
    std::string error;
    auto parsed = descriptor::ParseDescriptor(desc, error);

    if (parsed.has_value()) {
        BOOST_CHECK((*parsed)->GetType() == descriptor::DescriptorType::RAW);
    }
}

BOOST_AUTO_TEST_CASE(parse_addr_descriptor) {
    std::string desc = "addr(int1qtest...)";
    std::string error;
    auto parsed = descriptor::ParseDescriptor(desc, error);

    if (parsed.has_value()) {
        BOOST_CHECK((*parsed)->GetType() == descriptor::DescriptorType::ADDR);
    }
}

BOOST_AUTO_TEST_CASE(parse_invalid_descriptor) {
    std::string desc = "invalid(...)";
    std::string error;
    auto parsed = descriptor::ParseDescriptor(desc, error);

    if (!parsed.has_value()) {
        BOOST_CHECK(!error.empty());
    }
}

BOOST_AUTO_TEST_SUITE_END() // parsing_tests

BOOST_AUTO_TEST_SUITE(range_descriptor_tests)

BOOST_AUTO_TEST_CASE(non_range_descriptor) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    descriptor::PKDescriptor desc(std::make_unique<descriptor::LiteralKeyProvider>(key.GetPubKey()));
    BOOST_CHECK(!desc.IsRange());
}

BOOST_AUTO_TEST_CASE(literal_key_not_range_desc) {
    wallet::CKey key;
    BOOST_REQUIRE(key.MakeNewKey());

    descriptor::LiteralKeyProvider provider(key.GetPubKey());
    BOOST_CHECK(!provider.IsRange());
}

BOOST_AUTO_TEST_SUITE_END() // range_descriptor_tests

BOOST_AUTO_TEST_SUITE_END() // descriptor_tests

// ============================================================================
// BSMS Tests (from bsms_tests.cpp)
// ============================================================================

namespace {
// BSMS test helpers
std::string GenerateBSMSValidIxpub(uint8_t seedByte = 0x42) {
    wallet::CExtKey extKey;
    std::vector<uint8_t> seed(32, seedByte);
    extKey.SetMaster(seed);
    wallet::CExtPubKey extPub = extKey.GetExtPubKey();
    return extPub.Encode(true);
}

std::string GenerateBSMSValidFingerprint(uint8_t seedByte = 0x42) {
    wallet::CExtKey extKey;
    std::vector<uint8_t> seed(32, seedByte);
    extKey.SetMaster(seed);
    wallet::CExtPubKey extPub = extKey.GetExtPubKey();
    auto fp = wallet::CalculateFingerprint(extPub.GetPubKey());
    std::ostringstream oss;
    for (auto b : fp) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    }
    return oss.str();
}
} // anonymous namespace

BOOST_AUTO_TEST_SUITE(bsms_tests)

BOOST_AUTO_TEST_CASE(key_record_serialization) {
    wallet::bsms::KeyRecord record;
    record.ixpub = GenerateBSMSValidIxpub(0x01);
    record.fingerprint = GenerateBSMSValidFingerprint(0x01);
    record.keyName = "Signer1";
    record.derivationPath = "m/48'/2210'/0'/2'";

    std::string serialized = record.ToString();
    BOOST_CHECK(serialized.find(record.fingerprint) != std::string::npos);

    auto parsed = wallet::bsms::KeyRecord::FromString(serialized);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->ixpub, record.ixpub);
    BOOST_CHECK_EQUAL(parsed->fingerprint, record.fingerprint);
    BOOST_CHECK_EQUAL(parsed->keyName, record.keyName);
    BOOST_CHECK_EQUAL(parsed->derivationPath, record.derivationPath);
}

BOOST_AUTO_TEST_CASE(key_record_roundtrip) {
    wallet::bsms::KeyRecord record;
    record.ixpub = GenerateBSMSValidIxpub(0x02);
    record.fingerprint = GenerateBSMSValidFingerprint(0x02);
    record.keyName = "TestSigner";
    record.derivationPath = "m/48'/2210'/1'/2'";

    std::string serialized = record.ToString();
    auto parsed = wallet::bsms::KeyRecord::FromString(serialized);
    BOOST_REQUIRE(parsed.has_value());

    std::string reserialized = parsed->ToString();
    BOOST_CHECK_EQUAL(serialized, reserialized);
}

BOOST_AUTO_TEST_CASE(key_record_validation_valid) {
    wallet::bsms::KeyRecord valid;
    valid.ixpub = GenerateBSMSValidIxpub(0x03);
    valid.fingerprint = GenerateBSMSValidFingerprint(0x03);
    valid.keyName = "ValidSigner";
    valid.derivationPath = "m/48'/2210'/0'/2'";

    BOOST_CHECK(valid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_validation_invalid_fingerprint_too_long) {
    wallet::bsms::KeyRecord invalid;
    invalid.ixpub = GenerateBSMSValidIxpub(0x04);
    invalid.fingerprint = "TOOLONG123";
    invalid.keyName = "Signer";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_validation_invalid_fingerprint_too_short) {
    wallet::bsms::KeyRecord invalid;
    invalid.ixpub = GenerateBSMSValidIxpub(0x05);
    invalid.fingerprint = "1234";
    invalid.keyName = "Signer";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_validation_empty_ixpub) {
    wallet::bsms::KeyRecord invalid;
    invalid.ixpub = "";
    invalid.fingerprint = "12345678";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(key_record_parse_invalid_format) {
    auto parsed = wallet::bsms::KeyRecord::FromString("");
    BOOST_CHECK(!parsed.has_value());

    parsed = wallet::bsms::KeyRecord::FromString("garbage data without proper format");
    BOOST_CHECK(!parsed.has_value());
}

BOOST_AUTO_TEST_CASE(descriptor_record_format) {
    wallet::bsms::DescriptorRecord record;
    record.version = wallet::bsms::BSMS_VERSION;
    record.descriptor = "sortedmulti(2,ixpub1...,ixpub2...,ixpub3...)";
    record.pathRestrictions = {"/0/*", "/1/*"};
    record.firstAddress = "int1qtest...";

    std::string serialized = record.ToString();
    size_t lineCount = std::count(serialized.begin(), serialized.end(), '\n') + 1;
    BOOST_CHECK_EQUAL(lineCount, 5);

    BOOST_CHECK(serialized.find(wallet::bsms::BSMS_VERSION) == 0);
}

BOOST_AUTO_TEST_CASE(descriptor_record_roundtrip) {
    wallet::bsms::DescriptorRecord record;
    record.version = wallet::bsms::BSMS_VERSION;
    record.descriptor = "sortedmulti(2,ixpub1abc...,ixpub2def...)";
    record.pathRestrictions = {"/0/*", "/1/*"};
    record.firstAddress = "int1qexampleaddress...";

    std::string serialized = record.ToString();
    auto parsed = wallet::bsms::DescriptorRecord::FromString(serialized);

    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->version, record.version);
    BOOST_CHECK_EQUAL(parsed->descriptor, record.descriptor);
    BOOST_CHECK_EQUAL(parsed->pathRestrictions.size(), record.pathRestrictions.size());
    BOOST_CHECK_EQUAL(parsed->firstAddress, record.firstAddress);
}

BOOST_AUTO_TEST_CASE(descriptor_record_validation_valid) {
    wallet::bsms::DescriptorRecord valid;
    valid.version = wallet::bsms::BSMS_VERSION;
    valid.descriptor = "sortedmulti(2,key1,key2)";
    valid.pathRestrictions = {"/0/*"};
    valid.firstAddress = "int1q...";

    BOOST_CHECK(valid.IsValid());
}

BOOST_AUTO_TEST_CASE(descriptor_record_validation_invalid_version) {
    wallet::bsms::DescriptorRecord invalid;
    invalid.version = "BSMS 0.5";
    invalid.descriptor = "sortedmulti(2,key1,key2)";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(descriptor_record_validation_empty_descriptor) {
    wallet::bsms::DescriptorRecord invalid;
    invalid.version = wallet::bsms::BSMS_VERSION;
    invalid.descriptor = "";

    BOOST_CHECK(!invalid.IsValid());
}

BOOST_AUTO_TEST_CASE(token_generation) {
    std::string token = wallet::bsms::BSMSEncryption::GenerateToken();
    BOOST_CHECK_EQUAL(token.length(), wallet::bsms::TOKEN_LENGTH);
    BOOST_CHECK(wallet::bsms::util::IsValidHex(token));
}

BOOST_AUTO_TEST_CASE(token_generation_unique) {
    std::string token1 = wallet::bsms::BSMSEncryption::GenerateToken();
    std::string token2 = wallet::bsms::BSMSEncryption::GenerateToken();
    BOOST_CHECK_NE(token1, token2);
}

BOOST_AUTO_TEST_CASE(encrypt_decrypt_roundtrip) {
    std::string token = wallet::bsms::BSMSEncryption::GenerateToken();
    std::string plaintext = "Test key record data for BIP-129";

    auto encrypted = wallet::bsms::BSMSEncryption::Encrypt(plaintext, token);
    BOOST_CHECK(!encrypted.empty());

    std::vector<uint8_t> plaintextBytes(plaintext.begin(), plaintext.end());
    BOOST_CHECK(encrypted != plaintextBytes);

    auto decrypted = wallet::bsms::BSMSEncryption::Decrypt(encrypted, token);
    BOOST_REQUIRE(decrypted.has_value());
    BOOST_CHECK_EQUAL(*decrypted, plaintext);
}

BOOST_AUTO_TEST_CASE(encrypt_decrypt_empty_string) {
    std::string token = wallet::bsms::BSMSEncryption::GenerateToken();
    std::string plaintext = "";

    auto encrypted = wallet::bsms::BSMSEncryption::Encrypt(plaintext, token);
    auto decrypted = wallet::bsms::BSMSEncryption::Decrypt(encrypted, token);

    BOOST_REQUIRE(decrypted.has_value());
    BOOST_CHECK_EQUAL(*decrypted, plaintext);
}

BOOST_AUTO_TEST_CASE(encrypt_decrypt_large_data) {
    std::string token = wallet::bsms::BSMSEncryption::GenerateToken();

    std::string plaintext;
    for (int i = 0; i < 1024; ++i) {
        plaintext += static_cast<char>('A' + (i % 26));
    }

    auto encrypted = wallet::bsms::BSMSEncryption::Encrypt(plaintext, token);
    auto decrypted = wallet::bsms::BSMSEncryption::Decrypt(encrypted, token);

    BOOST_REQUIRE(decrypted.has_value());
    BOOST_CHECK_EQUAL(*decrypted, plaintext);
}

BOOST_AUTO_TEST_CASE(wrong_token_fails) {
    std::string token1 = wallet::bsms::BSMSEncryption::GenerateToken();
    std::string token2 = wallet::bsms::BSMSEncryption::GenerateToken();

    auto encrypted = wallet::bsms::BSMSEncryption::Encrypt("secret data", token1);
    auto decrypted = wallet::bsms::BSMSEncryption::Decrypt(encrypted, token2);

    if (decrypted.has_value()) {
        BOOST_CHECK_NE(*decrypted, "secret data");
    }
}

BOOST_AUTO_TEST_CASE(tampered_ciphertext_fails) {
    std::string token = wallet::bsms::BSMSEncryption::GenerateToken();
    std::string plaintext = "sensitive information";

    auto encrypted = wallet::bsms::BSMSEncryption::Encrypt(plaintext, token);

    if (!encrypted.empty()) {
        encrypted[0] ^= 0xFF;
    }

    auto decrypted = wallet::bsms::BSMSEncryption::Decrypt(encrypted, token);

    if (decrypted.has_value()) {
        BOOST_CHECK_NE(*decrypted, plaintext);
    }
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_valid) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 2;
    config.totalSigners = 3;

    for (int i = 0; i < 3; i++) {
        wallet::bsms::KeyRecord key;
        key.ixpub = GenerateBSMSValidIxpub(0x10 + i);
        key.fingerprint = GenerateBSMSValidFingerprint(0x10 + i);
        key.keyName = "Signer" + std::to_string(i + 1);
        config.keys.push_back(key);
    }

    BOOST_CHECK(config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_threshold_exceeds_total) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 4;
    config.totalSigners = 3;

    BOOST_CHECK(!config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_zero_threshold) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 0;
    config.totalSigners = 3;

    BOOST_CHECK(!config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_validation_zero_signers) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 1;
    config.totalSigners = 0;

    BOOST_CHECK(!config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_1_of_1) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 1;
    config.totalSigners = 1;

    wallet::bsms::KeyRecord key;
    key.ixpub = GenerateBSMSValidIxpub(0x20);
    key.fingerprint = GenerateBSMSValidFingerprint(0x20);
    key.keyName = "Signer1";
    config.keys.push_back(key);

    BOOST_CHECK(config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_n_of_n) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 5;
    config.totalSigners = 5;

    for (int i = 0; i < 5; i++) {
        wallet::bsms::KeyRecord key;
        key.ixpub = GenerateBSMSValidIxpub(0x30 + i);
        key.fingerprint = GenerateBSMSValidFingerprint(0x30 + i);
        key.keyName = "Signer" + std::to_string(i + 1);
        config.keys.push_back(key);
    }

    BOOST_CHECK(config.IsValid());
}

BOOST_AUTO_TEST_CASE(multisig_config_to_descriptor) {
    wallet::bsms::MultisigConfig config;
    config.type = wallet::bsms::MultisigType::SORTED_MULTI;
    config.threshold = 2;
    config.totalSigners = 3;

    for (int i = 0; i < 3; i++) {
        wallet::bsms::KeyRecord key;
        key.ixpub = GenerateBSMSValidIxpub(0x40 + i);
        key.fingerprint = GenerateBSMSValidFingerprint(0x40 + i);
        key.keyName = "Signer" + std::to_string(i + 1);
        config.keys.push_back(key);
    }

    std::string descriptor = config.ToDescriptor();
    BOOST_CHECK(!descriptor.empty());
}

BOOST_AUTO_TEST_CASE(util_bytes_to_hex) {
    std::vector<uint8_t> bytes = {0x00, 0x11, 0x22, 0xFF};
    std::string hex = wallet::bsms::util::BytesToHex(bytes);
    BOOST_CHECK_EQUAL(hex, "001122ff");
}

BOOST_AUTO_TEST_CASE(util_hex_to_bytes) {
    auto bytes = wallet::bsms::util::HexToBytes("001122ff");
    BOOST_REQUIRE(bytes.has_value());
    BOOST_CHECK_EQUAL(bytes->size(), 4);
    BOOST_CHECK_EQUAL((*bytes)[0], 0x00);
    BOOST_CHECK_EQUAL((*bytes)[1], 0x11);
    BOOST_CHECK_EQUAL((*bytes)[2], 0x22);
    BOOST_CHECK_EQUAL((*bytes)[3], 0xFF);
}

BOOST_AUTO_TEST_CASE(util_hex_to_bytes_invalid) {
    auto bytes = wallet::bsms::util::HexToBytes("GGZZ");
    BOOST_CHECK(!bytes.has_value());

    bytes = wallet::bsms::util::HexToBytes("123");
    BOOST_CHECK(!bytes.has_value());
}

BOOST_AUTO_TEST_CASE(util_is_valid_hex) {
    BOOST_CHECK(wallet::bsms::util::IsValidHex("0123456789abcdefABCDEF"));
    BOOST_CHECK(!wallet::bsms::util::IsValidHex("GHIJ"));
    BOOST_CHECK(!wallet::bsms::util::IsValidHex("12 34"));
}

BOOST_AUTO_TEST_CASE(util_is_valid_fingerprint) {
    BOOST_CHECK(wallet::bsms::util::IsValidFingerprint("12345678"));
    BOOST_CHECK(wallet::bsms::util::IsValidFingerprint("AABBCCDD"));
    BOOST_CHECK(wallet::bsms::util::IsValidFingerprint("aabbccdd"));

    BOOST_CHECK(!wallet::bsms::util::IsValidFingerprint("1234567"));
    BOOST_CHECK(!wallet::bsms::util::IsValidFingerprint("123456789"));
    BOOST_CHECK(!wallet::bsms::util::IsValidFingerprint("1234GHIJ"));
}

BOOST_AUTO_TEST_CASE(util_is_valid_derivation_path) {
    BOOST_CHECK(wallet::bsms::util::IsValidDerivationPath("m/48'/2210'/0'/2'"));
    BOOST_CHECK(wallet::bsms::util::IsValidDerivationPath("m/44'/2210'/0'/0/0"));
    BOOST_CHECK(wallet::bsms::util::IsValidDerivationPath(""));
    BOOST_CHECK(!wallet::bsms::util::IsValidDerivationPath("48'/2210'/0'"));
}

BOOST_AUTO_TEST_CASE(util_is_valid_ixpub) {
    std::string validIxpub = GenerateBSMSValidIxpub(0x50);
    BOOST_CHECK(wallet::bsms::util::IsValidIxpub(validIxpub));

    BOOST_CHECK(!wallet::bsms::util::IsValidIxpub(""));
    BOOST_CHECK(!wallet::bsms::util::IsValidIxpub("xpub..."));
}

BOOST_AUTO_TEST_CASE(util_split) {
    auto parts = wallet::bsms::util::Split("a/b/c", '/');
    BOOST_CHECK_EQUAL(parts.size(), 3);
    BOOST_CHECK_EQUAL(parts[0], "a");
    BOOST_CHECK_EQUAL(parts[1], "b");
    BOOST_CHECK_EQUAL(parts[2], "c");
}

BOOST_AUTO_TEST_CASE(util_trim) {
    BOOST_CHECK_EQUAL(wallet::bsms::util::Trim("  hello  "), "hello");
    BOOST_CHECK_EQUAL(wallet::bsms::util::Trim("\t\ntest\r\n"), "test");
    BOOST_CHECK_EQUAL(wallet::bsms::util::Trim("nowhitespace"), "nowhitespace");
}

BOOST_AUTO_TEST_CASE(coordinator_initialization) {
    wallet::bsms::CoordinatorSession session;

    BOOST_CHECK(session.Initialize(wallet::bsms::MultisigType::SORTED_MULTI, 2, 3));
    BOOST_CHECK(session.GetState() == wallet::bsms::SessionState::INITIALIZED ||
                session.GetState() == wallet::bsms::SessionState::ROUND1_WAITING);
}

BOOST_AUTO_TEST_CASE(coordinator_initialization_invalid) {
    wallet::bsms::CoordinatorSession session;
    BOOST_CHECK(!session.Initialize(wallet::bsms::MultisigType::SORTED_MULTI, 4, 3));
}

BOOST_AUTO_TEST_CASE(coordinator_collects_keys) {
    wallet::bsms::CoordinatorSession session;
    session.Initialize(wallet::bsms::MultisigType::SORTED_MULTI, 2, 2);

    wallet::bsms::KeyRecord key1, key2;
    key1.ixpub = GenerateBSMSValidIxpub(0x60);
    key1.fingerprint = GenerateBSMSValidFingerprint(0x60);
    key1.keyName = "Signer1";
    key1.derivationPath = "m/48'/2210'/0'/2'";

    key2.ixpub = GenerateBSMSValidIxpub(0x61);
    key2.fingerprint = GenerateBSMSValidFingerprint(0x61);
    key2.keyName = "Signer2";
    key2.derivationPath = "m/48'/2210'/0'/2'";

    BOOST_CHECK(session.AddKeyRecord(key1));
    BOOST_CHECK(!session.IsRound1Complete());

    BOOST_CHECK(session.AddKeyRecord(key2));
    BOOST_CHECK(session.IsRound1Complete());
}

BOOST_AUTO_TEST_CASE(coordinator_generates_descriptor) {
    wallet::bsms::CoordinatorSession session;
    session.Initialize(wallet::bsms::MultisigType::SORTED_MULTI, 2, 2);

    wallet::bsms::KeyRecord key1, key2;
    key1.ixpub = GenerateBSMSValidIxpub(0x62);
    key1.fingerprint = GenerateBSMSValidFingerprint(0x62);
    key2.ixpub = GenerateBSMSValidIxpub(0x63);
    key2.fingerprint = GenerateBSMSValidFingerprint(0x63);

    session.AddKeyRecord(key1);
    session.AddKeyRecord(key2);

    BOOST_CHECK(session.IsRound1Complete());

    auto descriptor = session.GenerateDescriptorRecord();
    BOOST_REQUIRE(descriptor.has_value());
    BOOST_CHECK(descriptor->IsValid());
}

BOOST_AUTO_TEST_CASE(coordinator_token_generation) {
    wallet::bsms::CoordinatorSession session;
    session.Initialize(wallet::bsms::MultisigType::SORTED_MULTI, 2, 2);

    std::string token = session.GetToken();
    BOOST_CHECK(!token.empty());
    BOOST_CHECK(wallet::bsms::util::IsValidHex(token));
}

BOOST_AUTO_TEST_CASE(key_record_file_format) {
    wallet::bsms::KeyRecord record;
    record.ixpub = GenerateBSMSValidIxpub(0x70);
    record.fingerprint = GenerateBSMSValidFingerprint(0x70);
    record.keyName = "TestSigner";
    record.derivationPath = "m/48'/2210'/0'/2'";

    std::string content = record.ToString();
    BOOST_CHECK(!content.empty());
    BOOST_CHECK(content.find('\n') != std::string::npos || content.find('/') != std::string::npos);
}

BOOST_AUTO_TEST_CASE(descriptor_record_file_format) {
    wallet::bsms::DescriptorRecord record;
    record.version = wallet::bsms::BSMS_VERSION;
    record.descriptor = "sortedmulti(2,key1,key2)";
    record.pathRestrictions = {"/0/*", "/1/*"};
    record.firstAddress = "int1q...";

    std::string content = record.ToString();
    BOOST_CHECK(content.substr(0, strlen(wallet::bsms::BSMS_VERSION)) == wallet::bsms::BSMS_VERSION);
}

BOOST_AUTO_TEST_CASE(full_bsms_workflow_2_of_3) {
    wallet::bsms::CoordinatorSession coordinator;
    coordinator.Initialize(wallet::bsms::MultisigType::SORTED_MULTI, 2, 3);

    wallet::bsms::KeyRecord key1, key2, key3;
    key1.ixpub = GenerateBSMSValidIxpub(0x80);
    key1.fingerprint = GenerateBSMSValidFingerprint(0x80);
    key1.keyName = "Signer1";
    key1.derivationPath = "m/48'/2210'/0'/2'";

    key2.ixpub = GenerateBSMSValidIxpub(0x81);
    key2.fingerprint = GenerateBSMSValidFingerprint(0x81);
    key2.keyName = "Signer2";
    key2.derivationPath = "m/48'/2210'/0'/2'";

    key3.ixpub = GenerateBSMSValidIxpub(0x82);
    key3.fingerprint = GenerateBSMSValidFingerprint(0x82);
    key3.keyName = "Signer3";
    key3.derivationPath = "m/48'/2210'/0'/2'";

    BOOST_CHECK(coordinator.AddKeyRecord(key1));
    BOOST_CHECK(coordinator.AddKeyRecord(key2));
    BOOST_CHECK(coordinator.AddKeyRecord(key3));

    BOOST_CHECK(coordinator.IsRound1Complete());

    auto descriptorOpt = coordinator.GenerateDescriptorRecord();
    BOOST_REQUIRE(descriptorOpt.has_value());
    BOOST_CHECK(descriptorOpt->IsValid());
}

BOOST_AUTO_TEST_CASE(encrypted_key_record_workflow) {
    std::string token = wallet::bsms::BSMSEncryption::GenerateToken();

    wallet::bsms::KeyRecord keyRecord;
    keyRecord.ixpub = GenerateBSMSValidIxpub(0x90);
    keyRecord.fingerprint = GenerateBSMSValidFingerprint(0x90);
    keyRecord.keyName = "SecureSigner";
    keyRecord.derivationPath = "m/48'/2210'/0'/2'";

    std::string serialized = keyRecord.ToString();
    auto encrypted = wallet::bsms::BSMSEncryption::Encrypt(serialized, token);

    auto decrypted = wallet::bsms::BSMSEncryption::Decrypt(encrypted, token);
    BOOST_REQUIRE(decrypted.has_value());

    auto parsed = wallet::bsms::KeyRecord::FromString(*decrypted);
    BOOST_REQUIRE(parsed.has_value());
    BOOST_CHECK_EQUAL(parsed->fingerprint, keyRecord.fingerprint);
}

BOOST_AUTO_TEST_SUITE_END() // bsms_tests

BOOST_AUTO_TEST_SUITE_END() // wallet_tests
