// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <wallet/paymentcode.h>
#include <wallet/hdchain.h>
#include <crypto/crypto.h>
#include <primitives/address.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstring>

// Initialize crypto subsystem for tests
struct PaymentCodeTestSetup {
    PaymentCodeTestSetup() {
        crypto::Initialize();
    }
    ~PaymentCodeTestSetup() {
        crypto::Shutdown();
    }
};

BOOST_FIXTURE_TEST_SUITE(paymentcode_tests, PaymentCodeTestSetup)

// ============================================================================
// Payment Code Generation
// ============================================================================

BOOST_AUTO_TEST_CASE(payment_code_generation)
{
    // Create master key from test seed
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    // Generate payment code
    wallet::PaymentCode paymentCode;
    BOOST_CHECK(paymentCode.Generate(master));

    // Verify it's valid and has private key
    BOOST_CHECK(paymentCode.IsValid());
    BOOST_CHECK(paymentCode.HasPrivate());
    BOOST_CHECK_EQUAL(paymentCode.GetVersion(), wallet::PAYMENT_CODE_VERSION);
}

BOOST_AUTO_TEST_CASE(payment_code_serialization)
{
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    wallet::PaymentCode original;
    BOOST_CHECK(original.Generate(master));

    // Serialize (includes private key when present)
    auto serialized = original.Serialize();
    BOOST_CHECK_EQUAL(serialized.size(), wallet::PAYMENT_CODE_FULL_SIZE);

    // Deserialize
    wallet::PaymentCode restored;
    BOOST_CHECK(restored.Deserialize(serialized));

    // Verify restored payment code matches
    BOOST_CHECK(restored.IsValid());
    BOOST_CHECK(restored.HasPrivate());
    BOOST_CHECK_EQUAL(restored.GetVersion(), original.GetVersion());
    BOOST_CHECK_EQUAL(restored.GetFeatures(), original.GetFeatures());
    BOOST_CHECK(restored.GetChainCode() == original.GetChainCode());
}

// ============================================================================
// Payment Code Encoding
// ============================================================================

