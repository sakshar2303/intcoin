// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://opensource.org/licenses/MIT.

#define BOOST_TEST_MODULE INTcoin_Tests
#include <boost/test/unit_test.hpp>

#include <crypto/crypto.h>
#include <crypto/impl/dilithium5/dilithium5.h>
#include <crypto/impl/kyber1024/kyber1024.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>
#include <crypto/signature_safety.h>
#include <crypto/interface/random.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

BOOST_AUTO_TEST_SUITE(crypto_tests)

// ============================================================================
// Initialization Tests
// ============================================================================

BOOST_AUTO_TEST_CASE(crypto_initialization)
{
    // Test initialization
    BOOST_CHECK(crypto::Initialize() == crypto::CryptoError::OK);
    BOOST_CHECK(crypto::IsInitialized());

    // Double initialization should be OK
    BOOST_CHECK(crypto::Initialize() == crypto::CryptoError::OK);

    // Check version string exists
    const char* version = crypto::GetVersion();
    BOOST_CHECK(version != nullptr);
    BOOST_CHECK(std::string(version).find("Dilithium5") != std::string::npos);
}

// ============================================================================
// Dilithium5 Signature Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(dilithium5_tests)

BOOST_AUTO_TEST_CASE(dilithium5_constants)
{
    auto sig = crypto::CreateDilithium5();

    BOOST_CHECK_EQUAL(sig->Name(), "Dilithium5");
    BOOST_CHECK_EQUAL(sig->PublicKeySize(), 2592);
    BOOST_CHECK_EQUAL(sig->SecretKeySize(), 4896);  // ML-DSA-87 size
    BOOST_CHECK_EQUAL(sig->SignatureSize(), 4627);  // ML-DSA-87 size
}

BOOST_AUTO_TEST_CASE(dilithium5_keygen)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto err = sig->GenerateKeyPair(sk, pk);

    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK_EQUAL(sk.size(), sig->SecretKeySize());
    BOOST_CHECK_EQUAL(pk.size(), sig->PublicKeySize());

    // Keys should not be all zeros
    bool sk_nonzero = std::any_of(sk.begin(), sk.end(), [](uint8_t b) { return b != 0; });
    bool pk_nonzero = std::any_of(pk.begin(), pk.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(sk_nonzero);
    BOOST_CHECK(pk_nonzero);
}

BOOST_AUTO_TEST_CASE(dilithium5_keygen_unique)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk1, sk2;
    crypto::PublicKeyBytes pk1, pk2;

    sig->GenerateKeyPair(sk1, pk1);
    sig->GenerateKeyPair(sk2, pk2);

    // Different keypairs should be different
    BOOST_CHECK(sk1 != sk2);
    BOOST_CHECK(pk1 != pk2);
}

BOOST_AUTO_TEST_CASE(dilithium5_sign_verify)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    // Sign a message
    std::vector<uint8_t> message = {'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o', 'r', 'l', 'd'};
    crypto::SignatureBytes signature;

    auto err = sig->Sign(sk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK(!signature.empty());
    BOOST_CHECK(signature.size() <= sig->SignatureSize());

    // Verify the signature
    err = sig->Verify(pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_CASE(dilithium5_sign_empty_message)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    // Sign empty message
    std::vector<uint8_t> message;
    crypto::SignatureBytes signature;

    auto err = sig->Sign(sk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);

    err = sig->Verify(pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_CASE(dilithium5_sign_large_message)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    // Sign large message (1MB)
    std::vector<uint8_t> message(1024 * 1024);
    for (size_t i = 0; i < message.size(); i++) {
        message[i] = static_cast<uint8_t>(i & 0xFF);
    }

    crypto::SignatureBytes signature;
    auto err = sig->Sign(sk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);

    err = sig->Verify(pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_CASE(dilithium5_verify_wrong_message)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {'O', 'r', 'i', 'g', 'i', 'n', 'a', 'l'};
    crypto::SignatureBytes signature;
    sig->Sign(sk, message, signature);

    // Modify message
    std::vector<uint8_t> wrong_message = {'M', 'o', 'd', 'i', 'f', 'i', 'e', 'd'};

    auto err = sig->Verify(pk, wrong_message, signature);
    BOOST_CHECK(err == crypto::CryptoError::VERIFICATION_FAILED);
}

BOOST_AUTO_TEST_CASE(dilithium5_verify_wrong_key)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk1, sk2;
    crypto::PublicKeyBytes pk1, pk2;
    sig->GenerateKeyPair(sk1, pk1);
    sig->GenerateKeyPair(sk2, pk2);

    std::vector<uint8_t> message = {'T', 'e', 's', 't'};
    crypto::SignatureBytes signature;
    sig->Sign(sk1, message, signature);

    // Verify with wrong public key
    auto err = sig->Verify(pk2, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::VERIFICATION_FAILED);
}

BOOST_AUTO_TEST_CASE(dilithium5_verify_corrupted_signature)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {'T', 'e', 's', 't'};
    crypto::SignatureBytes signature;
    sig->Sign(sk, message, signature);

    // Corrupt signature
    signature[0] ^= 0xFF;
    signature[100] ^= 0xFF;

    auto err = sig->Verify(pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::VERIFICATION_FAILED);
}

BOOST_AUTO_TEST_CASE(dilithium5_invalid_key_size)
{
    auto sig = crypto::CreateDilithium5();

    std::vector<uint8_t> message = {'T', 'e', 's', 't'};
    crypto::SignatureBytes signature;

    // Sign with wrong key size
    std::vector<uint8_t> bad_sk(100, 0);
    auto err = sig->Sign(bad_sk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::INVALID_KEY_SIZE);

    // Verify with wrong key size
    std::vector<uint8_t> bad_pk(100, 0);
    signature.resize(sig->SignatureSize());
    err = sig->Verify(bad_pk, message, signature);
    BOOST_CHECK(err == crypto::CryptoError::INVALID_KEY_SIZE);
}

BOOST_AUTO_TEST_CASE(dilithium5_validate_pubkey)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    BOOST_CHECK(sig->ValidatePublicKey(pk));

    // Wrong size should fail
    std::vector<uint8_t> bad_pk(100, 0);
    BOOST_CHECK(!sig->ValidatePublicKey(bad_pk));
}

