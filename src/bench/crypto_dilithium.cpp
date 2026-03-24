// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file LICENSE or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <crypto/crypto.h>

#include <cstdint>
#include <vector>

static void Dilithium5_KeyGen(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto& scheme = crypto::GetSignatureScheme();

    bench.unit("keygen").run([&] {
        crypto::SecretKeyBytes sk;
        crypto::PublicKeyBytes pk;
        scheme.GenerateKeyPair(sk, pk);
        ankerl::nanobench::doNotOptimizeAway(sk);
        ankerl::nanobench::doNotOptimizeAway(pk);
    });
}

static void Dilithium5_Sign(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto& scheme = crypto::GetSignatureScheme();

    // Generate a key pair
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    scheme.GenerateKeyPair(sk, pk);

    // Create a 32-byte message (typical transaction hash)
    std::vector<uint8_t> message(32, 0x42);

    bench.unit("sig").run([&] {
        crypto::SignatureBytes sig;
        scheme.Sign(sk, message, sig);
        ankerl::nanobench::doNotOptimizeAway(sig);
    });
}

static void Dilithium5_Verify(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto& scheme = crypto::GetSignatureScheme();

    // Generate a key pair
    crypto::SecretKeyBytes sk;
    crypto::PublicKeyBytes pk;
    scheme.GenerateKeyPair(sk, pk);

    // Create and sign a message
    std::vector<uint8_t> message(32, 0x42);
    crypto::SignatureBytes sig;
    scheme.Sign(sk, message, sig);

    bench.unit("verify").run([&] {
        auto result = scheme.Verify(pk, message, sig);
        ankerl::nanobench::doNotOptimizeAway(result);
    });
}

static void SHA3_256_32Bytes(benchmark::Bench& bench)
{
    crypto::Initialize();

    std::vector<uint8_t> data(32, 0x42);

    bench.batch(data.size()).unit("byte").run([&] {
        auto hash = crypto::Hash256(data);
        ankerl::nanobench::doNotOptimizeAway(hash);
    });
}

static void SHA3_256_256Bytes(benchmark::Bench& bench)
{
    crypto::Initialize();

    std::vector<uint8_t> data(256, 0x42);

    bench.batch(data.size()).unit("byte").run([&] {
        auto hash = crypto::Hash256(data);
        ankerl::nanobench::doNotOptimizeAway(hash);
    });
}

static void SHA3_256_1MB(benchmark::Bench& bench)
{
    crypto::Initialize();

    std::vector<uint8_t> data(1024 * 1024, 0x42);

    bench.batch(data.size()).unit("byte").run([&] {
        auto hash = crypto::Hash256(data);
        ankerl::nanobench::doNotOptimizeAway(hash);
    });
}

static void ChaCha20Poly1305_Encrypt_64Bytes(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto aead = crypto::GetAEAD();

    std::vector<uint8_t> key(32, 0x01);
    std::vector<uint8_t> nonce(12, 0x02);
    std::vector<uint8_t> plaintext(64, 0x42);
    std::vector<uint8_t> aad(16, 0x03);
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());

    bench.batch(plaintext.size()).unit("byte").run([&] {
        aead->Encrypt(key, nonce, aad, plaintext,
                      crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
        ankerl::nanobench::doNotOptimizeAway(ciphertext);
    });
}

static void ChaCha20Poly1305_Encrypt_256Bytes(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto aead = crypto::GetAEAD();

    std::vector<uint8_t> key(32, 0x01);
    std::vector<uint8_t> nonce(12, 0x02);
    std::vector<uint8_t> plaintext(256, 0x42);
    std::vector<uint8_t> aad(16, 0x03);
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());

    bench.batch(plaintext.size()).unit("byte").run([&] {
        aead->Encrypt(key, nonce, aad, plaintext,
                      crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
        ankerl::nanobench::doNotOptimizeAway(ciphertext);
    });
}

