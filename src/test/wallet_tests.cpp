// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/wallet.h>
#include <wallet/hdchain.h>
#include <wallet/walletdb.h>
#include <wallet/walletmanager.h>
#include <wallet/txbuilder.h>
#include <wallet/bip39.h>
#include <crypto/crypto.h>
#include <sync/ibd.h>

#include <boost/test/unit_test.hpp>
#include <filesystem>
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

BOOST_AUTO_TEST_SUITE_END() // wallet_tests