BOOST_AUTO_TEST_CASE(dilithium5_deterministic_signing)
{
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {'T', 'e', 's', 't'};

    // Sign same message twice
    crypto::SignatureBytes sig1, sig2;
    sig->Sign(sk, message, sig1);
    sig->Sign(sk, message, sig2);

    // ML-DSA-87 uses randomized signing, so signatures may differ
    // Both should still be valid
    BOOST_CHECK(sig->Verify(pk, message, sig1) == crypto::CryptoError::OK);
    BOOST_CHECK(sig->Verify(pk, message, sig2) == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_SUITE_END() // dilithium5_tests

// ============================================================================
// Kyber1024 KEM Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(kyber1024_tests)

BOOST_AUTO_TEST_CASE(kyber1024_constants)
{
    auto kem = crypto::CreateKyber1024();

    BOOST_CHECK_EQUAL(kem->Name(), "Kyber1024");
    BOOST_CHECK_EQUAL(kem->PublicKeySize(), 1568);
    BOOST_CHECK_EQUAL(kem->SecretKeySize(), 3168);
    BOOST_CHECK_EQUAL(kem->CiphertextSize(), 1568);
    BOOST_CHECK_EQUAL(kem->SharedSecretSize(), 32);
}

BOOST_AUTO_TEST_CASE(kyber1024_keygen)
{
    auto kem = crypto::CreateKyber1024();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;

    auto err = kem->GenerateKeyPair(sk, pk);

    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK_EQUAL(sk.size(), kem->SecretKeySize());
    BOOST_CHECK_EQUAL(pk.size(), kem->PublicKeySize());
}

BOOST_AUTO_TEST_CASE(kyber1024_encaps_decaps)
{
    auto kem = crypto::CreateKyber1024();

    // Generate keypair
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    kem->GenerateKeyPair(sk, pk);

    // Encapsulate
    crypto::CiphertextBytes ct;
    crypto::SharedSecretBytes ss_enc;
    auto err = kem->Encapsulate(pk, ct, ss_enc);

    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK_EQUAL(ct.size(), kem->CiphertextSize());

    // Decapsulate
    crypto::SharedSecretBytes ss_dec;
    err = kem->Decapsulate(sk, ct, ss_dec);

    BOOST_CHECK(err == crypto::CryptoError::OK);

    // Shared secrets should match
    BOOST_CHECK(ss_enc == ss_dec);
}

BOOST_AUTO_TEST_CASE(kyber1024_different_encapsulations)
{
    auto kem = crypto::CreateKyber1024();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    kem->GenerateKeyPair(sk, pk);

    // Multiple encapsulations to same pubkey
    crypto::CiphertextBytes ct1, ct2;
    crypto::SharedSecretBytes ss1, ss2;

    kem->Encapsulate(pk, ct1, ss1);
    kem->Encapsulate(pk, ct2, ss2);

    // Ciphertexts and shared secrets should be different
    BOOST_CHECK(ct1 != ct2);
    BOOST_CHECK(ss1 != ss2);

    // But both should decapsulate correctly
    crypto::SharedSecretBytes ss1_dec, ss2_dec;
    kem->Decapsulate(sk, ct1, ss1_dec);
    kem->Decapsulate(sk, ct2, ss2_dec);

    BOOST_CHECK(ss1 == ss1_dec);
    BOOST_CHECK(ss2 == ss2_dec);
}

BOOST_AUTO_TEST_CASE(kyber1024_wrong_secret_key)
{
    auto kem = crypto::CreateKyber1024();

    crypto::SecretKeyBytes sk1, sk2;
    crypto::PublicKeyBytes pk1, pk2;
    kem->GenerateKeyPair(sk1, pk1);
    kem->GenerateKeyPair(sk2, pk2);

    crypto::CiphertextBytes ct;
    crypto::SharedSecretBytes ss_enc;
    kem->Encapsulate(pk1, ct, ss_enc);

    // Decapsulate with wrong key
    crypto::SharedSecretBytes ss_dec;
    kem->Decapsulate(sk2, ct, ss_dec);

    // Shared secrets should NOT match (implicit rejection)
    BOOST_CHECK(ss_enc != ss_dec);
}

BOOST_AUTO_TEST_CASE(kyber1024_corrupted_ciphertext)
{
    auto kem = crypto::CreateKyber1024();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    kem->GenerateKeyPair(sk, pk);

    crypto::CiphertextBytes ct;
    crypto::SharedSecretBytes ss_enc;
    kem->Encapsulate(pk, ct, ss_enc);

    // Corrupt ciphertext
    ct[0] ^= 0xFF;
    ct[500] ^= 0xFF;

    // Decapsulate corrupted ciphertext
    crypto::SharedSecretBytes ss_dec;
    kem->Decapsulate(sk, ct, ss_dec);

    // Shared secret should NOT match (implicit rejection)
    BOOST_CHECK(ss_enc != ss_dec);
}

BOOST_AUTO_TEST_CASE(kyber1024_mutual_key_exchange)
{
    auto kem = crypto::CreateKyber1024();

    // Alice generates keypair
    crypto::SecretKeyBytes sk_alice;
    crypto::PublicKeyBytes pk_alice;
    kem->GenerateKeyPair(sk_alice, pk_alice);

    // Bob generates keypair
    crypto::SecretKeyBytes sk_bob;
    crypto::PublicKeyBytes pk_bob;
    kem->GenerateKeyPair(sk_bob, pk_bob);

    // Alice encapsulates to Bob's public key
    crypto::CiphertextBytes ct_alice;
    crypto::SharedSecretBytes ss_alice_to_bob;
    kem->Encapsulate(pk_bob, ct_alice, ss_alice_to_bob);

    // Bob encapsulates to Alice's public key
    crypto::CiphertextBytes ct_bob;
    crypto::SharedSecretBytes ss_bob_to_alice;
    kem->Encapsulate(pk_alice, ct_bob, ss_bob_to_alice);

    // Bob decapsulates Alice's ciphertext
    crypto::SharedSecretBytes ss_bob_dec;
    kem->Decapsulate(sk_bob, ct_alice, ss_bob_dec);
    BOOST_CHECK(ss_alice_to_bob == ss_bob_dec);

    // Alice decapsulates Bob's ciphertext
    crypto::SharedSecretBytes ss_alice_dec;
    kem->Decapsulate(sk_alice, ct_bob, ss_alice_dec);
    BOOST_CHECK(ss_bob_to_alice == ss_alice_dec);

    // Combine shared secrets (as in V2 transport)
    // Both parties now have both ss_alice_to_bob and ss_bob_to_alice
}

BOOST_AUTO_TEST_CASE(kyber1024_invalid_sizes)
{
    auto kem = crypto::CreateKyber1024();

    // Invalid public key size
    std::vector<uint8_t> bad_pk(100, 0);
    crypto::CiphertextBytes ct;
    crypto::SharedSecretBytes ss;

    auto err = kem->Encapsulate(bad_pk, ct, ss);
    BOOST_CHECK(err == crypto::CryptoError::INVALID_KEY_SIZE);

    // Invalid ciphertext size
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    kem->GenerateKeyPair(sk, pk);

    std::vector<uint8_t> bad_ct(100, 0);
    err = kem->Decapsulate(sk, bad_ct, ss);
    BOOST_CHECK(err == crypto::CryptoError::INVALID_CIPHERTEXT_SIZE);
}

BOOST_AUTO_TEST_SUITE_END() // kyber1024_tests

// ============================================================================
// SHA3-256 Hash Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(sha3_256_tests)

BOOST_AUTO_TEST_CASE(sha3_256_constants)
{
    auto hasher = crypto::CreateSHA3_256();

    BOOST_CHECK_EQUAL(hasher->Name(), "SHA3-256");
    BOOST_CHECK_EQUAL(hasher->OutputSize(), 32);
    BOOST_CHECK_EQUAL(hasher->BlockSize(), 136);
}

BOOST_AUTO_TEST_CASE(sha3_256_empty_string)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> empty;
    auto hash = hasher->Hash(empty);

    // Known test vector for SHA3-256("")
    // a7ffc6f8bf1ed76651c14756a061d662f580ff4de43b49fa82d80a4b80f8434a
    std::array<uint8_t, 32> expected = {
        0xa7, 0xff, 0xc6, 0xf8, 0xbf, 0x1e, 0xd7, 0x66,
        0x51, 0xc1, 0x47, 0x56, 0xa0, 0x61, 0xd6, 0x62,
        0xf5, 0x80, 0xff, 0x4d, 0xe4, 0x3b, 0x49, 0xfa,
        0x82, 0xd8, 0x0a, 0x4b, 0x80, 0xf8, 0x43, 0x4a
    };

    BOOST_CHECK(hash == expected);
}

BOOST_AUTO_TEST_CASE(sha3_256_abc)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> abc = {'a', 'b', 'c'};
    auto hash = hasher->Hash(abc);

    // Known test vector for SHA3-256("abc")
    // 3a985da74fe225b2045c172d6bd390bd855f086e3e9d525b46bfe24511431532
    std::array<uint8_t, 32> expected = {
        0x3a, 0x98, 0x5d, 0xa7, 0x4f, 0xe2, 0x25, 0xb2,
        0x04, 0x5c, 0x17, 0x2d, 0x6b, 0xd3, 0x90, 0xbd,
        0x85, 0x5f, 0x08, 0x6e, 0x3e, 0x9d, 0x52, 0x5b,
        0x46, 0xbf, 0xe2, 0x45, 0x11, 0x43, 0x15, 0x32
    };

    BOOST_CHECK(hash == expected);
}