static void ChaCha20Poly1305_Encrypt_1MB(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto aead = crypto::GetAEAD();

    std::vector<uint8_t> key(32, 0x01);
    std::vector<uint8_t> nonce(12, 0x02);
    std::vector<uint8_t> plaintext(1024 * 1024, 0x42);
    std::vector<uint8_t> aad(16, 0x03);
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());

    bench.batch(plaintext.size()).unit("byte").run([&] {
        aead->Encrypt(key, nonce, aad, plaintext,
                      crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});
        ankerl::nanobench::doNotOptimizeAway(ciphertext);
    });
}

static void ChaCha20Poly1305_Decrypt_64Bytes(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto aead = crypto::GetAEAD();

    std::vector<uint8_t> key(32, 0x01);
    std::vector<uint8_t> nonce(12, 0x02);
    std::vector<uint8_t> plaintext(64, 0x42);
    std::vector<uint8_t> aad(16, 0x03);
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    std::vector<uint8_t> decrypted(plaintext.size());

    // Encrypt first
    aead->Encrypt(key, nonce, aad, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    bench.batch(plaintext.size()).unit("byte").run([&] {
        aead->Decrypt(key, nonce, aad, ciphertext,
                      crypto::MutableByteSpan{decrypted.data(), decrypted.size()});
        ankerl::nanobench::doNotOptimizeAway(decrypted);
    });
}

static void ChaCha20Poly1305_Decrypt_256Bytes(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto aead = crypto::GetAEAD();

    std::vector<uint8_t> key(32, 0x01);
    std::vector<uint8_t> nonce(12, 0x02);
    std::vector<uint8_t> plaintext(256, 0x42);
    std::vector<uint8_t> aad(16, 0x03);
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    std::vector<uint8_t> decrypted(plaintext.size());

    // Encrypt first
    aead->Encrypt(key, nonce, aad, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    bench.batch(plaintext.size()).unit("byte").run([&] {
        aead->Decrypt(key, nonce, aad, ciphertext,
                      crypto::MutableByteSpan{decrypted.data(), decrypted.size()});
        ankerl::nanobench::doNotOptimizeAway(decrypted);
    });
}

static void ChaCha20Poly1305_Decrypt_1MB(benchmark::Bench& bench)
{
    crypto::Initialize();
    auto aead = crypto::GetAEAD();

    std::vector<uint8_t> key(32, 0x01);
    std::vector<uint8_t> nonce(12, 0x02);
    std::vector<uint8_t> plaintext(1024 * 1024, 0x42);
    std::vector<uint8_t> aad(16, 0x03);
    std::vector<uint8_t> ciphertext(plaintext.size() + aead->TagSize());
    std::vector<uint8_t> decrypted(plaintext.size());

    // Encrypt first
    aead->Encrypt(key, nonce, aad, plaintext,
                  crypto::MutableByteSpan{ciphertext.data(), ciphertext.size()});

    bench.batch(plaintext.size()).unit("byte").run([&] {
        aead->Decrypt(key, nonce, aad, ciphertext,
                      crypto::MutableByteSpan{decrypted.data(), decrypted.size()});
        ankerl::nanobench::doNotOptimizeAway(decrypted);
    });
}

BENCHMARK(Dilithium5_KeyGen);
BENCHMARK(Dilithium5_Sign);
BENCHMARK(Dilithium5_Verify);
BENCHMARK(SHA3_256_32Bytes);
BENCHMARK(SHA3_256_256Bytes);
BENCHMARK(SHA3_256_1MB);
BENCHMARK(ChaCha20Poly1305_Encrypt_64Bytes);
BENCHMARK(ChaCha20Poly1305_Encrypt_256Bytes);
BENCHMARK(ChaCha20Poly1305_Encrypt_1MB);
BENCHMARK(ChaCha20Poly1305_Decrypt_64Bytes);
BENCHMARK(ChaCha20Poly1305_Decrypt_256Bytes);
BENCHMARK(ChaCha20Poly1305_Decrypt_1MB);