BOOST_AUTO_TEST_CASE(payment_code_encoding_mainnet)
{
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    wallet::PaymentCode paymentCode;
    BOOST_CHECK(paymentCode.Generate(master));

    // Encode for mainnet
    std::string encoded = paymentCode.Encode(true);

    // Should start with "pay1"
    BOOST_CHECK_EQUAL(encoded.substr(0, 4), "pay1");

    // Should be decodable
    auto decoded = wallet::PaymentCode::Decode(encoded);
    BOOST_CHECK(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
}

BOOST_AUTO_TEST_CASE(payment_code_encoding_testnet)
{
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    wallet::PaymentCode paymentCode;
    BOOST_CHECK(paymentCode.Generate(master));

    // Encode for testnet
    std::string encoded = paymentCode.Encode(false);

    // Should start with "tpay1"
    BOOST_CHECK_EQUAL(encoded.substr(0, 5), "tpay1");

    // Should be decodable
    auto decoded = wallet::PaymentCode::Decode(encoded);
    BOOST_CHECK(decoded.has_value());
    BOOST_CHECK(decoded->IsValid());
}

BOOST_AUTO_TEST_CASE(payment_code_decode_invalid)
{
    // Test invalid payment codes
    auto decoded = wallet::PaymentCode::Decode("");
    BOOST_CHECK(!decoded.has_value());

    decoded = wallet::PaymentCode::Decode("invalid");
    BOOST_CHECK(!decoded.has_value());

    decoded = wallet::PaymentCode::Decode("pay1zzzzz");
    BOOST_CHECK(!decoded.has_value());
}

// ============================================================================
// Notification Address
// ============================================================================

BOOST_AUTO_TEST_CASE(notification_address_mainnet)
{
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    wallet::PaymentCode paymentCode;
    BOOST_CHECK(paymentCode.Generate(master));

    std::string notifAddr = paymentCode.GetNotificationAddress(true);

    // Should be a valid mainnet address (starts with int1q)
    BOOST_CHECK(!notifAddr.empty());
    BOOST_CHECK_EQUAL(notifAddr.substr(0, 5), "int1q");
}

BOOST_AUTO_TEST_CASE(notification_address_testnet)
{
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    wallet::PaymentCode paymentCode;
    BOOST_CHECK(paymentCode.Generate(master));

    std::string notifAddr = paymentCode.GetNotificationAddress(false);

    // Should be a valid testnet address (starts with tint1q)
    BOOST_CHECK(!notifAddr.empty());
    BOOST_CHECK_EQUAL(notifAddr.substr(0, 6), "tint1q");
}

// ============================================================================
// Identifier
// ============================================================================

BOOST_AUTO_TEST_CASE(payment_code_identifier)
{
    std::vector<uint8_t> seed(32, 0x42);
    wallet::HDMasterKey master;
    BOOST_CHECK(master.SetSeed(seed));

    wallet::PaymentCode paymentCode;
    BOOST_CHECK(paymentCode.Generate(master));

    auto identifier = paymentCode.GetIdentifier();
    BOOST_CHECK_EQUAL(identifier.size(), 4);

    // Identifier should be deterministic
    wallet::PaymentCode paymentCode2;
    BOOST_CHECK(paymentCode2.Generate(master));
    auto identifier2 = paymentCode2.GetIdentifier();
    BOOST_CHECK(identifier == identifier2);
}

// ============================================================================
// Notification Payload
// ============================================================================

BOOST_AUTO_TEST_CASE(notification_payload_creation)
{
    // Create sender payment code
    std::vector<uint8_t> senderSeed(32, 0x42);
    wallet::HDMasterKey senderMaster;
    BOOST_CHECK(senderMaster.SetSeed(senderSeed));

    wallet::PaymentCode senderCode;
    BOOST_CHECK(senderCode.Generate(senderMaster));

    // Create recipient payment code
    std::vector<uint8_t> recipientSeed(32, 0x99);
    wallet::HDMasterKey recipientMaster;
    BOOST_CHECK(recipientMaster.SetSeed(recipientSeed));

    wallet::PaymentCode recipientCode;
    BOOST_CHECK(recipientCode.Generate(recipientMaster));

    // Create notification payload
    auto senderIdentifier = senderCode.GetIdentifier();
    crypto::CiphertextBytes ciphertext;
    crypto::SharedSecretBytes sharedSecret;

    auto payload = recipientCode.CreateNotificationPayload(
        senderIdentifier, ciphertext, sharedSecret);

    // Payload should have expected size
    BOOST_CHECK_EQUAL(payload.size(), wallet::NOTIFICATION_PAYLOAD_SIZE);

    // Ciphertext should be set
    BOOST_CHECK(!ciphertext.empty());

    // Shared secret should be set (32 bytes)
    bool hasNonZero = false;
    for (size_t i = 0; i < sharedSecret.size(); ++i) {
        if (sharedSecret[i] != 0) {
            hasNonZero = true;
            break;
        }
    }
    BOOST_CHECK(hasNonZero);
}

BOOST_AUTO_TEST_CASE(notification_processing)
{
    // Create sender payment code
    std::vector<uint8_t> senderSeed(32, 0x42);
    wallet::HDMasterKey senderMaster;
    BOOST_CHECK(senderMaster.SetSeed(senderSeed));

    wallet::PaymentCode senderCode;
    BOOST_CHECK(senderCode.Generate(senderMaster));

    // Create recipient payment code
    std::vector<uint8_t> recipientSeed(32, 0x99);
    wallet::HDMasterKey recipientMaster;
    BOOST_CHECK(recipientMaster.SetSeed(recipientSeed));

    wallet::PaymentCode recipientCode;
    BOOST_CHECK(recipientCode.Generate(recipientMaster));

    // Create notification payload
    auto senderIdentifier = senderCode.GetIdentifier();
    crypto::CiphertextBytes ciphertext;
    crypto::SharedSecretBytes senderSharedSecret;

    auto payload = recipientCode.CreateNotificationPayload(
        senderIdentifier, ciphertext, senderSharedSecret);

    // Recipient processes the notification
    std::array<uint8_t, 4> extractedIdentifier;
    crypto::SharedSecretBytes recipientSharedSecret;

    BOOST_CHECK(recipientCode.ProcessNotification(
        payload, extractedIdentifier, recipientSharedSecret));

    // Extracted identifier should match sender's
    BOOST_CHECK(extractedIdentifier == senderIdentifier);

    // Shared secrets should match
    BOOST_CHECK(senderSharedSecret == recipientSharedSecret);
}

// ============================================================================
// Address Derivation
// ============================================================================

BOOST_AUTO_TEST_CASE(payment_address_derivation)
{
    // Setup shared secret and chain code
    crypto::SharedSecretBytes sharedSecret;
    for (size_t i = 0; i < sharedSecret.size(); ++i) {
        sharedSecret[i] = static_cast<uint8_t>(i);
    }

    std::array<uint8_t, 32> chainCode;
    for (size_t i = 0; i < chainCode.size(); ++i) {
        chainCode[i] = static_cast<uint8_t>(0xFF - i);
    }

    // Derive addresses at different indices
    std::string addr0 = wallet::PaymentCode::DerivePaymentAddress(
        sharedSecret, chainCode, 0, true);
    std::string addr1 = wallet::PaymentCode::DerivePaymentAddress(
        sharedSecret, chainCode, 1, true);
    std::string addr2 = wallet::PaymentCode::DerivePaymentAddress(
        sharedSecret, chainCode, 2, true);

    // All addresses should be valid mainnet addresses
    BOOST_CHECK(!addr0.empty());
    BOOST_CHECK(!addr1.empty());
    BOOST_CHECK(!addr2.empty());
    BOOST_CHECK_EQUAL(addr0.substr(0, 5), "int1q");
    BOOST_CHECK_EQUAL(addr1.substr(0, 5), "int1q");
    BOOST_CHECK_EQUAL(addr2.substr(0, 5), "int1q");

    // All addresses should be different
    BOOST_CHECK(addr0 != addr1);
    BOOST_CHECK(addr1 != addr2);
    BOOST_CHECK(addr0 != addr2);
}

BOOST_AUTO_TEST_CASE(payment_address_determinism)
{
    crypto::SharedSecretBytes sharedSecret;
    for (size_t i = 0; i < sharedSecret.size(); ++i) {
        sharedSecret[i] = static_cast<uint8_t>(i);
    }

    std::array<uint8_t, 32> chainCode;
    for (size_t i = 0; i < chainCode.size(); ++i) {
        chainCode[i] = static_cast<uint8_t>(0xFF - i);
    }

    // Derive same address twice
    std::string addr1 = wallet::PaymentCode::DerivePaymentAddress(
        sharedSecret, chainCode, 0, true);
    std::string addr2 = wallet::PaymentCode::DerivePaymentAddress(
        sharedSecret, chainCode, 0, true);

    // Should be identical
    BOOST_CHECK_EQUAL(addr1, addr2);
}

BOOST_AUTO_TEST_CASE(payment_key_derivation)
{
    crypto::SharedSecretBytes sharedSecret;
    for (size_t i = 0; i < sharedSecret.size(); ++i) {
        sharedSecret[i] = static_cast<uint8_t>(i);
    }

    std::array<uint8_t, 32> chainCode;
    for (size_t i = 0; i < chainCode.size(); ++i) {
        chainCode[i] = static_cast<uint8_t>(0xFF - i);
    }

    // Derive key
    wallet::CKey key;
    BOOST_CHECK(wallet::PaymentCode::DerivePaymentKey(
        sharedSecret, chainCode, 0, key));

    // Key should be valid and usable for signing
    BOOST_CHECK(key.IsValid());

    uint256 hash;
    hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

    std::vector<uint8_t> sig;
    BOOST_CHECK(key.Sign(hash, sig));
    BOOST_CHECK(!sig.empty());
}

// ============================================================================
// IsNotificationTransaction
// ============================================================================

BOOST_AUTO_TEST_CASE(is_notification_transaction)
{
    // Create a simple transaction with OP_RETURN
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    // Add a dummy input
    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    mtx.vin[0].prevout.n = 0;

    // Add OP_RETURN output with notification magic
    std::vector<uint8_t> opReturnData;
    // Magic bytes: "IPPC" (0x49505043)
    opReturnData.push_back(0x49);
    opReturnData.push_back(0x50);
    opReturnData.push_back(0x50);
    opReturnData.push_back(0x43);
    // Version byte
    opReturnData.push_back(0x01);
    // Pad to notification payload size
    opReturnData.resize(wallet::NOTIFICATION_PAYLOAD_SIZE, 0);

    CScript opReturnScript;
    opReturnScript << OP_RETURN;
    opReturnScript.insert(opReturnScript.end(), opReturnData.begin(), opReturnData.end());

    mtx.vout.emplace_back(0, opReturnScript);

    CTransaction tx(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);

    // Should be recognized as notification transaction
    BOOST_CHECK(wallet::IsNotificationTransaction(tx));
}

BOOST_AUTO_TEST_CASE(is_not_notification_transaction)
{
    // Create a normal transaction without OP_RETURN
    CMutableTransaction mtx;
    mtx.nVersion = 2;
    mtx.nLockTime = 0;

    mtx.vin.emplace_back();
    mtx.vin[0].prevout.hash.SetHex("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    mtx.vin[0].prevout.n = 0;

    // Regular P2PKH output
    CScript script;
    script << OP_DUP << OP_HASH160;
    std::vector<uint8_t> hash(20, 0x42);
    script.insert(script.end(), hash.begin(), hash.end());
    script << OP_EQUALVERIFY << OP_CHECKSIG_DILITHIUM;

    mtx.vout.emplace_back(100000, script);

    CTransaction tx(std::move(mtx.vin), std::move(mtx.vout), mtx.nVersion, mtx.nLockTime);

    // Should NOT be recognized as notification transaction
    BOOST_CHECK(!wallet::IsNotificationTransaction(tx));
}

// ============================================================================
// Full Workflow Test
// ============================================================================

BOOST_AUTO_TEST_CASE(full_payment_workflow)
{
    // Alice (recipient) creates a payment code
    std::vector<uint8_t> aliceSeed(32, 0xAA);
    wallet::HDMasterKey aliceMaster;
    BOOST_CHECK(aliceMaster.SetSeed(aliceSeed));

    wallet::PaymentCode aliceCode;
    BOOST_CHECK(aliceCode.Generate(aliceMaster));

    // Alice encodes and publishes her payment code
    std::string aliceEncodedCode = aliceCode.Encode(true);
    BOOST_CHECK(!aliceEncodedCode.empty());

    // Bob (sender) decodes Alice's payment code
    auto alicePublicCode = wallet::PaymentCode::Decode(aliceEncodedCode);
    BOOST_CHECK(alicePublicCode.has_value());
    BOOST_CHECK(alicePublicCode->IsValid());
    BOOST_CHECK(!alicePublicCode->HasPrivate());  // Bob doesn't have Alice's private key

    // Bob creates his own payment code
    std::vector<uint8_t> bobSeed(32, 0xBB);
    wallet::HDMasterKey bobMaster;
    BOOST_CHECK(bobMaster.SetSeed(bobSeed));

    wallet::PaymentCode bobCode;
    BOOST_CHECK(bobCode.Generate(bobMaster));

    // Bob creates notification payload for Alice
    auto bobIdentifier = bobCode.GetIdentifier();
    crypto::CiphertextBytes ciphertext;
    crypto::SharedSecretBytes bobSharedSecret;

    auto payload = alicePublicCode->CreateNotificationPayload(
        bobIdentifier, ciphertext, bobSharedSecret);
    BOOST_CHECK_EQUAL(payload.size(), wallet::NOTIFICATION_PAYLOAD_SIZE);

    // Alice processes Bob's notification
    std::array<uint8_t, 4> extractedIdentifier;
    crypto::SharedSecretBytes aliceSharedSecret;

    BOOST_CHECK(aliceCode.ProcessNotification(
        payload, extractedIdentifier, aliceSharedSecret));

    // Verify sender identifier matches
    BOOST_CHECK(extractedIdentifier == bobIdentifier);

    // Verify shared secrets match
    BOOST_CHECK(aliceSharedSecret == bobSharedSecret);

    // Both can derive the same payment addresses
    auto aliceChainCode = aliceCode.GetChainCode();

    std::string aliceDerived = wallet::PaymentCode::DerivePaymentAddress(
        aliceSharedSecret, aliceChainCode, 0, true);
    std::string bobDerived = wallet::PaymentCode::DerivePaymentAddress(
        bobSharedSecret, aliceChainCode, 0, true);

    BOOST_CHECK_EQUAL(aliceDerived, bobDerived);

    // Bob can send to this address
    // Alice can derive the private key to spend from it
    wallet::CKey aliceKey;
    BOOST_CHECK(wallet::PaymentCode::DerivePaymentKey(
        aliceSharedSecret, aliceChainCode, 0, aliceKey));
    BOOST_CHECK(aliceKey.IsValid());
}

BOOST_AUTO_TEST_SUITE_END()