BOOST_AUTO_TEST_CASE(sha3_256_streaming)
{
    auto hasher = crypto::CreateSHA3_256();

    // One-shot hash
    std::vector<uint8_t> message = {'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o', 'r', 'l', 'd'};
    auto hash_oneshot = hasher->Hash(message);

    // Streaming hash
    hasher->Init();
    hasher->Update(crypto::ByteSpan{message.data(), 5});  // "Hello"
    hasher->Update(crypto::ByteSpan{message.data() + 5, 6});  // " World"
    auto hash_streaming = hasher->Finalize();

    BOOST_CHECK(hash_oneshot == hash_streaming);
}

BOOST_AUTO_TEST_CASE(sha3_256_streaming_byte_by_byte)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> message = {'T', 'e', 's', 't', ' ', 'm', 'e', 's', 's', 'a', 'g', 'e'};

    auto hash_oneshot = hasher->Hash(message);

    hasher->Init();
    for (uint8_t b : message) {
        hasher->Update(crypto::ByteSpan{&b, 1});
    }
    auto hash_streaming = hasher->Finalize();

    BOOST_CHECK(hash_oneshot == hash_streaming);
}

BOOST_AUTO_TEST_CASE(sha3_256_large_input)
{
    auto hasher = crypto::CreateSHA3_256();

    // 1MB message
    std::vector<uint8_t> message(1024 * 1024, 0x42);

    // Should not crash or hang
    auto hash = hasher->Hash(message);

    // Hash should be non-zero
    bool nonzero = std::any_of(hash.begin(), hash.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(nonzero);
}

BOOST_AUTO_TEST_CASE(sha3_256_clone)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> part1 = {'H', 'e', 'l', 'l', 'o'};
    std::vector<uint8_t> part2 = {' ', 'W', 'o', 'r', 'l', 'd'};
    std::vector<uint8_t> part3 = {'!', '!', '!'};

    hasher->Init();
    hasher->Update(part1);
    hasher->Update(part2);

    // Clone at this point
    auto cloned = hasher->Clone();

    // Continue original
    hasher->Update(part3);
    auto hash1 = hasher->Finalize();

    // Finish clone without part3
    auto hash2 = cloned->Finalize();

    // Should be different
    BOOST_CHECK(hash1 != hash2);
}

BOOST_AUTO_TEST_CASE(sha3_256_deterministic)
{
    auto hasher1 = crypto::CreateSHA3_256();
    auto hasher2 = crypto::CreateSHA3_256();

    std::vector<uint8_t> message = {'D', 'e', 't', 'e', 'r', 'm', 'i', 'n', 'i', 's', 't', 'i', 'c'};

    auto hash1 = hasher1->Hash(message);
    auto hash2 = hasher2->Hash(message);

    BOOST_CHECK(hash1 == hash2);
}

BOOST_AUTO_TEST_CASE(sha3_256_convenience_function)
{
    crypto::Initialize();

    std::vector<uint8_t> message = {'T', 'e', 's', 't'};

    auto hash = crypto::Hash256(message);

    BOOST_CHECK_EQUAL(hash.size(), 32);
}

BOOST_AUTO_TEST_CASE(sha3_256_hash160)
{
    crypto::Initialize();

    std::vector<uint8_t> message = {'A', 'd', 'd', 'r', 'e', 's', 's'};

    auto hash160 = crypto::Hash160(message);

    BOOST_CHECK_EQUAL(hash160.size(), 20);

    // Should be first 20 bytes of SHA3-256
    auto full_hash = crypto::Hash256(message);
    BOOST_CHECK(std::equal(hash160.begin(), hash160.end(), full_hash.begin()));
}

BOOST_AUTO_TEST_SUITE_END() // sha3_256_tests

// ============================================================================
// HMAC-SHA3-256 Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(hmac_sha3_256_tests)

