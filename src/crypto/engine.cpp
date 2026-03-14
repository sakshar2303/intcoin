// Copyright (c) 2024-2026 The INTcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://opensource.org/licenses/MIT.

#include <crypto/crypto.h>
#include <crypto/impl/dilithium5/dilithium5.h>
#include <crypto/impl/kyber1024/kyber1024.h>
#include <crypto/impl/sha3/sha3.h>
#include <crypto/impl/chacha20poly1305/chacha20poly1305.h>

#include <oqs/oqs.h>

#include <atomic>
#include <memory>
#include <mutex>

namespace crypto {

namespace {

std::atomic<bool> g_initialized{false};
std::atomic<int> g_ref_count{0};  // Reference count for thread-safe Init/Shutdown
std::mutex g_init_mutex;

// Singleton instances
std::unique_ptr<ISignatureScheme> g_signature;
std::unique_ptr<IKeyEncapsulation> g_kem;

} // anonymous namespace

CryptoError Initialize() {
    std::lock_guard<std::mutex> lock(g_init_mutex);

    // Increment reference count
    ++g_ref_count;

    if (g_initialized.load()) {
        return CryptoError::OK;  // Already initialized
    }

    // Initialize liboqs
    OQS_init();

    // Create singleton instances
    g_signature = std::make_unique<Dilithium5Signature>();
    g_kem = std::make_unique<Kyber1024KEM>();

    g_initialized.store(true);
    return CryptoError::OK;
}

void Shutdown() {
    std::lock_guard<std::mutex> lock(g_init_mutex);

    if (!g_initialized.load()) {
        return;
    }

    // Decrement reference count - only shutdown when count reaches 0
    if (--g_ref_count > 0) {
        return;  // Other users still active
    }

    // Release singletons
    g_signature.reset();
    g_kem.reset();

    // Cleanup liboqs (if supported)
    // Note: liboqs doesn't have a cleanup function in older versions

    g_initialized.store(false);
}

bool IsInitialized() {
    return g_initialized.load();
}

const char* GetVersion() {
    return "INTcoin Crypto 1.0.0 (Dilithium5 + Kyber1024 + SHA3-256)";
}

ISignatureScheme& GetSignatureScheme() {
    if (!g_initialized.load()) {
        Initialize();
    }
    return *g_signature;
}

IKeyEncapsulation& GetKEM() {
    if (!g_initialized.load()) {
        Initialize();
    }
    return *g_kem;
}

std::unique_ptr<IHashFunction> GetHasher() {
    return CreateSHA3_256();
}

std::unique_ptr<IAEAD> GetAEAD() {
    return CreateChaCha20Poly1305();
}

} // namespace crypto