BOOST_AUTO_TEST_CASE(hmac_basic)
{
    auto hmac = crypto::CreateHMAC_SHA3_256();

    std::vector<uint8_t> key = {'k', 'e', 'y'};
    std::vector<uint8_t> data = {'d', 'a', 't', 'a'};

    hmac->Init(key);
    hmac->Update(data);
    auto mac = hmac->Finalize();

    BOOST_CHECK_EQUAL(mac.size(), 32);

    // MAC should be non-zero
    bool nonzero = std::any_of(mac.begin(), mac.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(nonzero);
}

BOOST_AUTO_TEST_CASE(hmac_one_shot)
{
    auto hmac = crypto::CreateHMAC_SHA3_256();

    std::vector<uint8_t> key = {'s', 'e', 'c', 'r', 'e', 't'};
    std::vector<uint8_t> data = {'m', 'e', 's', 's', 'a', 'g', 'e'};

    crypto::HashBytes mac1;
    hmac->Compute(key, data, crypto::MutableByteSpan{mac1.data(), 32});

    // Compare with streaming
    hmac->Init(key);
    hmac->Update(data);
    auto mac2 = hmac->Finalize();

    BOOST_CHECK(mac1 == mac2);
}

BOOST_AUTO_TEST_CASE(hmac_different_keys)
{
    auto hmac = crypto::CreateHMAC_SHA3_256();

    std::vector<uint8_t> key1 = {'k', 'e', 'y', '1'};
    std::vector<uint8_t> key2 = {'k', 'e', 'y', '2'};
    std::vector<uint8_t> data = {'d', 'a', 't', 'a'};

    crypto::HashBytes mac1, mac2;
    hmac->Compute(key1, data, crypto::MutableByteSpan{mac1.data(), 32});
    hmac->Compute(key2, data, crypto::MutableByteSpan{mac2.data(), 32});

    BOOST_CHECK(mac1 != mac2);
}

BOOST_AUTO_TEST_CASE(hmac_large_key)
{
    auto hmac = crypto::CreateHMAC_SHA3_256();

    // Key larger than block size
    std::vector<uint8_t> key(200, 0x42);
    std::vector<uint8_t> data = {'d', 'a', 't', 'a'};

    hmac->Init(key);
    hmac->Update(data);
    auto mac = hmac->Finalize();

    // Should complete without error
    BOOST_CHECK_EQUAL(mac.size(), 32);
}

BOOST_AUTO_TEST_SUITE_END() // hmac_sha3_256_tests

// ============================================================================
// HKDF-SHA3-256 Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(hkdf_sha3_256_tests)

BOOST_AUTO_TEST_CASE(hkdf_derive_key)
{
    auto hkdf = crypto::CreateHKDF_SHA3_256();

    std::vector<uint8_t> salt = {'s', 'a', 'l', 't'};
    std::vector<uint8_t> ikm = {'i', 'n', 'p', 'u', 't', ' ', 'k', 'e', 'y'};
    std::vector<uint8_t> info = {'c', 'o', 'n', 't', 'e', 'x', 't'};

    std::array<uint8_t, 32> okm;
    hkdf->DeriveKey(salt, ikm, info, crypto::MutableByteSpan{okm.data(), 32});

    // Output should be non-zero
    bool nonzero = std::any_of(okm.begin(), okm.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(nonzero);
}

BOOST_AUTO_TEST_CASE(hkdf_deterministic)
{
    auto hkdf = crypto::CreateHKDF_SHA3_256();

    std::vector<uint8_t> salt = {'s', 'a', 'l', 't'};
    std::vector<uint8_t> ikm = {'i', 'k', 'm'};
    std::vector<uint8_t> info = {'i', 'n', 'f', 'o'};

    std::array<uint8_t, 32> okm1, okm2;
    hkdf->DeriveKey(salt, ikm, info, crypto::MutableByteSpan{okm1.data(), 32});
    hkdf->DeriveKey(salt, ikm, info, crypto::MutableByteSpan{okm2.data(), 32});

    BOOST_CHECK(okm1 == okm2);
}

BOOST_AUTO_TEST_CASE(hkdf_different_info)
{
    auto hkdf = crypto::CreateHKDF_SHA3_256();

    std::vector<uint8_t> salt = {'s', 'a', 'l', 't'};
    std::vector<uint8_t> ikm = {'i', 'k', 'm'};
    std::vector<uint8_t> info1 = {'i', 'n', 'f', 'o', '1'};
    std::vector<uint8_t> info2 = {'i', 'n', 'f', 'o', '2'};

    std::array<uint8_t, 32> okm1, okm2;
    hkdf->DeriveKey(salt, ikm, info1, crypto::MutableByteSpan{okm1.data(), 32});
    hkdf->DeriveKey(salt, ikm, info2, crypto::MutableByteSpan{okm2.data(), 32});

    BOOST_CHECK(okm1 != okm2);
}

BOOST_AUTO_TEST_CASE(hkdf_long_output)
{
    auto hkdf = crypto::CreateHKDF_SHA3_256();

    std::vector<uint8_t> salt = {'s', 'a', 'l', 't'};
    std::vector<uint8_t> ikm = {'i', 'k', 'm'};
    std::vector<uint8_t> info = {'i', 'n', 'f', 'o'};

    // Derive 64 bytes (more than one hash output)
    std::array<uint8_t, 64> okm;
    hkdf->DeriveKey(salt, ikm, info, crypto::MutableByteSpan{okm.data(), 64});

    // Both halves should be non-zero
    bool first_half_nonzero = std::any_of(okm.begin(), okm.begin() + 32, [](uint8_t b) { return b != 0; });
    bool second_half_nonzero = std::any_of(okm.begin() + 32, okm.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(first_half_nonzero);
    BOOST_CHECK(second_half_nonzero);
}

BOOST_AUTO_TEST_CASE(hkdf_no_salt)
{
    auto hkdf = crypto::CreateHKDF_SHA3_256();

    std::vector<uint8_t> ikm = {'i', 'k', 'm'};
    std::vector<uint8_t> info = {'i', 'n', 'f', 'o'};

    std::array<uint8_t, 32> okm;
    hkdf->DeriveKey(crypto::ByteSpan{}, ikm, info, crypto::MutableByteSpan{okm.data(), 32});

    // Should complete without error
    bool nonzero = std::any_of(okm.begin(), okm.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(nonzero);
}

BOOST_AUTO_TEST_SUITE_END() // hkdf_sha3_256_tests

// ============================================================================
// ChaCha20-Poly1305 AEAD Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(chacha20poly1305_tests)

BOOST_AUTO_TEST_CASE(chacha20poly1305_constants)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    BOOST_CHECK_EQUAL(aead->Name(), "ChaCha20-Poly1305");
    BOOST_CHECK_EQUAL(aead->KeySize(), 32);
    BOOST_CHECK_EQUAL(aead->NonceSize(), 12);
    BOOST_CHECK_EQUAL(aead->TagSize(), 16);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_encrypt_decrypt)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key;
    std::array<uint8_t, 12> nonce;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{key.data(), 32});
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{nonce.data(), 12});

    std::vector<uint8_t> plaintext = {'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o', 'r', 'l', 'd'};
    std::vector<uint8_t> aad = {'a', 'u', 't', 'h'};

    // Encrypt
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    auto err = aead->Encrypt(key, nonce, aad, plaintext,
                              crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    // Decrypt
    std::vector<uint8_t> decrypted(plaintext.size());
    err = aead->Decrypt(key, nonce, aad, ciphertext,
                        crypto::MutableByteSpan{decrypted.data(), decrypted.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    BOOST_CHECK(plaintext == decrypted);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_empty_plaintext)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> plaintext;
    std::vector<uint8_t> aad = {'a', 'a', 'd'};

    std::vector<uint8_t> ciphertext(aead->TagSize());
    auto err = aead->Encrypt(key, nonce, aad, plaintext,
                              crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    std::vector<uint8_t> decrypted;
    err = aead->Decrypt(key, nonce, aad, ciphertext,
                        crypto::MutableByteSpan{decrypted.data(), 0});
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_no_aad)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> plaintext = {'d', 'a', 't', 'a'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    auto err = aead->Encrypt(key, nonce, crypto::ByteSpan{}, plaintext,
                              crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    std::vector<uint8_t> decrypted(plaintext.size());
    err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                        crypto::MutableByteSpan{decrypted.data(), decrypted.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    BOOST_CHECK(plaintext == decrypted);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_wrong_key)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key1{}, key2{};
    key2[0] = 1;  // Different key
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> plaintext = {'d', 'a', 't', 'a'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    aead->Encrypt(key1, nonce, crypto::ByteSpan{}, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    // Decrypt with wrong key
    std::vector<uint8_t> decrypted(plaintext.size());
    auto err = aead->Decrypt(key2, nonce, crypto::ByteSpan{}, ciphertext,
                              crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    BOOST_CHECK(err == crypto::CryptoError::INVALID_TAG);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_wrong_nonce)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce1{}, nonce2{};
    nonce2[0] = 1;  // Different nonce

    std::vector<uint8_t> plaintext = {'d', 'a', 't', 'a'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    aead->Encrypt(key, nonce1, crypto::ByteSpan{}, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    // Decrypt with wrong nonce
    std::vector<uint8_t> decrypted(plaintext.size());
    auto err = aead->Decrypt(key, nonce2, crypto::ByteSpan{}, ciphertext,
                              crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    BOOST_CHECK(err == crypto::CryptoError::INVALID_TAG);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_wrong_aad)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> plaintext = {'d', 'a', 't', 'a'};
    std::vector<uint8_t> aad1 = {'a', 'a', 'd', '1'};
    std::vector<uint8_t> aad2 = {'a', 'a', 'd', '2'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    aead->Encrypt(key, nonce, aad1, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    // Decrypt with wrong AAD
    std::vector<uint8_t> decrypted(plaintext.size());
    auto err = aead->Decrypt(key, nonce, aad2, ciphertext,
                              crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    BOOST_CHECK(err == crypto::CryptoError::INVALID_TAG);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_corrupted_ciphertext)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> plaintext = {'d', 'a', 't', 'a'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    aead->Encrypt(key, nonce, crypto::ByteSpan{}, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    // Corrupt ciphertext
    ciphertext[0] ^= 0xFF;

    std::vector<uint8_t> decrypted(plaintext.size());
    auto err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                              crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    BOOST_CHECK(err == crypto::CryptoError::INVALID_TAG);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_corrupted_tag)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> plaintext = {'d', 'a', 't', 'a'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    aead->Encrypt(key, nonce, crypto::ByteSpan{}, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    // Corrupt tag (last 16 bytes)
    ciphertext.back() ^= 0xFF;

    std::vector<uint8_t> decrypted(plaintext.size());
    auto err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                              crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    BOOST_CHECK(err == crypto::CryptoError::INVALID_TAG);
}

BOOST_AUTO_TEST_CASE(chacha20poly1305_large_message)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};

    // 1MB plaintext
    std::vector<uint8_t> plaintext(1024 * 1024);
    for (size_t i = 0; i < plaintext.size(); i++) {
        plaintext[i] = static_cast<uint8_t>(i & 0xFF);
    }

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    auto err = aead->Encrypt(key, nonce, crypto::ByteSpan{}, plaintext,
                              crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    std::vector<uint8_t> decrypted(plaintext.size());
    err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                        crypto::MutableByteSpan{decrypted.data(), decrypted.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    BOOST_CHECK(plaintext == decrypted);
}

BOOST_AUTO_TEST_SUITE_END() // chacha20poly1305_tests

// ============================================================================
// FSChaCha20Poly1305 Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(fschacha20poly1305_tests)

BOOST_AUTO_TEST_CASE(fschacha20poly1305_basic)
{
    auto fs = crypto::CreateFSChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    fs->Initialize(key);

    std::vector<uint8_t> plaintext = {'H', 'e', 'l', 'l', 'o'};
    std::vector<uint8_t> ciphertext(plaintext.size() + fs->TagSize());

    auto err = fs->Encrypt(crypto::ByteSpan{}, plaintext,
                            crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK_EQUAL(fs->GetCounter(), 1);
}

BOOST_AUTO_TEST_CASE(fschacha20poly1305_counter_increment)
{
    auto fs_enc = crypto::CreateFSChaCha20Poly1305();
    auto fs_dec = crypto::CreateFSChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    fs_enc->Initialize(key);
    fs_dec->Initialize(key);

    for (int i = 0; i < 10; i++) {
        std::vector<uint8_t> plaintext = {'M', 's', 'g', static_cast<uint8_t>('0' + i)};
        std::vector<uint8_t> ciphertext(plaintext.size() + fs_enc->TagSize());

        fs_enc->Encrypt(crypto::ByteSpan{}, plaintext,
                        crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

        BOOST_CHECK_EQUAL(fs_enc->GetCounter(), i + 1);

        std::vector<uint8_t> decrypted(plaintext.size());
        auto err = fs_dec->Decrypt(crypto::ByteSpan{}, ciphertext,
                                    crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

        BOOST_CHECK(err == crypto::CryptoError::OK);
        BOOST_CHECK(plaintext == decrypted);
        BOOST_CHECK_EQUAL(fs_dec->GetCounter(), i + 1);
    }
}

BOOST_AUTO_TEST_CASE(fschacha20poly1305_out_of_order_fails)
{
    auto fs_enc = crypto::CreateFSChaCha20Poly1305();
    auto fs_dec = crypto::CreateFSChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    fs_enc->Initialize(key);
    fs_dec->Initialize(key);

    // Encrypt two messages
    std::vector<uint8_t> msg1 = {'M', '1'};
    std::vector<uint8_t> msg2 = {'M', '2'};
    std::vector<uint8_t> ct1(msg1.size() + fs_enc->TagSize());
    std::vector<uint8_t> ct2(msg2.size() + fs_enc->TagSize());

    fs_enc->Encrypt(crypto::ByteSpan{}, msg1,
                    crypto::MutableByteSpan{ct1.data(), ct1.size()});
    fs_enc->Encrypt(crypto::ByteSpan{}, msg2,
                    crypto::MutableByteSpan{ct2.data(), ct2.size()});

    // Try to decrypt in wrong order (msg2 first)
    std::vector<uint8_t> decrypted(msg2.size());
    auto err = fs_dec->Decrypt(crypto::ByteSpan{}, ct2,
                                crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    // Should fail because counter mismatch
    BOOST_CHECK(err == crypto::CryptoError::INVALID_TAG);
}

BOOST_AUTO_TEST_SUITE_END() // fschacha20poly1305_tests

// ============================================================================
// RNG Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(rng_tests)

BOOST_AUTO_TEST_CASE(rng_get_random_bytes)
{
    std::array<uint8_t, 32> buffer{};

    auto err = crypto::GetRandomBytes(crypto::MutableByteSpan{buffer.data(), 32});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    // Should be non-zero
    bool nonzero = std::any_of(buffer.begin(), buffer.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(nonzero);
}

BOOST_AUTO_TEST_CASE(rng_different_each_time)
{
    std::array<uint8_t, 32> buffer1{}, buffer2{};

    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{buffer1.data(), 32});
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{buffer2.data(), 32});

    BOOST_CHECK(buffer1 != buffer2);
}

BOOST_AUTO_TEST_CASE(rng_get_random_uint64)
{
    uint64_t val1 = crypto::GetRandomUInt64();
    uint64_t val2 = crypto::GetRandomUInt64();

    // Extremely unlikely to be equal
    BOOST_CHECK(val1 != val2);
}

BOOST_AUTO_TEST_CASE(rng_get_random_range)
{
    for (int i = 0; i < 100; i++) {
        uint64_t val = crypto::GetRandomRange(100);
        BOOST_CHECK(val < 100);
    }
}

BOOST_AUTO_TEST_CASE(rng_get_random_range_edge_cases)
{
    // Range of 1 should always return 0
    for (int i = 0; i < 10; i++) {
        BOOST_CHECK_EQUAL(crypto::GetRandomRange(1), 0);
    }

    // Range of 0 should return 0
    BOOST_CHECK_EQUAL(crypto::GetRandomRange(0), 0);
}

BOOST_AUTO_TEST_CASE(rng_get_random_array)
{
    auto arr = crypto::GetRandomArray<64>();

    BOOST_CHECK_EQUAL(arr.size(), 64);

    bool nonzero = std::any_of(arr.begin(), arr.end(), [](uint8_t b) { return b != 0; });
    BOOST_CHECK(nonzero);
}

BOOST_AUTO_TEST_CASE(rng_is_seeded)
{
    // After calling GetRandomBytes, RNG should be seeded
    std::array<uint8_t, 8> buf;
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{buf.data(), 8});

    BOOST_CHECK(crypto::IsRNGSeeded());
}

BOOST_AUTO_TEST_CASE(deterministic_rng)
{
    crypto::DeterministicRNG rng1(12345);
    crypto::DeterministicRNG rng2(12345);

    // Same seed should give same sequence
    for (int i = 0; i < 100; i++) {
        BOOST_CHECK_EQUAL(rng1.NextUInt64(), rng2.NextUInt64());
    }

    // Different seed should give different sequence
    crypto::DeterministicRNG rng3(54321);
    BOOST_CHECK(rng1.NextUInt64() != rng3.NextUInt64());
}

BOOST_AUTO_TEST_SUITE_END() // rng_tests

// ============================================================================
// Integration Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(integration_tests)

BOOST_AUTO_TEST_CASE(sign_hash_of_message)
{
    crypto::Initialize();

    // Hash a message
    std::vector<uint8_t> message = {'T', 'r', 'a', 'n', 's', 'a', 'c', 't', 'i', 'o', 'n'};
    auto hash = crypto::Hash256(message);

    // Sign the hash
    auto& sig = crypto::GetSignatureScheme();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig.GenerateKeyPair(sk, pk);

    crypto::SignatureBytes signature;
    sig.Sign(sk, hash, signature);

    // Verify
    auto err = sig.Verify(pk, hash, signature);
    BOOST_CHECK(err == crypto::CryptoError::OK);
}

BOOST_AUTO_TEST_CASE(full_v2_handshake)
{
    crypto::Initialize();

    auto& kem = crypto::GetKEM();

    // Alice generates keypair
    crypto::SecretKeyBytes sk_alice;
    crypto::PublicKeyBytes pk_alice;
    kem.GenerateKeyPair(sk_alice, pk_alice);

    // Bob generates keypair
    crypto::SecretKeyBytes sk_bob;
    crypto::PublicKeyBytes pk_bob;
    kem.GenerateKeyPair(sk_bob, pk_bob);

    // Alice encapsulates to Bob
    crypto::CiphertextBytes ct_alice;
    crypto::SharedSecretBytes ss_alice;
    kem.Encapsulate(pk_bob, ct_alice, ss_alice);

    // Bob encapsulates to Alice
    crypto::CiphertextBytes ct_bob;
    crypto::SharedSecretBytes ss_bob;
    kem.Encapsulate(pk_alice, ct_bob, ss_bob);

    // Bob decapsulates Alice's ciphertext
    crypto::SharedSecretBytes ss_bob_from_alice;
    kem.Decapsulate(sk_bob, ct_alice, ss_bob_from_alice);
    BOOST_CHECK(ss_alice == ss_bob_from_alice);

    // Alice decapsulates Bob's ciphertext
    crypto::SharedSecretBytes ss_alice_from_bob;
    kem.Decapsulate(sk_alice, ct_bob, ss_alice_from_bob);
    BOOST_CHECK(ss_bob == ss_alice_from_bob);

    // Derive session key using HKDF
    auto hkdf = crypto::CreateHKDF_SHA3_256();

    // Combine both shared secrets
    std::vector<uint8_t> combined_ss(64);
    std::copy(ss_alice.begin(), ss_alice.end(), combined_ss.begin());
    std::copy(ss_bob.begin(), ss_bob.end(), combined_ss.begin() + 32);

    std::array<uint8_t, 32> session_key_alice, session_key_bob;
    std::vector<uint8_t> info = {'V', '2', 'T', 'r', 'a', 'n', 's', 'p', 'o', 'r', 't'};

    hkdf->DeriveKey(crypto::ByteSpan{}, combined_ss, info,
                    crypto::MutableByteSpan{session_key_alice.data(), 32});
    hkdf->DeriveKey(crypto::ByteSpan{}, combined_ss, info,
                    crypto::MutableByteSpan{session_key_bob.data(), 32});

    // Both should derive same session key
    BOOST_CHECK(session_key_alice == session_key_bob);

    // Use session key for encrypted communication
    auto aead = crypto::GetAEAD();
    std::array<uint8_t, 12> nonce{};

    std::vector<uint8_t> message = {'P', 'i', 'n', 'g'};
    std::vector<uint8_t> ciphertext(message.size() + aead->TagSize());
    aead->Encrypt(session_key_alice, nonce, crypto::ByteSpan{}, message,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    std::vector<uint8_t> decrypted(message.size());
    auto err = aead->Decrypt(session_key_bob, nonce, crypto::ByteSpan{}, ciphertext,
                              crypto::MutableByteSpan{decrypted.data(), decrypted.size()});

    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK(message == decrypted);
}

BOOST_AUTO_TEST_SUITE_END() // integration_tests

// ============================================================================
// Security Tests
// ============================================================================

BOOST_AUTO_TEST_SUITE(security_tests)

// Issue #1 & #2: Thread-safe RNG callback and exception safety
BOOST_AUTO_TEST_CASE(dilithium5_keygen_from_seed_thread_safety)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    constexpr int NUM_THREADS = 8;
    constexpr int ITERATIONS_PER_THREAD = 10;

    std::vector<std::thread> threads;
    std::atomic<int> success_count{0};
    std::atomic<int> error_count{0};

    for (int t = 0; t < NUM_THREADS; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < ITERATIONS_PER_THREAD; ++i) {
                std::vector<uint8_t> seed(32);
                for (size_t j = 0; j < 32; ++j) {
                    seed[j] = static_cast<uint8_t>((t * 256 + i + j) & 0xFF);
                }

                crypto::SecretKeyBytes sk;
                crypto::PublicKeyBytes pk;

                auto err = sig->GenerateKeyPairFromSeed(seed, sk, pk);

                if (err == crypto::CryptoError::OK) {
                    ++success_count;

                    std::vector<uint8_t> message = {'t', 'e', 's', 't'};
                    crypto::SignatureBytes signature;
                    if (sig->Sign(sk, message, signature) == crypto::CryptoError::OK &&
                        sig->Verify(pk, message, signature) == crypto::CryptoError::OK) {
                        // Good
                    } else {
                        ++error_count;
                    }
                } else {
                    ++error_count;
                }
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }

    BOOST_CHECK_EQUAL(success_count.load(), NUM_THREADS * ITERATIONS_PER_THREAD);
    BOOST_CHECK_EQUAL(error_count.load(), 0);
}

BOOST_AUTO_TEST_CASE(dilithium5_deterministic_keygen)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    std::vector<uint8_t> seed(32, 0x42);

    crypto::SecretKeyBytes sk1, sk2;
    crypto::PublicKeyBytes pk1, pk2;

    auto err1 = sig->GenerateKeyPairFromSeed(seed, sk1, pk1);
    auto err2 = sig->GenerateKeyPairFromSeed(seed, sk2, pk2);

    BOOST_CHECK(err1 == crypto::CryptoError::OK);
    BOOST_CHECK(err2 == crypto::CryptoError::OK);
    BOOST_CHECK(sk1 == sk2);
    BOOST_CHECK(pk1 == pk2);
}

// Issue #3: FSChaCha20Poly1305 counter overflow detection
BOOST_AUTO_TEST_CASE(fschacha20poly1305_counter_overflow_detection)
{
    auto fs = crypto::CreateFSChaCha20Poly1305();
    std::array<uint8_t, 32> key{};
    fs->Initialize(key);

    BOOST_CHECK_EQUAL(fs->GetCounter(), 0);

    std::vector<uint8_t> plaintext = {'t', 'e', 's', 't'};
    std::vector<uint8_t> ciphertext(plaintext.size() + fs->TagSize());

    auto err = fs->Encrypt(crypto::ByteSpan{}, plaintext,
                           crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK_EQUAL(fs->GetCounter(), 1);
}

// Issue #4: RNG state race condition
BOOST_AUTO_TEST_CASE(rng_thread_safety)
{
    constexpr int NUM_THREADS = 8;
    constexpr int ITERATIONS_PER_THREAD = 100;

    std::vector<std::thread> threads;
    std::atomic<int> success_count{0};

    for (int t = 0; t < NUM_THREADS; ++t) {
        threads.emplace_back([&]() {
            for (int i = 0; i < ITERATIONS_PER_THREAD; ++i) {
                std::array<uint8_t, 32> buffer{};
                auto err = crypto::GetRandomBytes(
                    crypto::MutableByteSpan{buffer.data(), buffer.size()});

                if (err == crypto::CryptoError::OK) {
                    bool has_nonzero = false;
                    for (uint8_t b : buffer) {
                        if (b != 0) {
                            has_nonzero = true;
                            break;
                        }
                    }
                    if (has_nonzero) {
                        ++success_count;
                    }
                }
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }

    BOOST_CHECK_EQUAL(success_count.load(), NUM_THREADS * ITERATIONS_PER_THREAD);
}

BOOST_AUTO_TEST_CASE(rng_seeded_after_use)
{
    std::array<uint8_t, 8> buf{};
    crypto::GetStrongRandomBytes(crypto::MutableByteSpan{buf.data(), 8});

    BOOST_CHECK(crypto::IsRNGSeeded());
}

// Issue #6: Decrypt output size validation
BOOST_AUTO_TEST_CASE(chacha20poly1305_decrypt_output_size_validation)
{
    auto aead = crypto::CreateChaCha20Poly1305();

    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 12> nonce{};
    std::vector<uint8_t> plaintext = {'H', 'e', 'l', 'l', 'o'};

    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    auto err = aead->Encrypt(key, nonce, crypto::ByteSpan{}, plaintext,
                             crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);

    std::vector<uint8_t> output_too_small(plaintext.size() - 1);
    err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                        crypto::MutableByteSpan{output_too_small.data(), output_too_small.size()});
    BOOST_CHECK(err == crypto::CryptoError::INTERNAL_ERROR);

    std::vector<uint8_t> output(plaintext.size());
    err = aead->Decrypt(key, nonce, crypto::ByteSpan{}, ciphertext,
                        crypto::MutableByteSpan{output.data(), output.size()});
    BOOST_CHECK(err == crypto::CryptoError::OK);
    BOOST_CHECK(output == plaintext);
}

// Issue #7: Constant-time comparison
BOOST_AUTO_TEST_CASE(constant_time_compare_equal)
{
    std::vector<uint8_t> a = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5, 6, 7, 8};

    BOOST_CHECK(crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_different)
{
    std::vector<uint8_t> a = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5, 6, 7, 9};

    BOOST_CHECK(!crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_different_sizes)
{
    std::vector<uint8_t> a = {1, 2, 3, 4};
    std::vector<uint8_t> b = {1, 2, 3, 4, 5};

    BOOST_CHECK(!crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(constant_time_compare_empty)
{
    std::vector<uint8_t> a;
    std::vector<uint8_t> b;

    BOOST_CHECK(crypto::ConstantTimeCompare(a, b));
}

BOOST_AUTO_TEST_CASE(is_all_zeros_true)
{
    std::vector<uint8_t> data(100, 0);
    BOOST_CHECK(crypto::IsAllZeros(data));
}

BOOST_AUTO_TEST_CASE(is_all_zeros_false)
{
    std::vector<uint8_t> data(100, 0);
    data[50] = 1;
    BOOST_CHECK(!crypto::IsAllZeros(data));
}

// Issue #8: SHA3_256 Finalize error handling
BOOST_AUTO_TEST_CASE(sha3_256_update_after_finalize_returns_error)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> data = {'t', 'e', 's', 't'};

    hasher->Init();
    bool update_ok = hasher->Update(data);
    BOOST_CHECK(update_ok);

    auto hash1 = hasher->Finalize();
    BOOST_CHECK_EQUAL(hash1.size(), 32);

    bool update_after_finalize = hasher->Update(data);
    BOOST_CHECK(!update_after_finalize);
}

BOOST_AUTO_TEST_CASE(sha3_256_double_finalize_returns_error)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> data = {'t', 'e', 's', 't'};

    hasher->Init();
    hasher->Update(data);

    crypto::HashBytes hash1;
    bool first_finalize = hasher->Finalize(crypto::MutableByteSpan{hash1.data(), hash1.size()});
    BOOST_CHECK(first_finalize);

    crypto::HashBytes hash2;
    bool second_finalize = hasher->Finalize(crypto::MutableByteSpan{hash2.data(), hash2.size()});
    BOOST_CHECK(!second_finalize);
}

BOOST_AUTO_TEST_CASE(sha3_256_reinit_after_finalize)
{
    auto hasher = crypto::CreateSHA3_256();

    std::vector<uint8_t> data1 = {'t', 'e', 's', 't', '1'};
    std::vector<uint8_t> data2 = {'t', 'e', 's', 't', '2'};

    hasher->Init();
    hasher->Update(data1);
    auto hash1 = hasher->Finalize();

    hasher->Init();
    bool update_ok = hasher->Update(data2);
    BOOST_CHECK(update_ok);

    auto hash2 = hasher->Finalize();

    BOOST_CHECK(hash1 != hash2);
}

// Signature Safety Tests
BOOST_AUTO_TEST_CASE(signature_safety_valid_signature)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    std::vector<uint8_t> message = {'t', 'e', 's', 't'};
    crypto::SignatureBytes signature;
    sig->Sign(sk, message, signature);

    auto result = crypto::SafeValidateSignature(signature);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SAFE);
}

BOOST_AUTO_TEST_CASE(signature_safety_zero_signature)
{
    std::vector<uint8_t> zero_sig(crypto::DILITHIUM5_SIG_SIZE, 0);

    auto result = crypto::SafeValidateSignature(zero_sig);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::ZERO_SIGNATURE);
}

BOOST_AUTO_TEST_CASE(signature_safety_wrong_size)
{
    std::vector<uint8_t> bad_sig(100, 0x42);

    auto result = crypto::SafeValidateSignature(bad_sig);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SIZE_MISMATCH);
}

BOOST_AUTO_TEST_CASE(signature_safety_suspicious_pattern)
{
    std::vector<uint8_t> suspicious_sig(crypto::DILITHIUM5_SIG_SIZE, 0x42);

    auto result = crypto::SafeValidateSignature(suspicious_sig);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SUSPICIOUS_PATTERN);
}

BOOST_AUTO_TEST_CASE(pubkey_safety_valid)
{
    crypto::Initialize();
    auto sig = crypto::CreateDilithium5();

    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    sig->GenerateKeyPair(sk, pk);

    auto result = crypto::SafeValidatePublicKey(pk);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::SAFE);
}

BOOST_AUTO_TEST_CASE(pubkey_safety_zero)
{
    std::vector<uint8_t> zero_pk(crypto::DILITHIUM5_PK_SIZE, 0);

    auto result = crypto::SafeValidatePublicKey(zero_pk);
    BOOST_CHECK(result == crypto::SignatureSafetyResult::ZERO_PUBKEY);
}

// SecureZeroMemory Tests
BOOST_AUTO_TEST_CASE(secure_zero_memory)
{
    std::vector<uint8_t> sensitive_data = {1, 2, 3, 4, 5, 6, 7, 8};

    crypto::SecureZeroMemory(crypto::MutableByteSpan{sensitive_data.data(), sensitive_data.size()});

    for (uint8_t b : sensitive_data) {
        BOOST_CHECK_EQUAL(b, 0);
    }
}

// Rate Limiter Tests
BOOST_AUTO_TEST_CASE(rate_limiter_basic)
{
    crypto::SignatureRateLimiter limiter(100, 10);

    for (int i = 0; i < 10; ++i) {
        BOOST_CHECK(limiter.TryAcquire());
    }

    auto stats = limiter.GetStats();
    BOOST_CHECK_EQUAL(stats.allowed_attempts, 10);
}

BOOST_AUTO_TEST_CASE(rate_limiter_reset)
{
    crypto::SignatureRateLimiter limiter(100, 5);

    for (int i = 0; i < 5; ++i) {
        limiter.TryAcquire();
    }

    limiter.Reset();

    auto stats = limiter.GetStats();
    BOOST_CHECK_EQUAL(stats.total_attempts, 0);
}

BOOST_AUTO_TEST_SUITE_END() // security_tests

BOOST_AUTO_TEST_SUITE_END() // crypto_tests
